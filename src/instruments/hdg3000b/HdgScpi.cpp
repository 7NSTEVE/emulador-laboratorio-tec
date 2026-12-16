#include "HdgScpi.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <vector>

namespace lab::hdg3000b {
namespace {

std::string trim(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    size_t e = sv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

std::string toUpper(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> split(std::string_view sv, char delim) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= sv.size()) {
        size_t next = sv.find(delim, pos);
        if (next == std::string_view::npos) {
            out.push_back(trim(sv.substr(pos)));
            break;
        }
        out.push_back(trim(sv.substr(pos, next - pos)));
        pos = next + 1;
    }
    return out;
}

bool matchToken(std::string_view tok, std::string_view shortForm, std::string_view longForm) {
    const std::string u = toUpper(tok);
    return u == toUpper(shortForm) || u == toUpper(longForm);
}

// Parse a numeric argument with optional SI / AWG unit suffixes (HZ, KHZ, MHZ, V, MV, VPP, S, MS, US, DEG, PCT, %)
bool parseNumericWithUnit(std::string_view raw, double& outVal) {
    std::string s = trim(raw);
    if (s.empty()) return false;
    const std::string u = toUpper(s);
    if (u == "INF" || u == "INFinity" || u == "INFINITY") {
        outVal = 1e38;
        return true;
    }
    size_t endIdx = 0;
    try {
        outVal = std::stod(s, &endIdx);
    } catch (...) {
        return false;
    }
    if (!std::isfinite(outVal)) return false;
    std::string unit = toUpper(trim(std::string_view(s).substr(endIdx)));
    if (unit.empty() || unit == "HZ" || unit == "V" || unit == "VPP" || unit == "S" ||
        unit == "DEG" || unit == "OHM" || unit == "OHMS" || unit == "%" || unit == "PCT") {
        return true;
    }
    if (unit == "MHZ" || unit == "MOHM") { outVal *= 1e6; return true; }
    if (unit == "KHZ" || unit == "KOHM") { outVal *= 1e3; return true; }
    if (unit == "MV" || unit == "MVPP" || unit == "MS") { outVal *= 1e-3; return true; }
    if (unit == "US" || unit == "UV") { outVal *= 1e-6; return true; }
    if (unit == "NS") { outVal *= 1e-9; return true; }
    return false;
}

bool parseBoolToken(std::string_view raw, bool& outVal) {
    const std::string u = toUpper(trim(raw));
    if (u == "1" || u == "ON" || u == "TRUE") { outVal = true; return true; }
    if (u == "0" || u == "OFF" || u == "FALSE") { outVal = false; return true; }
    return false;
}

std::string fmtSci(double v) {
    std::ostringstream os;
    os << std::scientific << std::setprecision(6) << v;
    return os.str();
}

std::string waveToScpi(const std::string& w) {
    if (w == "sine") return "SIN";
    if (w == "square") return "SQU";
    if (w == "ramp") return "RAMP";
    if (w == "triangle") return "TRI";
    if (w == "pulse") return "PULS";
    if (w == "noise") return "NOIS";
    if (w == "dc") return "DC";
    if (w == "arb") return "ARB";
    if (w == "harmonic") return "HARM";
    return "SIN";
}

bool scpiToWave(std::string_view tok, std::string& outWave) {
    const std::string u = toUpper(trim(tok));
    if (u == "SIN" || u == "SINE" || u == "SINUSOID") { outWave = "sine"; return true; }
    if (u == "SQU" || u == "SQUARE") { outWave = "square"; return true; }
    if (u == "RAMP") { outWave = "ramp"; return true; }
    if (u == "TRI" || u == "TRIANGLE") { outWave = "triangle"; return true; }
    if (u == "PULS" || u == "PULSE") { outWave = "pulse"; return true; }
    if (u == "NOIS" || u == "NOISE") { outWave = "noise"; return true; }
    if (u == "DC") { outWave = "dc"; return true; }
    if (u == "ARB" || u == "USER") { outWave = "arb"; return true; }
    if (u == "HARM" || u == "HARMONIC") { outWave = "harmonic"; return true; }
    return false;
}

bool parseModShapeToken(std::string_view tok, std::string& outShape) {
    const std::string u = toUpper(trim(tok));
    if (u == "SIN" || u == "SINE") { outShape = "sine"; return true; }
    if (u == "SQU" || u == "SQUARE") { outShape = "square"; return true; }
    if (u == "RAMP" || u == "TRI" || u == "TRIANGLE") { outShape = "ramp"; return true; }
    if (u == "NOIS" || u == "NOISE") { outShape = "noise"; return true; }
    return false;
}

std::string modShapeToScpi(const std::string& s) {
    if (s == "square") return "SQU";
    if (s == "ramp") return "RAMP";
    if (s == "noise") return "NOIS";
    return "SIN";
}

bool parseModTypeToken(std::string_view tok, std::string& outMode) {
    const std::string u = toUpper(trim(tok));
    if (u == "AM") { outMode = "am"; return true; }
    if (u == "DSBAM" || u == "DSBC" || u == "DSB") { outMode = "dsbam"; return true; }
    if (u == "FM") { outMode = "fm"; return true; }
    if (u == "PM") { outMode = "pm"; return true; }
    if (u == "ASK" || u == "ASKEY") { outMode = "ask"; return true; }
    if (u == "FSK" || u == "FSKEY") { outMode = "fsk"; return true; }
    if (u == "3FSK" || u == "3FSKEY") { outMode = "3fsk"; return true; }
    if (u == "4FSK" || u == "4FSKEY") { outMode = "4fsk"; return true; }
    if (u == "PSK" || u == "PSKEY") { outMode = "psk"; return true; }
    if (u == "BPSK" || u == "BPSKEY") { outMode = "bpsk"; return true; }
    if (u == "QPSK" || u == "QPSKEY") { outMode = "qpsk"; return true; }
    if (u == "OSK" || u == "OSKEY") { outMode = "osk"; return true; }
    if (u == "PWM") { outMode = "pwm"; return true; }
    if (u == "NONE" || u == "OFF") { outMode = "none"; return true; }
    return false;
}

// Parse optional channel suffix on SOURce[1|2], OUTPut[1|2], TRIGger[1|2]
bool parseChannelHeader(std::string_view tok, std::string_view shortBase, std::string_view longBase, int& chOut) {
    const std::string u = toUpper(tok);
    const std::string sb = toUpper(shortBase);
    const std::string lb = toUpper(longBase);
    if (u == sb || u == lb) { chOut = 1; return true; }
    if (u == sb + "1" || u == lb + "1") { chOut = 1; return true; }
    if (u == sb + "2" || u == lb + "2") { chOut = 2; return true; }
    return false;
}

} // namespace

HdgScpi::HdgScpi(LabBenchState& state, std::string modelName)
    : m_state(state), m_model(std::move(modelName)) {}

void HdgScpi::pushError(int code, std::string_view msg) {
    std::ostringstream os;
    os << code << ",\"" << msg << "\"";
    m_errors.push_back(os.str());
    if (m_errors.size() > 32) m_errors.pop_front();
    m_esr |= (code <= -200 ? 16 : 32);
}

HdgScpiResult HdgScpi::execute(std::string_view commandLine) {
    HdgScpiResult agg;
    const auto parts = split(commandLine, ';');
    std::vector<std::string> replies;
    for (const auto& part : parts) {
        if (part.empty()) continue;
        auto r = executeSingle(part);
        if (!r.ok) {
            agg.ok = false;
            if (agg.error.empty()) agg.error = r.error;
        }
        if (r.mutated) agg.mutated = true;
        if (r.triggered) agg.triggered = true;
        if (!r.reply.empty()) replies.push_back(r.reply);
    }
    for (size_t i = 0; i < replies.size(); ++i) {
        if (i) agg.reply += ";";
        agg.reply += replies[i];
    }
    return agg;
}

HdgScpiResult HdgScpi::executeSingle(std::string_view rawCmd) {
    HdgScpiResult res;
    std::string line = trim(rawCmd);
    if (line.empty()) return res;

    // Split header from arguments at first whitespace
    size_t sp = 0;
    while (sp < line.size() && !std::isspace(static_cast<unsigned char>(line[sp]))) ++sp;
    std::string header = line.substr(0, sp);
    std::string arg = (sp < line.size()) ? trim(line.substr(sp + 1)) : std::string{};

    const bool isQuery = (!header.empty() && header.back() == '?');
    if (isQuery) header.pop_back();
    if (!header.empty() && header.front() == ':') header.erase(header.begin());

    const std::string hUp = toUpper(header);

    // IEEE 488.2 common commands
    if (hUp == "*IDN" && isQuery) {
        res.reply = "Hantek," + m_model + ",SN000001,1.0.0";
        return res;
    }
    if (hUp == "*RST" && !isQuery) {
        m_state.gen = GenState{};
        m_state.gen.on = false;
        m_state.gen2 = GenState{};
        m_state.gen2.on = false;
        m_state.genPower = true;
        clearErrors();
        res.mutated = true;
        return res;
    }
    if (hUp == "*CLS" && !isQuery) {
        clearErrors();
        return res;
    }
    if (hUp == "*OPC" && isQuery) {
        res.reply = "1";
        return res;
    }
    if (hUp == "*ESR" && isQuery) {
        res.reply = std::to_string(m_esr);
        m_esr = 0;
        return res;
    }
    if (hUp == "*STB" && isQuery) {
        res.reply = std::to_string(m_errors.empty() ? 0 : 4);
        return res;
    }
    if (hUp == "*TRG" && !isQuery) {
        m_state.gen.manualTrigSeq++;
        m_state.gen2.manualTrigSeq++;
        res.triggered = true;
        res.mutated = true;
        return res;
    }

    auto tokens = split(header, ':');
    if (tokens.empty()) {
        res.ok = false;
        res.error = "Empty SCPI header";
        pushError(-113, "Undefined header");
        return res;
    }

    // SYSTem:ERRor? | VERSion? | BEEPer | CLKSource | SYNChronize:PHASe
    if (matchToken(tokens[0], "SYST", "SYSTEM")) {
        if (tokens.size() >= 2 && matchToken(tokens[1], "ERR", "ERROR") && isQuery) {
            if (m_errors.empty()) {
                res.reply = "0,\"No error\"";
            } else {
                res.reply = m_errors.front();
                m_errors.pop_front();
            }
            return res;
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "VERS", "VERSION") && isQuery) {
            res.reply = "2024.0";
            return res;
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "SYNC", "SYNCHRONIZE")) {
            m_state.gen.phaseDeg = 0.0;
            m_state.gen2.phaseDeg = 0.0;
            res.mutated = true;
            return res;
        }
        res.ok = false;
        res.error = "Unsupported SYSTem command";
        pushError(-113, "Undefined header");
        return res;
    }

    // COUNter[:STATe | :GATEtime | :MEASure?]
    if (matchToken(tokens[0], "COUN", "COUNTER")) {
        if (tokens.size() == 1 || matchToken(tokens[1], "STAT", "STATE")) {
            if (isQuery) { res.reply = m_state.genCounterOn ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid COUNter:STATe"; pushError(-104, "Data type error"); return res; }
            m_state.genCounterOn = on;
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[1], "GATE", "GATETIME")) {
            if (isQuery) { res.reply = fmtSci(m_state.genCounterGateS); return res; }
            double sec = 0.0;
            if (!parseNumericWithUnit(arg, sec) || sec < 1e-3 || sec > 10.0) {
                res.ok = false; res.error = "Counter gate time out of range"; pushError(-222, "Data out of range"); return res;
            }
            m_state.genCounterGateS = sec;
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[1], "MEAS", "MEASURE") && isQuery) {
            const LabBenchOutput out = solveBench(m_state);
            double fHz = 0.0;
            if (out.ok && out.ch1Acq.stats.freq > 0.0) fHz = out.ch1Acq.stats.freq;
            else if (out.ok && out.ch2Acq.stats.freq > 0.0) fHz = out.ch2Acq.stats.freq;
            else if (m_state.gen.on) fHz = m_state.gen.freq;
            res.reply = fmtSci(fHz);
            return res;
        }
        res.ok = false;
        res.error = "Unsupported COUNter command";
        pushError(-113, "Undefined header");
        return res;
    }

    // OUTPut[1|2][:STATe | :LOAD]
    int ch = 1;
    if (parseChannelHeader(tokens[0], "OUTP", "OUTPUT", ch)) {
        GenState& g = (ch == 2) ? m_state.gen2 : m_state.gen;
        if (tokens.size() == 1 || matchToken(tokens[1], "STAT", "STATE")) {
            if (isQuery) {
                res.reply = g.on ? "ON" : "OFF";
                return res;
            }
            bool v = false;
            if (!parseBoolToken(arg, v)) {
                res.ok = false;
                res.error = "Invalid OUTPut boolean";
                pushError(-104, "Data type error");
                return res;
            }
            g.on = v;
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "LOAD", "LOAD")) {
            if (isQuery) {
                res.reply = g.load50 ? "50" : "INF";
                return res;
            }
            const std::string aUp = toUpper(arg);
            if (aUp == "INF" || aUp == "MAX" || aUp == "HIGHZ") {
                g.load50 = false;
                res.mutated = true;
                return res;
            }
            if (aUp == "MIN") {
                g.load50 = true;
                res.mutated = true;
                return res;
            }
            double ohms = 0.0;
            if (!parseNumericWithUnit(arg, ohms) || ohms <= 0.0) {
                res.ok = false;
                res.error = "Invalid OUTPut:LOAD value";
                pushError(-222, "Data out of range");
                return res;
            }
            g.load50 = (ohms <= 100.0);
            res.mutated = true;
            return res;
        }
        res.ok = false;
        res.error = "Unsupported OUTPut subcommand";
        pushError(-113, "Undefined header");
        return res;
    }

    // TRIGger[1|2][:SOURce | :IMMediate]
    if (parseChannelHeader(tokens[0], "TRIG", "TRIGGER", ch)) {
        GenState& g = (ch == 2) ? m_state.gen2 : m_state.gen;
        if (tokens.size() == 1 || matchToken(tokens[1], "IMM", "IMMEDIATE")) {
            if (!isQuery) {
                g.manualTrigSeq++;
                res.triggered = true;
                res.mutated = true;
                return res;
            }
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "SOUR", "SOURCE")) {
            if (isQuery) {
                res.reply = g.trigSource;
                return res;
            }
            const std::string aUp = toUpper(arg);
            if (aUp == "IMM" || aUp == "IMMEDIATE" || aUp == "INT" || aUp == "INTERNAL") g.trigSource = "INT";
            else if (aUp == "EXT" || aUp == "EXTERNAL") g.trigSource = "EXT";
            else if (aUp == "BUS") g.trigSource = "BUS";
            else if (aUp == "MAN" || aUp == "MANUAL") g.trigSource = "MAN";
            else {
                res.ok = false;
                res.error = "Invalid TRIGger:SOURce";
                pushError(-224, "Illegal parameter value");
                return res;
            }
            res.mutated = true;
            return res;
        }
        res.ok = false;
        res.error = "Unsupported TRIGger command";
        pushError(-113, "Undefined header");
        return res;
    }

    // Optional SOURce[1|2] prefix (also allow omitted SOURce1: per IEEE/SCPI default node)
    size_t idx = 0;
    if (parseChannelHeader(tokens[0], "SOUR", "SOURCE", ch)) {
        idx = 1;
    } else {
        ch = 1;
        idx = 0;
    }
    if (idx >= tokens.size()) {
        res.ok = false;
        res.error = "Missing SOURce subcommand";
        pushError(-113, "Undefined header");
        return res;
    }

    GenState& g = (ch == 2) ? m_state.gen2 : m_state.gen;
    // Official Hantek MOD prefix (:SOURce<n>:MOD [ON|OFF] | :MOD:TYPE <type> | :MOD:<TYPE>:...)
    if (matchToken(tokens[idx], "MOD", "MODULATION")) {
        if (idx + 1 == tokens.size() || matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = (g.modMode != "none") ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid MOD:STATe"; pushError(-104, "Data type error"); return res; }
            if (on) {
                if (g.modMode == "none") g.modMode = "am";
                g.sweepOn = false;
            } else {
                g.modMode = "none";
            }
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "TYP", "TYPE")) {
            if (isQuery) { res.reply = toUpper(g.modMode); return res; }
            std::string m;
            if (!parseModTypeToken(arg, m)) { res.ok = false; res.error = "Invalid MOD:TYPE"; pushError(-224, "Illegal parameter value"); return res; }
            g.modMode = m;
            if (m != "none") g.sweepOn = false;
            res.mutated = true;
            return res;
        }
        // Otherwise unwrap MOD: prefix so :MOD:AM:DEPTh, :MOD:FM:DEV, :MOD:FSKey:FREQ, etc. share unified logic
        ++idx;
    }
    const std::string& sub = tokens[idx];

    // APPLy:<WAVE> [freq[,amp[,offset[,phase]]]]
    if (matchToken(sub, "APPL", "APPLY") && idx + 1 < tokens.size()) {
        std::string w;
        const std::string wTok = toUpper(tokens[idx + 1]);
        if (!scpiToWave(wTok, w)) {
            res.ok = false;
            res.error = "Unknown APPLy waveform";
            pushError(-113, "Undefined header");
            return res;
        }
        g.wave = w;
        if (wTok == "DC") g.vpp = 0.0;
        if (!arg.empty()) {
            const auto params = split(arg, ',');
            double val = 0.0;
            if (params.size() >= 1 && !params[0].empty() && toUpper(params[0]) != "DEF") {
                if (!parseNumericWithUnit(params[0], val) || val <= 0.0 || val > 100e6) {
                    res.ok = false; res.error = "Invalid APPLy frequency"; pushError(-222, "Data out of range"); return res;
                }
                g.freq = val;
            }
            if (params.size() >= 2 && !params[1].empty() && toUpper(params[1]) != "DEF") {
                if (!parseNumericWithUnit(params[1], val) || val < 0.0 || val > 20.0) {
                    res.ok = false; res.error = "Invalid APPLy amplitude"; pushError(-222, "Data out of range"); return res;
                }
                g.vpp = val;
            }
            if (params.size() >= 3 && !params[2].empty() && toUpper(params[2]) != "DEF") {
                if (!parseNumericWithUnit(params[2], val) || std::fabs(val) > 10.0) {
                    res.ok = false; res.error = "Invalid APPLy offset"; pushError(-222, "Data out of range"); return res;
                }
                g.offset = val;
            }
            if (params.size() >= 4 && !params[3].empty() && toUpper(params[3]) != "DEF") {
                if (!parseNumericWithUnit(params[3], val)) {
                    res.ok = false; res.error = "Invalid APPLy phase"; pushError(-222, "Data out of range"); return res;
                }
                g.phaseDeg = val;
            }
        }
        g.on = true;
        res.mutated = true;
        return res;
    }

    // FUNCtion[:SHAPe] | FUNCtion:SQUare:DCYCle|DPERiod | RAMP:SYMMetry | PULSe:* | ARB[:SHAPe]
    if (matchToken(sub, "FUNC", "FUNCTION")) {
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "SQU", "SQUARE") &&
            (matchToken(tokens[idx + 2], "DCYC", "DCYCLE") || matchToken(tokens[idx + 2], "DPER", "DPERIOD"))) {
            if (isQuery) { res.reply = fmtSci(g.duty * 100.0); return res; }
            double pct = 0.0;
            if (!parseNumericWithUnit(arg, pct) || pct < 1.0 || pct > 99.0) {
                res.ok = false; res.error = "Duty out of range [1..99%]"; pushError(-222, "Data out of range"); return res;
            }
            g.duty = pct / 100.0;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "RAMP", "RAMP") &&
            matchToken(tokens[idx + 2], "SYMM", "SYMMETRY")) {
            if (isQuery) { res.reply = fmtSci(g.rampSymmetry * 100.0); return res; }
            double pct = 0.0;
            if (!parseNumericWithUnit(arg, pct) || pct < 0.0 || pct > 100.0) {
                res.ok = false; res.error = "Ramp symmetry out of range [0..100%]"; pushError(-222, "Data out of range"); return res;
            }
            g.rampSymmetry = pct / 100.0;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "PULS", "PULSE")) {
            if (matchToken(tokens[idx + 2], "DCYC", "DCYCLE") || matchToken(tokens[idx + 2], "DPER", "DPERIOD")) {
                if (isQuery) { res.reply = fmtSci(g.duty * 100.0); return res; }
                double pct = 0.0;
                if (!parseNumericWithUnit(arg, pct) || pct < 1.0 || pct > 99.0) {
                    res.ok = false; res.error = "Pulse duty out of range [1..99%]"; pushError(-222, "Data out of range"); return res;
                }
                g.duty = pct / 100.0; res.mutated = true; return res;
            }
            if (matchToken(tokens[idx + 2], "WIDT", "WIDTH")) {
                if (isQuery) { res.reply = fmtSci(g.duty / std::max(1e-6, g.freq)); return res; }
                double sec = 0.0;
                if (!parseNumericWithUnit(arg, sec) || sec <= 0.0) {
                    res.ok = false; res.error = "Invalid pulse width"; pushError(-222, "Data out of range"); return res;
                }
                g.duty = std::clamp(sec * std::max(1e-6, g.freq), 0.01, 0.99);
                res.mutated = true; return res;
            }
            if (matchToken(tokens[idx + 2], "TRAN", "TRANSITION")) {
                const bool isTrail = (idx + 3 < tokens.size() && matchToken(tokens[idx + 3], "TRA", "TRAILING"));
                if (isQuery) { res.reply = fmtSci(isTrail ? g.trailEdgeS : g.leadEdgeS); return res; }
                double sec = 0.0;
                if (!parseNumericWithUnit(arg, sec) || sec < 0.0) {
                    res.ok = false; res.error = "Invalid pulse transition"; pushError(-222, "Data out of range"); return res;
                }
                if (isTrail) g.trailEdgeS = sec; else g.leadEdgeS = sec;
                res.mutated = true; return res;
            }
        }
        if (idx + 1 < tokens.size() && matchToken(tokens[idx + 1], "ARB", "ARBITRARY")) {
            if (isQuery) { res.reply = toUpper(g.arbPreset); return res; }
            std::string u = toUpper(trim(arg));
            if (u == "SINC" || u == "EXPFALL" || u == "EXPRISE" || u == "ECG" ||
                u == "GAUSS" || u == "HAVERSINE" || u == "LORENTZ" || u == "DUALTONE") {
                std::string low = u;
                for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                g.arbPreset = low;
                g.wave = "arb";
                res.mutated = true; return res;
            }
            res.ok = false; res.error = "Unknown ARB shape"; pushError(-224, "Illegal parameter value"); return res;
        }
        if (idx + 1 == tokens.size() || matchToken(tokens[idx + 1], "SHAP", "SHAPE")) {
            if (isQuery) { res.reply = waveToScpi(g.wave); return res; }
            std::string w;
            if (!scpiToWave(arg, w)) {
                res.ok = false; res.error = "Unsupported FUNCtion waveform"; pushError(-224, "Illegal parameter value"); return res;
            }
            g.wave = w;
            if (w == "dc") g.vpp = 0.0;
            res.mutated = true;
            return res;
        }
    }

    // HARMonic: STATe | TYPe | ORDEr | AMPLitude | PHASe
    if (matchToken(sub, "HARM", "HARMONIC") && idx + 1 < tokens.size()) {
        if (matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = (g.wave == "harmonic") ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid HARMonic:STATe"; pushError(-104, "Data type error"); return res; }
            g.wave = on ? "harmonic" : "sine";
            res.mutated = true; return res;
        }
        if (matchToken(tokens[idx + 1], "TYP", "TYPE")) {
            if (isQuery) { res.reply = g.harmonicType; return res; }
            const std::string u = toUpper(arg);
            if (u == "ALL" || u == "EVEN" || u == "ODD") { g.harmonicType = u; res.mutated = true; return res; }
            res.ok = false; res.error = "Invalid HARMonic:TYPe"; pushError(-224, "Illegal parameter value"); return res;
        }
        if (matchToken(tokens[idx + 1], "ORDE", "ORDER")) {
            if (isQuery) { res.reply = std::to_string(g.harmonicOrder); return res; }
            double n = 0.0;
            if (!parseNumericWithUnit(arg, n) || n < 2.0 || n > 16.0) {
                res.ok = false; res.error = "Harmonic order out of range [2..16]"; pushError(-222, "Data out of range"); return res;
            }
            g.harmonicOrder = static_cast<int>(std::llround(n));
            res.mutated = true; return res;
        }
        if (matchToken(tokens[idx + 1], "AMPL", "AMPLITUDE")) {
            if (isQuery) { res.reply = fmtSci(g.harmonicAmpRatio); return res; }
            double v = 0.0;
            if (!parseNumericWithUnit(arg, v) || v < 0.0 || v > 20.0) {
                res.ok = false; res.error = "Harmonic amplitude out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.harmonicAmpRatio = v; res.mutated = true; return res;
        }
        if (matchToken(tokens[idx + 1], "PHAS", "PHASE")) {
            if (isQuery) { res.reply = fmtSci(g.harmonicPhaseDeg); return res; }
            double deg = 0.0;
            if (!parseNumericWithUnit(arg, deg) || std::fabs(deg) > 360.0) {
                res.ok = false; res.error = "Harmonic phase out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.harmonicPhaseDeg = deg; res.mutated = true; return res;
        }
    }

    // PULSe:DCYCle|DPERiod | WIDTh | TRANsition
    if (matchToken(sub, "PULS", "PULSE") && idx + 1 < tokens.size()) {
        if (matchToken(tokens[idx + 1], "DCYC", "DCYCLE") || matchToken(tokens[idx + 1], "DPER", "DPERIOD")) {
            if (isQuery) { res.reply = fmtSci(g.duty * 100.0); return res; }
            double pct = 0.0;
            if (!parseNumericWithUnit(arg, pct) || pct < 1.0 || pct > 99.0) {
                res.ok = false; res.error = "Pulse duty out of range [1..99%]"; pushError(-222, "Data out of range"); return res;
            }
            g.duty = pct / 100.0;
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "WIDT", "WIDTH")) {
            if (isQuery) { res.reply = fmtSci(g.duty / std::max(1e-6, g.freq)); return res; }
            double sec = 0.0;
            if (!parseNumericWithUnit(arg, sec) || sec <= 0.0) {
                res.ok = false; res.error = "Invalid pulse width"; pushError(-222, "Data out of range"); return res;
            }
            g.duty = std::clamp(sec * std::max(1e-6, g.freq), 0.01, 0.99);
            res.mutated = true; return res;
        }
        if (matchToken(tokens[idx + 1], "TRAN", "TRANSITION")) {
            const bool isTrail = (idx + 2 < tokens.size() && matchToken(tokens[idx + 2], "TRA", "TRAILING"));
            if (isQuery) { res.reply = fmtSci(isTrail ? g.trailEdgeS : g.leadEdgeS); return res; }
            double sec = 0.0;
            if (!parseNumericWithUnit(arg, sec) || sec < 0.0) {
                res.ok = false; res.error = "Invalid pulse transition"; pushError(-222, "Data out of range"); return res;
            }
            if (isTrail) g.trailEdgeS = sec; else g.leadEdgeS = sec;
            res.mutated = true; return res;
        }
    }

    // FREQuency[:FIXed | :STARt | :STOP]
    if (matchToken(sub, "FREQ", "FREQUENCY")) {
        if (idx + 1 < tokens.size() && matchToken(tokens[idx + 1], "STAR", "START")) {
            if (isQuery) { res.reply = fmtSci(g.sweepStartHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 100e6) {
                res.ok = false; res.error = "Sweep start frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.sweepStartHz = hz;
            res.mutated = true;
            return res;
        }
        if (idx + 1 < tokens.size() && matchToken(tokens[idx + 1], "STOP", "STOP")) {
            if (isQuery) { res.reply = fmtSci(g.sweepStopHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 100e6) {
                res.ok = false; res.error = "Sweep stop frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.sweepStopHz = hz;
            res.mutated = true;
            return res;
        }
        if (idx + 1 < tokens.size() && matchToken(tokens[idx + 1], "CENT", "CENTER")) {
            if (isQuery) { res.reply = fmtSci(0.5 * (g.sweepStartHz + g.sweepStopHz)); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 100e6) {
                res.ok = false; res.error = "Sweep center frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            const double halfSpan = std::max(1.0, 0.5 * std::fabs(g.sweepStopHz - g.sweepStartHz));
            g.sweepStartHz = std::max(1.0, hz - halfSpan);
            g.sweepStopHz = std::min(100e6, hz + halfSpan);
            res.mutated = true; return res;
        }
        if (idx + 1 < tokens.size() && matchToken(tokens[idx + 1], "SPAN", "SPAN")) {
            if (isQuery) { res.reply = fmtSci(std::fabs(g.sweepStopHz - g.sweepStartHz)); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz < 0.0 || hz > 100e6) {
                res.ok = false; res.error = "Sweep span out of range"; pushError(-222, "Data out of range"); return res;
            }
            const double center = 0.5 * (g.sweepStartHz + g.sweepStopHz);
            g.sweepStartHz = std::max(1.0, center - 0.5 * hz);
            g.sweepStopHz = std::min(100e6, center + 0.5 * hz);
            res.mutated = true; return res;
        }
        if (idx + 1 == tokens.size() || matchToken(tokens[idx + 1], "FIX", "FIXED")) {
            if (isQuery) { res.reply = fmtSci(g.freq); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 100e6) {
                res.ok = false; res.error = "Frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.freq = hz;
            res.mutated = true;
            return res;
        }
    }

    // VOLTage[:LEVel][:IMMediate][:AMPLitude] | VOLTage:OFFSet
    if (matchToken(sub, "VOLT", "VOLTAGE")) {
        bool isOffset = false;
        for (size_t k = idx + 1; k < tokens.size(); ++k) {
            if (matchToken(tokens[k], "OFFS", "OFFSET")) { isOffset = true; break; }
        }
        if (isOffset) {
            if (isQuery) { res.reply = fmtSci(g.offset); return res; }
            double v = 0.0;
            if (!parseNumericWithUnit(arg, v) || std::fabs(v) > 10.0) {
                res.ok = false; res.error = "Offset out of range [-10..10 V]"; pushError(-222, "Data out of range"); return res;
            }
            g.offset = v;
            res.mutated = true;
            return res;
        }
        if (isQuery) { res.reply = fmtSci(g.vpp); return res; }
        double vpp = 0.0;
        if (!parseNumericWithUnit(arg, vpp) || vpp < 0.0 || vpp > 20.0) {
            res.ok = false; res.error = "Amplitude out of range [0..20 Vpp]"; pushError(-222, "Data out of range"); return res;
        }
        g.vpp = vpp;
        res.mutated = true;
        return res;
    }

    // PHASe[:ADJust | :SYNChronize]
    if (matchToken(sub, "PHAS", "PHASE")) {
        if (idx + 1 < tokens.size() && matchToken(tokens[idx + 1], "SYNC", "SYNCHRONIZE")) {
            m_state.gen.phaseDeg = 0.0;
            m_state.gen2.phaseDeg = 0.0;
            res.mutated = true;
            return res;
        }
        if (isQuery) { res.reply = fmtSci(g.phaseDeg); return res; }
        double deg = 0.0;
        if (!parseNumericWithUnit(arg, deg) || std::fabs(deg) > 360.0) {
            res.ok = false; res.error = "Phase out of range [-360..360 deg]"; pushError(-222, "Data out of range"); return res;
        }
        g.phaseDeg = deg;
        res.mutated = true;
        return res;
    }

    // AM:STATe | AM:DEPTh | AM:INTernal:FREQuency
    if (matchToken(sub, "AM", "AM") && idx + 1 < tokens.size()) {
        if (matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = (g.modMode == "am") ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid AM:STATe"; pushError(-104, "Data type error"); return res; }
            if (on) { g.modMode = "am"; g.sweepOn = false; }
            else if (g.modMode == "am") g.modMode = "none";
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "DEPT", "DEPTH")) {
            if (isQuery) { res.reply = fmtSci(g.modDepthPct); return res; }
            double d = 0.0;
            if (!parseNumericWithUnit(arg, d) || d < 0.0 || d > 120.0) {
                res.ok = false; res.error = "AM depth out of range [0..120%]"; pushError(-222, "Data out of range"); return res;
            }
            g.modDepthPct = d;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
            matchToken(tokens[idx + 2], "FREQ", "FREQUENCY")) {
            if (isQuery) { res.reply = fmtSci(g.modFreqHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 1e6) {
                res.ok = false; res.error = "AM frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.modFreqHz = hz;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
            matchToken(tokens[idx + 2], "FUNC", "FUNCTION")) {
            if (isQuery) { res.reply = modShapeToScpi(g.modShape); return res; }
            std::string sh;
            if (!parseModShapeToken(arg, sh)) { res.ok = false; res.error = "Invalid AM:INT:FUNC"; pushError(-224, "Illegal parameter value"); return res; }
            g.modShape = sh; res.mutated = true; return res;
        }
    }

    // DSBAM: STATe | INTernal:FREQuency | INTernal:FUNCtion
    if ((matchToken(sub, "DSBAM", "DSBAM") || matchToken(sub, "DSBC", "DSBC")) && idx + 1 < tokens.size()) {
        if (matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = (g.modMode == "dsbam") ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid DSBAM:STATe"; pushError(-104, "Data type error"); return res; }
            if (on) { g.modMode = "dsbam"; g.sweepOn = false; } else if (g.modMode == "dsbam") g.modMode = "none";
            res.mutated = true; return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") && matchToken(tokens[idx + 2], "FREQ", "FREQUENCY")) {
            if (isQuery) { res.reply = fmtSci(g.modFreqHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 1e6) { res.ok = false; res.error = "DSBAM freq out of range"; pushError(-222, "Data out of range"); return res; }
            g.modFreqHz = hz; res.mutated = true; return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") && matchToken(tokens[idx + 2], "FUNC", "FUNCTION")) {
            if (isQuery) { res.reply = modShapeToScpi(g.modShape); return res; }
            std::string sh;
            if (!parseModShapeToken(arg, sh)) { res.ok = false; res.error = "Invalid DSBAM:INT:FUNC"; pushError(-224, "Illegal parameter value"); return res; }
            g.modShape = sh; res.mutated = true; return res;
        }
    }

    // ASK / 3FSK / 4FSK / PSK / BPSK / QPSK / OSK digital keying modulations
    {
        std::string keyMode;
        const std::string subU = toUpper(sub);
        if (subU == "ASK" || subU == "ASKEY") keyMode = "ask";
        else if (subU == "3FSK" || subU == "3FSKEY") keyMode = "3fsk";
        else if (subU == "4FSK" || subU == "4FSKEY") keyMode = "4fsk";
        else if (subU == "PSK" || subU == "PSKEY") keyMode = "psk";
        else if (subU == "BPSK" || subU == "BPSKEY") keyMode = "bpsk";
        else if (subU == "QPSK" || subU == "QPSKEY") keyMode = "qpsk";
        else if (subU == "OSK" || subU == "OSKEY") keyMode = "osk";
        if (!keyMode.empty() && idx + 1 < tokens.size()) {
            if (matchToken(tokens[idx + 1], "STAT", "STATE")) {
                if (isQuery) { res.reply = (g.modMode == keyMode) ? "ON" : "OFF"; return res; }
                bool on = false;
                if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid keying STATe"; pushError(-104, "Data type error"); return res; }
                if (on) { g.modMode = keyMode; g.sweepOn = false; } else if (g.modMode == keyMode) g.modMode = "none";
                res.mutated = true; return res;
            }
            if (matchToken(tokens[idx + 1], "FREQ", "FREQUENCY") || matchToken(tokens[idx + 1], "HOP", "HOP")) {
                if (isQuery) { res.reply = fmtSci(g.fskHopFreqHz); return res; }
                double hz = 0.0;
                if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 100e6) { res.ok = false; res.error = "Hop freq out of range"; pushError(-222, "Data out of range"); return res; }
                g.fskHopFreqHz = hz; res.mutated = true; return res;
            }
            if (matchToken(tokens[idx + 1], "PHAS", "PHASE")) {
                if (isQuery) { res.reply = fmtSci(g.pmDevDeg); return res; }
                double deg = 0.0;
                if (!parseNumericWithUnit(arg, deg) || deg < 0.0 || deg > 360.0) { res.ok = false; res.error = "Keying phase out of range"; pushError(-222, "Data out of range"); return res; }
                g.pmDevDeg = deg; res.mutated = true; return res;
            }
            if (matchToken(tokens[idx + 1], "RATE", "RATE") ||
                (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
                 (matchToken(tokens[idx + 2], "RATE", "RATE") || matchToken(tokens[idx + 2], "FREQ", "FREQUENCY")))) {
                if (isQuery) { res.reply = fmtSci(g.modFreqHz); return res; }
                double hz = 0.0;
                if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 1e6) { res.ok = false; res.error = "Keying rate out of range"; pushError(-222, "Data out of range"); return res; }
                g.modFreqHz = hz; res.mutated = true; return res;
            }
        }
    }
    if (matchToken(sub, "FM", "FM") && idx + 1 < tokens.size()) {
        if (matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = (g.modMode == "fm") ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid FM:STATe"; pushError(-104, "Data type error"); return res; }
            if (on) { g.modMode = "fm"; g.sweepOn = false; }
            else if (g.modMode == "fm") g.modMode = "none";
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "DEV", "DEVIATION")) {
            if (isQuery) { res.reply = fmtSci(g.fmDevHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz < 0.0 || hz > 50e6) {
                res.ok = false; res.error = "FM deviation out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.fmDevHz = hz;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
            matchToken(tokens[idx + 2], "FREQ", "FREQUENCY")) {
            if (isQuery) { res.reply = fmtSci(g.modFreqHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 1e6) {
                res.ok = false; res.error = "FM modulating frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.modFreqHz = hz;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
            matchToken(tokens[idx + 2], "FUNC", "FUNCTION")) {
            if (isQuery) { res.reply = modShapeToScpi(g.modShape); return res; }
            std::string sh;
            if (!parseModShapeToken(arg, sh)) { res.ok = false; res.error = "Invalid FM:INT:FUNC"; pushError(-224, "Illegal parameter value"); return res; }
            g.modShape = sh; res.mutated = true; return res;
        }
    }

    // PM:STATe | PM:DEViation | PM:INTernal:FREQuency
    if (matchToken(sub, "PM", "PM") && idx + 1 < tokens.size()) {
        if (matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = (g.modMode == "pm") ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid PM:STATe"; pushError(-104, "Data type error"); return res; }
            if (on) { g.modMode = "pm"; g.sweepOn = false; }
            else if (g.modMode == "pm") g.modMode = "none";
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "DEV", "DEVIATION")) {
            if (isQuery) { res.reply = fmtSci(g.pmDevDeg); return res; }
            double deg = 0.0;
            if (!parseNumericWithUnit(arg, deg) || deg < 0.0 || deg > 360.0) {
                res.ok = false; res.error = "PM deviation out of range [0..360 deg]"; pushError(-222, "Data out of range"); return res;
            }
            g.pmDevDeg = deg;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
            matchToken(tokens[idx + 2], "FREQ", "FREQUENCY")) {
            if (isQuery) { res.reply = fmtSci(g.modFreqHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 1e6) {
                res.ok = false; res.error = "PM modulating frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.modFreqHz = hz;
            res.mutated = true;
            return res;
        }
    }

    // FSKey / FSK: STATe | FREQuency | INTernal:RATE
    if ((matchToken(sub, "FSK", "FSKEY")) && idx + 1 < tokens.size()) {
        if (matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = (g.modMode == "fsk") ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid FSK:STATe"; pushError(-104, "Data type error"); return res; }
            if (on) { g.modMode = "fsk"; g.sweepOn = false; }
            else if (g.modMode == "fsk") g.modMode = "none";
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "FREQ", "FREQUENCY")) {
            if (isQuery) { res.reply = fmtSci(g.fskHopFreqHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 100e6) {
                res.ok = false; res.error = "FSK hop frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.fskHopFreqHz = hz;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
            matchToken(tokens[idx + 2], "RATE", "RATE")) {
            if (isQuery) { res.reply = fmtSci(g.modFreqHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 1e6) {
                res.ok = false; res.error = "FSK rate out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.modFreqHz = hz;
            res.mutated = true;
            return res;
        }
    }

    // PWM: STATe | DEViation[:DCYCle] | INTernal:FREQuency
    if (matchToken(sub, "PWM", "PWM") && idx + 1 < tokens.size()) {
        if (matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = (g.modMode == "pwm") ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid PWM:STATe"; pushError(-104, "Data type error"); return res; }
            if (on) { g.modMode = "pwm"; g.sweepOn = false; }
            else if (g.modMode == "pwm") g.modMode = "none";
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "DEV", "DEVIATION")) {
            if (isQuery) { res.reply = fmtSci(g.pwmDevDuty * 100.0); return res; }
            double pct = 0.0;
            if (!parseNumericWithUnit(arg, pct) || pct < 0.0 || pct > 49.0) {
                res.ok = false; res.error = "PWM duty deviation out of range [0..49%]"; pushError(-222, "Data out of range"); return res;
            }
            g.pwmDevDuty = pct / 100.0;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
            matchToken(tokens[idx + 2], "FREQ", "FREQUENCY")) {
            if (isQuery) { res.reply = fmtSci(g.modFreqHz); return res; }
            double hz = 0.0;
            if (!parseNumericWithUnit(arg, hz) || hz <= 0.0 || hz > 1e6) {
                res.ok = false; res.error = "PWM modulating frequency out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.modFreqHz = hz;
            res.mutated = true;
            return res;
        }
    }

    // SWEep[:STATe] | SPACing | TIME | HTIMe | RTIMe | TRIGger:SOURce
    if (matchToken(sub, "SWE", "SWEEP")) {
        if (idx + 1 == tokens.size() || matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = g.sweepOn ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid SWEep:STATe"; pushError(-104, "Data type error"); return res; }
            g.sweepOn = on;
            if (on) g.modMode = "none";
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "SPAC", "SPACING")) {
            if (isQuery) { res.reply = g.sweepLog ? "LOG" : "LIN"; return res; }
            const std::string u = toUpper(arg);
            if (u == "LIN" || u == "LINEAR") g.sweepLog = false;
            else if (u == "LOG" || u == "LOGARITHMIC") g.sweepLog = true;
            else { res.ok = false; res.error = "Invalid SWEep:SPACing"; pushError(-224, "Illegal parameter value"); return res; }
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "TIME", "TIME")) {
            if (isQuery) { res.reply = fmtSci(g.sweepTimeS); return res; }
            double sec = 0.0;
            if (!parseNumericWithUnit(arg, sec) || sec < 1e-6 || sec > 500.0) {
                res.ok = false; res.error = "Sweep time out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.sweepTimeS = sec;
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "HTIM", "HTIME")) {
            if (isQuery) { res.reply = fmtSci(g.sweepHoldTimeS); return res; }
            double sec = 0.0;
            if (!parseNumericWithUnit(arg, sec) || sec < 0.0 || sec > 500.0) {
                res.ok = false; res.error = "Sweep hold time out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.sweepHoldTimeS = sec;
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "RTIM", "RTIME")) {
            if (isQuery) { res.reply = fmtSci(g.sweepRetTimeS); return res; }
            double sec = 0.0;
            if (!parseNumericWithUnit(arg, sec) || sec < 0.0 || sec > 500.0) {
                res.ok = false; res.error = "Sweep return time out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.sweepRetTimeS = sec;
            res.mutated = true;
            return res;
        }
    }

    // BURSt[:STATe] | NCYCles|NPERiods | INTernal:PERiod | MODE | PHASe | GATE:POLarity
    if (matchToken(sub, "BURS", "BURST")) {
        if (idx + 1 == tokens.size() || matchToken(tokens[idx + 1], "STAT", "STATE")) {
            if (isQuery) { res.reply = g.burstOn ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBoolToken(arg, on)) { res.ok = false; res.error = "Invalid BURSt:STATe"; pushError(-104, "Data type error"); return res; }
            g.burstOn = on;
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "NCYC", "NCYCLES") || matchToken(tokens[idx + 1], "NPER", "NPERIODS")) {
            if (isQuery) { res.reply = std::to_string(g.burstCycles); return res; }
            double n = 0.0;
            if (!parseNumericWithUnit(arg, n) || n < 1.0 || n > 1e6) {
                res.ok = false; res.error = "Burst cycle count out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.burstCycles = static_cast<int>(std::llround(n));
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "INT", "INTERNAL") &&
            matchToken(tokens[idx + 2], "PER", "PERIOD")) {
            if (isQuery) { res.reply = fmtSci(g.burstPeriodS); return res; }
            double sec = 0.0;
            if (!parseNumericWithUnit(arg, sec) || sec < 1e-6 || sec > 500.0) {
                res.ok = false; res.error = "Burst period out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.burstPeriodS = sec;
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "MODE", "MODE")) {
            if (isQuery) { res.reply = g.burstMode.empty() ? "TRIG" : g.burstMode; return res; }
            const std::string u = toUpper(arg);
            if (u == "TRIG" || u == "TRIGGERED" || u == "NCYC") {
                g.burstMode = "TRIG";
            } else if (u == "INF" || u == "INFINITY") {
                g.burstMode = "INF";
            } else if (u == "GAT" || u == "GATED") {
                g.burstMode = "GAT";
            } else {
                res.ok = false; res.error = "Invalid BURSt:MODE"; pushError(-224, "Illegal parameter value"); return res;
            }
            res.mutated = true;
            return res;
        }
        if (matchToken(tokens[idx + 1], "PHAS", "PHASE")) {
            if (isQuery) { res.reply = fmtSci(g.burstPhaseDeg); return res; }
            double deg = 0.0;
            if (!parseNumericWithUnit(arg, deg) || std::fabs(deg) > 360.0) {
                res.ok = false; res.error = "Burst phase out of range"; pushError(-222, "Data out of range"); return res;
            }
            g.burstPhaseDeg = deg;
            res.mutated = true;
            return res;
        }
        if (idx + 2 < tokens.size() && matchToken(tokens[idx + 1], "GATE", "GATE") &&
            matchToken(tokens[idx + 2], "POL", "POLARITY")) {
            if (isQuery) { res.reply = g.gatePolarityPos ? "NORM" : "INV"; return res; }
            const std::string u = toUpper(arg);
            if (u == "NORM" || u == "NORMAL" || u == "POS" || u == "POSITIVE") g.gatePolarityPos = true;
            else if (u == "INV" || u == "INVERTED" || u == "NEG" || u == "NEGATIVE") g.gatePolarityPos = false;
            else { res.ok = false; res.error = "Invalid BURSt:GATE:POLarity"; pushError(-224, "Illegal parameter value"); return res; }
            res.mutated = true;
            return res;
        }
    }

    res.ok = false;
    res.error = "Undefined SCPI header: " + header;
    pushError(-113, "Undefined header");
    return res;
}

} // namespace lab::hdg3000b
