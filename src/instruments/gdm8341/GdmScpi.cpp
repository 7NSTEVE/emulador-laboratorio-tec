#include "GdmScpi.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <vector>

namespace lab::gdm8341 {
namespace {

constexpr const char* kOverloadStr = "+9.900000E+37";

std::string trim(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    size_t e = sv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

std::string stripQuotes(std::string s) {
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        return s.substr(1, s.size() - 2);
    }
    return s;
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

bool parseNumeric(std::string_view raw, double& outVal) {
    std::string s = trim(raw);
    if (s.empty()) return false;
    size_t endIdx = 0;
    try {
        outVal = std::stod(s, &endIdx);
    } catch (...) {
        return false;
    }
    if (!std::isfinite(outVal)) return false;
    std::string unit = toUpper(trim(std::string_view(s).substr(endIdx)));
    if (unit.empty() || unit == "V" || unit == "A" || unit == "OHM" || unit == "OHMS" ||
        unit == "F" || unit == "HZ" || unit == "DB" || unit == "DBM") {
        return true;
    }
    if (unit == "MV" || unit == "MA" || unit == "MF") { outVal *= 1e-3; return true; }
    if (unit == "UV" || unit == "UA" || unit == "UF") { outVal *= 1e-6; return true; }
    if (unit == "NF") { outVal *= 1e-9; return true; }
    if (unit == "PF") { outVal *= 1e-12; return true; }
    if (unit == "KOHM" || unit == "KHZ") { outVal *= 1e3; return true; }
    if (unit == "MOHM" || unit == "MHZ") { outVal *= 1e6; return true; }
    return false;
}

bool parseBool(std::string_view raw, bool& outVal) {
    const std::string u = toUpper(trim(raw));
    if (u == "1" || u == "ON" || u == "TRUE") { outVal = true; return true; }
    if (u == "0" || u == "OFF" || u == "FALSE") { outVal = false; return true; }
    return false;
}

std::string fmtReading(double v) {
    if (!std::isfinite(v)) return kOverloadStr;
    std::ostringstream os;
    os << std::showpos << std::scientific << std::uppercase << std::setprecision(6) << v;
    return os.str();
}

std::string modeToScpiName(const std::string& m) {
    if (m == "DCV") return "VOLT:DC";
    if (m == "ACV") return "VOLT:AC";
    if (m == "DCACV") return "VOLT:DCAC";
    if (m == "DCI") return "CURR:DC";
    if (m == "ACI") return "CURR:AC";
    if (m == "DCACI") return "CURR:DCAC";
    if (m == "OHM") return "RES";
    if (m == "CAP") return "CAP";
    if (m == "FREQ") return "FREQ";
    if (m == "PERIOD") return "PER";
    if (m == "DIODE") return "DIOD";
    if (m == "CONT") return "CONT";
    return "VOLT:DC";
}

bool parseModeTokens(const std::vector<std::string>& tokens, size_t start, std::string& outMode) {
    if (start >= tokens.size()) return false;
    const std::string& t0 = tokens[start];
    if (matchToken(t0, "VOLT", "VOLTAGE")) {
        if (start + 1 < tokens.size() && (matchToken(tokens[start + 1], "DCAC", "DCAC") ||
                                          matchToken(tokens[start + 1], "ACDC", "ACDC"))) {
            outMode = "DCACV"; return true;
        }
        if (start + 1 < tokens.size() && matchToken(tokens[start + 1], "AC", "AC")) {
            outMode = "ACV"; return true;
        }
        if (start + 1 == tokens.size() || matchToken(tokens[start + 1], "DC", "DC")) {
            outMode = "DCV"; return true;
        }
        return false;
    }
    if (matchToken(t0, "CURR", "CURRENT")) {
        if (start + 1 < tokens.size() && (matchToken(tokens[start + 1], "DCAC", "DCAC") ||
                                          matchToken(tokens[start + 1], "ACDC", "ACDC"))) {
            outMode = "DCACI"; return true;
        }
        if (start + 1 < tokens.size() && matchToken(tokens[start + 1], "AC", "AC")) {
            outMode = "ACI"; return true;
        }
        if (start + 1 == tokens.size() || matchToken(tokens[start + 1], "DC", "DC")) {
            outMode = "DCI"; return true;
        }
        return false;
    }
    if (matchToken(t0, "RES", "RESISTANCE")) { outMode = "OHM"; return true; }
    if (matchToken(t0, "CAP", "CAPACITANCE")) { outMode = "CAP"; return true; }
    if (matchToken(t0, "FREQ", "FREQUENCY")) { outMode = "FREQ"; return true; }
    if (matchToken(t0, "PER", "PERIOD")) { outMode = "PERIOD"; return true; }
    if (matchToken(t0, "DIOD", "DIODE")) { outMode = "DIODE"; return true; }
    if (matchToken(t0, "CONT", "CONTINUITY")) { outMode = "CONT"; return true; }
    return false;
}

} // namespace

GdmScpi::GdmScpi(LabBenchState& state)
    : m_state(state),
      m_rate((state.dmm.detRate == 'S' || state.dmm.detRate == 'M' || state.dmm.detRate == 'F')
                 ? state.dmm.detRate : 'M') {}

void GdmScpi::pushError(int code, std::string_view msg) {
    std::ostringstream os;
    os << code << ",\"" << msg << "\"";
    m_errors.push_back(os.str());
    if (m_errors.size() > 32) m_errors.pop_front();
    m_esr |= (code <= -200 ? 16 : 32);
}

bool GdmScpi::applyRangeArg(const std::string& mode, std::string_view rawArg) {
    std::string arg = trim(rawArg);
    if (arg.empty()) return true;
    // Allow "AUTO" or "<range>[,<res>]"
    const auto parts = split(arg, ',');
    const std::string rTok = toUpper(parts[0]);
    if (rTok.empty() || rTok == "AUTO" || rTok == "DEF" || rTok == "DEFAULT") {
        m_state.dmm.manualFullScale = 0.0;
        return true;
    }
    if (rTok == "MIN") {
        if (mode == "DCV" || mode == "ACV" || mode == "DCACV") m_state.dmm.manualFullScale = 0.5;
        else if (mode == "DCI" || mode == "ACI" || mode == "DCACI") m_state.dmm.manualFullScale = 0.0005;
        else if (mode == "OHM") m_state.dmm.manualFullScale = 500.0;
        else m_state.dmm.manualFullScale = 0.0;
        return true;
    }
    if (rTok == "MAX") {
        if (mode == "DCV") m_state.dmm.manualFullScale = 1000.0;
        else if (mode == "ACV" || mode == "DCACV") m_state.dmm.manualFullScale = 750.0;
        else if (mode == "DCI" || mode == "ACI" || mode == "DCACI") m_state.dmm.manualFullScale = 10.0;
        else if (mode == "OHM") m_state.dmm.manualFullScale = 50e6;
        else m_state.dmm.manualFullScale = 0.0;
        return true;
    }
    double val = 0.0;
    if (!parseNumeric(parts[0], val) || val < 0.0) return false;
    m_state.dmm.manualFullScale = val;
    return true;
}

std::string GdmScpi::measurePrimary() {
    const LabBenchOutput out = solveBench(m_state);
    if (!out.ok || !out.dmmConnected || out.jackMismatch || out.dmmMain.overload) {
        m_lastVal = 9.9e37;
        m_lastOverload = true;
        m_hasMeasurement = true;
        return kOverloadStr;
    }
    double v = out.dmmMain.value;
    if (m_calcEnabled) {
        if (m_calcFunc == "NULL") {
            // solveBench() already applies dmm.relRef when m_state.dmm.rel == true
            if (!m_state.dmm.rel) v = v - m_state.dmm.relRef;
        } else if (m_calcFunc == "DBM") {
            const double pW = (v * v) / std::max(1.0, m_state.dmm.dbmRefOhms);
            v = (pW > 1e-18) ? (10.0 * std::log10(pW / 1e-3)) : -150.0;
        } else if (m_calcFunc == "DB") {
            const double ratio = std::fabs(v) / std::max(1e-12, std::fabs(m_dbRefV));
            v = (ratio > 1e-12) ? (20.0 * std::log10(ratio)) : -240.0;
        } else if (m_calcFunc == "MINMAX" || m_state.dmm.minMaxActive) {
            m_state.dmm.minVal = std::min(m_state.dmm.minVal, v);
            m_state.dmm.maxVal = std::max(m_state.dmm.maxVal, v);
        } else if (m_calcFunc == "MATH") {
            if (m_mathType == "MXB") {
                v = m_mathM * v + m_mathB;
            } else if (m_mathType == "INV") {
                if (std::fabs(v) < 1e-18) {
                    m_lastVal = 9.9e37; m_lastOverload = true; m_hasMeasurement = true;
                    return kOverloadStr;
                }
                v = 1.0 / v;
            } else if (m_mathType == "PERC") {
                if (std::fabs(m_mathPercRef) < 1e-18) {
                    m_lastVal = 9.9e37; m_lastOverload = true; m_hasMeasurement = true;
                    return kOverloadStr;
                }
                v = ((v - m_mathPercRef) / m_mathPercRef) * 100.0;
            }
        }
    }
    m_lastVal = v;
    m_lastOverload = false;
    m_hasMeasurement = true;
    return fmtReading(v);
}

std::string GdmScpi::measureSecondary() {
    const LabBenchOutput out = solveBench(m_state);
    if (!out.ok || !out.dmmConnected || m_state.dmm.secondary.empty() || out.dmmSub.overload) {
        return kOverloadStr;
    }
    return fmtReading(out.dmmSub.value);
}

GdmScpiResult GdmScpi::execute(std::string_view commandLine) {
    GdmScpiResult agg;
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
        if (r.measured) agg.measured = true;
        if (!r.reply.empty()) replies.push_back(r.reply);
    }
    for (size_t i = 0; i < replies.size(); ++i) {
        if (i) agg.reply += ";";
        agg.reply += replies[i];
    }
    return agg;
}

GdmScpiResult GdmScpi::executeSingle(std::string_view rawCmd) {
    GdmScpiResult res;
    std::string line = trim(rawCmd);
    if (line.empty()) return res;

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
        res.reply = "GWInstek,GDM8341,SN000001,1.00";
        return res;
    }
    if (hUp == "*RST" && !isQuery) {
        const std::string pr = m_state.dmm.probeR;
        const std::string pb = m_state.dmm.probeB;
        const bool lj = m_state.dmm.lowJack;
        const bool hj = m_state.dmm.highJack;
        const bool fo = m_state.dmm.fuseOpen;
        const bool f12 = m_state.dmm.fuse12AOpen;
        m_state.dmm = DmmState{};
        m_state.dmm.probeR = pr;
        m_state.dmm.probeB = pb;
        m_state.dmm.lowJack = lj;
        m_state.dmm.highJack = hj;
        m_state.dmm.fuseOpen = fo;
        m_state.dmm.fuse12AOpen = f12;
        m_rate = 'M';
        m_state.dmm.detRate = 'M';
        m_calcFunc = "NONE";
        m_calcEnabled = false;
        m_hasMeasurement = false;
        clearErrors();
        res.mutated = true;
        return res;
    }
    if (hUp == "*CLS" && !isQuery) { clearErrors(); return res; }
    if (hUp == "*OPC" && isQuery) { res.reply = "1"; return res; }
    if (hUp == "*ESR" && isQuery) { res.reply = std::to_string(m_esr); m_esr = 0; return res; }
    if (hUp == "*STB" && isQuery) { res.reply = std::to_string(m_errors.empty() ? 0 : 4); return res; }
    if (hUp == "*TRG" && !isQuery) {
        res.reply = measurePrimary();
        res.measured = true;
        res.mutated = true;
        return res;
    }

    auto tokens = split(header, ':');
    if (tokens.empty()) {
        res.ok = false; res.error = "Empty SCPI header"; pushError(-113, "Undefined header"); return res;
    }

    // SYSTem:ERRor? | BEEPer | LOCal | REMote | VERSion?
    if (matchToken(tokens[0], "SYST", "SYSTEM")) {
        if (tokens.size() >= 2 && matchToken(tokens[1], "ERR", "ERROR") && isQuery) {
            if (m_errors.empty()) res.reply = "+0,\"No error\"";
            else { res.reply = m_errors.front(); m_errors.pop_front(); }
            return res;
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "VERS", "VERSION") && isQuery) {
            res.reply = "1.00";
            return res;
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "BEEP", "BEEPER")) {
            if (isQuery) { res.reply = (m_state.dmm.beepMode != "OFF") ? "1" : "0"; return res; }
            bool on = true;
            if (!parseBool(arg, on)) { res.ok = false; res.error = "Invalid SYSTem:BEEPer"; pushError(-104, "Data type error"); return res; }
            m_state.dmm.beepMode = on ? "PASS" : "OFF";
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "LOC", "LOCAL") && !isQuery) {
            m_state.dmm.remoteMode = false;
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "REM", "REMOTE") && !isQuery) {
            m_state.dmm.remoteMode = true;
            res.mutated = true;
            return res;
        }
        res.ok = false; res.error = "Unsupported SYSTem command"; pushError(-113, "Undefined header"); return res;
    }

    // TRIGger:SOURce INT|EXT
    if (matchToken(tokens[0], "TRIG", "TRIGGER")) {
        if (tokens.size() >= 2 && matchToken(tokens[1], "SOUR", "SOURCE")) {
            if (isQuery) { res.reply = m_state.dmm.trigExt ? "EXT" : "INT"; return res; }
            const std::string u = toUpper(arg);
            if (u == "INT" || u == "INTERNAL" || u == "IMM" || u == "IMMEDIATE") m_state.dmm.trigExt = false;
            else if (u == "EXT" || u == "EXTERNAL" || u == "BUS") m_state.dmm.trigExt = true;
            else { res.ok = false; res.error = "Invalid TRIGger:SOURce"; pushError(-224, "Illegal parameter value"); return res; }
            res.mutated = true;
            return res;
        }
        res.ok = false; res.error = "Unsupported TRIGger command"; pushError(-113, "Undefined header"); return res;
    }

    // INPut:IMPedance:AUTO ON|OFF (>10 GOhm vs 10 MOhm on 500 mV/5 V DCV)
    if (matchToken(tokens[0], "INP", "INPUT")) {
        if (tokens.size() >= 3 && matchToken(tokens[1], "IMP", "IMPEDANCE") && matchToken(tokens[2], "AUTO", "AUTO")) {
            if (isQuery) { res.reply = m_state.dmm.highInputZ ? "1" : "0"; return res; }
            bool on = false;
            if (!parseBool(arg, on)) { res.ok = false; res.error = "Invalid INPut:IMPedance:AUTO"; pushError(-104, "Data type error"); return res; }
            m_state.dmm.highInputZ = on;
            res.mutated = true;
            return res;
        }
        res.ok = false; res.error = "Unsupported INPut command"; pushError(-113, "Undefined header"); return res;
    }

    // READ? | VAL1? | VAL2? | FETCh?
    if (matchToken(tokens[0], "READ", "READ") || matchToken(tokens[0], "VAL1", "VAL1")) {
        if (isQuery) {
            res.reply = measurePrimary();
            res.measured = true;
            return res;
        }
    }
    if (matchToken(tokens[0], "VAL2", "VAL2") && isQuery) {
        res.reply = measureSecondary();
        res.measured = true;
        return res;
    }
    if (matchToken(tokens[0], "FETC", "FETCH") && isQuery) {
        if (!m_hasMeasurement) res.reply = measurePrimary();
        else res.reply = m_lastOverload ? kOverloadStr : fmtReading(m_lastVal);
        res.measured = true;
        return res;
    }

    // CONFigure2:... (secondary display per GDM-834X manual)
    if (matchToken(tokens[0], "CONF2", "CONFIGURE2")) {
        if (isQuery && (tokens.size() == 1 || matchToken(tokens[1], "STAT", "STATE") || matchToken(tokens[1], "FUNC", "FUNCTION"))) {
            res.reply = m_state.dmm.secondary.empty() ? "\"NONE\"" : ("\"" + modeToScpiName(m_state.dmm.secondary) + "\"");
            return res;
        }
        if (tokens.size() >= 2 && !isQuery) {
            if (matchToken(tokens[1], "OFF", "OFF") || matchToken(tokens[1], "NONE", "NONE")) {
                m_state.dmm.secondary.clear();
                res.mutated = true;
                return res;
            }
            std::string secMode;
            if (parseModeTokens(tokens, 1, secMode)) {
                m_state.dmm.secondary = secMode;
                res.mutated = true;
                return res;
            }
        }
        res.ok = false; res.error = "Unsupported CONFigure2 command"; pushError(-113, "Undefined header"); return res;
    }

    // CONFigure:...
    if (matchToken(tokens[0], "CONF", "CONFIGURE")) {
        if (isQuery && (tokens.size() == 1 || matchToken(tokens[1], "STAT", "STATE") || matchToken(tokens[1], "FUNC", "FUNCTION"))) {
            std::ostringstream os;
            os << "\"" << modeToScpiName(m_state.dmm.mode) << ",";
            if (m_state.dmm.manualFullScale <= 0.0) os << "AUTO\"";
            else os << m_state.dmm.manualFullScale << "\"";
            res.reply = os.str();
            return res;
        }
        if (tokens.size() >= 2 && !isQuery) {
            std::string newMode;
            if (parseModeTokens(tokens, 1, newMode)) {
                m_state.dmm.mode = newMode;
                if (!applyRangeArg(newMode, arg)) {
                    res.ok = false; res.error = "Invalid CONFigure range"; pushError(-222, "Data out of range"); return res;
                }
                res.mutated = true;
                return res;
            }
        }
        res.ok = false; res.error = "Unsupported CONFigure command"; pushError(-113, "Undefined header"); return res;
    }

    // MEASure:<mode>? [<range>]
    if (matchToken(tokens[0], "MEAS", "MEASURE")) {
        if (isQuery && tokens.size() >= 2) {
            std::string newMode;
            if (parseModeTokens(tokens, 1, newMode)) {
                m_state.dmm.mode = newMode;
                if (!applyRangeArg(newMode, arg)) {
                    res.ok = false; res.error = "Invalid MEASure range"; pushError(-222, "Data out of range"); return res;
                }
                res.mutated = true;
                res.measured = true;
                res.reply = measurePrimary();
                return res;
            }
        }
        res.ok = false; res.error = "Unsupported MEASure query"; pushError(-113, "Undefined header"); return res;
    }

    // SENSe:...
    if (matchToken(tokens[0], "SENS", "SENSE")) {
        if (tokens.size() >= 2 && matchToken(tokens[1], "FUNC", "FUNCTION")) {
            if (isQuery) {
                res.reply = "\"" + modeToScpiName(m_state.dmm.mode) + "\"";
                return res;
            }
            std::string a = toUpper(stripQuotes(arg));
            auto subToks = split(a, ':');
            std::string newMode;
            if (!parseModeTokens(subToks, 0, newMode)) {
                res.ok = false; res.error = "Invalid SENSe:FUNCtion"; pushError(-224, "Illegal parameter value"); return res;
            }
            m_state.dmm.mode = newMode;
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 3 && matchToken(tokens[1], "DET", "DETECTOR") &&
            matchToken(tokens[2], "RATE", "RATE")) {
            if (isQuery) {
                if (m_state.dmm.detRate == 'S' || m_state.dmm.detRate == 'M' || m_state.dmm.detRate == 'F')
                    m_rate = m_state.dmm.detRate;
                res.reply = std::string(1, m_rate);
                return res;
            }
            const std::string u = toUpper(arg);
            if (u == "S" || u == "SLOW") m_rate = 'S';
            else if (u == "M" || u == "MED" || u == "MEDIUM") m_rate = 'M';
            else if (u == "F" || u == "FAST") m_rate = 'F';
            else {
                res.ok = false; res.error = "Invalid SENSe:DETector:RATE (S|M|F)"; pushError(-224, "Illegal parameter value"); return res;
            }
            m_state.dmm.detRate = m_rate;
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 3 && matchToken(tokens[1], "CONT", "CONTINUITY") &&
            matchToken(tokens[2], "THR", "THRESHOLD")) {
            if (isQuery) { res.reply = fmtReading(m_state.dmm.contThresholdOhms); return res; }
            double ohms = 0.0;
            if (!parseNumeric(arg, ohms) || ohms < 1.0 || ohms > 1000.0) {
                res.ok = false; res.error = "Continuity threshold out of range [1..1000 Ohm]"; pushError(-222, "Data out of range"); return res;
            }
            m_state.dmm.contThresholdOhms = ohms;
            res.mutated = true;
            return res;
        }
        // SENSe:VOLTage:DC:RANGe[:AUTO] | SENSe:CURRent:DC:RANGe | SENSe:RESistance:RANGe
        for (size_t k = 1; k < tokens.size(); ++k) {
            if (matchToken(tokens[k], "RANG", "RANGE")) {
                const bool autoLeaf = (k + 1 < tokens.size() && matchToken(tokens[k + 1], "AUTO", "AUTO"));
                if (autoLeaf) {
                    if (isQuery) { res.reply = (m_state.dmm.manualFullScale <= 0.0) ? "1" : "0"; return res; }
                    bool a = true;
                    if (!parseBool(arg, a)) { res.ok = false; res.error = "Invalid RANGe:AUTO"; pushError(-104, "Data type error"); return res; }
                    if (a) m_state.dmm.manualFullScale = 0.0;
                    res.mutated = true;
                    return res;
                }
                if (isQuery) {
                    res.reply = (m_state.dmm.manualFullScale <= 0.0) ? "AUTO" : fmtReading(m_state.dmm.manualFullScale);
                    return res;
                }
                if (!applyRangeArg(m_state.dmm.mode, arg)) {
                    res.ok = false; res.error = "Invalid RANGe value"; pushError(-222, "Data out of range"); return res;
                }
                res.mutated = true;
                return res;
            }
        }
        res.ok = false; res.error = "Unsupported SENSe command"; pushError(-113, "Undefined header"); return res;
    }

    // CALCulate:...
    if (matchToken(tokens[0], "CALC", "CALCULATE")) {
        if (tokens.size() >= 2 && matchToken(tokens[1], "FUNC", "FUNCTION")) {
            if (isQuery) { res.reply = m_calcFunc; return res; }
            const std::string u = toUpper(stripQuotes(arg));
            if (u == "NULL" || u == "REL") m_calcFunc = "NULL";
            else if (u == "DB") m_calcFunc = "DB";
            else if (u == "DBM") m_calcFunc = "DBM";
            else if (u == "HOLD") m_calcFunc = "HOLD";
            else if (u == "COMP" || u == "LIM" || u == "LIMIT") m_calcFunc = "COMP";
            else if (u == "MINMAX" || u == "MINM" || u == "AVER" || u == "AVERAGE") m_calcFunc = "MINMAX";
            else if (u == "MATH" || u == "MXB" || u == "INV" || u == "PERC") {
                m_calcFunc = "MATH";
                if (u == "MXB" || u == "INV" || u == "PERC") m_mathType = u;
            }
            else if (u == "NONE" || u == "OFF") m_calcFunc = "NONE";
            else {
                res.ok = false; res.error = "Invalid CALCulate:FUNCtion"; pushError(-224, "Illegal parameter value"); return res;
            }
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 2 && matchToken(tokens[1], "STAT", "STATE")) {
            if (isQuery) { res.reply = m_calcEnabled ? "ON" : "OFF"; return res; }
            bool on = false;
            if (!parseBool(arg, on)) { res.ok = false; res.error = "Invalid CALCulate:STATe"; pushError(-104, "Data type error"); return res; }
            m_calcEnabled = on;
            m_state.dmm.rel = (on && m_calcFunc == "NULL");
            m_state.dmm.hold = (on && m_calcFunc == "HOLD");
            m_state.dmm.minMaxActive = (on && m_calcFunc == "MINMAX");
            if (m_state.dmm.minMaxActive) { m_state.dmm.minVal = 1e30; m_state.dmm.maxVal = -1e30; }
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 3 && matchToken(tokens[1], "NULL", "NULL") && matchToken(tokens[2], "OFFS", "OFFSET")) {
            if (isQuery) { res.reply = fmtReading(m_state.dmm.relRef); return res; }
            double v = 0.0;
            if (!parseNumeric(arg, v)) { res.ok = false; res.error = "Invalid NULL:OFFSet"; pushError(-222, "Data out of range"); return res; }
            m_state.dmm.relRef = v;
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 3 && matchToken(tokens[1], "DBM", "DBM") && matchToken(tokens[2], "REF", "REFERENCE")) {
            if (isQuery) { res.reply = fmtReading(m_state.dmm.dbmRefOhms); return res; }
            double ohms = 0.0;
            if (!parseNumeric(arg, ohms) || ohms < 1.0 || ohms > 10000.0) {
                res.ok = false; res.error = "dBm ref out of range [1..10000 Ohm]"; pushError(-222, "Data out of range"); return res;
            }
            m_state.dmm.dbmRefOhms = ohms;
            res.mutated = true;
            return res;
        }
        if (tokens.size() >= 3 && matchToken(tokens[1], "LIM", "LIMIT")) {
            if (matchToken(tokens[2], "LOW", "LOWER")) {
                if (isQuery) { res.reply = fmtReading(m_compLow); return res; }
                double v = 0.0;
                if (!parseNumeric(arg, v)) { res.ok = false; res.error = "Invalid LIMit:LOWer"; pushError(-222, "Data out of range"); return res; }
                m_compLow = v;
                res.mutated = true;
                return res;
            }
            if (matchToken(tokens[2], "UPP", "UPPER")) {
                if (isQuery) { res.reply = fmtReading(m_compHigh); return res; }
                double v = 0.0;
                if (!parseNumeric(arg, v)) { res.ok = false; res.error = "Invalid LIMit:UPPer"; pushError(-222, "Data out of range"); return res; }
                m_compHigh = v;
                res.mutated = true;
                return res;
            }
        }
        if (tokens.size() >= 3 && matchToken(tokens[1], "COMP", "COMP") && matchToken(tokens[2], "RES", "RESULT") && isQuery) {
            if (!m_hasMeasurement) measurePrimary();
            if (m_lastOverload) res.reply = "HIGH";
            else if (m_lastVal < m_compLow) res.reply = "LOW";
            else if (m_lastVal > m_compHigh) res.reply = "HIGH";
            else res.reply = "PASS";
            return res;
        }
        if (tokens.size() >= 3 && matchToken(tokens[1], "MATH", "MATH")) {
            if (matchToken(tokens[2], "TYP", "TYPE")) {
                if (isQuery) { res.reply = m_mathType; return res; }
                const std::string u = toUpper(stripQuotes(arg));
                if (u == "MXB" || u == "MX+B") m_mathType = "MXB";
                else if (u == "INV" || u == "1/X") m_mathType = "INV";
                else if (u == "PERC" || u == "REF%") m_mathType = "PERC";
                else { res.ok = false; res.error = "Invalid CALCulate:MATH:TYPE"; pushError(-224, "Illegal parameter value"); return res; }
                res.mutated = true;
                return res;
            }
            if (matchToken(tokens[2], "MMF", "MMFACTOR")) {
                if (isQuery) { res.reply = fmtReading(m_mathM); return res; }
                double v = 0.0;
                if (!parseNumeric(arg, v)) { res.ok = false; res.error = "Invalid MATH:MMFactor"; pushError(-222, "Data out of range"); return res; }
                m_mathM = v; res.mutated = true; return res;
            }
            if (matchToken(tokens[2], "MBF", "MBFACTOR")) {
                if (isQuery) { res.reply = fmtReading(m_mathB); return res; }
                double v = 0.0;
                if (!parseNumeric(arg, v)) { res.ok = false; res.error = "Invalid MATH:MBFactor"; pushError(-222, "Data out of range"); return res; }
                m_mathB = v; res.mutated = true; return res;
            }
            if (matchToken(tokens[2], "PERC", "PERCENT")) {
                if (isQuery) { res.reply = fmtReading(m_mathPercRef); return res; }
                double v = 0.0;
                if (!parseNumeric(arg, v) || std::fabs(v) < 1e-12) { res.ok = false; res.error = "Invalid MATH:PERCent"; pushError(-222, "Data out of range"); return res; }
                m_mathPercRef = v; res.mutated = true; return res;
            }
        }
        if (tokens.size() >= 3 && matchToken(tokens[1], "AVER", "AVERAGE") && isQuery) {
            if (matchToken(tokens[2], "MIN", "MINIMUM")) {
                res.reply = (m_state.dmm.minVal < 1e29) ? fmtReading(m_state.dmm.minVal) : kOverloadStr;
                return res;
            }
            if (matchToken(tokens[2], "MAX", "MAXIMUM")) {
                res.reply = (m_state.dmm.maxVal > -1e29) ? fmtReading(m_state.dmm.maxVal) : kOverloadStr;
                return res;
            }
        }
        res.ok = false; res.error = "Unsupported CALCulate command"; pushError(-113, "Undefined header"); return res;
    }

    res.ok = false;
    res.error = "Undefined SCPI header: " + header;
    pushError(-113, "Undefined header");
    return res;
}

} // namespace lab::gdm8341
