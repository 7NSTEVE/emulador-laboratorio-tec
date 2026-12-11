#include "lab_circuit.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>
#include <iomanip>
#include <set>
#include <sstream>

namespace lab {
namespace {

struct UnionFind {
    std::map<std::string, std::string> p;
    std::string find(const std::string& x) {
        auto it = p.find(x);
        if (it == p.end()) { p[x] = x; return x; }
        if (it->second == x) return x;
        return it->second = find(it->second);
    }
    void unite(const std::string& a, const std::string& b) {
        auto ra = find(a), rb = find(b);
        if (ra != rb) p[ra] = rb;
    }
};

std::vector<std::string> splitColon(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find(':', start);
        if (pos == std::string::npos) { out.push_back(s.substr(start)); break; }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

double actualWithTol(double nom, double tolPct, unsigned seed) {
    if (tolPct <= 0.0) return nom;
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(-1.0, 1.0);
    return nom * (1.0 + u(rng) * tolPct / 100.0);
}

std::string jsonEscape(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '\"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else out += c;
    }
    out += "\"";
    return out;
}

DmmMode parseDmmMode(const std::string& m) {
    if (m == "ACV") return DmmMode::ACV;
    if (m == "DCI" || m == "DCA") return DmmMode::DCI;
    if (m == "ACI" || m == "ACA") return DmmMode::ACI;
    if (m == "OHM" || m == "Ω") return DmmMode::OHM;
    if (m == "CONT" || m == "Continuidad") return DmmMode::CONT;
    if (m == "DIODE" || m == "Diodo") return DmmMode::DIODE;
    if (m == "CAP" || m == "Capacitancia") return DmmMode::CAP;
    if (m == "FREQ" || m == "Frecuencia") return DmmMode::FREQ;
    return DmmMode::DCV;
}

SourceDesc::Type parseWaveType(const std::string& w) {
    if (w == "square") return SourceDesc::Type::Square;
    if (w == "triangle") return SourceDesc::Type::Triangle;
    if (w == "ramp") return SourceDesc::Type::Ramp;
    if (w == "noise") return SourceDesc::Type::Noise;
    return SourceDesc::Type::Sine;
}

std::string fmtNum(double v, int prec = 6) {
    if (!std::isfinite(v)) return "0";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", prec, v);
    return buf;
}

// Mini parser JSON ligero y seguro (sin dependencias externas) para state JSON
struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<JVal> arr;
    std::map<std::string, JVal> obj;
    const JVal* get(const std::string& k) const {
        if (type != Obj) return nullptr;
        auto it = obj.find(k);
        return it == obj.end() ? nullptr : &it->second;
    }
    std::string getStr(const std::string& k, const std::string& def = "") const {
        auto* p = get(k);
        return (p && p->type == Str) ? p->str : def;
    }
    double getNum(const std::string& k, double def = 0.0) const {
        auto* p = get(k);
        return (p && p->type == Num) ? p->num : def;
    }
    bool getBool(const std::string& k, bool def = false) const {
        auto* p = get(k);
        return (p && p->type == Bool) ? p->b : def;
    }
};

struct JParser {
    const std::string& s;
    size_t i = 0;
    void ws() { while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i; }
    bool parseStr(std::string& out) {
        ws();
        if (i >= s.size() || s[i] != '"') return false;
        ++i; out.clear();
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c == '\\' && i < s.size()) {
                char e = s[i++];
                if (e == 'n') out += '\n';
                else if (e == 't') out += '\t';
                else out += e;
            } else out += c;
        }
        return false;
    }
    bool parse(JVal& v) {
        ws();
        if (i >= s.size()) return false;
        char c = s[i];
        if (c == '"') { v.type = JVal::Str; return parseStr(v.str); }
        if (c == '{') {
            v.type = JVal::Obj; ++i; ws();
            if (i < s.size() && s[i] == '}') { ++i; return true; }
            while (i < s.size()) {
                std::string k;
                if (!parseStr(k)) return false;
                ws();
                if (i >= s.size() || s[i++] != ':') return false;
                JVal val;
                if (!parse(val)) return false;
                v.obj[k] = std::move(val);
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; return true; }
                return false;
            }
            return false;
        }
        if (c == '[') {
            v.type = JVal::Arr; ++i; ws();
            if (i < s.size() && s[i] == ']') { ++i; return true; }
            while (i < s.size()) {
                JVal item;
                if (!parse(item)) return false;
                v.arr.push_back(std::move(item));
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; return true; }
                return false;
            }
            return false;
        }
        if (s.compare(i, 4, "true") == 0) { v.type = JVal::Bool; v.b = true; i += 4; return true; }
        if (s.compare(i, 5, "false") == 0) { v.type = JVal::Bool; v.b = false; i += 5; return true; }
        if (s.compare(i, 4, "null") == 0) { v.type = JVal::Null; i += 4; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            size_t start = i;
            if (s[i] == '-') ++i;
            while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) {
                if ((s[i] == '+' || s[i] == '-') && s[i - 1] != 'e' && s[i - 1] != 'E') break;
                ++i;
            }
            v.type = JVal::Num;
            v.num = std::strtod(s.substr(start, i - start).c_str(), nullptr);
            return true;
        }
        return false;
    }
};

} // namespace

std::string rawNetOfEndpoint(const std::string& key) {
    if (key.rfind("H:", 0) == 0) {
        auto p = splitColon(key);
        if (p.size() >= 3) {
            int col = std::atoi(p[1].c_str());
            int row = std::atoi(p[2].c_str());
            return "S" + std::to_string(row) + (col < 5 ? "L" : "R");
        }
    }
    if (key.rfind("RAIL:", 0) == 0) {
        auto p = splitColon(key);
        if (p.size() >= 3) {
            int idx = std::atoi(p[1].c_str());
            int row = std::atoi(p[2].c_str());
            return "RAIL" + std::to_string(idx) + "_" + std::to_string(row / 21);
        }
    }
    return key;
}

std::string endpointLabel(const std::string& key) {
    if (key.rfind("H:", 0) == 0) {
        auto p = splitColon(key);
        if (p.size() >= 3) {
            int col = std::atoi(p[1].c_str());
            int row = std::atoi(p[2].c_str()) + 1;
            return std::string(1, static_cast<char>('a' + std::max(0, std::min(9, col)))) + std::to_string(row);
        }
    }
    if (key.rfind("RAIL:", 0) == 0) {
        auto p = splitColon(key);
        if (p.size() >= 3) {
            static const char* nm[] = {"+izq", "-izq", "+der", "-der"};
            int idx = std::max(0, std::min(3, std::atoi(p[1].c_str())));
            return std::string(nm[idx]) + " r" + std::to_string(std::atoi(p[2].c_str()) + 1);
        }
    }
    return key;
}

LabBenchState makePresetBench(int presetId) {
    LabBenchState st;
    st.presetId = presetId;
    st.opMode = 1;
    auto mkC = [&](const char* id, const char* kind, const char* a, const char* b,
                   double nom, double tol, const char* tag = "") {
        BenchComp c;
        c.id = id; c.kind = kind; c.a = a; c.b = b;
        c.nominal = nom; c.tolPct = tol; c.tag = tag;
        c.actual = (std::string(kind) == "D") ? 0.0 : actualWithTol(nom, tol, static_cast<unsigned>(st.comps.size() * 7919 + 13));
        if (c.kind == "C") c.esr = nom >= 100e-6 ? 0.3 : nom >= 1e-6 ? 0.8 : 2.0;
        st.comps.push_back(c);
    };
    auto mkW = [&](const char* id, const char* a, const char* b, int col) {
        st.wires.push_back({id, a, b, col});
    };

    if (presetId == 0) {
        // Hito obligatorio: 10 V, R1 = R2 = 1 MOhm (tolerancia 0 % en preset 0 para exactitud 5.000 -> 3.333333 V)
        st.psu.on = true; st.psu.voltage = 10.0; st.psu.ilimit = 0.5;
        st.gen.on = true; st.gen.wave = "sine"; st.gen.freq = 1000.0; st.gen.vpp = 5.0;
        mkC("R1", "R", "H:4:1", "H:4:6", 1e6, 0.0, "R1");
        mkC("R2", "R", "H:4:6", "H:4:11", 1e6, 0.0, "R2");
        mkW("W1", "PSU_POS", "H:0:1", 0);
        mkW("W2", "PSU_NEG", "H:0:11", 1);
        st.dmm.mode = "DCV";
        st.dmm.probeR = "H:4:6"; st.dmm.probeB = "H:4:11";
        st.scope.probe1 = "off"; st.scope.screenAttn1 = 1;
        st.scope.tip1 = "H:4:6"; st.scope.gnd1 = "H:4:11";
        st.scope.vdiv1 = 2.0; st.scope.sdiv = 0.001;
    } else if (presetId == 1) {
        // RC transitorio: Hantek cuadrada 0..5 V a 0.2 Hz, R 10 kOhm, C 100 uF (tau = 1 s)
        st.psu.on = false;
        st.gen.on = true; st.gen.wave = "square"; st.gen.freq = 0.2; st.gen.vpp = 5.0; st.gen.offset = 2.5;
        mkC("R1", "R", "H:4:1", "H:4:6", 10000.0, 1.0, "R");
        mkC("C1", "C", "H:4:6", "H:4:11", 100e-6, 10.0, "C");
        mkW("W1", "GEN_OUT", "H:0:1", 0);
        mkW("W2", "GEN_GND", "H:0:11", 3);
        st.scope.probe1 = "1x"; st.scope.tip1 = "H:4:6"; st.scope.gnd1 = "H:4:11";
        st.scope.ch2On = true; st.scope.probe2 = "1x"; st.scope.tip2 = "H:0:1"; st.scope.gnd2 = "H:0:11";
        st.scope.vdiv1 = 1.0; st.scope.vdiv2 = 2.0; st.scope.sdiv = 0.2;
        st.dmm.mode = "DCV"; st.dmm.probeR = "H:4:6"; st.dmm.probeB = "H:4:11";
    } else if (presetId == 2) {
        // Puente de Wheatstone equilibrado: 1k/2k y 500/1k a 10 V
        st.psu.on = true; st.psu.voltage = 10.0; st.psu.ilimit = 0.5; st.gen.on = false;
        mkC("R1", "R", "H:4:1", "H:4:11", 1000.0, 0.0, "R1");
        mkC("R2", "R", "H:4:11", "H:4:21", 2000.0, 0.0, "R2");
        mkC("R3", "R", "H:9:1", "H:9:11", 500.0, 0.0, "R3");
        mkC("R4", "R", "H:9:11", "H:9:21", 1000.0, 0.0, "R4");
        mkC("RG", "R", "H:4:11", "H:9:11", 10000.0, 0.0, "RG");
        mkW("W1", "PSU_POS", "H:0:1", 0);
        mkW("W2", "PSU_POS", "H:5:1", 0);
        mkW("W3", "PSU_NEG", "H:0:21", 1);
        mkW("W4", "PSU_NEG", "H:5:21", 1);
        st.dmm.mode = "DCV"; st.dmm.probeR = "H:4:11"; st.dmm.probeB = "H:9:11";
        st.scope.probe1 = "1x"; st.scope.tip1 = "H:4:11"; st.scope.gnd1 = "H:0:21";
    } else if (presetId == 3) {
        // Rectificador media onda (IMG_0082/IMG_0088): Hantek 10 Vpp 100 Hz seno, D1 1N4148, RL 1 kOhm
        st.psu.on = false;
        st.gen.on = true; st.gen.wave = "sine"; st.gen.freq = 100.0; st.gen.vpp = 10.0; st.gen.offset = 0.0;
        mkC("D1", "D", "H:4:1", "H:4:6", 0.0, 0.0, "D");
        mkC("RL", "R", "H:4:6", "H:4:11", 1000.0, 1.0, "RL");
        mkW("W1", "GEN_OUT", "H:0:1", 0);
        mkW("W2", "GEN_GND", "H:0:11", 1);
        st.scope.probe1 = "1x"; st.scope.tip1 = "H:0:1"; st.scope.gnd1 = "H:0:11";
        st.scope.ch2On = true; st.scope.probe2 = "1x"; st.scope.tip2 = "H:4:6"; st.scope.gnd2 = "H:4:11";
        st.scope.vdiv1 = 5.0; st.scope.vdiv2 = 2.0; st.scope.sdiv = 0.002;
        st.dmm.mode = "ACV"; st.dmm.probeR = "H:4:6"; st.dmm.probeB = "H:4:11";
    } else {
        // Cortocircuito / sobrecarga CC: 10 V, limite 100 mA, carga 10 Ohm
        st.psu.on = true; st.psu.voltage = 10.0; st.psu.ilimit = 0.1; st.gen.on = false;
        mkC("RL", "R", "H:4:1", "H:4:11", 10.0, 0.0, "RL");
        mkW("W1", "PSU_POS", "H:0:1", 0);
        mkW("W2", "PSU_NEG", "H:0:11", 1);
        st.dmm.mode = "DCV"; st.dmm.probeR = "H:4:1"; st.dmm.probeB = "H:4:11";
        st.scope.probe1 = "1x"; st.scope.tip1 = "H:4:1"; st.scope.gnd1 = "H:4:11";
        st.scope.vdiv1 = 1.0; st.scope.sdiv = 0.001;
    }
    return st;
}

LabBenchOutput solveBench(const LabBenchState& st) {
    LabBenchOutput out;
    UnionFind uf;
    for (const auto& w : st.wires) uf.unite(rawNetOfEndpoint(w.a), rawNetOfEndpoint(w.b));
    std::map<std::string, std::string> canonOf;
    auto reg = [&](const std::string& ep) {
        if (ep.empty()) return;
        std::string r = rawNetOfEndpoint(ep);
        canonOf[r] = uf.find(r);
    };
    for (const auto& w : st.wires) { reg(w.a); reg(w.b); }
    for (const auto& c : st.comps) { reg(c.a); reg(c.b); }
    for (const auto* ep : {&st.scope.tip1, &st.scope.gnd1, &st.scope.tip2, &st.scope.gnd2, &st.dmm.probeR, &st.dmm.probeB})
        reg(*ep);
    for (const char* t : {"PSU_POS", "PSU_NEG", "GEN_OUT", "GEN_GND", "DMM_HI", "DMM_LO"}) reg(t);

    bool psuNegWired = false, genGndWired = false;
    for (const auto& w : st.wires) {
        if (w.a == "PSU_NEG" || w.b == "PSU_NEG") { psuNegWired = true; out.psuConnected = true; }
        if (w.a == "PSU_POS" || w.b == "PSU_POS") out.psuConnected = true;
        if (w.a == "GEN_GND" || w.b == "GEN_GND") genGndWired = true;
    }
    std::string refCanon = "0";
    if (psuNegWired) refCanon = canonOf["PSU_NEG"];
    else if (genGndWired) refCanon = canonOf["GEN_GND"];

    auto CN = [&](const std::string& ep) -> std::string {
        std::string raw = rawNetOfEndpoint(ep);
        auto it = canonOf.find(raw);
        std::string c = it == canonOf.end() ? uf.find(raw) : it->second;
        return c == refCanon ? std::string("0") : c;
    };

    std::vector<Element> els;
    if (st.psu.on) {
        Element vs; vs.id = "PSU_V"; vs.kind = Element::Kind::VSource;
        vs.a = "PSU_INT"; vs.b = CN("PSU_NEG");
        vs.source.type = SourceDesc::Type::Dc; vs.source.value = st.psu.voltage; vs.ilimit = st.psu.ilimit;
        els.push_back(vs);
        Element rs; rs.id = "PSU_RS"; rs.kind = Element::Kind::Resistor;
        rs.a = "PSU_INT"; rs.b = CN("PSU_POS"); rs.R = 0.05;
        els.push_back(rs);
    }
    if (st.gen.on) {
        Element g; g.id = "GEN_V"; g.kind = Element::Kind::VSource;
        g.a = "GEN_INT"; g.b = CN("GEN_GND");
        g.source.type = parseWaveType(st.gen.wave);
        g.source.freq = st.gen.freq;
        g.source.vpp = st.gen.vpp * (st.gen.load50 ? 2.0 : 1.0);
        g.source.offset = st.gen.offset * (st.gen.load50 ? 2.0 : 1.0);
        g.source.phaseDeg = st.gen.phaseDeg;
        g.source.duty = st.gen.duty;
        els.push_back(g);
        Element rg; rg.id = "GEN_RS"; rg.kind = Element::Kind::Resistor;
        rg.a = "GEN_INT"; rg.b = CN("GEN_OUT"); rg.R = 50.0;
        els.push_back(rg);
    }

    bool anyDiode = false;
    for (const auto& c : st.comps) {
        std::string na = CN(c.a), nb = CN(c.b);
        double val = c.actual > 0.0 ? c.actual : c.nominal;
        if (c.kind == "R") {
            Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = std::max(1e-3, val);
            els.push_back(e);
        } else if (c.kind == "POT") {
            double p = std::max(0.01, std::min(0.99, c.potPos));
            std::string mid = c.id + "_WIPER";
            Element r1; r1.id = c.id + "_A"; r1.kind = Element::Kind::Resistor; r1.a = na; r1.b = mid; r1.R = val * p;
            Element r2; r2.id = c.id + "_B"; r2.kind = Element::Kind::Resistor; r2.a = mid; r2.b = nb; r2.R = val * (1.0 - p);
            els.push_back(r1); els.push_back(r2);
        } else if (c.kind == "C") {
            std::string mid = c.id + "_ESR";
            Element es; es.id = mid + "_r"; es.kind = Element::Kind::Resistor; es.a = na; es.b = mid; es.R = c.esr;
            Element e; e.id = c.id; e.kind = Element::Kind::Capacitor; e.a = mid; e.b = nb; e.C = val;
            els.push_back(es); els.push_back(e);
        } else if (c.kind == "L") {
            Element e; e.id = c.id; e.kind = Element::Kind::Inductor; e.a = na; e.b = nb; e.L = val;
            els.push_back(e);
        } else if (c.kind == "D") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Diode; e.a = na; e.b = nb;
            els.push_back(e);
        }
    }
    for (const auto& w : st.wires) {
        Element e; e.id = w.id; e.kind = Element::Kind::Resistor;
        e.a = CN(w.a); e.b = CN(w.b); e.R = 0.2 * 0.053 + 0.005;
        els.push_back(e);
    }

    auto addScopeProbe = [&](const char* pid, const std::string& tip, const std::string& gnd, const std::string& mode) {
        if (mode == "off" || tip.empty() || gnd.empty()) return;
        std::string nt = CN(tip), ng = CN(gnd);
        if (nt == ng) return;
        const bool is10x = (mode == "10x");
        Element r; r.id = std::string(pid) + "_R"; r.kind = Element::Kind::Resistor; r.a = nt; r.b = ng;
        r.R = is10x ? 10.0e6 : 1.0e6;
        Element c; c.id = std::string(pid) + "_C"; c.kind = Element::Kind::Capacitor; c.a = nt; c.b = ng;
        c.C = (is10x ? 10.0 : 16.0) * 1e-12; // 1 MOhm || 16 pF oficial punta 1x GDS-1202B
        els.push_back(r); els.push_back(c);
    };
    addScopeProbe("SC1", st.scope.tip1, st.scope.gnd1, st.scope.probe1);
    if (st.scope.ch2On) addScopeProbe("SC2", st.scope.tip2, st.scope.gnd2, st.scope.probe2);

    // DMM GDM-8341 dentro del circuito (con impedancia o shunt real del rango)
    DmmMode dm = parseDmmMode(st.dmm.mode);
    if (!st.dmm.probeR.empty() && !st.dmm.probeB.empty()) {
        std::string nr = CN(st.dmm.probeR), nb = CN(st.dmm.probeB);
        if (nr != nb) {
            out.dmmConnected = true;
            if (dm == DmmMode::DCV || dm == DmmMode::ACV || dm == DmmMode::FREQ) {
                Element e; e.id = "DMM_RIN"; e.kind = Element::Kind::Resistor; e.a = nr; e.b = nb;
                e.R = st.dmm.manualFullScale > 0.0 ? dmmInputOhms(st.dmm.manualFullScale) : 10.0e6;
                els.push_back(e);
            } else if (dm == DmmMode::OHM || dm == DmmMode::CONT || dm == DmmMode::DIODE) {
                Element e; e.id = "DMM_ITEST"; e.kind = Element::Kind::ISource; e.a = nb; e.b = nr; e.I = 0.001;
                els.push_back(e);
            } else if (dm == DmmMode::DCI || dm == DmmMode::ACI) {
                Element e; e.id = "DMM_BURDEN"; e.kind = Element::Kind::Resistor; e.a = nr; e.b = nb;
                e.R = dmmShuntOhms(st.dmm.manualFullScale > 0.0 ? st.dmm.manualFullScale : 0.05);
                els.push_back(e);
            }
        }
    }

    out.dc = solveDC(els);
    std::set<std::string> watch;
    watch.insert("0");
    for (const auto& c : st.comps) { watch.insert(CN(c.a)); watch.insert(CN(c.b)); }
    for (const auto* ep : {&st.scope.tip1, &st.scope.gnd1, &st.scope.tip2, &st.scope.gnd2, &st.dmm.probeR, &st.dmm.probeB})
        if (!ep->empty()) watch.insert(CN(*ep));

    double tEnd = std::max(60e-6, std::min(10.0, 10.0 * st.scope.sdiv));
    if (st.gen.on && st.gen.freq > 0 && st.presetId == 1) tEnd = 4.0 / st.gen.freq;
    int steps = anyDiode ? 480 : 600;
    out.tr = solveTransient(els, tEnd, steps, std::vector<std::string>(watch.begin(), watch.end()));
    out.dt = out.tr.dt;
    out.ok = out.dc.ok;

    // PSU readouts
    out.psuCC = std::find(out.dc.limited.begin(), out.dc.limited.end(), "PSU_V") != out.dc.limited.end();
    if (st.psu.on) {
        out.psuVout = std::fabs(out.dc.V(CN("PSU_POS")) - out.dc.V(CN("PSU_NEG")));
        out.psuIout = std::fabs(out.dc.currents.count("PSU_V") ? out.dc.currents.at("PSU_V") : 0.0);
    }

    // Scope CH1 / CH2
    auto buildScopeTrace = [&](const std::string& tip, const std::string& gnd, const std::string& probe,
                               int screenAttn, double vdiv, int coupling, ScopeAcqResult& acq, double& dcOut) {
        if (probe == "off" || tip.empty() || gnd.empty()) {
            dcOut = (st.presetId == 0 && &acq == &out.ch1Acq) ? out.dc.V(CN("H:4:6")) : 0.0;
            std::vector<double> flat(200, 0.0);
            ScopeAcqConfig cfg; cfg.voltsPerDiv = vdiv; cfg.coupling = static_cast<ScopeCoupling>(coupling);
            acq = acquireScopeChannel(flat, out.dt > 0 ? out.dt : 1e-6, cfg);
            return;
        }
        std::string nt = CN(tip), ng = CN(gnd);
        dcOut = out.dc.V(nt) - out.dc.V(ng);
        auto itA = out.tr.traces.find(nt), itB = out.tr.traces.find(ng);
        std::vector<double> raw;
        if (itA != out.tr.traces.end()) {
            raw.resize(itA->second.size());
            for (size_t i = 0; i < raw.size(); ++i) {
                double vb = (ng == "0" || itB == out.tr.traces.end()) ? 0.0 : itB->second[i];
                raw[i] = itA->second[i] - vb;
            }
        }
        double physAttn = (probe == "10x") ? 10.0 : 1.0;
        ScopeAcqConfig cfg;
        cfg.voltsPerDiv = vdiv;
        cfg.coupling = static_cast<ScopeCoupling>(coupling);
        cfg.bwLimit20MHz = st.scope.bwLimit;
        cfg.probeScale = double(screenAttn) / physAttn;
        cfg.noiseSigmaDiv = 0.012;
        acq = acquireScopeChannel(raw, out.dt, cfg);
    };
    buildScopeTrace(st.scope.tip1, st.scope.gnd1, st.scope.probe1, st.scope.screenAttn1,
                    st.scope.vdiv1, st.scope.coupling1, out.ch1Acq, out.ch1Dc);
    if (st.scope.ch2On) {
        buildScopeTrace(st.scope.tip2, st.scope.gnd2, st.scope.probe2, st.scope.screenAttn2,
                        st.scope.vdiv2, st.scope.coupling2, out.ch2Acq, out.ch2Dc);
    }
    if (st.scope.fftOn && !out.ch1Acq.samples.empty()) out.ch1Fft = computeFFT(out.ch1Acq.samples, out.dt);

    // DMM GDM-8341 reading
    if (out.dmmConnected) {
        std::string nr = CN(st.dmm.probeR), nb = CN(st.dmm.probeB);
        double vdc = out.dc.V(nr) - out.dc.V(nb);
        out.dmmRawV = vdc;
        std::vector<double> diff;
        auto itA = out.tr.traces.find(nr), itB = out.tr.traces.find(nb);
        if (itA != out.tr.traces.end()) {
            size_t skip = itA->second.size() / 100;
            for (size_t i = skip; i < itA->second.size(); ++i) {
                double vb = (nb == "0" || itB == out.tr.traces.end()) ? 0.0 : itB->second[i];
                diff.push_back(itA->second[i] - vb);
            }
        }
        TraceStats ts = diff.size() >= 4 ? analyzeTrace(diff, out.dt) : TraceStats{};
        if (dm == DmmMode::DCV) {
            out.dmmMain = measureDmm(vdc - (st.dmm.rel ? st.dmm.relRef : 0.0), DmmMode::DCV, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(ts.rmsAc, DmmMode::ACV, 0.0);
        } else if (dm == DmmMode::ACV) {
            out.dmmMain = measureDmm(ts.rmsAc, DmmMode::ACV, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(vdc, DmmMode::DCV, 0.0);
        } else if (dm == DmmMode::OHM || dm == DmmMode::CONT) {
            out.dmmMain = measureDmm(vdc / 0.001, dm, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(vdc, DmmMode::DCV, 0.0);
        } else if (dm == DmmMode::DIODE) {
            out.dmmMain = measureDmm(vdc, DmmMode::DIODE, 5.0);
        } else if (dm == DmmMode::DCI) {
            double i = out.dc.currents.count("DMM_BURDEN") ? out.dc.currents.at("DMM_BURDEN") : 0.0;
            out.dmmMain = measureDmm(i, DmmMode::DCI, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(ts.rmsAc / dmmShuntOhms(out.dmmMain.fullScale), DmmMode::ACI, 0.0);
        } else if (dm == DmmMode::ACI) {
            double sh = dmmShuntOhms(st.dmm.manualFullScale > 0.0 ? st.dmm.manualFullScale : 0.05);
            out.dmmMain = measureDmm(ts.rmsAc / sh, DmmMode::ACI, st.dmm.manualFullScale);
        } else if (dm == DmmMode::FREQ) {
            out.dmmMain = measureDmm(ts.freq, DmmMode::FREQ, 0.0);
            out.dmmSub = measureDmm(ts.vpp, DmmMode::ACV, 0.0);
        } else if (dm == DmmMode::CAP) {
            double cVal = -1.0;
            for (const auto& c : st.comps)
                if (c.kind == "C" && ((CN(c.a) == nr && CN(c.b) == nb) || (CN(c.a) == nb && CN(c.b) == nr)))
                    cVal = c.actual > 0 ? c.actual : c.nominal;
            out.dmmMain = measureDmm(cVal, DmmMode::CAP, 0.0);
        }
    } else {
        out.dmmMain.formatted = "----";
        out.dmmMain.unit = (dm == DmmMode::DCI || dm == DmmMode::ACI) ? "mA" : (dm == DmmMode::OHM ? "Ω" : "V");
        out.dmmMain.rangeLabel = "AUTO";
    }

    // Gen preview (240 puntos, 2 periodos)
    Element genEl; genEl.id = "GEN"; genEl.kind = Element::Kind::VSource;
    genEl.source.type = parseWaveType(st.gen.wave);
    genEl.source.freq = st.gen.freq; genEl.source.vpp = st.gen.vpp;
    genEl.source.offset = st.gen.offset; genEl.source.phaseDeg = st.gen.phaseDeg; genEl.source.duty = st.gen.duty;
    const double span = st.gen.freq > 0.0 ? 2.0 / st.gen.freq : 1.0;
    out.genPreview.resize(240);
    for (int i = 0; i < 240; ++i)
        out.genPreview[i] = st.gen.on ? sourceValue(genEl, span * i / 239.0) : 0.0;

    // Divisor telemetry
    const BenchComp *r1c = nullptr, *r2c = nullptr;
    for (const auto& c : st.comps) {
        if (c.tag == "R1") r1c = &c;
        if (c.tag == "R2") r2c = &c;
    }
    if (r1c && r2c && st.presetId == 0) {
        out.hasDivisor = true;
        double r1 = r1c->actual > 0 ? r1c->actual : r1c->nominal;
        double r2 = r2c->actual > 0 ? r2c->actual : r2c->nominal;
        out.divNoLoadV = st.psu.voltage * r2 / (r1 + r2);
        double vMeas = std::fabs(out.dc.V(CN(r2c->a)) - out.dc.V(CN(r2c->b)));
        out.divLoadErrPct = out.divNoLoadV > 0.0 ? (out.divNoLoadV - vMeas) / out.divNoLoadV * 100.0 : 0.0;
    }

    // Diagnósticos térmicos y net volts
    for (int r = 0; r < 63; ++r) {
        for (int side = 0; side < 2; ++side) {
            std::string raw = "S" + std::to_string(r) + (side ? "R" : "L");
            auto it = canonOf.find(raw);
            if (it != canonOf.end()) {
                std::string cn = it->second == refCanon ? "0" : it->second;
                out.netVolts[raw] = (out.tr.ok ? out.tr.final : out.dc).V(cn);
            }
        }
    }
    for (const auto& c : st.comps) {
        CompDiag d; d.id = c.id;
        double va = out.dc.V(CN(c.a)), vb = out.dc.V(CN(c.b));
        d.voltageV = va - vb;
        if (c.kind == "POT") {
            double ia = out.dc.currents.count(c.id + "_A") ? out.dc.currents.at(c.id + "_A") : 0.0;
            d.currentA = ia;
        } else {
            d.currentA = out.dc.currents.count(c.id) ? out.dc.currents.at(c.id) : 0.0;
        }
        double rated = c.kind == "D" ? 0.2 : (c.kind == "C" ? 1e6 : 0.25);
        d.thermal = computeThermal(d.voltageV, d.currentA, rated);
        if (c.kind == "C" && d.voltageV < -0.1) {
            d.reverseCap = true;
            out.warnings.push_back(c.id + ": polaridad inversa (" + fmtNum(d.voltageV, 2) + " V)");
        }
        if (d.thermal.damaged) out.warnings.push_back(c.id + ": sobrecarga (" + fmtNum(d.thermal.powerW, 3) + " W, Tj=" + fmtNum(d.thermal.tempC, 0) + " C)");
        else if (d.thermal.hot) out.warnings.push_back(c.id + ": calentamiento (" + fmtNum(d.thermal.tempC, 0) + " C)");
        out.compDiags.push_back(d);
    }
    if (st.psu.on && out.psuCC)
        out.warnings.push_back(out.psuVout < 0.5 ? "Cortocircuito: fuente en CC (Vout~0 V)" : "Fuente limitando corriente (CC)");
    return out;
}

std::string benchOutputToJson(const LabBenchState& st, const LabBenchOutput& out) {
    std::ostringstream os;
    auto writeArr = [&](const std::vector<double>& v, int maxN) {
        os << "[";
        if (!v.empty()) {
            int take = std::min<int>(static_cast<int>(v.size()), maxN);
            for (int i = 0; i < take; ++i) {
                size_t idx = take == 1 ? 0 : static_cast<size_t>(double(i) / (take - 1) * (v.size() - 1));
                os << (i ? "," : "") << fmtNum(v[idx], 4);
            }
        }
        os << "]";
    };
    os << "{\n";
    os << "  \"ok\": " << (out.ok ? "true" : "false") << ",\n";
    os << "  \"preset_id\": " << st.presetId << ",\n";
    os << "  \"op_mode\": " << st.opMode << ",\n";
    os << "  \"loaded\": " << (st.scope.probe1 != "off" ? "true" : "false") << ",\n";
    os << "  \"probe_mode\": " << jsonEscape(st.scope.probe1) << ",\n";
    os << "  \"v_mid_dc\": " << fmtNum(out.ch1Dc, 6) << ",\n";
    os << "  \"v_ideal_no_load\": " << fmtNum(out.hasDivisor ? out.divNoLoadV : 5.0, 6) << ",\n";
    os << "  \"loading_error_pct\": " << fmtNum(out.divLoadErrPct, 4) << ",\n";
    os << "  \"dt\": " << out.dt << ",\n";
    os << "  \"trace\": "; writeArr(out.ch1Acq.samples, 200); os << ",\n";
    os << "  \"scope\": {\n";
    os << "    \"run\": " << (st.scope.run ? "true" : "false") << ",\n";
    os << "    \"ch1_on\": " << (st.scope.ch1On ? "true" : "false") << ",\n";
    os << "    \"ch2_on\": " << (st.scope.ch2On ? "true" : "false") << ",\n";
    os << "    \"probe1\": " << jsonEscape(st.scope.probe1) << ",\n";
    os << "    \"probe2\": " << jsonEscape(st.scope.probe2) << ",\n";
    os << "    \"screen_attn1\": " << st.scope.screenAttn1 << ",\n";
    os << "    \"screen_attn2\": " << st.scope.screenAttn2 << ",\n";
    os << "    \"vdiv1\": " << st.scope.vdiv1 << ",\n";
    os << "    \"vdiv2\": " << st.scope.vdiv2 << ",\n";
    os << "    \"sdiv\": " << st.scope.sdiv << ",\n";
    os << "    \"coupling1\": " << st.scope.coupling1 << ",\n";
    os << "    \"bw_limit\": " << (st.scope.bwLimit ? "true" : "false") << ",\n";
    os << "    \"measure_menu\": " << (st.scope.measureMenu ? "true" : "false") << ",\n";
    os << "    \"fft_on\": " << (st.scope.fftOn ? "true" : "false") << ",\n";
    os << "    \"ch1_dc\": " << fmtNum(out.ch1Dc, 6) << ",\n";
    os << "    \"ch2_dc\": " << fmtNum(out.ch2Dc, 6) << ",\n";
    os << "    \"ch1_vpp\": " << fmtNum(out.ch1Acq.stats.vpp, 4) << ",\n";
    os << "    \"ch1_vmax\": " << fmtNum(out.ch1Acq.stats.vmax, 4) << ",\n";
    os << "    \"ch1_vmin\": " << fmtNum(out.ch1Acq.stats.vmin, 4) << ",\n";
    os << "    \"ch1_mean\": " << fmtNum(out.ch1Acq.stats.mean, 4) << ",\n";
    os << "    \"ch1_rms\": " << fmtNum(out.ch1Acq.stats.rms, 4) << ",\n";
    os << "    \"ch1_freq\": " << fmtNum(out.ch1Acq.stats.freq, 3) << ",\n";
    os << "    \"ch2_vpp\": " << fmtNum(out.ch2Acq.stats.vpp, 4) << ",\n";
    os << "    \"ch2_rms\": " << fmtNum(out.ch2Acq.stats.rms, 4) << ",\n";
    os << "    \"ch1_trace\": "; writeArr(out.ch1Acq.samples, 200); os << ",\n";
    os << "    \"ch2_trace\": "; writeArr(out.ch2Acq.samples, 200); os << "\n";
    os << "  },\n";
    os << "  \"dmm\": {\n";
    os << "    \"connected\": " << (out.dmmConnected ? "true" : "false") << ",\n";
    os << "    \"mode\": " << jsonEscape(st.dmm.mode) << ",\n";
    os << "    \"hold\": " << (st.dmm.hold ? "true" : "false") << ",\n";
    os << "    \"rel\": " << (st.dmm.rel ? "true" : "false") << ",\n";
    os << "    \"formatted\": " << jsonEscape(out.dmmMain.formatted) << ",\n";
    os << "    \"unit\": " << jsonEscape(out.dmmMain.unit) << ",\n";
    os << "    \"range\": " << jsonEscape(out.dmmMain.rangeLabel) << ",\n";
    os << "    \"overload\": " << (out.dmmMain.overload ? "true" : "false") << ",\n";
    os << "    \"value\": " << fmtNum(out.dmmMain.value, 6) << ",\n";
    os << "    \"shunt_ohms\": " << fmtNum(out.dmmMain.shuntOhms, 4) << ",\n";
    os << "    \"input_ohms\": " << fmtNum(out.dmmMain.inputOhms, 1) << ",\n";
    os << "    \"sub_formatted\": " << jsonEscape(out.dmmSub.formatted) << ",\n";
    os << "    \"sub_unit\": " << jsonEscape(out.dmmSub.unit) << "\n";
    os << "  },\n";
    os << "  \"psu\": {\n";
    os << "    \"provisional\": true,\n";
    os << "    \"on\": " << (st.psu.on ? "true" : "false") << ",\n";
    os << "    \"connected\": " << (out.psuConnected ? "true" : "false") << ",\n";
    os << "    \"cc_mode\": " << (out.psuCC ? "true" : "false") << ",\n";
    os << "    \"set_v\": " << fmtNum(st.psu.voltage, 3) << ",\n";
    os << "    \"set_ilim\": " << fmtNum(st.psu.ilimit, 4) << ",\n";
    os << "    \"vout\": " << fmtNum(out.psuVout, 4) << ",\n";
    os << "    \"iout\": " << fmtNum(out.psuIout, 5) << "\n";
    os << "  },\n";
    os << "  \"gen\": {\n";
    os << "    \"on\": " << (st.gen.on ? "true" : "false") << ",\n";
    os << "    \"wave\": " << jsonEscape(st.gen.wave) << ",\n";
    os << "    \"freq\": " << fmtNum(st.gen.freq, 3) << ",\n";
    os << "    \"vpp\": " << fmtNum(st.gen.vpp, 3) << ",\n";
    os << "    \"offset\": " << fmtNum(st.gen.offset, 3) << ",\n";
    os << "    \"phase\": " << fmtNum(st.gen.phaseDeg, 2) << ",\n";
    os << "    \"duty\": " << fmtNum(st.gen.duty, 3) << ",\n";
    os << "    \"load50\": " << (st.gen.load50 ? "true" : "false") << ",\n";
    os << "    \"trace\": "; writeArr(out.genPreview, 240); os << "\n";
    os << "  },\n";
    os << "  \"diagnostics\": [\n";
    for (size_t i = 0; i < out.compDiags.size(); ++i) {
        const auto& d = out.compDiags[i];
        os << "    {\"id\": " << jsonEscape(d.id) << ", \"v\": " << fmtNum(d.voltageV, 4)
           << ", \"i\": " << fmtNum(d.currentA, 6) << ", \"power_w\": " << fmtNum(d.thermal.powerW, 5)
           << ", \"temp_c\": " << fmtNum(d.thermal.tempC, 1)
           << ", \"hot\": " << (d.thermal.hot ? "true" : "false")
           << ", \"damaged\": " << (d.thermal.damaged ? "true" : "false") << "}"
           << (i + 1 < out.compDiags.size() ? "," : "") << "\n";
    }
    os << "  ],\n";
    os << "  \"warnings\": [";
    for (size_t i = 0; i < out.warnings.size(); ++i)
        os << (i ? ", " : "") << jsonEscape(out.warnings[i]);
    os << "]\n}\n";
    return os.str();
}

std::string benchStateToJson(const LabBenchState& st) {
    std::ostringstream os;
    os << std::setprecision(15);
    os << "{\n";
    os << "  \"preset_id\": " << st.presetId << ",\n";
    os << "  \"op_mode\": " << st.opMode << ",\n";
    os << "  \"psu\": {\"on\": " << (st.psu.on ? "true" : "false") << ", \"voltage\": " << st.psu.voltage << ", \"ilimit\": " << st.psu.ilimit << "},\n";
    os << "  \"gen\": {\"on\": " << (st.gen.on ? "true" : "false") << ", \"wave\": " << jsonEscape(st.gen.wave)
       << ", \"freq\": " << st.gen.freq << ", \"vpp\": " << st.gen.vpp << ", \"offset\": " << st.gen.offset
       << ", \"phase\": " << st.gen.phaseDeg << ", \"duty\": " << st.gen.duty << ", \"load50\": " << (st.gen.load50 ? "true" : "false") << "},\n";
    os << "  \"scope\": {\"run\": " << (st.scope.run ? "true" : "false") << ", \"ch1_on\": " << (st.scope.ch1On ? "true" : "false")
       << ", \"ch2_on\": " << (st.scope.ch2On ? "true" : "false") << ", \"probe1\": " << jsonEscape(st.scope.probe1)
       << ", \"probe2\": " << jsonEscape(st.scope.probe2) << ", \"screen_attn1\": " << st.scope.screenAttn1
       << ", \"screen_attn2\": " << st.scope.screenAttn2 << ", \"vdiv1\": " << st.scope.vdiv1
       << ", \"vdiv2\": " << st.scope.vdiv2 << ", \"sdiv\": " << st.scope.sdiv
       << ", \"trig\": " << st.scope.trigLevel << ", \"coupling1\": " << st.scope.coupling1
       << ", \"bw_limit\": " << (st.scope.bwLimit ? "true" : "false") << ", \"measure_menu\": " << (st.scope.measureMenu ? "true" : "false")
       << ", \"fft_on\": " << (st.scope.fftOn ? "true" : "false")
       << ", \"tip1\": " << jsonEscape(st.scope.tip1) << ", \"gnd1\": " << jsonEscape(st.scope.gnd1)
       << ", \"tip2\": " << jsonEscape(st.scope.tip2) << ", \"gnd2\": " << jsonEscape(st.scope.gnd2) << "},\n";
    os << "  \"dmm\": {\"mode\": " << jsonEscape(st.dmm.mode) << ", \"manual_fs\": " << st.dmm.manualFullScale
       << ", \"hold\": " << (st.dmm.hold ? "true" : "false") << ", \"rel\": " << (st.dmm.rel ? "true" : "false")
       << ", \"probe_r\": " << jsonEscape(st.dmm.probeR) << ", \"probe_b\": " << jsonEscape(st.dmm.probeB) << "},\n";
    os << "  \"comps\": [\n";
    for (size_t i = 0; i < st.comps.size(); ++i) {
        const auto& c = st.comps[i];
        os << "    {\"id\": " << jsonEscape(c.id) << ", \"kind\": " << jsonEscape(c.kind)
           << ", \"a\": " << jsonEscape(c.a) << ", \"b\": " << jsonEscape(c.b)
           << ", \"nominal\": " << c.nominal << ", \"tol_pct\": " << c.tolPct
           << ", \"actual\": " << c.actual << ", \"esr\": " << c.esr
           << ", \"pot_pos\": " << c.potPos << ", \"tag\": " << jsonEscape(c.tag) << "}"
           << (i + 1 < st.comps.size() ? "," : "") << "\n";
    }
    os << "  ],\n";
    os << "  \"wires\": [\n";
    for (size_t i = 0; i < st.wires.size(); ++i) {
        const auto& w = st.wires[i];
        os << "    {\"id\": " << jsonEscape(w.id) << ", \"a\": " << jsonEscape(w.a)
           << ", \"b\": " << jsonEscape(w.b) << ", \"color\": " << w.color << "}"
           << (i + 1 < st.wires.size() ? "," : "") << "\n";
    }
    os << "  ]\n}\n";
    return os.str();
}

bool loadBenchStateFromJson(const std::string& jsonText, LabBenchState& outState, std::string& err) {
    JParser p{jsonText, 0};
    JVal root;
    if (!p.parse(root) || root.type != JVal::Obj) { err = "JSON invalido"; return false; }
    int pid = static_cast<int>(root.getNum("preset_id", 0));
    outState = makePresetBench(pid);
    outState.opMode = static_cast<int>(root.getNum("op_mode", outState.opMode));
    if (auto* psu = root.get("psu")) {
        outState.psu.on = psu->getBool("on", outState.psu.on);
        outState.psu.voltage = psu->getNum("voltage", outState.psu.voltage);
        outState.psu.ilimit = psu->getNum("ilimit", outState.psu.ilimit);
    }
    if (auto* gen = root.get("gen")) {
        outState.gen.on = gen->getBool("on", outState.gen.on);
        outState.gen.wave = gen->getStr("wave", outState.gen.wave);
        outState.gen.freq = gen->getNum("freq", outState.gen.freq);
        outState.gen.vpp = gen->getNum("vpp", outState.gen.vpp);
        outState.gen.offset = gen->getNum("offset", outState.gen.offset);
        outState.gen.phaseDeg = gen->getNum("phase", outState.gen.phaseDeg);
        outState.gen.duty = gen->getNum("duty", outState.gen.duty);
        outState.gen.load50 = gen->getBool("load50", outState.gen.load50);
    }
    if (auto* sc = root.get("scope")) {
        outState.scope.run = sc->getBool("run", outState.scope.run);
        outState.scope.ch1On = sc->getBool("ch1_on", outState.scope.ch1On);
        outState.scope.ch2On = sc->getBool("ch2_on", outState.scope.ch2On);
        outState.scope.probe1 = sc->getStr("probe1", outState.scope.probe1);
        outState.scope.probe2 = sc->getStr("probe2", outState.scope.probe2);
        outState.scope.screenAttn1 = static_cast<int>(sc->getNum("screen_attn1", outState.scope.screenAttn1));
        outState.scope.screenAttn2 = static_cast<int>(sc->getNum("screen_attn2", outState.scope.screenAttn2));
        outState.scope.vdiv1 = sc->getNum("vdiv1", outState.scope.vdiv1);
        outState.scope.vdiv2 = sc->getNum("vdiv2", outState.scope.vdiv2);
        outState.scope.sdiv = sc->getNum("sdiv", outState.scope.sdiv);
        outState.scope.trigLevel = sc->getNum("trig", outState.scope.trigLevel);
        outState.scope.coupling1 = static_cast<int>(sc->getNum("coupling1", outState.scope.coupling1));
        outState.scope.bwLimit = sc->getBool("bw_limit", outState.scope.bwLimit);
        outState.scope.measureMenu = sc->getBool("measure_menu", outState.scope.measureMenu);
        outState.scope.fftOn = sc->getBool("fft_on", outState.scope.fftOn);
        outState.scope.tip1 = sc->getStr("tip1", outState.scope.tip1);
        outState.scope.gnd1 = sc->getStr("gnd1", outState.scope.gnd1);
        outState.scope.tip2 = sc->getStr("tip2", outState.scope.tip2);
        outState.scope.gnd2 = sc->getStr("gnd2", outState.scope.gnd2);
    }
    if (auto* dm = root.get("dmm")) {
        outState.dmm.mode = dm->getStr("mode", outState.dmm.mode);
        outState.dmm.manualFullScale = dm->getNum("manual_fs", outState.dmm.manualFullScale);
        outState.dmm.hold = dm->getBool("hold", outState.dmm.hold);
        outState.dmm.rel = dm->getBool("rel", outState.dmm.rel);
        outState.dmm.probeR = dm->getStr("probe_r", outState.dmm.probeR);
        outState.dmm.probeB = dm->getStr("probe_b", outState.dmm.probeB);
    }
    if (auto* cs = root.get("comps"); cs && cs->type == JVal::Arr) {
        outState.comps.clear();
        for (const auto& item : cs->arr) {
            BenchComp c;
            c.id = item.getStr("id", "R1"); c.kind = item.getStr("kind", "R");
            c.a = item.getStr("a"); c.b = item.getStr("b");
            c.nominal = item.getNum("nominal", 1000.0);
            c.tolPct = item.getNum("tol_pct", 0.0);
            c.actual = item.getNum("actual", c.nominal);
            c.esr = item.getNum("esr", 0.2);
            c.potPos = item.getNum("pot_pos", 0.5);
            c.tag = item.getStr("tag");
            outState.comps.push_back(c);
        }
    }
    if (auto* ws = root.get("wires"); ws && ws->type == JVal::Arr) {
        outState.wires.clear();
        for (const auto& item : ws->arr) {
            BenchWire w;
            w.id = item.getStr("id", "W1");
            w.a = item.getStr("a"); w.b = item.getStr("b");
            w.color = static_cast<int>(item.getNum("color", 0));
            outState.wires.push_back(w);
        }
    }
    return true;
}

} // namespace lab
