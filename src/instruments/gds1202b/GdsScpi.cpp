#include "GdsScpi.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace gds1202b {

namespace {

std::string trim(std::string_view sv) {
    size_t a = 0, b = sv.size();
    while (a < b && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) --b;
    return std::string(sv.substr(a, b - a));
}

std::string toUpper(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> splitColon(std::string_view header) {
    std::vector<std::string> segs;
    size_t i = 0;
    if (!header.empty() && header[0] == ':') i = 1;
    while (i < header.size()) {
        size_t j = header.find(':', i);
        if (j == std::string_view::npos) {
            segs.push_back(toUpper(header.substr(i)));
            break;
        }
        segs.push_back(toUpper(header.substr(i, j - i)));
        i = j + 1;
    }
    return segs;
}

// Match SCPI mnemonic allowing short form (e.g. "CHAN", "SCAL") or long form ("CHANNEL", "SCALE")
bool matchMnem(std::string_view seg, std::string_view shortForm, std::string_view longForm) {
    if (seg == shortForm || seg == longForm) return true;
    if (seg.size() >= shortForm.size() && seg.size() <= longForm.size()) {
        return longForm.substr(0, seg.size()) == seg;
    }
    return false;
}

// Extract trailing numeric index from segment like "CHAN1" / "CHANNEL2" / "MEAS3" / "REF4"
bool matchIndexed(std::string_view seg, std::string_view shortBase, std::string_view longBase, int& outIdx) {
    size_t k = seg.size();
    while (k > 0 && std::isdigit(static_cast<unsigned char>(seg[k - 1]))) --k;
    if (k == seg.size()) return false;
    auto base = seg.substr(0, k);
    if (!matchMnem(base, shortBase, longBase)) return false;
    int idx = 0;
    auto [ptr, ec] = std::from_chars(seg.data() + k, seg.data() + seg.size(), idx);
    if (ec != std::errc{}) return false;
    outIdx = idx;
    return true;
}

bool parseDouble(std::string_view sv, double& out) {
    std::string s = trim(sv);
    if (s.empty()) return false;
    // Strip optional units (V, mV, us, ns, ms, s, Hz, kHz, MHz, %, X)
    double mul = 1.0;
    auto u = toUpper(s);
    auto stripSuffix = [&](std::string_view suf, double factor) -> bool {
        if (u.size() > suf.size() && u.ends_with(suf)) {
            s.resize(s.size() - suf.size());
            mul = factor;
            return true;
        }
        return false;
    };
    if (!stripSuffix("MHZ", 1e6) && !stripSuffix("KHZ", 1e3) && !stripSuffix("HZ", 1.0) &&
        !stripSuffix("MV", 1e-3) && !stripSuffix("UV", 1e-6) && !stripSuffix("KV", 1e3) &&
        !stripSuffix("NS", 1e-9) && !stripSuffix("US", 1e-6) && !stripSuffix("MS", 1e-3) &&
        !stripSuffix("V", 1.0) && !stripSuffix("S", 1.0) && !stripSuffix("%", 1.0) && !stripSuffix("X", 1.0)) {
        mul = 1.0;
    }
    try {
        size_t pos = 0;
        double v = std::stod(s, &pos);
        if (pos == 0 || !std::isfinite(v)) return false;
        out = v * mul;
        return true;
    } catch (...) {
        return false;
    }
}

bool parseBoolOnOff(std::string_view sv, bool& out) {
    auto u = toUpper(trim(sv));
    if (u == "ON" || u == "1" || u == "TRUE") { out = true; return true; }
    if (u == "OFF" || u == "0" || u == "FALSE") { out = false; return true; }
    return false;
}

std::string fmtSciUpper(double v, int prec = 3) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*E", prec, v);
    return buf;
}

std::string fmtSciLower(double v, int prec = 3) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*e", prec, v);
    return buf;
}

std::string fmtFixed(double v, int prec = 3) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", prec, v);
    return buf;
}

std::string onOff(bool b) { return b ? "ON" : "OFF"; }

std::string normalizeChannelSource(std::string_view sv) {
    auto u = toUpper(trim(sv));
    if (u == "1" || u == "CH1" || u == "CHANNEL1") return "CH1";
    if (u == "2" || u == "CH2" || u == "CHANNEL2") return "CH2";
    if (u == "MATH" || u == "M") return "MATH";
    if (u == "EXT" || u == "EXTERNAL") return "EXT";
    if (u == "LINE" || u == "ACLINE") return "LINE";
    return u;
}

// V1/V2, *LRN? and VDEL all use the same source, offset and units as
// the bench. This is a conversion of display divisions, not a second ADC.
lab::CursorAxis configuredCursorAxis(const GdsSettings& settings) {
    lab::ScopeState sc;
    settings.applyToScopeState(sc);
    return lab::cursorAxis(sc);
}

double measurementScale(const GdsSettings& settings,std::string_view source) {
    if (source=="CH1") return settings.ch[0].scale;
    if (source=="CH2") return settings.ch[1].scale;
    if (source!="MATH") return 0.;
    lab::ScopeState scope;
    settings.applyToScopeState(scope);
    if (!scope.mathMode || !scope.ch1On || !scope.ch2On ||
        scope.ch1CurrentProbe || scope.ch2CurrentProbe) return 0.;
    return scope.mathVdiv;
}

enum class CursorUnit { Seconds, Volts, VoltsSquared };

bool parseCursorValue(std::string_view text, CursorUnit unit, double& value) {
    auto input=toUpper(trim(text));
    size_t n=0;
    try { value=std::stod(input,&n); }
    catch (...) { return false; }
    if (unit==CursorUnit::Seconds && input.substr(0,n).find_first_not_of("0123456789+-.E")!=std::string::npos)
        return false;
    const auto suffix=trim(std::string_view(input).substr(n));
    if (!suffix.empty()) {
        if (unit==CursorUnit::Seconds) {
            if      (suffix=="NS") value/=1e9;
            else if (suffix=="US" || suffix=="\xC2\xB5S" || suffix=="\xCE\xBCS") value/=1e6;
            else if (suffix=="MS") value/=1e3;
            else if (suffix!="S") return false;
        } else if (unit==CursorUnit::VoltsSquared) {
            if (suffix!="V2" && suffix!="V^2") return false;
        } else if (suffix=="MV") value*=1e-3;
        else if (suffix=="UV") value*=1e-6;
        else if (suffix=="KV") value*=1e3;
        else if (suffix!="V") return false;
    }
    return std::isfinite(value);
}

} // namespace

GdsScpi::GdsScpi(GdsSettings& settings, TraceProvider traces)
    : m_s(settings), m_traces(std::move(traces)) {}

bool GdsScpi::saveSetup(int slot) {
    if (slot < 1 || slot > 20) return false;
    m_savedSetups[slot] = m_s;
    return true;
}

bool GdsScpi::recallSetup(int slot) {
    auto it = m_savedSetups.find(slot);
    if (it == m_savedSetups.end()) return false;
    m_s = it->second;
    return true;
}

std::span<const double> GdsScpi::selectSourceSamples(std::string_view src, double& outDt) const {
    outDt = 0.0;
    if (!m_traces) return {};
    auto tv = m_traces();
    auto u = toUpper(src);
    if (u == "CH2") { outDt = tv.dt2; return tv.ch2; }
    if (u == "MATH") {
        // A provider may still be serving a held or prior acquisition.
        if (!(measurementScale(m_s,u)>0.)) return {};
        outDt = tv.dtMath;
        return tv.math;
    }
    if (u != "CH1") return {};
    outDt = tv.dt1;
    return tv.ch1;
}

std::string formatTriggerCounter(TriggerCounterReading value) {
    if (value.status==TriggerCounterStatus::BelowRange) return "<2 Hz";
    if (value.status==TriggerCounterStatus::AboveRange) return ">200 MHz";
    if (value.status==TriggerCounterStatus::Aliased) return "ALIAS";
    if (!value.valid()) return "--";
    // Round before choosing the prefix so 999.9999 Hz reads 1.00000 kHz.
    const double factor=std::pow(10.,5.-std::floor(std::log10(value.frequencyHz)));
    const double hz=std::round(value.frequencyHz*factor)/factor;
    const double divisor=hz>=1.e6 ? 1.e6 : hz>=1.e3 ? 1.e3 : 1.;
    const double number=hz/divisor;
    char buf[32];
    std::snprintf(buf,sizeof buf,"%.*f %s",number>=100. ? 3 : number>=10. ? 4 : 5,number,
                  divisor==1.e6 ? "MHz" : divisor==1.e3 ? "kHz" : "Hz");
    return buf;
}

TriggerCounterReading GdsScpi::triggerCounter() const {
    const auto& trig=m_s.trigger;
    // EXT and LINE have no source traces here. In particular, do not
    // silently read CH1 for them or pretend unmodeled filters are active.
    if (!m_traces || (trig.source!="CH1" && trig.source!="CH2") || trig.alternate ||
        trig.type!="EDGE" || trig.couple!="DC" || trig.noiseReject || trig.reject!="OFF" ||
        !std::isfinite(trig.levelHighV)) return {};
    const bool second=trig.source=="CH2";
    const auto& ch=m_s.ch[second ? 1 : 0];
    if (!ch.display || ch.coupling=="GND") return {};
    const auto view=m_traces();
    if (view.triggerCounter) {
        const auto value=*view.triggerCounter;
        if (value.status==TriggerCounterStatus::Valid && !value.valid()) return {};
        return value;
    }
    // For trace-only consumers, use undivided same-slope intervals, not
    // :MEASure:FREQuency? or its cursor gate, source and reference levels.
    return countTriggerEdges(second ? view.ch2 : view.ch1,second ? view.dt2 : view.dt1,
                             trig.levelHighV,trig.edgeSlope=="FALL");
}

std::string GdsScpi::formatLrn() const {
    std::ostringstream os;
    // Exact GW Instek GDS-1202B V1.32 *LRN? layout (142 fields verified live)
    os << ":DISPlay:WAVEform " << m_s.display.waveform
       << ";PERSistence " << (m_s.display.persistenceInf ? std::string("INF") : fmtSciUpper(m_s.display.persistenceS))
       << ";INTensity:WAVEform " << m_s.display.intensityWaveform
       << ";INTensity:GRATicule " << m_s.display.intensityGraticule
       << ";GRATicule " << m_s.display.graticule << ";";

    for (int i = 0; i < 2; ++i) {
        const auto& c = m_s.ch[static_cast<size_t>(i)];
        os << ":CHANnel CH" << (i + 1)
           << ":DISPlay " << onOff(c.display)
           << ";BWLimit " << c.bwLimit
           << ";COUPling " << c.coupling
           << ";INVert " << onOff(c.invert)
           << ";POSition " << fmtSciUpper(c.positionV)
           << ";PROBe:RATio " << fmtSciLower(c.probeRatio)
           << ";PROBe:TYPe " << c.probeType
           << ";SCALe " << fmtSciUpper(c.scale)
           << ";IMPedance 1E+6"
           << ";EXPand " << c.expand << ";";
    }

    os << ":MATH:TYPe " << m_s.math.type
       << ";DISP " << onOff(m_s.math.display)
       << ";DUAL:SOURce1 " << m_s.math.dualSource1
       << ";SOURce2 " << m_s.math.dualSource2
       << ";OPERator " << m_s.math.dualOperator
       << ";POSition " << fmtSciUpper(m_s.math.dualPosition)
       << ";SCALe " << fmtSciUpper(m_s.math.dualScale)
       << ";FFT:SOURce " << m_s.math.fftSource
       << ";MAG " << m_s.math.fftMag
       << ";WINDow " << m_s.math.fftWindow
       << ";POSition " << fmtSciUpper(m_s.math.fftPosition)
       << ";SCALe " << fmtSciUpper(m_s.math.fftScale)
       << ";DEFine " << m_s.math.defineExpr << ";";

    os << ":MATHVAR:VAR1 " << fmtSciUpper(m_s.math.var1, 4)
       << ";VAR2 " << fmtSciUpper(m_s.math.var2, 4)
       << ";ADVanced:POSition " << fmtSciUpper(m_s.math.advPosition)
       << ";ADVanced:SCALe " << fmtSciUpper(m_s.math.advScale) << ";";

    os << ":MEASure:GATing " << m_s.measure.gating
       << ";SOURce1 " << m_s.measure.source1
       << ";SOURce2 " << m_s.measure.source2 << ";";

    os << ":TIMebase:MODe " << m_s.timebase.mode
       << ";SCALe " << fmtSciUpper(m_s.timebase.scale)
       << ";POSition " << fmtSciUpper(m_s.timebase.position)
       << ";WINDow:SCALe " << fmtSciUpper(m_s.timebase.windowScale) << ";";

    // GW Instek V1.32 firmware emits "SAMPE" inside *LRN? (and "SAMPLE" on :ACQ:MOD?)
    std::string acqLrn = (m_s.acquire.mode == "SAMPLE") ? "SAMPE" : m_s.acquire.mode;
    os << ":ACQuire:MODe " << acqLrn
       << ";AVERage " << m_s.acquire.averageCount << ";";

    const auto cAxis=configuredCursorAxis(m_s);
    os << ":CURSor:SOURce " << m_s.cursor.source
       << ";MODe " << m_s.cursor.mode
       << ";H1Position " << (m_s.cursor.hasH ? fmtSciUpper(m_s.cursor.h1Div * m_s.timebase.scale) : "")
       << ";H2Position " << (m_s.cursor.hasH ? fmtSciUpper(m_s.cursor.h2Div * m_s.timebase.scale) : "")
       << ";V1Position " << (m_s.cursor.hasV && cAxis ? fmtSciUpper(cAxis.value(m_s.cursor.v1Div)) : "")
       << ";V2Position " << (m_s.cursor.hasV && cAxis ? fmtSciUpper(cAxis.value(m_s.cursor.v2Div)) : "") << ";";

    os << ":HARDcopy:MODe " << m_s.hardcopy.mode
       << ";PRINTINKSaver " << onOff(m_s.hardcopy.printInkSaver)
       << ";SAVEINKSaver " << onOff(m_s.hardcopy.saveInkSaver)
       << ";SAVEFORMat " << m_s.hardcopy.saveFormat
       << ";ASSIGN " << m_s.hardcopy.assign << ";";

    const auto counter=triggerCounter();
    os << ":TRIGger:FREQuency " << (counter.valid() ? fmtSciUpper(counter.frequencyHz,5) : std::string("   infmHz"))
       << ";TYPe " << m_s.trigger.type
       << ";SOURce " << m_s.trigger.source
       << ";COUPle " << m_s.trigger.couple
       << ";NREJ " << onOff(m_s.trigger.noiseReject)
       << ";REJect " << m_s.trigger.reject
       << ";MODe " << m_s.trigger.mode
       << ";HOLDoff " << fmtSciLower(m_s.trigger.holdoffS)
       << ";LEVelH " << fmtSciUpper(m_s.trigger.levelHighV)
       << ";LEVelL " << (m_s.trigger.hasLevelLow ? fmtSciUpper(m_s.trigger.levelLowV) : std::string("?"))
       << ";EDGe:SLOP " << m_s.trigger.edgeSlope
       << ";DELay:TYPe " << m_s.trigger.delayType
       << ";DELay:TIME " << fmtFixed(m_s.trigger.delayTimeS)
       << ";DELay:EVENt " << m_s.trigger.delayEvents
       << ";DELay:LEVel " << (m_s.trigger.hasDelayLevel ? fmtSciUpper(m_s.trigger.delayLevelV) : std::string("?"))
       << ";DELay:SLOP " << m_s.trigger.delaySlope
       << ";PULSEWidth:POLarity " << m_s.trigger.pwPolarity
       << ";RUNT:POLarity " << m_s.trigger.runtPolarity
       << ";RUNT:WHEn " << m_s.trigger.runtWhen
       << ";RUNT:TIMe " << fmtFixed(m_s.trigger.runtTimeS)
       << ";RISEFall:SLOP " << m_s.trigger.rfSlope
       << ";RISEFall:WHEn " << m_s.trigger.rfWhen
       << ";RISEFall:TIMe " << fmtFixed(m_s.trigger.rfTimeS)
       << ";VIDeo:TYPe " << m_s.trigger.videoType
       << ";VIDeo:FIELd " << m_s.trigger.videoField
       << ";VIDeo:LINe " << m_s.trigger.videoLine
       << ";VIDeo:POLarity " << m_s.trigger.videoPolarity
       << ";PULSe:WHEn " << m_s.trigger.pwWhen
       << ";PULSe:TIME " << fmtFixed(m_s.trigger.pwTimeS)
       << ";ALTernate " << onOff(m_s.trigger.alternate)
       << ";EXTERnal:PRObe:TYPe " << m_s.trigger.extProbeType
       << ";EXTERnal:PRObe:RATio " << fmtSciLower(m_s.trigger.extProbeRatio) << ";";

    for (int i = 0; i < 4; ++i) {
        const auto& r = m_s.ref[static_cast<size_t>(i)];
        os << ":REF" << (i + 1)
           << ":DISPlay " << onOff(r.display)
           << ";TIMebase:POSition " << fmtSciUpper(r.timebasePos)
           << ";SCALe " << fmtSciUpper(r.timebaseScale)
           << ";OFFSet " << fmtSciUpper(r.offsetV)
           << ";SCALe " << fmtSciUpper(r.scaleV) << ";";
    }

    os << ":CHANnel1:LABel " << m_s.ch[0].label << ";"
       << ":CHANnel2:LABel " << m_s.ch[1].label << ";";
    for (int i = 0; i < 4; ++i) os << ":REF" << (i + 1) << ":LABel " << m_s.ref[static_cast<size_t>(i)].label << ";";
    for (int i = 0; i < 20; ++i) os << ":SET" << (i + 1) << ":LABel " << m_s.setupLabels[static_cast<size_t>(i)] << ";";
    os << ":BUS1:LABel " << m_s.bus.label << ";"
       << ":CHANnel1:LABel:DISPlay " << onOff(m_s.ch[0].labelDisplay) << ";"
       << ":CHANnel2:LABel:DISPlay " << onOff(m_s.ch[1].labelDisplay) << ";";
    for (int i = 0; i < 4; ++i) os << ":REF" << i << ":LABel:DISPlay " << onOff(m_s.ref[static_cast<size_t>(i)].labelDisplay) << ";";
    os << ":BUS1:LABel:DISPlay " << onOff(m_s.bus.labelDisplay) << ";";

    return os.str();
}

bool GdsScpi::applyAtlasKeyValue(std::string_view key, std::string_view value) {
    std::string cmd(key);
    if (!value.empty()) {
        cmd.push_back(' ');
        cmd.append(value);
    }
    auto res = executeSingle(cmd);
    return res.ok;
}

ScpiResult GdsScpi::execute(std::string_view commandLine) {
    ScpiResult agg;
    std::string line = trim(commandLine);
    if (line.empty()) return agg;

    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos < line.size()) {
        size_t semi = line.find(';', pos);
        if (semi == std::string::npos) {
            parts.push_back(trim(line.substr(pos)));
            break;
        }
        parts.push_back(trim(line.substr(pos, semi - pos)));
        pos = semi + 1;
    }

    std::vector<std::string> replies;
    for (const auto& part : parts) {
        if (part.empty()) continue;
        auto r = executeSingle(part);
        if (!r.ok) {
            agg.ok = false;
            agg.error = r.error;
            m_esr |= 0x20; // Command error bit
            return agg;
        }
        if (r.mutated) agg.mutated = true;
        if (r.requestedAutoset) agg.requestedAutoset = true;
        if (r.requestedForceTrig) agg.requestedForceTrig = true;
        if (!r.reply.empty()) replies.push_back(r.reply);
    }
    for (size_t i = 0; i < replies.size(); ++i) {
        if (i > 0) agg.reply.push_back(';');
        agg.reply.append(replies[i]);
    }
    return agg;
}

ScpiResult GdsScpi::executeSingle(std::string_view rawCmd) {
    ScpiResult res;
    std::string s = trim(rawCmd);
    if (s.empty()) return res;

    // Split header and optional argument
    size_t sp = s.find_first_of(" \t");
    std::string hdr = (sp == std::string::npos) ? s : s.substr(0, sp);
    std::string arg = (sp == std::string::npos) ? "" : trim(s.substr(sp + 1));
    bool isQuery = (!hdr.empty() && hdr.back() == '?');
    if (isQuery) hdr.pop_back();
    std::string hdrU = toUpper(hdr);

    // --- IEEE 488.2 Common commands ---
    if (hdrU == "*IDN") {
        if (!isQuery) { res.ok = false; res.error = "*IDN is query-only"; return res; }
        res.reply = m_s.manufacturer + "," + m_s.model + "," + m_s.serial + "," + m_s.firmwareVersion;
        return res;
    }
    if (hdrU == "*LRN") {
        if (!isQuery) { res.ok = false; res.error = "*LRN is query-only"; return res; }
        res.reply = formatLrn();
        return res;
    }
    if (hdrU == "*RST") {
        m_s.resetDefault();
        res.mutated = true;
        return res;
    }
    if (hdrU == "*OPC") {
        if (isQuery) res.reply = "1";
        return res;
    }
    if (hdrU == "*CLS") {
        m_esr = 0;
        return res;
    }
    if (hdrU == "*ESR") {
        if (isQuery) { res.reply = std::to_string(m_esr); m_esr = 0; }
        return res;
    }
    if (hdrU == "*SAV") {
        double d = 0;
        if (!parseDouble(arg, d) || !saveSetup(static_cast<int>(d))) {
            res.ok = false; res.error = "Invalid *SAV slot (1..20)";
        }
        return res;
    }
    if (hdrU == "*RCL") {
        double d = 0;
        if (!parseDouble(arg, d) || !recallSetup(static_cast<int>(d))) {
            res.ok = false; res.error = "Invalid or empty *RCL slot";
        } else {
            res.mutated = true;
        }
        return res;
    }

    auto segs = splitColon(hdrU);
    if (segs.empty()) { res.ok = false; res.error = "Empty SCPI header"; return res; }
    const auto& s0 = segs[0];

    // --- Top-level action commands ---
    if (matchMnem(s0, "RUN", "RUN")) { m_s.run = true; m_s.singleArmed = false; res.mutated = true; return res; }
    if (matchMnem(s0, "STOP", "STOP")) { m_s.run = false; m_s.singleArmed = false; res.mutated = true; return res; }
    if (matchMnem(s0, "SING", "SINGLE")) { m_s.run = true; m_s.singleArmed = true; res.mutated = true; return res; }
    if (matchMnem(s0, "AUTOS", "AUTOSET")) { res.requestedAutoset = true; res.mutated = true; return res; }
    if (matchMnem(s0, "FORC", "FORCE")) { res.requestedForceTrig = true; res.mutated = true; return res; }

    // --- :CHANnel<1|2>:* ---
    int chIdx = 0;
    if (matchIndexed(s0, "CHAN", "CHANNEL", chIdx)) {
        if (chIdx < 1 || chIdx > 2) {
            res.ok = false;
            res.error = "GDS-1202B has 2 channels (CH1, CH2); CH3/CH4 not supported";
            return res;
        }
        auto& ch = m_s.ch[static_cast<size_t>(chIdx - 1)];
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :CHAN command"; return res; }
        const auto& s1 = segs[1];

        if (matchMnem(s1, "DISP", "DISPLAY")) {
            if (isQuery) { res.reply = onOff(ch.display); return res; }
            bool b = false;
            if (!parseBoolOnOff(arg, b)) { res.ok = false; res.error = "Invalid bool"; return res; }
            ch.display = b;
            m_s.enforceConstraints();
            res.mutated = true;
            return res;
        }
        if (matchMnem(s1, "COUP", "COUPLING")) {
            if (isQuery) { res.reply = ch.coupling; return res; }
            auto u = toUpper(arg);
            if (u != "DC" && u != "AC" && u != "GND") { res.ok = false; res.error = "Invalid coupling"; return res; }
            ch.coupling = u; res.mutated = true; return res;
        }
        if (matchMnem(s1, "BWL", "BWLIMIT")) {
            if (isQuery) {
                if (ch.bwLimit == "20MHz") res.reply = "2.000E+07";
                else if (ch.bwLimit == "100MHz") res.reply = "1.000E+08";
                else res.reply = "FULL";
                return res;
            }
            auto u = toUpper(arg);
            if (u == "FULL" || u == "OFF" || u == "0") ch.bwLimit = "FULL";
            else if (u == "20M" || u == "20MHZ" || u == "2E7" || u == "2E+7" || u == "20E6" || u == "20000000" || u == "ON" || u == "1") ch.bwLimit = "20MHz";
            else if (u == "100M" || u == "100MHZ" || u == "1E8" || u == "1E+8" || u == "100E6" || u == "100000000") ch.bwLimit = "100MHz";
            else { res.ok = false; res.error = "GDS-1202B BWLimit supports FULL, 20MHz, 100MHz"; return res; }
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "INV", "INVERT")) {
            if (isQuery) { res.reply = onOff(ch.invert); return res; }
            bool b = false;
            if (!parseBoolOnOff(arg, b)) { res.ok = false; res.error = "Invalid bool"; return res; }
            ch.invert = b; res.mutated = true; return res;
        }
        if (matchMnem(s1, "SCAL", "SCALE")) {
            if (isQuery) { res.reply = fmtSciUpper(ch.scale); return res; }
            double v = 0;
            if (!parseDouble(arg, v) || v <= 0.0) { res.ok = false; res.error = "Invalid scale"; return res; }
            ch.scale = v;
            m_s.enforceConstraints();
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "POS", "POSITION")) {
            if (isQuery) { res.reply = fmtSciUpper(ch.positionV); return res; }
            double v = 0;
            if (!parseDouble(arg, v)) { res.ok = false; res.error = "Invalid position"; return res; }
            ch.positionV = v; res.mutated = true; return res;
        }
        if (matchMnem(s1, "IMP", "IMPEDANCE")) {
            if (isQuery) { res.reply = "1E+6"; return res; }
            // GDS-1202B has fixed 1 MOhm input impedance
            ch.impedance = 1e6;
            return res;
        }
        if (matchMnem(s1, "EXP", "EXPAND")) {
            if (isQuery) { res.reply = ch.expand; return res; }
            auto u = toUpper(arg);
            if (u == "GROUND" || u == "GND") ch.expand = "GROUND";
            else if (u == "CENTER" || u == "CENT") ch.expand = "CENTER";
            else { res.ok = false; res.error = "Invalid expand"; return res; }
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "DESK", "DESKEW")) {
            if (isQuery) { res.reply = fmtSciLower(ch.deskewS); return res; }
            double v = 0;
            if (!parseDouble(arg, v)) { res.ok = false; res.error = "Invalid deskew"; return res; }
            ch.deskewS = std::clamp(v, -50e-9, 50e-9);
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "PROB", "PROBE") && segs.size() >= 3) {
            if (matchMnem(segs[2], "RAT", "RATIO")) {
                if (isQuery) { res.reply = fmtSciLower(ch.probeRatio); return res; }
                double r = 1.0;
                if (!parseDouble(arg, r) || r <= 0.0) { res.ok = false; res.error = "Invalid probe ratio"; return res; }
                double oldR = ch.probeRatio;
                ch.probeRatio = std::clamp(r, 0.001, 1000.0);
                if (oldR > 0.0) ch.scale *= (ch.probeRatio / oldR);
                m_s.enforceConstraints();
                res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "TYP", "TYPE")) {
                if (isQuery) { res.reply = ch.probeType; return res; }
                auto u = toUpper(arg);
                if (u.starts_with("VOLT")) ch.probeType = "VOLTAGE";
                else if (u.starts_with("CURR")) ch.probeType = "CURRENT";
                else { res.ok = false; res.error = "Invalid probe type"; return res; }
                res.mutated = true; return res;
            }
        }
        if (matchMnem(s1, "LAB", "LABEL")) {
            if (segs.size() >= 3 && matchMnem(segs[2], "DISP", "DISPLAY")) {
                if (isQuery) { res.reply = onOff(ch.labelDisplay); return res; }
                bool b = false;
                if (!parseBoolOnOff(arg, b)) { res.ok = false; res.error = "Invalid bool"; return res; }
                ch.labelDisplay = b; res.mutated = true; return res;
            }
            if (isQuery) { res.reply = ch.label; return res; }
            ch.label = arg; res.mutated = true; return res;
        }
        res.ok = false; res.error = "Unknown :CHAN subcommand: " + s1; return res;
    }

    // --- :TIMebase:* ---
    if (matchMnem(s0, "TIM", "TIMEBASE")) {
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :TIM"; return res; }
        const auto& s1 = segs[1];
        if (matchMnem(s1, "SCAL", "SCALE")) {
            if (isQuery) { res.reply = fmtSciLower(m_s.timebase.scale, 6); return res; }
            double v = 0;
            if (!parseCursorValue(arg, CursorUnit::Seconds, v) || v <= 0.0) { res.ok = false; res.error = "Invalid timebase scale"; return res; }
            m_s.timebase.scale = v;
            m_s.enforceConstraints();
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "POS", "POSITION")) {
            if (isQuery) { res.reply = fmtSciUpper(m_s.timebase.position); return res; }
            double v = 0;
            if (!parseCursorValue(arg, CursorUnit::Seconds, v)) { res.ok = false; res.error = "Invalid timebase pos"; return res; }
            m_s.timebase.position = v; res.mutated = true; return res;
        }
        if (matchMnem(s1, "MOD", "MODE")) {
            if (isQuery) { res.reply = m_s.timebase.mode; return res; }
            auto u = toUpper(arg);
            if (u == "MAIN" || u == "WINDOW" || u == "ZOOM" || u == "ROLL" || u == "XY" ||
                u == "XY MODE" || u == "TRIGGERED XY") {
                const bool isXy = (u == "XY" || u == "XY MODE" || u == "TRIGGERED XY");
                m_s.timebase.mode = isXy ? "XY" : ((u == "ZOOM") ? "WINDOW" : u);
                m_s.acquire.xyMode = isXy;
                res.mutated = true; return res;
            }
            res.ok = false; res.error = "Invalid timebase mode"; return res;
        }
        if (matchMnem(s1, "WIND", "WINDOW") && segs.size() >= 3) {
            if (matchMnem(segs[2], "SCAL", "SCALE")) {
                if (isQuery) { res.reply = fmtSciUpper(m_s.timebase.windowScale); return res; }
                double v = 0;
                if (!parseDouble(arg, v) || v <= 0.0) { res.ok = false; res.error = "Invalid window scale"; return res; }
                m_s.timebase.windowScale = std::clamp(v, kSdivLadder.front(), m_s.timebase.scale);
                res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "POS", "POSITION")) {
                if (isQuery) { res.reply = fmtSciUpper(m_s.timebase.windowPosition); return res; }
                double v = 0;
                if (!parseDouble(arg, v)) { res.ok = false; res.error = "Invalid window pos"; return res; }
                m_s.timebase.windowPosition = v; res.mutated = true; return res;
            }
        }
        res.ok = false; res.error = "Unknown :TIM subcommand: " + s1; return res;
    }

    // --- :TRIGger:* ---
    if (matchMnem(s0, "TRIG", "TRIGGER")) {
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :TRIG"; return res; }
        const auto& s1 = segs[1];
        if (matchMnem(s1, "TYP", "TYPE")) {
            if (isQuery) { res.reply = m_s.trigger.type; return res; }
            auto u = toUpper(arg);
            if (u == "EDGE" || u == "DELAY" || u == "PULSEWIDTH" || u == "PW" || u == "VIDEO" ||
                u == "RUNT" || u == "RISEFALL" || u == "TIMEOUT" || u == "BUS") {
                m_s.trigger.type = (u == "PW") ? "PULSEWIDTH" : u;
                res.mutated = true; return res;
            }
            res.ok = false; res.error = "Invalid trigger type"; return res;
        }
        if (matchMnem(s1, "SOUR", "SOURCE")) {
            if (isQuery) { res.reply = m_s.trigger.source; return res; }
            auto src = normalizeChannelSource(arg);
            if (src == "EXT" && !m_s.isExtTriggerAllowed()) {
                res.ok = false;
                res.error = "EXT trigger unavailable when CH1 and CH2 are both ON on GDS-1202B";
                return res;
            }
            if (src != "CH1" && src != "CH2" && src != "EXT" && src != "LINE") {
                res.ok = false; res.error = "Invalid trigger source on 2-ch GDS-1202B"; return res;
            }
            m_s.trigger.source = src; res.mutated = true; return res;
        }
        if (matchMnem(s1, "MOD", "MODE")) {
            if (isQuery) { res.reply = m_s.trigger.mode; return res; }
            auto u = toUpper(arg);
            if (u == "AUTO" || u == "NORMAL" || u == "NORM") {
                m_s.trigger.mode = (u == "NORM") ? "NORMAL" : u;
                res.mutated = true; return res;
            }
            res.ok = false; res.error = "Invalid trigger mode"; return res;
        }
        if (matchMnem(s1, "COUP", "COUPLE") || matchMnem(s1, "COUP", "COUPLING")) {
            if (isQuery) { res.reply = m_s.trigger.couple; return res; }
            auto u = toUpper(arg);
            if (u == "DC" || u == "AC" || u == "HFR" || u == "LFR") {
                m_s.trigger.couple = u; res.mutated = true; return res;
            }
            res.ok = false; res.error = "Invalid trigger coupling"; return res;
        }
        if (matchMnem(s1, "NREJ", "NREJECTION")) {
            if (isQuery) { res.reply = onOff(m_s.trigger.noiseReject); return res; }
            bool b = false;
            if (!parseBoolOnOff(arg, b)) { res.ok = false; res.error = "Invalid bool"; return res; }
            m_s.trigger.noiseReject = b; res.mutated = true; return res;
        }
        if (matchMnem(s1, "REJ", "REJECT")) {
            if (isQuery) { res.reply = m_s.trigger.reject; return res; }
            auto u = toUpper(arg);
            if (u == "OFF" || u == "LF" || u == "HF") { m_s.trigger.reject = u; res.mutated = true; return res; }
            res.ok = false; res.error = "Invalid reject"; return res;
        }
        if (matchMnem(s1, "HOLD", "HOLDOFF")) {
            if (isQuery) { res.reply = fmtSciLower(m_s.trigger.holdoffS); return res; }
            double v = 0;
            if (!parseDouble(arg, v) || v < 0.0) { res.ok = false; res.error = "Invalid holdoff"; return res; }
            m_s.trigger.holdoffS = std::clamp(v, 4e-9, 10.0);
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "LEV", "LEVEL") || s1 == "LEVELH" || s1 == "LEVH") {
            if (isQuery) { res.reply = fmtSciUpper(m_s.trigger.levelHighV); return res; }
            double v = 0;
            if (!parseDouble(arg, v)) { res.ok = false; res.error = "Invalid trigger level"; return res; }
            m_s.trigger.levelHighV = v; res.mutated = true; return res;
        }
        if (s1 == "LEVELL" || s1 == "LEVL") {
            if (isQuery) { res.reply = m_s.trigger.hasLevelLow ? fmtSciUpper(m_s.trigger.levelLowV) : "?"; return res; }
            double v = 0;
            if (parseDouble(arg, v)) { m_s.trigger.levelLowV = v; m_s.trigger.hasLevelLow = true; res.mutated = true; }
            return res;
        }
        if (matchMnem(s1, "EDG", "EDGE") && segs.size() >= 3 && matchMnem(segs[2], "SLOP", "SLOPE")) {
            if (isQuery) { res.reply = m_s.trigger.edgeSlope; return res; }
            auto u = toUpper(arg);
            if (u == "RISE" || u == "RISING" || u == "POS") m_s.trigger.edgeSlope = "RISE";
            else if (u == "FALL" || u == "FALLING" || u == "NEG") m_s.trigger.edgeSlope = "FALL";
            else if (u == "EITHER" || u == "EITH") m_s.trigger.edgeSlope = "EITHER";
            else { res.ok = false; res.error = "Invalid slope"; return res; }
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "ALT", "ALTERNATE")) {
            if (isQuery) { res.reply = onOff(m_s.trigger.alternate); return res; }
            bool b = false;
            if (!parseBoolOnOff(arg, b)) { res.ok = false; res.error = "Invalid bool"; return res; }
            m_s.trigger.alternate = b; res.mutated = true; return res;
        }
        if (matchMnem(s1, "FREQ", "FREQUENCY")) {
            if (isQuery) {
                const auto counter=triggerCounter();
                res.reply=counter.valid() ? fmtSciUpper(counter.frequencyHz,5) : "infmHz";
            } else {
                res.ok=false;
                res.error="Trigger frequency is read-only";
            }
            return res;
        }
        if (matchMnem(s1, "DEL", "DELAY") && segs.size() >= 3) {
            if (matchMnem(segs[2], "TYP", "TYPE")) {
                if (isQuery) { res.reply = m_s.trigger.delayType; return res; }
                m_s.trigger.delayType = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "TIM", "TIME")) {
                if (isQuery) { res.reply = fmtFixed(m_s.trigger.delayTimeS); return res; }
                double v = 0; if (parseDouble(arg, v)) { m_s.trigger.delayTimeS = std::max(0.0, v); res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[2], "EVEN", "EVENT")) {
                if (isQuery) { res.reply = std::to_string(m_s.trigger.delayEvents); return res; }
                double v = 1; if (parseDouble(arg, v)) { m_s.trigger.delayEvents = std::max(1, static_cast<int>(v)); res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[2], "SLOP", "SLOPE")) {
                if (isQuery) { res.reply = m_s.trigger.delaySlope; return res; }
                m_s.trigger.delaySlope = toUpper(arg); res.mutated = true; return res;
            }
        }
        if ((matchMnem(s1, "PULS", "PULSEWIDTH") || matchMnem(s1, "PULS", "PULSE")) && segs.size() >= 3) {
            if (matchMnem(segs[2], "POL", "POLARITY")) {
                if (isQuery) { res.reply = m_s.trigger.pwPolarity; return res; }
                m_s.trigger.pwPolarity = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "WHE", "WHEN")) {
                if (isQuery) { res.reply = m_s.trigger.pwWhen; return res; }
                m_s.trigger.pwWhen = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "TIM", "TIME")) {
                if (isQuery) { res.reply = fmtFixed(m_s.trigger.pwTimeS); return res; }
                double v = 0; if (parseDouble(arg, v)) { m_s.trigger.pwTimeS = std::max(0.0, v); res.mutated = true; }
                return res;
            }
        }
        if (matchMnem(s1, "VID", "VIDEO") && segs.size() >= 3) {
            if (matchMnem(segs[2], "TYP", "TYPE")) {
                if (isQuery) { res.reply = m_s.trigger.videoType; return res; }
                m_s.trigger.videoType = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "FIEL", "FIELD")) {
                if (isQuery) { res.reply = m_s.trigger.videoField; return res; }
                m_s.trigger.videoField = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "LIN", "LINE")) {
                if (isQuery) { res.reply = std::to_string(m_s.trigger.videoLine); return res; }
                double v = 1; if (parseDouble(arg, v)) { m_s.trigger.videoLine = std::max(1, static_cast<int>(v)); res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[2], "POL", "POLARITY")) {
                if (isQuery) { res.reply = m_s.trigger.videoPolarity; return res; }
                m_s.trigger.videoPolarity = toUpper(arg); res.mutated = true; return res;
            }
        }
        if (matchMnem(s1, "RUNT", "RUNT") && segs.size() >= 3) {
            if (matchMnem(segs[2], "POL", "POLARITY")) {
                if (isQuery) { res.reply = m_s.trigger.runtPolarity; return res; }
                m_s.trigger.runtPolarity = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "WHE", "WHEN")) {
                if (isQuery) { res.reply = m_s.trigger.runtWhen; return res; }
                m_s.trigger.runtWhen = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "TIM", "TIME")) {
                if (isQuery) { res.reply = fmtFixed(m_s.trigger.runtTimeS); return res; }
                double v = 0; if (parseDouble(arg, v)) { m_s.trigger.runtTimeS = std::max(0.0, v); res.mutated = true; }
                return res;
            }
        }
        if (matchMnem(s1, "RISEF", "RISEFALL") && segs.size() >= 3) {
            if (matchMnem(segs[2], "SLOP", "SLOPE")) {
                if (isQuery) { res.reply = m_s.trigger.rfSlope; return res; }
                m_s.trigger.rfSlope = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "WHE", "WHEN")) {
                if (isQuery) { res.reply = m_s.trigger.rfWhen; return res; }
                m_s.trigger.rfWhen = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[2], "TIM", "TIME")) {
                if (isQuery) { res.reply = fmtFixed(m_s.trigger.rfTimeS); return res; }
                double v = 0; if (parseDouble(arg, v)) { m_s.trigger.rfTimeS = std::max(0.0, v); res.mutated = true; }
                return res;
            }
        }
        if (matchMnem(s1, "EXTER", "EXTERNAL") && segs.size() >= 4 && matchMnem(segs[2], "PROB", "PROBE")) {
            if (matchMnem(segs[3], "TYP", "TYPE")) {
                if (isQuery) { res.reply = m_s.trigger.extProbeType; return res; }
                m_s.trigger.extProbeType = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[3], "RAT", "RATIO")) {
                if (isQuery) { res.reply = fmtSciLower(m_s.trigger.extProbeRatio); return res; }
                double r = 1.0; if (parseDouble(arg, r) && r > 0.0) { m_s.trigger.extProbeRatio = r; res.mutated = true; }
                return res;
            }
        }
        res.ok = false; res.error = "Unknown :TRIG subcommand: " + s1; return res;
    }

    // --- :ACQuire:* ---
    if (matchMnem(s0, "ACQ", "ACQUIRE")) {
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :ACQ"; return res; }
        const auto& s1 = segs[1];
        if (matchMnem(s1, "MOD", "MODE")) {
            if (isQuery) {
                res.reply = (m_s.acquire.mode == "PEAKDETECT") ? "PDETECT" : m_s.acquire.mode;
                return res;
            }
            auto u = toUpper(arg);
            if (u == "SAMPLE" || u == "SAMPE" || u == "SAMP") m_s.acquire.mode = "SAMPLE";
            else if (u == "PEAKDETECT" || u == "PDETECT" || u == "PEAK") m_s.acquire.mode = "PEAKDETECT";
            else if (u == "AVERAGE" || u == "AVER") m_s.acquire.mode = "AVERAGE";
            else if (u == "HIGHRES" || u == "HIRES") m_s.acquire.mode = "HIGHRES";
            else { res.ok = false; res.error = "Invalid acquire mode"; return res; }
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "AVER", "AVERAGE")) {
            if (isQuery) { res.reply = std::to_string(m_s.acquire.averageCount); return res; }
            double v = 4;
            if (!parseDouble(arg, v)) { res.ok = false; res.error = "Invalid average count"; return res; }
            int best = kAverageCounts[0];
            for (int c : kAverageCounts) if (std::abs(c - v) < std::abs(best - v)) best = c;
            m_s.acquire.averageCount = best; res.mutated = true; return res;
        }
        if (matchMnem(s1, "REC", "RECORDLENGTH") || matchMnem(s1, "LENG", "LENGTH")) {
            if (isQuery) { res.reply = std::to_string(m_s.acquire.recordLength); return res; }
            double v = 10000;
            if (!parseDouble(arg, v)) { res.ok = false; res.error = "Invalid record length"; return res; }
            int best = kRecordLengths[0];
            for (int c : kRecordLengths) if (std::abs(c - v) < std::abs(best - v)) best = c;
            m_s.acquire.recordLength = best; res.mutated = true; return res;
        }
        if (s1 == "XY") {
            if (isQuery) { res.reply = onOff(m_s.acquire.xyMode); return res; }
            bool b = false;
            if (!parseBoolOnOff(arg, b)) { res.ok = false; res.error = "Invalid bool"; return res; }
            m_s.acquire.xyMode = b;
            m_s.timebase.mode = b ? "XY" : "MAIN";
            res.mutated = true; return res;
        }
        res.ok = false; res.error = "Unknown :ACQ subcommand: " + s1; return res;
    }

    // --- :DISPlay:* ---
    if (matchMnem(s0, "DISP", "DISPLAY")) {
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :DISP"; return res; }
        const auto& s1 = segs[1];
        if (matchMnem(s1, "WAVE", "WAVEFORM")) {
            if (isQuery) { res.reply = m_s.display.waveform; return res; }
            auto u = toUpper(arg);
            if (u == "VECTOR" || u == "VECTORS") m_s.display.waveform = "VECTOR";
            else if (u == "DOTS" || u == "DOT") m_s.display.waveform = "DOTS";
            else { res.ok = false; res.error = "Invalid display waveform"; return res; }
            res.mutated = true; return res;
        }
        if (matchMnem(s1, "PERS", "PERSISTENCE")) {
            if (isQuery) { res.reply = m_s.display.persistenceInf ? "INF" : fmtSciUpper(m_s.display.persistenceS); return res; }
            auto u = toUpper(arg);
            if (u == "INF" || u == "INFINITE") { m_s.display.persistenceInf = true; res.mutated = true; return res; }
            double v = 0.24;
            if (parseDouble(arg, v)) { m_s.display.persistenceInf = false; m_s.display.persistenceS = std::clamp(v, 0.016, 4.0); res.mutated = true; return res; }
            res.ok = false; res.error = "Invalid persistence"; return res;
        }
        if (matchMnem(s1, "GRAT", "GRATICULE")) {
            if (isQuery) { res.reply = m_s.display.graticule; return res; }
            auto u = toUpper(arg);
            if (u == "FULL" || u == "GRID" || u == "CROSS" || u == "FRAME") { m_s.display.graticule = u; res.mutated = true; return res; }
            res.ok = false; res.error = "Invalid graticule"; return res;
        }
        if (matchMnem(s1, "INT", "INTENSITY") && segs.size() >= 3) {
            if (matchMnem(segs[2], "WAVE", "WAVEFORM")) {
                if (isQuery) { res.reply = std::to_string(m_s.display.intensityWaveform); return res; }
                double v = 50; if (parseDouble(arg, v)) { m_s.display.intensityWaveform = std::clamp(static_cast<int>(v), 0, 100); res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[2], "GRAT", "GRATICULE")) {
                if (isQuery) { res.reply = std::to_string(m_s.display.intensityGraticule); return res; }
                double v = 50; if (parseDouble(arg, v)) { m_s.display.intensityGraticule = std::clamp(static_cast<int>(v), 0, 100); res.mutated = true; }
                return res;
            }
        }
        res.ok = false; res.error = "Unknown :DISP subcommand: " + s1; return res;
    }

    // --- :CURSor:* ---
    if (matchMnem(s0, "CURS", "CURSOR")) {
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :CURS"; return res; }
        const auto& s1 = segs[1];
        if (matchMnem(s1, "SOUR", "SOURCE")) {
            if (isQuery) { res.reply = m_s.cursor.source; return res; }
            const auto source=normalizeChannelSource(arg);
            if (!lab::isCursorSource(source)) {
                res.ok=false; res.error="Invalid cursor source"; return res;
            }
            m_s.cursor.source=source; res.mutated=true; return res;
        }
        if (matchMnem(s1, "MOD", "MODE")) {
            if (isQuery) {
                if (m_s.cursor.mode == "HORIZONTAL") res.reply = "H";
                else if (m_s.cursor.mode == "VERTICAL") res.reply = "V";
                else if (m_s.cursor.mode == "BOTH") res.reply = "HV";
                else res.reply = "OFF";
                return res;
            }
            auto u = toUpper(arg);
            if (u == "OFF" || u == "H" || u == "HORIZONTAL" || u == "HOR" ||
                u == "V" || u == "VERTICAL" || u == "VER" || u == "HV" || u == "BOTH") {
                if (u == "H" || u == "HOR") u = "HORIZONTAL";
                if (u == "V" || u == "VER") u = "VERTICAL";
                if (u == "HV") u = "BOTH";
                m_s.cursor.mode = u;
                m_s.cursor.hasH = (u == "HORIZONTAL" || u == "BOTH");
                m_s.cursor.hasV = (u == "VERTICAL" || u == "BOTH");
                res.mutated = true; return res;
            }
            res.ok = false; res.error = "Invalid cursor mode"; return res;
        }
        const bool firstH=matchMnem(s1,"H1P","H1POSITION");
        if (firstH || matchMnem(s1,"H2P","H2POSITION")) {
            auto& div=firstH ? m_s.cursor.h1Div : m_s.cursor.h2Div;
            const auto scale=m_s.timebase.scale;
            if (!(scale>0.) || !std::isfinite(scale)) {
                res.ok=false; res.error="Invalid cursor timebase"; return res;
            }
            if (isQuery) {
                if (!(std::abs(div)<=5.) || !std::isfinite(div*scale)) {
                    res.ok=false; res.error="Invalid cursor position"; return res;
                }
                res.reply=fmtSciUpper(div*scale); return res;
            }
            double value=0.;
            // Allow only the rounding of an exact endpoint expressed in another unit.
            if (!parseCursorValue(arg,CursorUnit::Seconds,value) ||
                !(std::abs(value/scale)<=std::nextafter(5.,6.))) {
                res.ok=false; res.error="Invalid cursor time, unit or position"; return res;
            }
            div=std::clamp(value/scale,-5.,5.);
            m_s.cursor.hasH=true; res.mutated=true; return res;
        }
        const bool firstV=matchMnem(s1,"V1P","V1POSITION");
        if (firstV || matchMnem(s1,"V2P","V2POSITION")) {
            const auto axis=configuredCursorAxis(m_s);
            if (!axis) { res.ok=false; res.error=axis.error; return res; }
            auto& div=firstV ? m_s.cursor.v1Div : m_s.cursor.v2Div;
            if (isQuery) { res.reply=fmtSciUpper(axis.value(div)); return res; }
            double value=0.;
            const auto unit=axis.squared ? CursorUnit::VoltsSquared : CursorUnit::Volts;
            if (!parseCursorValue(arg,unit,value) ||
                !(std::abs(axis.position(value))<=4.)) {
                res.ok=false; res.error="Invalid cursor value, unit or position"; return res;
            }
            div=axis.position(value);
            m_s.cursor.hasV=true; res.mutated=true; return res;
        }
        const bool horizontal=matchMnem(s1,"HDEL","HDELTA");
        if (isQuery && (horizontal || matchMnem(s1,"VDEL","VDELTA"))) {
            const auto axis=configuredCursorAxis(m_s);
            if (!axis) { res.ok=false; res.error=axis.error; return res; }
            const auto& cur=m_s.cursor;
            double delta=0.;
            if (horizontal) {
                delta=(cur.h2Div-cur.h1Div)*m_s.timebase.scale;
                if ((cur.mode!="HORIZONTAL" && cur.mode!="BOTH") ||
                    !(std::abs(cur.h1Div)<=5.) || !(std::abs(cur.h2Div)<=5.) ||
                    !(m_s.timebase.scale>0.) || !std::isfinite(delta)) {
                    res.ok=false; res.error="No active horizontal cursor pair"; return res;
                }
            } else {
                if ((cur.mode!="VERTICAL" && cur.mode!="BOTH") ||
                    !(std::abs(cur.v1Div)<=4.) || !(std::abs(cur.v2Div)<=4.)) {
                    res.ok=false; res.error="No active vertical cursor pair"; return res;
                }
                delta=axis.delta(cur.v1Div,cur.v2Div);
            }
            double dt=0.;
            if (selectSourceSamples(cur.source,dt).empty()) {
                res.ok=false; res.error="No selected trace"; return res;
            }
            res.reply=fmtSciUpper(delta);
            return res;
        }
        res.ok = false; res.error = "Unknown :CURS subcommand: " + s1; return res;
    }

    // --- :MATH:* and :MATHVAR:* ---
    if (matchMnem(s0, "MATH", "MATH")) {
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :MATH"; return res; }
        const auto& s1 = segs[1];
        if (matchMnem(s1, "DISP", "DISPLAY")) {
            if (isQuery) { res.reply = onOff(m_s.math.display); return res; }
            bool b = false; if (!parseBoolOnOff(arg, b)) { res.ok = false; res.error = "Invalid bool"; return res; }
            m_s.math.display = b; res.mutated = true; return res;
        }
        if (matchMnem(s1, "TYP", "TYPE")) {
            if (isQuery) { res.reply = m_s.math.type; return res; }
            auto u = toUpper(arg);
            if (u == "DUAL" || u == "FFT" || u == "ADVANCED" || u == "ADV") {
                m_s.math.type = (u == "ADV") ? "ADVANCED" : u; res.mutated = true; return res;
            }
            res.ok = false; res.error = "Invalid math type"; return res;
        }
        if (matchMnem(s1, "DUAL", "DUAL") && segs.size() >= 3) {
            if (matchMnem(segs[2], "SOUR1", "SOURCE1")) { if (isQuery) { res.reply = m_s.math.dualSource1; return res; } m_s.math.dualSource1 = normalizeChannelSource(arg); res.mutated = true; return res; }
            if (matchMnem(segs[2], "SOUR2", "SOURCE2")) { if (isQuery) { res.reply = m_s.math.dualSource2; return res; } m_s.math.dualSource2 = normalizeChannelSource(arg); res.mutated = true; return res; }
            if (matchMnem(segs[2], "OPER", "OPERATOR")) { if (isQuery) { res.reply = m_s.math.dualOperator; return res; } m_s.math.dualOperator = toUpper(arg); res.mutated = true; return res; }
            if (matchMnem(segs[2], "SCAL", "SCALE")) { if (isQuery) { res.reply = fmtSciUpper(m_s.math.dualScale); return res; } double v = 1; if (parseDouble(arg, v) && v > 0) { m_s.math.dualScale = v; res.mutated = true; } return res; }
            if (matchMnem(segs[2], "POS", "POSITION")) { if (isQuery) { res.reply = fmtSciUpper(m_s.math.dualPosition); return res; } double v = 0; if (parseDouble(arg, v)) { m_s.math.dualPosition = v; res.mutated = true; } return res; }
        }
        if (matchMnem(s1, "FFT", "FFT") && segs.size() >= 3) {
            if (matchMnem(segs[2], "SOUR", "SOURCE")) { if (isQuery) { res.reply = m_s.math.fftSource; return res; } m_s.math.fftSource = normalizeChannelSource(arg); res.mutated = true; return res; }
            if (matchMnem(segs[2], "WIND", "WINDOW")) { if (isQuery) { res.reply = m_s.math.fftWindow; return res; } m_s.math.fftWindow = toUpper(arg); res.mutated = true; return res; }
            if (matchMnem(segs[2], "MAG", "MAG")) { if (isQuery) { res.reply = m_s.math.fftMag; return res; } m_s.math.fftMag = toUpper(arg); res.mutated = true; return res; }
            if (matchMnem(segs[2], "SCAL", "SCALE")) { if (isQuery) { res.reply = fmtSciUpper(m_s.math.fftScale); return res; } double v = 20; if (parseDouble(arg, v) && v > 0) { m_s.math.fftScale = v; res.mutated = true; } return res; }
            if (matchMnem(segs[2], "POS", "POSITION")) { if (isQuery) { res.reply = fmtSciUpper(m_s.math.fftPosition); return res; } double v = 0; if (parseDouble(arg, v)) { m_s.math.fftPosition = v; res.mutated = true; } return res; }
        }
        if (matchMnem(s1, "SOUR2", "SOURCE2")) { if (isQuery) { res.reply = m_s.math.dualSource2; return res; } m_s.math.dualSource2 = normalizeChannelSource(arg); res.mutated = true; return res; }
        if (matchMnem(s1, "OPER", "OPERATOR")) { if (isQuery) { res.reply = m_s.math.dualOperator; return res; } m_s.math.dualOperator = toUpper(arg); res.mutated = true; return res; }
        if (matchMnem(s1, "WIND", "WINDOW")) { if (isQuery) { res.reply = m_s.math.fftWindow; return res; } m_s.math.fftWindow = toUpper(arg); res.mutated = true; return res; }
        if (matchMnem(s1, "MAG", "MAG")) { if (isQuery) { res.reply = m_s.math.fftMag; return res; } m_s.math.fftMag = toUpper(arg); res.mutated = true; return res; }
        if (matchMnem(s1, "DEF", "DEFINE")) { if (isQuery) { res.reply = m_s.math.defineExpr; return res; } m_s.math.defineExpr = arg; res.mutated = true; return res; }
        if (matchMnem(s1, "SCAL", "SCALE")) { if (isQuery) { res.reply = fmtSciUpper(m_s.math.type == "FFT" ? m_s.math.fftScale : m_s.math.dualScale); return res; } double v = 1; if (parseDouble(arg, v) && v > 0) { if (m_s.math.type == "FFT") m_s.math.fftScale = v; else m_s.math.dualScale = v; res.mutated = true; } return res; }
        if (matchMnem(s1, "POS", "POSITION")) { if (isQuery) { res.reply = fmtSciUpper(m_s.math.type == "FFT" ? m_s.math.fftPosition : m_s.math.dualPosition); return res; } double v = 0; if (parseDouble(arg, v)) { if (m_s.math.type == "FFT") m_s.math.fftPosition = v; else m_s.math.dualPosition = v; res.mutated = true; } return res; }
        res.ok = false; res.error = "Unknown :MATH subcommand: " + s1; return res;
    }

    if (s0 == "MATHVAR" && segs.size() >= 2) {
        if (segs[1] == "VAR1") { if (isQuery) { res.reply = fmtSciUpper(m_s.math.var1, 4); return res; } double v = 0; if (parseDouble(arg, v)) { m_s.math.var1 = v; res.mutated = true; } return res; }
        if (segs[1] == "VAR2") { if (isQuery) { res.reply = fmtSciUpper(m_s.math.var2, 4); return res; } double v = 0; if (parseDouble(arg, v)) { m_s.math.var2 = v; res.mutated = true; } return res; }
        return res;
    }

    // --- :MEASure:* and :MEASUrement:* (ALL 36 official items + stats/gating/ref levels) ---
    if (matchMnem(s0, "MEAS", "MEASURE") || matchMnem(s0, "MEASU", "MEASUREMENT")) {
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :MEAS"; return res; }
        const auto& s1 = segs[1];

        if (matchMnem(s1, "GAT", "GATING")) {
            if (isQuery) { res.reply = m_s.measure.gating; return res; }
            auto u = toUpper(arg);
            if (u == "SCREEN" || u == "CURSORS" || u == "CURSOR") { m_s.measure.gating = (u == "CURSOR") ? "CURSORS" : u; res.mutated = true; return res; }
            res.ok = false; res.error = "Invalid gating"; return res;
        }
        if (matchMnem(s1, "SOUR1", "SOURCE1") || matchMnem(s1, "SOUR", "SOURCE")) {
            if (isQuery) { res.reply = m_s.measure.source1; return res; }
            m_s.measure.source1 = normalizeChannelSource(arg); res.mutated = true; return res;
        }
        if (matchMnem(s1, "SOUR2", "SOURCE2")) {
            if (isQuery) { res.reply = m_s.measure.source2; return res; }
            m_s.measure.source2 = normalizeChannelSource(arg); res.mutated = true; return res;
        }
        if (matchMnem(s1, "METH", "METHOD")) {
            if (isQuery) { res.reply = m_s.measure.highLowMethod; return res; }
            auto u = toUpper(arg);
            if (u == "AUTO" || u == "HISTOGRAM" || u == "MINMAX") { m_s.measure.highLowMethod = u; res.mutated = true; return res; }
            res.ok = false; res.error = "Invalid High-Low method"; return res;
        }
        if (matchMnem(s1, "REFL", "REFLEVEL") && segs.size() >= 4 && matchMnem(segs[2], "PERC", "PERCENT")) {
            auto& ref = segs[3];
            double* target = nullptr;
            if (ref == "HIGH") target = &m_s.measure.refHighPct;
            else if (ref == "LOW") target = &m_s.measure.refLowPct;
            else if (ref == "MID") target = &m_s.measure.refMidPct;
            else if (ref == "MID2") target = &m_s.measure.refMid2Pct;
            if (target) {
                if (isQuery) { res.reply = fmtFixed(*target, 1); return res; }
                double v = 50.0; if (parseDouble(arg, v)) { *target = std::clamp(v, 0.0, 100.0); res.mutated = true; }
                return res;
            }
        }
        if (matchMnem(s1, "STATI", "STATISTICS")) {
            if (segs.size() == 2) {
                if (isQuery) { res.reply = onOff(m_s.measure.statisticsOn); return res; }
                bool b = false; if (parseBoolOnOff(arg, b)) { m_s.measure.statisticsOn = b; res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[2], "MOD", "MODE")) {
                if (isQuery) { res.reply = onOff(m_s.measure.statisticsOn); return res; }
                bool b = false; if (parseBoolOnOff(arg, b)) { m_s.measure.statisticsOn = b; res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[2], "WEIG", "WEIGHTING")) {
                if (isQuery) { res.reply = std::to_string(m_s.measure.statisticsWeight); return res; }
                double v = 2; if (parseDouble(arg, v)) { m_s.measure.statisticsWeight = std::clamp(static_cast<int>(v), 2, 1000); res.mutated = true; }
                return res;
            }
        }

        // :MEASUrement:MEAS<1..8>:...
        int slotIdx = 0;
        if (matchIndexed(s1, "MEAS", "MEAS", slotIdx)) {
            if (slotIdx < 1 || slotIdx > 8) { res.ok = false; res.error = "Measurement slot must be 1..8"; return res; }
            auto& sl = m_s.measure.measSlots[static_cast<size_t>(slotIdx - 1)];
            if (segs.size() < 3) { res.ok = false; res.error = "Incomplete :MEAS<x>"; return res; }
            const auto& s2 = segs[2];
            if (matchMnem(s2, "STAT", "STATE")) {
                if (isQuery) { res.reply = onOff(sl.enabled); return res; }
                bool b = false; if (!parseBoolOnOff(arg, b)) { res.ok = false; res.error = "Invalid bool"; return res; }
                sl.enabled = b; res.mutated = true; return res;
            }
            if (matchMnem(s2, "SOUR1", "SOURCE1") || matchMnem(s2, "SOUR", "SOURCE")) {
                if (isQuery) { res.reply = sl.source1; return res; }
                sl.source1 = normalizeChannelSource(arg); res.mutated = true; return res;
            }
            if (matchMnem(s2, "SOUR2", "SOURCE2")) {
                if (isQuery) { res.reply = sl.source2; return res; }
                sl.source2 = normalizeChannelSource(arg); res.mutated = true; return res;
            }
            if (matchMnem(s2, "TYP", "TYPE")) {
                if (isQuery) { res.reply = measDescriptor(sl.type).scpiName; return res; }
                auto mt = parseMeasType(arg);
                if (!mt) { res.ok = false; res.error = "Unknown measurement type: " + arg; return res; }
                sl.type = *mt; sl.enabled = true; res.mutated = true; return res;
            }
            if (matchMnem(s2, "VAL", "VALUE") && isQuery) {
                double dt1 = 0.0, dt2 = 0.0;
                auto tr1 = selectSourceSamples(sl.source1, dt1);
                auto tr2 = selectSourceSamples(sl.source2, dt2);
                auto val = computeMeasurement36(sl.type, tr1, dt1, tr2, dt2, m_s.measure, m_s.cursor,
                                                measurementScale(m_s,sl.source1), measurementScale(m_s,sl.source2));
                res.reply = val ? fmtSciUpper(*val, 3) : "?";
                return res;
            }
        }

        // Direct 36-item queries: :MEASure:PK2PK?, :MEASure:FREQuency?, :MEASure:FRRDelay?, ...
        if (auto mt = parseMeasType(s1)) {
            if (!isQuery) { res.ok = false; res.error = ":MEASure:<item> is query-only"; return res; }
            double dt1 = 0.0, dt2 = 0.0;
            auto tr1 = selectSourceSamples(m_s.measure.source1, dt1);
            auto tr2 = selectSourceSamples(m_s.measure.source2, dt2);
            auto val = computeMeasurement36(*mt, tr1, dt1, tr2, dt2, m_s.measure, m_s.cursor,
                                            measurementScale(m_s,m_s.measure.source1), measurementScale(m_s,m_s.measure.source2));
            res.reply = val ? fmtSciUpper(*val, 3) : "?";
            return res;
        }
        res.ok = false; res.error = "Unknown :MEAS subcommand: " + s1; return res;
    }

    // --- :HARDcopy:* ---
    if (matchMnem(s0, "HARD", "HARDCOPY")) {
        if (segs.size() < 2) { res.ok = false; res.error = "Incomplete :HARD"; return res; }
        const auto& s1 = segs[1];
        if (matchMnem(s1, "MOD", "MODE")) { if (isQuery) { res.reply = m_s.hardcopy.mode; return res; } m_s.hardcopy.mode = toUpper(arg); res.mutated = true; return res; }
        if (matchMnem(s1, "SAVEFORM", "SAVEFORMAT")) { if (isQuery) { res.reply = m_s.hardcopy.saveFormat; return res; } m_s.hardcopy.saveFormat = toUpper(arg); res.mutated = true; return res; }
        if (matchMnem(s1, "ASS", "ASSIGN")) { if (isQuery) { res.reply = m_s.hardcopy.assign; return res; } m_s.hardcopy.assign = toUpper(arg); res.mutated = true; return res; }
        if (matchMnem(s1, "PRINTINKS", "PRINTINKSAVER")) { if (isQuery) { res.reply = onOff(m_s.hardcopy.printInkSaver); return res; } bool b = false; if (parseBoolOnOff(arg, b)) { m_s.hardcopy.printInkSaver = b; res.mutated = true; } return res; }
        if (matchMnem(s1, "SAVEINKS", "SAVEINKSAVER")) { if (isQuery) { res.reply = onOff(m_s.hardcopy.saveInkSaver); return res; } bool b = false; if (parseBoolOnOff(arg, b)) { m_s.hardcopy.saveInkSaver = b; res.mutated = true; } return res; }
        return res;
    }

    // --- :REF<1..4>:* ---
    int refIdx = 0;
    if (matchIndexed(s0, "REF", "REF", refIdx)) {
        if (refIdx < 1 || refIdx > 4) { res.ok = false; res.error = "REF must be 1..4"; return res; }
        auto& r = m_s.ref[static_cast<size_t>(refIdx - 1)];
        if (segs.size() >= 2) {
            if (matchMnem(segs[1], "DISP", "DISPLAY")) {
                if (isQuery) { res.reply = onOff(r.display); return res; }
                bool b = false; if (parseBoolOnOff(arg, b)) { r.display = b; res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[1], "SCAL", "SCALE")) {
                if (isQuery) { res.reply = fmtSciUpper(r.scaleV); return res; }
                double v = 0; if (parseDouble(arg, v) && v > 0) { r.scaleV = v; res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[1], "OFFS", "OFFSET")) {
                if (isQuery) { res.reply = fmtSciUpper(r.offsetV); return res; }
                double v = 0; if (parseDouble(arg, v)) { r.offsetV = v; res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[1], "LAB", "LABEL")) {
                if (isQuery) { res.reply = r.label; return res; }
                r.label = arg; res.mutated = true; return res;
            }
        }
        return res;
    }

    // --- :BUS1:* ---
    if (s0 == "BUS1" || s0 == "BUS") {
        if (segs.size() >= 2) {
            if (matchMnem(segs[1], "DISP", "DISPLAY")) {
                if (isQuery) { res.reply = onOff(m_s.bus.display); return res; }
                bool b = false; if (parseBoolOnOff(arg, b)) { m_s.bus.display = b; res.mutated = true; }
                return res;
            }
            if (matchMnem(segs[1], "TYP", "TYPE")) {
                if (isQuery) { res.reply = m_s.bus.type; return res; }
                m_s.bus.type = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[1], "LAB", "LABEL")) {
                if (segs.size() >= 3 && matchMnem(segs[2], "DISP", "DISPLAY")) {
                    if (isQuery) { res.reply = onOff(m_s.bus.labelDisplay); return res; }
                    bool b = false; if (parseBoolOnOff(arg, b)) { m_s.bus.labelDisplay = b; res.mutated = true; }
                    return res;
                }
                if (isQuery) { res.reply = m_s.bus.label; return res; }
                m_s.bus.label = arg; res.mutated = true; return res;
            }
        }
        return res;
    }

    // --- :SYSTem:* ---
    if (matchMnem(s0, "SYST", "SYSTEM")) {
        if (segs.size() >= 2) {
            if (matchMnem(segs[1], "LANG", "LANGUAGE")) {
                if (isQuery) { res.reply = m_s.utility.language; return res; }
                m_s.utility.language = toUpper(arg); res.mutated = true; return res;
            }
            if (matchMnem(segs[1], "PROB", "PROBECOMP") && segs.size() >= 3 && matchMnem(segs[2], "FREQ", "FREQUENCY")) {
                if (isQuery) { res.reply = fmtSciUpper(m_s.utility.probeCompFreqHz); return res; }
                double f = 1000.0; if (parseDouble(arg, f)) { m_s.utility.probeCompFreqHz = std::clamp(f, 1000.0, 200000.0); res.mutated = true; }
                return res;
            }
        }
        return res;
    }

    res.ok = false;
    res.error = "Unknown SCPI command: " + hdrU;
    return res;
}

} // namespace gds1202b
