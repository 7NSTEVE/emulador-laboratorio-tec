#include "lab_circuit.h"
#include "ngspice_backend.h"
#include "spice_netlist.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>
#include <iomanip>
#include <set>
#include <sstream>
#include <utility>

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
    if (m == "FREQ" || m == "PERIOD" || m == "Frecuencia") return DmmMode::FREQ;
    if (m == "DBM" || m == "dBm") return DmmMode::DBM;
    if (m == "DCACV" || m == "DC+AC") return DmmMode::DCACV;
    return DmmMode::DCV;
}

SourceDesc::Type parseWaveType(const std::string& w) {
    if (w == "square") return SourceDesc::Type::Square;
    if (w == "pulse") return SourceDesc::Type::Pulse;
    if (w == "dc") return SourceDesc::Type::Dc;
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
            // Second strip has independent clips. Keep first-strip net IDs.
            return (col < 10 ? "S" : "B2S") + std::to_string(row) + (col % 10 < 5 ? "L" : "R");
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
    // Bench convention: both BNC shields share the grounded return.
    if (key == "GEN2_GND") return "GEN_GND";
    if (key == "PSU_POS") return "PSU_CH1_POS";
    if (key == "PSU_NEG") return "PSU_CH1_NEG";
    return key;
}

std::string endpointLabel(const std::string& key) {
    if (key.rfind("H:", 0) == 0) {
        auto p = splitColon(key);
        if (p.size() >= 3) {
            int col = std::atoi(p[1].c_str());
            int row = std::atoi(p[2].c_str()) + 1;
            return (col < 10 ? "" : "II:") + std::string(1, static_cast<char>('a' + std::clamp(col,0,19) % 10)) + std::to_string(row);
        }
    }
    if (key.rfind("RAIL:", 0) == 0) {
        auto p = splitColon(key);
        if (p.size() >= 3) {
            static const char* nm[] = {"I:superior +", "I:superior -", "I:inferior -", "II:inferior -", "I:inferior +", "II:superior +", "II:superior -", "II:inferior +"};
            int idx = std::clamp(std::atoi(p[1].c_str()),0,7);
            return std::string(nm[idx]) + " r" + std::to_string(std::atoi(p[2].c_str()) + 1);
        }
    }
    // Bench convention: both BNC shields share the grounded return.
    if (key == "GEN2_GND") return "GEN_GND";
    if (key == "PSU_POS") return "PSU_CH1_POS";
    if (key == "PSU_NEG") return "PSU_CH1_NEG";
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
        st.scope.vdiv1 = 1.0; st.scope.vdiv2 = 2.0; st.scope.sdiv = 0.5;
        st.scope.trigLevel = 2.0; st.scope.trigSource = 2;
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
    } else if (presetId == 10) {
        // TEC Lab 8, figure 1 only. Same frequency and topology, reduced amplitude.
        st.psu.on = false;
        st.gen.freq = 1.e4; st.gen.vpp = 4.;
        mkC("Rm","R","H:4:18","H:4:26",1.e3,0.);
        mkC("C1","C","H:2:26","H:2:34",1.e-8,0.);
        mkW("W1","GEN_OUT","H:0:18",0);
        mkW("W2","GEN_GND","H:0:34",1);
        auto& s=st.scope;
        s.ch2On=true;
        s.tip1="H:2:18"; s.gnd1="H:1:34";
        s.tip2="H:0:26"; s.gnd2="H:4:34";
        s.probe1=s.probe2="1x";
        s.vdiv1=s.vdiv2=s.mathVdiv=1.; s.sdiv=20.e-6;
        s.highResAcq=true; s.mathMode=1;
    } else if (presetId == 11) {
        // Generic beta-model NTC in a loaded divider, DCV on the sensor.
        st.gen.on=false;
        st.psu.voltage=5.; st.psu.ilimit=.05; st.psu.ch2On=false;
        mkC("R1","R","H:4:18","H:4:26",1.e4,0.);
        mkC("RT1","NTC","H:2:26","H:2:34",1.e4,0.);
        mkW("W1","PSU_POS","H:0:18",0);
        mkW("W2","PSU_NEG","H:0:34",1);
        st.dmm.probeR="H:0:26"; st.dmm.probeB="H:4:34";
    } else if (presetId >= 6 && presetId <= 9) {
        // Fictional 5 V classroom fixture, not a procedure for real hardware.
        st.psu.voltage=5.; st.psu.ilimit=presetId==7 ? .8 : .1;
        st.gen.on=st.gen2.on=false;
        st.scope.probe1="off"; st.scope.ch2On=false;
        mkW("W1","PSU_POS","H:0:24",0);
        mkW("W2","PSU_NEG","H:0:40",1);
        st.dmm.probeR="H:2:32"; st.dmm.probeB="H:2:40";
        if (presetId == 6) {
            mkC("R1","R","H:4:24","H:4:32",330.,0.);
            st.dmm.lowJack=true; st.dmm.mode="DCI";
        } else if (presetId == 7) {
            // Prepare a mismatch: no current path until a physical port is selected.
            mkC("RL","R","H:4:24","H:4:40",1000.,0.);
            st.dmm.probeR="H:2:24"; st.dmm.mode="DCI";
        } else if (presetId==8) {
            mkC("R1","R","H:4:24","H:3:32",330.,0.);
            mkC("LED1","LED","H:4:32","H:4:40",1.90,0.);
            mkC("CP1","CP","H:8:25","H:8:38",100e-6,0.);
            mkW("W3","H:1:24","H:5:25",2);
            mkW("W4","H:1:40","H:5:38",4);
        } else {
            // Additive RGB assembly: three electrically independent junctions.
            mkC("R1","R","H:4:24","H:4:30",330.,0.);
            mkC("R2","R","H:3:24","H:3:32",330.,0.);
            mkC("R3","R","H:2:24","H:2:34",330.,0.);
            mkC("LED_R","LED","H:1:30","H:1:40",1.90,0.,"RGB");
            st.comps.back().ledHex="#F33A32";
            mkC("LED_G","LED","H:1:32","H:1:40",2.35,0.,"RGB");
            st.comps.back().ledHex="#1ED868";
            mkC("LED_B","LED","H:1:34","H:1:40",3.05,0.,"RGB");
            st.comps.back().ledHex="#3778F5";
        }
    } else if (presetId == 5) {
        // Two independent 50-ohm generators. Test loads on separate strips.
        st.psu.on = false;
        st.gen.on = true; st.gen.freq = 1000; st.gen.vpp = 4;
        st.gen2.on = true; st.gen2.freq = 500; st.gen2.vpp = 2; st.gen2.phaseDeg = 90;
        mkC("R1","R","H:4:8","H:4:18",50.,0.,"CH1");
        mkC("R2","R","H:14:27","H:14:37",50.,0.,"CH2");
        mkW("W1","GEN_OUT","H:0:8",2);
        mkW("W2","GEN_GND","H:0:18",1);
        mkW("W3","GEN2_OUT","H:10:27",3);
        mkW("W4","GEN2_GND","H:10:37",1);
        st.scope.ch2On = true; st.scope.probe1 = st.scope.probe2 = "1x";
        st.dmm.mode="ACV"; st.dmm.probeR="H:1:8"; st.dmm.probeB="H:1:18";
        st.scope.tip1 = "H:3:8"; st.scope.gnd1 = "H:3:18";
        st.scope.tip2 = "H:13:27"; st.scope.gnd2 = "H:13:37";
        st.scope.vdiv1 = st.scope.vdiv2 = .5; st.scope.sdiv = .0005;
        st.scope.offset1Div = 1.5; st.scope.offset2Div = -1.5;
    } else if (presetId == 12) {
        // Fase 1: Mesa vacía / Protoboard completamente libre (montaje desde cero)
        st.psu.on = false; st.psu.voltage = 5.0; st.psu.ilimit = 0.5;
        st.gen.on = false; st.gen.wave = "sine"; st.gen.freq = 1000.0; st.gen.vpp = 5.0; st.gen.offset = 0.0;
        st.gen2.on = false;
        st.dmm.mode = "DCV"; st.dmm.probeR.clear(); st.dmm.probeB.clear();
        st.scope.probe1 = "off"; st.scope.probe2 = "off"; st.scope.ch2On = false;
        st.scope.tip1.clear(); st.scope.gnd1.clear(); st.scope.tip2.clear(); st.scope.gnd2.clear();
        st.scope.vdiv1 = 2.0; st.scope.sdiv = 0.001;
    } else if (presetId == 13) {
        // Fase 2: RC Paso 5 V (R = 1 kOhm, C = 100 uF, tau = 0.1 s, 5*tau = 0.5 s)
        st.psu.on = true; st.psu.voltage = 5.0; st.psu.ilimit = 0.5;
        st.gen.on = false; st.gen2.on = false;
        mkC("R1", "R", "H:4:1", "H:4:6", 1000.0, 0.0, "R1");
        mkC("C1", "C", "H:4:6", "H:4:11", 100e-6, 0.0, "C1");
        st.comps.back().esr = 0.05;
        mkW("W1", "PSU_POS", "H:0:1", 0);
        mkW("W2", "PSU_NEG", "H:0:11", 1);
        st.dmm.mode = "DCV"; st.dmm.probeR = "H:4:6"; st.dmm.probeB = "H:4:11";
        st.scope.probe1 = "10x"; st.scope.screenAttn1 = 10; st.scope.tip1 = "H:4:6"; st.scope.gnd1 = "H:4:11";
        st.scope.ch2On = true; st.scope.probe2 = "10x"; st.scope.screenAttn2 = 10; st.scope.tip2 = "H:0:1"; st.scope.gnd2 = "H:4:11";
        st.scope.vdiv1 = 2.0; st.scope.vdiv2 = 2.0; st.scope.sdiv = 0.05; st.scope.trigLevel = 1.0;
    } else if (presetId == 14) {
        // TEC EL-2110 Lab 8 completo: Rm = 1 kOhm, C = 10 nF, f = 10 kHz, 10 Vpp, Math CH1-CH2
        st.psu.on = false;
        st.gen.on = true; st.gen.wave = "sine"; st.gen.freq = 10000.0; st.gen.vpp = 10.0; st.gen.offset = 0.0;
        st.gen2.on = false;
        mkC("Rm", "R", "H:4:1", "H:4:6", 1000.0, 0.0, "Rm");
        mkC("C1", "C", "H:4:6", "H:4:11", 10e-9, 0.0, "C1");
        st.comps.back().esr = 0.05;
        mkW("W1", "GEN_OUT", "H:0:1", 0);
        mkW("W2", "GEN_GND", "H:0:11", 1);
        st.dmm.mode = "ACV"; st.dmm.probeR = "H:4:6"; st.dmm.probeB = "H:4:11";
        st.scope.probe1 = "10x"; st.scope.screenAttn1 = 10; st.scope.tip1 = "H:0:1"; st.scope.gnd1 = "H:0:11";
        st.scope.ch2On = true; st.scope.probe2 = "10x"; st.scope.screenAttn2 = 10; st.scope.tip2 = "H:4:6"; st.scope.gnd2 = "H:0:11";
        st.scope.vdiv1 = 2.0; st.scope.vdiv2 = 2.0; st.scope.sdiv = 20e-6;
        st.scope.trigLevel = 0.0; st.scope.trigSource = 1;
        st.scope.mathMode = 1; st.scope.earthIsolated = false;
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

double ntcResistance(double r25, double celsius) {
    // Murata, NTC Basic Characteristics: temperatures in K. These parameter
    // values specify a fictitious component, not a commercial part or curve.
    const double tempK=std::clamp(celsius,-20.,80.) + 273.15;
    return r25*std::exp(3950.*(1./tempK - 1./298.15));
}

double ldrResistance(double rAt10Lux, double lux) {
    // Curva típica fotorresistencia CdS (GL5528): R(E) = R10 * (10 / E)^gamma, gamma ~ 0.7
    const double rBase = rAt10Lux > 10.0 ? rAt10Lux : 10000.0;
    const double eLux = std::clamp(lux, 0.1, 100000.0);
    return std::clamp(rBase * std::pow(10.0 / eLux, 0.7), 50.0, 2.0e6);
}

namespace {
// Estimate the period from the acquisition itself, not a setpoint. A 20%
// Schmitt band rejects ADC chatter near the midpoint. Only stable periods count.
double measuredPeriod(const std::vector<double>& y) {
    if (y.size()<32) return 0.;
    auto bounds=std::minmax_element(y.begin(),y.end());
    const double span=*bounds.second-*bounds.first;
    const double mid=(*bounds.second+*bounds.first)*.5;
    bool rise=false,fall=false;
    std::vector<double> intervals;
    double up=-1.,down=-1.;
    for (size_t i=1;i<y.size();++i) {
        if (y[i-1]<mid-.1*span) rise=true;
        if (y[i-1]>mid+.1*span) fall=true;
        const bool rising=rise && y[i-1]<mid && y[i]>=mid;
        const bool falling=fall && y[i-1]>mid && y[i]<=mid;
        if (!rising && !falling) continue;
        const double t=i-1+(mid-y[i-1])/(y[i]-y[i-1]);
        double& prev=rising?up:down;
        if (prev>=0.) intervals.push_back(t-prev);
        prev=t;
        if (rising) rise=false;
        else fall=false;
    }
    if (intervals.empty()) return 0.;
    double period=0.;
    for(double d:intervals) period+=d;
    period/=intervals.size();
    if (period<16) return 0.;
    for (double d:intervals) if (std::abs(d-period)>.04*period) return 0.;
    return period;
}

// Fit sine + cosine + DC via the two centred normal equations. Reject weak,
// clipped, non-sinusoidal or unrelated channels rather than printing 0 degrees.
bool sinePhase(const ScopeAcqResult& ch, double period, double& phase) {
    const auto& y=ch.samples;
    if (ch.clipped || ch.aliased || period<16.) return false;
    const double omega=6.283185307179586/period;
    double a=0.,b=0.,aa=0.,ab=0.,bb=0.,s=0.,ss=0.,as=0.,bs=0.;
    for (size_t i=0;i<y.size();++i) {
        const double u=std::cos(omega*i),v=std::sin(omega*i);
        a+=u; b+=v; aa+=u*u; ab+=u*v; bb+=v*v;
        s+=y[i]; ss+=y[i]*y[i]; as+=u*y[i]; bs+=v*y[i];
    }
    const double inv=1./y.size();
    aa-=a*a*inv; ab-=a*b*inv; bb-=b*b*inv;
    as-=a*s*inv; bs-=b*s*inv; ss-=s*s*inv;
    const double det=aa*bb-ab*ab;
    if (det<=1.e-12 || ss<=1.e-12) return false;
    const double u=(bb*as-ab*bs)/det, v=(aa*bs-ab*as)/det;
    if (u*as+v*bs<.985*ss) return false;
    phase=std::atan2(u,v);
    return true;
}
}

void evaluateScopeMath(const ScopeState& sc, LabBenchOutput& out) {
    out.mathSamples.clear(); out.mathStats={}; out.ch1Fft={};
    out.xyPoints.clear();
    out.phaseValid=false; out.phase21Deg=0.;
    if (sc.fftOn && out.ch1Connected && !out.ch1Acq.samples.empty())
        out.ch1Fft=computeFFT(out.ch1Acq.samples,out.dt);
    if (!sc.ch1On || !sc.ch2On || !out.ch1Connected || !out.ch2Connected ||
        out.ch1Acq.samples.size()!=out.ch2Acq.samples.size()) return;
    if (sc.xyMode) {
        const size_t n = out.ch1Acq.samples.size();
        out.xyPoints.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            out.xyPoints.emplace_back(out.ch1Acq.samples[i], out.ch2Acq.samples[i]);
        }
    }
    double p1=0., p2=0.;
    const double period=measuredPeriod(out.ch1Acq.samples);
    if (out.ch1Acq.stats.vpp>.15*sc.vdiv1 && out.ch2Acq.stats.vpp>.15*sc.vdiv2 &&
        sinePhase(out.ch1Acq,period,p1) && sinePhase(out.ch2Acq,period,p2)) {
        out.phase21Deg=std::remainder((p2-p1)*57.29577951308232,360.);
        out.phaseValid=true;
        // At exactly two cycles the record can contain only one rising edge.
        // Stable falling edges carry the same timing information.
        out.ch1Acq.stats.period=period*out.ch1Acq.dt;
        out.ch1Acq.stats.freq=1./out.ch1Acq.stats.period;
    }
    if (sc.fftOn || !sc.mathMode) return;
    const auto& a=(sc.mathA==1?out.ch1Acq:out.ch2Acq).samples;
    const auto& b=(sc.mathB==1?out.ch1Acq:out.ch2Acq).samples;
    out.mathSamples.resize(a.size());
    for (size_t i=0;i<a.size();++i) {
        if (sc.mathMode == 1) out.mathSamples[i] = a[i] - b[i];
        else if (sc.mathMode == 2) out.mathSamples[i] = a[i] + b[i];
        else out.mathSamples[i] = a[i] * b[i];
    }
    out.mathStats=analyzeTrace(out.mathSamples,out.dt);
    out.mathAcq.samples = out.mathSamples;
    out.mathAcq.stats = out.mathStats;
    out.mathAcq.dt = out.dt;
    out.mathAcq.recordLength = out.mathSamples.size();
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
    for (const auto& c : st.comps) { reg(c.a); reg(c.b); reg(c.c); reg(c.d); reg(c.e); }
    for (const auto& [pinKey, _] : st.externalPinVoltages) reg(pinKey);
    for (const auto* ep : {&st.scope.tip1, &st.scope.gnd1, &st.scope.tip2, &st.scope.gnd2, &st.dmm.probeR, &st.dmm.probeB})
        reg(*ep);
    for (const char* t : {"PSU_CH1_POS", "PSU_CH1_NEG", "PSU_CH2_POS", "PSU_CH2_NEG", "PSU_GND",
                          "GEN_OUT", "GEN2_OUT", "GEN_GND", "DMM_HI", "DMM_LO", "ARD:GND"}) reg(t);

    bool psuCh1NegWired = false, psuCh2NegWired = false, genGndWired = false, ardGndWired = false;
    for (const auto& w : st.wires) {
        std::string wa = rawNetOfEndpoint(w.a), wb = rawNetOfEndpoint(w.b);
        if (wa == "PSU_CH1_NEG" || wb == "PSU_CH1_NEG") { psuCh1NegWired = true; out.psuCh1Connected = true; }
        if (wa == "PSU_CH1_POS" || wb == "PSU_CH1_POS") out.psuCh1Connected = true;
        if (wa == "PSU_CH2_NEG" || wb == "PSU_CH2_NEG") { psuCh2NegWired = true; out.psuCh2Connected = true; }
        if (wa == "PSU_CH2_POS" || wb == "PSU_CH2_POS") out.psuCh2Connected = true;
        if (wa == "GEN_GND" || wb == "GEN_GND") genGndWired = true;
        if (wa == "ARD:GND" || wb == "ARD:GND") ardGndWired = true;
    }
    out.psuConnected = out.psuCh1Connected || out.psuCh2Connected;
    std::string refCanon = "0";
    if (st.psu.mode == 1 && psuCh2NegWired) refCanon = canonOf["PSU_CH2_NEG"];
    else if (psuCh1NegWired) refCanon = canonOf["PSU_CH1_NEG"];
    else if (psuCh2NegWired) refCanon = canonOf["PSU_CH2_NEG"];
    else if (genGndWired) refCanon = canonOf["GEN_GND"];
    else if (ardGndWired) refCanon = canonOf["ARD:GND"];

    auto CN = [&](const std::string& ep) -> std::string {
        std::string raw = rawNetOfEndpoint(ep);
        auto it = canonOf.find(raw);
        std::string c = it == canonOf.end() ? uf.find(raw) : it->second;
        return c == refCanon ? std::string("0") : c;
    };

    std::vector<Element> els;
    const double v1Set = std::max(0.0, std::min(32.0, st.psu.voltage));
    const double i1Set = PsuState::limitA(st.psu.ilimit);
    const double v2Set = (st.psu.mode == 0) ? std::max(0.0, std::min(32.0, st.psu.ch2Voltage)) : v1Set;
    const double i2Set = (st.psu.mode != 2) ? PsuState::limitA(st.psu.ch2Ilimit) : i1Set;

    if (st.psu.on && st.psu.ch1On) {
        Element vs; vs.id = "PSU_CH1_V"; vs.kind = Element::Kind::VSource;
        vs.a = "PSU_CH1_INT"; vs.b = CN("PSU_CH1_NEG");
        vs.source.type = SourceDesc::Type::Dc; vs.source.value = v1Set; vs.source.rippleVrms = st.psu.rippleVrms; vs.ilimit = i1Set;
        els.push_back(vs);
        Element rs; rs.id = "PSU_CH1_RS"; rs.kind = Element::Kind::Resistor;
        rs.a = "PSU_CH1_INT"; rs.b = CN("PSU_CH1_POS"); rs.R = 0.05;
        els.push_back(rs);
    }
    if (st.psu.on && st.psu.ch2On) {
        Element vs; vs.id = "PSU_CH2_V"; vs.kind = Element::Kind::VSource;
        vs.a = "PSU_CH2_INT"; vs.b = CN("PSU_CH2_NEG");
        vs.source.type = SourceDesc::Type::Dc; vs.source.value = v2Set; vs.source.rippleVrms = st.psu.rippleVrms; vs.ilimit = i2Set;
        els.push_back(vs);
        Element rs; rs.id = "PSU_CH2_RS"; rs.kind = Element::Kind::Resistor;
        rs.a = "PSU_CH2_INT"; rs.b = CN("PSU_CH2_POS"); rs.R = 0.05;
        els.push_back(rs);
    }
    if (st.psu.on && st.psu.ch1On && st.psu.ch2On) {
        if (st.psu.mode == 1) { // Series tracking relay: CH1- tied to CH2+ (1 mOhm contact)
            std::string c1n = CN("PSU_CH1_NEG"), c2p = CN("PSU_CH2_POS");
            if (c1n != c2p) {
                Element rel; rel.id = "PSU_RELAY_SER"; rel.kind = Element::Kind::Resistor;
                rel.a = c1n; rel.b = c2p; rel.R = 1e-3;
                els.push_back(rel);
            }
        } else if (st.psu.mode == 2) { // Parallel tracking relays: CH1+||CH2+ and CH1-||CH2-
            std::string c1p = CN("PSU_CH1_POS"), c2p = CN("PSU_CH2_POS");
            if (c1p != c2p) {
                Element rp; rp.id = "PSU_RELAY_PAR_P"; rp.kind = Element::Kind::Resistor;
                rp.a = c1p; rp.b = c2p; rp.R = 1e-3;
                els.push_back(rp);
            }
            std::string c1n = CN("PSU_CH1_NEG"), c2n = CN("PSU_CH2_NEG");
            if (c1n != c2n) {
                Element rn; rn.id = "PSU_RELAY_PAR_N"; rn.kind = Element::Kind::Resistor;
                rn.a = c1n; rn.b = c2n; rn.R = 1e-3;
                els.push_back(rn);
            }
        }
    }
    auto stampGenerator = [&](const GenState& cfg, const std::string& id) {
        if (!st.genPower || !cfg.on) return;
        Element g; g.id = id + "_V"; g.kind = Element::Kind::VSource;
        g.a = id + "_INT"; g.b = CN("GEN_GND");
        const double scale = cfg.load50 ? 2.0 : 1.0;
        g.source.type = parseWaveType(cfg.wave); g.source.freq = cfg.freq;
        g.source.value = cfg.offset * scale;
        g.source.vpp = cfg.vpp * scale; g.source.offset = cfg.offset * scale;
        g.source.phaseDeg = cfg.phaseDeg; g.source.duty = cfg.duty;
        els.push_back(g);
        Element rg; rg.id = id + "_RS"; rg.kind = Element::Kind::Resistor;
        rg.a = g.a; rg.b = CN(id + "_OUT"); rg.R = 50.0;
        els.push_back(rg);
    };
    stampGenerator(st.gen, "GEN");
    stampGenerator(st.gen2, "GEN2");

    // Acoplamiento eléctrico directo de pines de Arduino Uno virtual (Thevenin Vth + Rth)
    for (const auto& [pinKey, vTh] : st.externalPinVoltages) {
        if (pinKey == "ARD:GND") continue;
        const std::string nPin = CN(pinKey);
        const std::string nRef = ardGndWired ? CN("ARD:GND") : std::string("0");
        if (nPin == nRef) continue;
        double rTh = 1e7;
        auto itR = st.externalPinResistances.find(pinKey);
        if (itR != st.externalPinResistances.end()) rTh = std::max(0.1, itR->second);
        const std::string sid = spiceSanitizeId(pinKey);
        Element vs; vs.id = "EXTV_" + sid; vs.kind = Element::Kind::VSource;
        vs.a = "EXTI_" + sid; vs.b = nRef;
        vs.source.type = SourceDesc::Type::Dc; vs.source.value = vTh;
        Element rs; rs.id = "EXTR_" + sid; rs.kind = Element::Kind::Resistor;
        rs.a = vs.a; rs.b = nPin; rs.R = rTh;
        els.push_back(vs); els.push_back(rs);
    }

    bool anyDiode = false;
    for (const auto& c : st.comps) {
        const bool discA = c.pinADisconnected || c.lifted == "a";
        const bool discB = c.pinBDisconnected || c.lifted == "b";
        if (discA || discB || !c.failure.empty()) {
            if (discA || discB) {
                out.warnings.push_back("Componente " + c.id + ": patilla desconectada (circuito abierto en rama)");
            }
            continue;
        }
        std::string na = CN(c.a), nb = CN(c.b);
        double val = c.actual > 0.0 ? c.actual : c.nominal;
        if (c.kind == "R" || c.kind == "NTC" || c.kind == "LDR") {
            if (c.kind == "NTC") val = ntcResistance(val, st.sensorC);
            else if (c.kind == "LDR") val = ldrResistance(val, st.lightLux);
            Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = std::max(1e-3, val);
            els.push_back(e);
        } else if (c.kind == "FUSE") {
            Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = 0.05;
            els.push_back(e);
        } else if (c.kind == "SW") {
            const bool closed = (c.param2 >= 0.5);
            Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = closed ? 0.05 : 1e9;
            els.push_back(e);
        } else if (c.kind == "POT") {
            double p = std::max(0.01, std::min(0.99, c.potPos));
            std::string mid = c.c.empty() ? (c.id + "_WIPER") : CN(c.c);
            Element r1; r1.id = c.id + "_A"; r1.kind = Element::Kind::Resistor; r1.a = na; r1.b = mid; r1.R = std::max(1e-3, val * p);
            Element r2; r2.id = c.id + "_B"; r2.kind = Element::Kind::Resistor; r2.a = mid; r2.b = nb; r2.R = std::max(1e-3, val * (1.0 - p));
            els.push_back(r1); els.push_back(r2);
        } else if (c.kind == "C" || c.kind == "CP") {
            std::string mid = c.id + "_ESR";
            Element es; es.id = mid + "_r"; es.kind = Element::Kind::Resistor; es.a = na; es.b = mid; es.R = c.esr;
            Element e; e.id = c.id; e.kind = Element::Kind::Capacitor; e.a = mid; e.b = nb; e.C = val;
            els.push_back(es); els.push_back(e);
        } else if (c.kind == "L") {
            Element e; e.id = c.id; e.kind = Element::Kind::Inductor; e.a = na; e.b = nb; e.L = val;
            els.push_back(e);
        } else if (c.kind == "LED") {
            anyDiode = true;
            // Illustrative diode curve normalized at 10 mA; color is not a datasheet.
            Element e; e.id=c.id; e.kind=Element::Kind::Diode; e.a=na;
            e.b=c.id+"_LED_K"; e.n=3.;
            e.Is=.01/std::expm1(std::clamp(c.nominal,1.5,3.6)/(e.n*kVt));
            Element lead; lead.id=c.id+"_RS"; lead.kind=Element::Kind::Resistor;
            lead.a=e.b; lead.b=nb; lead.R=8.;
            els.push_back(e); els.push_back(lead);
        } else if (c.kind == "D") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Diode; e.a = na; e.b = nb;
            e.subtype = c.subtype;
            if (c.subtype == "1N4004" || c.subtype == "1N4001G") {
                e.Is = 1.41e-8;
                e.n = 1.98;
            }
            els.push_back(e);
        } else if (c.kind == "ZENER") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Zener; e.a = na; e.b = nb;
            e.Vz = c.param2 > 0.5 ? c.param2 : (c.nominal > 0.5 ? c.nominal : 5.1);
            e.subtype = c.subtype.empty() ? "1N4733A" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "BJT_NPN" || c.kind == "BJT_PNP") {
            anyDiode = true;
            Element e; e.id = c.id;
            e.kind = (c.kind == "BJT_NPN") ? Element::Kind::BjtNpn : Element::Kind::BjtPnp;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.Is = 1e-14;
            e.betaF = c.param2 > 1.0 ? c.param2 : (c.nominal > 1.0 ? c.nominal : 150.0);
            e.subtype = c.subtype.empty() ? (c.kind == "BJT_NPN" ? "2N2222" : "2N3906") : c.subtype;
            els.push_back(e);
        } else if (c.kind == "NMOS") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Nmos;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.vth = c.param2 > 0.1 ? c.param2 : (c.nominal > 0.1 ? c.nominal : 2.0);
            e.kp = 0.2; e.lambda = 0.02;
            e.subtype = c.subtype.empty() ? "2N7000" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "OPAMP") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::OpAmp;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.gain = c.param2 > 10.0 ? c.param2 : 1e5;
            e.subtype = c.subtype.empty() ? "LM741" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "NE555") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Ne555;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.subtype = "NE555";
            els.push_back(e);
        } else if (c.kind == "GATE") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::LogicGate;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.subtype = c.subtype.empty() ? "AND" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "LM3914") {
            // Carga de entrada de pin 5 (SIG -> GND 10 MOhm) y corriente de reposo V+ -> GND
            Element rin; rin.id = c.id + "_SIG"; rin.kind = Element::Kind::Resistor; rin.a = na; rin.b = nb; rin.R = 10e6;
            els.push_back(rin);
            if (!c.d.empty()) {
                Element rsup; rsup.id = c.id + "_SUP"; rsup.kind = Element::Kind::Resistor;
                rsup.a = CN(c.d); rsup.b = nb; rsup.R = 1500.0;
                els.push_back(rsup);
            }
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
        const bool isBnc = (mode == "bnc");
        Element r; r.id = std::string(pid) + "_R"; r.kind = Element::Kind::Resistor; r.a = nt; r.b = ng;
        r.R = is10x ? 10.0e6 : 1.0e6;
        Element c; c.id = std::string(pid) + "_C"; c.kind = Element::Kind::Capacitor; c.a = nt; c.b = ng;
        // Entrada desnuda BNC GDS-1202B = 1 MOhm || 14 pF; sonda pasiva 1x con cable ~46 pF; sonda 10x ~10 pF
        c.C = (is10x ? 10.0 : (isBnc ? 14.0 : 46.0)) * 1e-12;
        els.push_back(r); els.push_back(c);
    };
    addScopeProbe("SC1", st.scope.tip1, st.scope.gnd1, st.scope.probe1);
    // Hiding a trace is not physically unplugging a BNC or opening a clip.
    addScopeProbe("SC2", st.scope.tip2, st.scope.gnd2, st.scope.probe2);

    // Two scope ground clips share a return, not two isolated inputs.
    // The small link resistance models the virtual clip pair, not a safety rating.
    const auto& sc=st.scope;
    auto ground = [&](const char* id,const std::string& lhs,const std::string& rhs) {
        if (lhs.empty() || rhs.empty() || CN(lhs)==CN(rhs)) return;
        Element link; link.id=id; link.kind=Element::Kind::Resistor;
        link.a=CN(lhs); link.b=CN(rhs); link.R=.10;
        els.push_back(link); out.sharedGround=true;
        out.warnings.push_back("Retornos comunes: las pinzas unen nodos distintos");
    };
    if (!sc.earthIsolated && sc.probe1!="off" && sc.probe2!="off")
        ground("SCOPE_GROUND_LINK",sc.gnd1,sc.gnd2);
    if (!sc.earthIsolated && genGndWired) {
        if (sc.probe1!="off" && !sc.gnd1.empty()) ground("GEN_SCOPE_RETURN",sc.gnd1,"GEN_GND");
        else if (sc.probe2!="off") ground("GEN_SCOPE_RETURN",sc.gnd2,"GEN_GND");
    }

    // DMM GDM-8341 dentro del circuito (con impedancia o shunt real del rango)
    DmmMode dm = parseDmmMode(st.dmm.mode);
    const bool wantsI = dm==DmmMode::DCI || dm==DmmMode::ACI;
    // GDM-834X p.153: fixed test current in continuity/diode, not all Ω ranges.
    const double testCurrent = (dm==DmmMode::CONT || dm==DmmMode::DIODE) ? .00083 : .001;
    const bool bothLeads = !st.dmm.probeR.empty() && !st.dmm.probeB.empty();
    out.jackMismatch = bothLeads && (wantsI != st.dmm.lowJack);
    const double shunt = dmmShuntOhms(st.dmm.manualFullScale>0 && st.dmm.manualFullScale<=.5 && wantsI
                                        ? st.dmm.manualFullScale : .05);
    if (st.dmm.fuseOpen) out.warnings.push_back("Fusible virtual de mA abierto");
    if (out.jackMismatch) out.warnings.push_back("Función y borne no coinciden: revise las puntas");
    if (st.dmm.probeR.empty()!=st.dmm.probeB.empty()) out.warnings.push_back("Falta una punta del multímetro");
    if (bothLeads) {
        std::string nr = CN(st.dmm.probeR), nb = CN(st.dmm.probeB);
        if (nr != nb) {
            out.dmmConnected = !out.jackMismatch && !(st.dmm.lowJack && st.dmm.fuseOpen);
            if (st.dmm.lowJack) {
                if (!st.dmm.fuseOpen) {
                    Element e; e.id="DMM_BURDEN"; e.kind=Element::Kind::Resistor;
                    e.a=nr; e.b=nb; e.R=shunt; els.push_back(e);
                    if (st.psu.on && ((nr==CN("PSU_POS") && nb==CN("PSU_NEG")) ||
                        (nb==CN("PSU_POS") && nr==CN("PSU_NEG"))))
                        out.warnings.push_back("La rama de corriente puentea la fuente en el modelo");
                }
            } else if (wantsI) {
                // A current function on the V jack must not move the red lead.
            } else if (dm == DmmMode::DCV || dm == DmmMode::ACV || dm == DmmMode::FREQ || dm == DmmMode::DBM || dm == DmmMode::DCACV) {
                Element e; e.id = "DMM_RIN"; e.kind = Element::Kind::Resistor; e.a = nr; e.b = nb;
                e.R = st.dmm.manualFullScale > 0.0 ? dmmInputOhms(st.dmm.manualFullScale) : 10.0e6;
                if (dm == DmmMode::ACV || dm == DmmMode::DBM || dm == DmmMode::DCACV) {
                    // GW Instek GDM-834X p.152: primary ACV 1 MΩ || 100 pF.
                    // Stamp once, independently of range/REL and secondary display selection.
                    e.R = 1.e6;
                    Element c; c.id="DMM_CIN"; c.kind=Element::Kind::Capacitor;
                    c.a=nr; c.b=nb; c.C=100.e-12; els.push_back(c);
                }
                els.push_back(e);
            } else if (dm == DmmMode::OHM || dm == DmmMode::CONT || dm == DmmMode::DIODE) {
                Element e; e.id = "DMM_ITEST"; e.kind = Element::Kind::ISource; e.a = nb; e.b = nr; e.I = testCurrent;
                els.push_back(e);
            }
        } else out.warnings.push_back("Puntas en el mismo nodo: diferencia nula");
    }

    std::set<std::string> watch;
    watch.insert("0");
    for (const auto& c : st.comps) {
        watch.insert(CN(c.a)); watch.insert(CN(c.b));
        if (!c.c.empty()) watch.insert(CN(c.c));
        if (!c.d.empty()) watch.insert(CN(c.d));
        if (!c.e.empty()) watch.insert(CN(c.e));
    }
    for (const auto& [pinKey, _] : st.externalPinVoltages) watch.insert(CN(pinKey));
    for (const auto* ep : {&st.scope.tip1, &st.scope.gnd1, &st.scope.tip2, &st.scope.gnd2, &st.dmm.probeR, &st.dmm.probeB})
        if (!ep->empty()) watch.insert(CN(*ep));

    const double tSpan = std::max(60e-6, std::min(10.0, 10.0 * st.scope.sdiv));
    double tSim = tSpan;
    double maxGenFrequency = 0;
    for (const GenState* gen : {&st.gen, &st.gen2}) {
        if (!st.genPower || !gen->on || gen->freq <= 0) continue;
        maxGenFrequency = std::max(maxGenFrequency, gen->freq);
        tSim = std::min(15., std::max(tSim, tSpan + 1.5 / gen->freq));
    }
    int steps=1200;
    double settling=0.;
    // A single sine through a linear RC network: reserve three cycles for the
    // startup transient and refine backward Euler. Never key this on MATH or
    // channel visibility: reading or hiding a trace must not change the load.
    const auto& gen=st.gen;
    if (!anyDiode && st.genPower && gen.on && !st.gen2.on && gen.wave=="sine" &&
        gen.freq>0. && tSpan*gen.freq>=1.5 && tSpan*gen.freq<=8. &&
        std::any_of(st.comps.begin(),st.comps.end(),[](const auto& c){return c.kind=="C";})) {
        settling=3./gen.freq;
        tSim=std::min(15.,tSim+settling);
        steps=std::clamp(static_cast<int>(std::ceil(1000.*tSim*gen.freq-1.e-8)),1200,6500);
    } else if (anyDiode && st.genPower && gen.on && gen.freq > 0.0) {
        // Rectificadores con capacitor de filtro grande (p.ej. Lab 10: 1500 uF @ 60 Hz):
        // pre-estabilización (pre-roll) para alcanzar régimen permanente antes de la ventana de captura.
        double maxC = 0.0;
        for (const auto& c : st.comps) {
            if ((c.kind == "C" || c.kind == "CP") && c.failure.empty() && c.lifted.empty()) {
                maxC = std::max(maxC, c.actual > 0.0 ? c.actual : c.nominal);
            }
        }
        if (maxC >= 100e-6) {
            settling = std::min(1.5, std::max(10.0 / gen.freq, 12.0 * 50.0 * maxC));
            tSim = std::min(15.0, tSpan + settling + 1.5 / gen.freq);
            steps = std::clamp(static_cast<int>(std::ceil(80.0 * tSim * gen.freq)), 1600, 3600);
        } else if (tSim > tSpan * 3.0) {
            steps = std::min(2400, std::max(1200, static_cast<int>(std::llround(1000.0 * (tSim / tSpan)))));
        }
    } else if (tSim > tSpan * 3.0) {
        const int maxSteps = anyDiode ? 2400 : 6000;
        steps = std::min(maxSteps, std::max(1200, static_cast<int>(std::llround(1000.0 * (tSim / tSpan)))));
    }
    const std::vector<std::string> watchVec(watch.begin(), watch.end());
    out.solverCheck.requested = st.solverBackend.empty() ? "mna" : st.solverBackend;
    out.solverCheck.active = "mna";
    const bool wantNgspice = (out.solverCheck.requested == "ngspice" || out.solverCheck.requested == "crosscheck");
    const bool wantCrosscheck = (out.solverCheck.requested == "crosscheck");
    if (wantNgspice) {
        NgspiceInfo ngi = probeNgspice();
        out.solverCheck.ngspiceAvailable = ngi.available;
        out.solverCheck.ngspiceVersion = ngi.version;
        out.solverCheck.ngspiceDllPath = ngi.dllPath;
        if (ngi.available) {
            std::string ngErr;
            Solution ngDc = solveDCNgspice(els, &ngErr);
            TransientResult ngTr = ngDc.ok ? solveTransientNgspice(els, tSim, steps, watchVec, &ngErr) : TransientResult{};
            if (ngDc.ok && ngTr.ok) {
                out.dc = std::move(ngDc);
                out.tr = std::move(ngTr);
                out.solverCheck.active = ngi.version.empty() ? "ngspice" : ngi.version;
                if (wantCrosscheck) {
                    Solution mnaDc = solveDC(els);
                    TransientResult mnaTr = solveTransient(els, tSim, steps, watchVec);
                    if (mnaDc.ok && mnaTr.ok) {
                        out.solverCheck.crosscheckRan = true;
                        std::string cmpA, cmpB;
                        const bool sc1A = (st.scope.probe1 != "off" && !st.scope.tip1.empty() && !st.scope.gnd1.empty());
                        if (sc1A) { cmpA = CN(st.scope.tip1); cmpB = CN(st.scope.gnd1); }
                        else if (!st.comps.empty()) { cmpA = CN(st.comps.front().b); cmpB = "0"; }
                        bool hasUserReactive = false;
                        for (const auto& c : st.comps) {
                            if (c.kind == "C" || c.kind == "CP" || c.kind == "L") { hasUserReactive = true; break; }
                        }
                        double maxDiff = 0.0, sumSq = 0.0, maxObs = 0.0;
                        size_t cnt = 0;
                        auto itNgA = out.tr.traces.find(cmpA), itMnA = mnaTr.traces.find(cmpA);
                        auto itNgB = out.tr.traces.find(cmpB), itMnB = mnaTr.traces.find(cmpB);
                        if (!cmpA.empty() && itNgA != out.tr.traces.end() && itMnA != mnaTr.traces.end()) {
                            size_t n = std::min(itNgA->second.size(), itMnA->second.size());
                            const size_t kBeg = hasUserReactive ? 1 : std::max<size_t>(1, n / 50);
                            for (size_t k = kBeg; k < n; ++k) {
                                double vNg = itNgA->second[k] - ((cmpB == "0" || itNgB == out.tr.traces.end()) ? 0.0 : itNgB->second[k]);
                                double vMn = itMnA->second[k] - ((cmpB == "0" || itMnB == mnaTr.traces.end()) ? 0.0 : itMnB->second[k]);
                                double d = std::fabs(vNg - vMn);
                                maxDiff = std::max(maxDiff, d);
                                sumSq += d * d;
                                maxObs = std::max({maxObs, std::fabs(vNg), std::fabs(vMn)});
                                ++cnt;
                            }
                            if (!hasUserReactive) {
                                double dcNg = out.dc.V(cmpA) - (cmpB == "0" ? 0.0 : out.dc.V(cmpB));
                                double dcMn = mnaDc.V(cmpA) - (cmpB == "0" ? 0.0 : mnaDc.V(cmpB));
                                maxDiff = std::max(maxDiff, std::fabs(dcNg - dcMn));
                                maxObs = std::max({maxObs, std::fabs(dcNg), std::fabs(dcMn)});
                            }
                        }
                        double refScale = std::max(maxObs, 1.0);
                        if (st.psu.on) refScale = std::max(refScale, std::fabs(st.psu.voltage));
                        if (st.gen.on) refScale = std::max(refScale, std::fabs(st.gen.vpp));
                        out.solverCheck.maxAbsDiffV = maxDiff;
                        out.solverCheck.rmsDiffV = cnt > 0 ? std::sqrt(sumSq / static_cast<double>(cnt)) : 0.0;
                        out.solverCheck.maxRelPct = (maxDiff / refScale) * 100.0;
                        out.solverCheck.within1Pct = (out.solverCheck.maxRelPct < 1.0);
                    }
                }
            } else {
                out.solverCheck.fallbackUsed = true;
                out.solverCheck.solverError = ngErr.empty() ? "Fallo en ngspice" : ngErr;
                out.warnings.push_back("Motor SPICE fallo (fallback a MNA): " + out.solverCheck.solverError);
                out.dc = solveDC(els);
                out.tr = solveTransient(els, tSim, steps, watchVec);
            }
        } else {
            out.solverCheck.fallbackUsed = true;
            out.solverCheck.solverError = ngi.error;
            out.warnings.push_back("ngspice no disponible (fallback a MNA): " + ngi.error);
            out.dc = solveDC(els);
            out.tr = solveTransient(els, tSim, steps, watchVec);
        }
    } else {
        out.dc = solveDC(els);
        out.tr = solveTransient(els, tSim, steps, watchVec);
    }
    out.dt = out.tr.dt;
    out.ok = out.dc.ok;
    // Retroalimentación eléctrica a pines externos (Arduino Uno)
    for (const auto& [pinKey, vTh] : st.externalPinVoltages) {
        const std::string nPin = CN(pinKey);
        const std::string nRef = ardGndWired ? CN("ARD:GND") : std::string("0");
        const double vMeas = out.dc.V(nPin) - out.dc.V(nRef);
        double rTh = 1e7;
        auto itR = st.externalPinResistances.find(pinKey);
        if (itR != st.externalPinResistances.end()) rTh = std::max(0.1, itR->second);
        out.externalPinMeasuredV[pinKey] = vMeas;
        out.externalPinMeasuredI[pinKey] = (pinKey == "ARD:GND") ? 0.0 : ((vTh - vMeas) / rTh);
    }
    if (out.dc.currents.count("DMM_BURDEN")) {
        out.shuntRms=std::abs(out.dc.currents.at("DMM_BURDEN"));
        const std::string r=CN(st.dmm.probeR), b=CN(st.dmm.probeB);
        auto x=out.tr.traces.find(r), y=out.tr.traces.find(b);
        if (out.tr.ok && x!=out.tr.traces.end() && y!=out.tr.traces.end()) {
            const auto n=std::min(x->second.size(),y->second.size());
            double ss=0.;
            for (size_t i=0;i<n;++i) {
                double current=(x->second[i]-y->second[i])/shunt;
                ss+=current*current;
            }
            if (n) out.shuntRms=std::max(out.shuntRms,std::sqrt(ss/n));
        }
    }

    // GPE-2323 readouts (CH1, CH2 y serie)
    out.psuCC = std::find(out.dc.limited.begin(), out.dc.limited.end(), "PSU_CH1_V") != out.dc.limited.end();
    out.psuCh2CC = std::find(out.dc.limited.begin(), out.dc.limited.end(), "PSU_CH2_V") != out.dc.limited.end();
    if (st.psu.on && st.psu.ch1On) {
        out.psuVout = out.dc.V(CN("PSU_CH1_POS")) - out.dc.V(CN("PSU_CH1_NEG"));
        out.psuIout = std::fabs(out.dc.currents.count("PSU_CH1_V") ? out.dc.currents.at("PSU_CH1_V") : 0.0);
    }
    if (st.psu.on && st.psu.ch2On) {
        out.psuCh2Vout = out.dc.V(CN("PSU_CH2_POS")) - out.dc.V(CN("PSU_CH2_NEG"));
        out.psuCh2Iout = std::fabs(out.dc.currents.count("PSU_CH2_V") ? out.dc.currents.at("PSU_CH2_V") : 0.0);
    }
    if (st.psu.on && st.psu.ch1On && st.psu.ch2On) {
        out.psuSeriesVout = std::fabs(out.dc.V(CN("PSU_CH1_POS")) - out.dc.V(CN("PSU_CH2_NEG")));
    }

    // Referencia teórica explícita de nodo (H01: separada estrictamente de entradas del osciloscopio)
    if (st.presetId == 0) {
        out.nodeMidLabel = "H:4:6";
        out.nodeMidVoltage = out.dc.V(CN("H:4:6")) - out.dc.V(CN("H:4:11"));
    } else if (!st.comps.empty()) {
        out.nodeMidLabel = st.comps.front().b;
        out.nodeMidVoltage = out.dc.V(CN(st.comps.front().b));
    }

    // Scope CH1 / CH2 con ventana sincronizada al trigger real
    auto extractRawDiff = [&](const std::string& tip, const std::string& gnd, const std::string& probe, bool& isConn, double& dcIn) {
        std::vector<double> raw;
        if (probe == "off" || tip.empty() || gnd.empty()) {
            isConn = false;
            dcIn = 0.0;
            return raw;
        }
        std::string nt = CN(tip), ng = CN(gnd);
        isConn = (nt != ng);
        dcIn = out.dc.V(nt) - out.dc.V(ng);
        auto itA = out.tr.traces.find(nt), itB = out.tr.traces.find(ng);
        if (itA != out.tr.traces.end()) {
            raw.resize(itA->second.size());
            for (size_t i = 0; i < raw.size(); ++i) {
                double vb = (ng == "0" || itB == out.tr.traces.end()) ? 0.0 : itB->second[i];
                raw[i] = itA->second[i] - vb;
            }
        }
        return raw;
    };

    std::vector<double> raw1 = extractRawDiff(st.scope.tip1, st.scope.gnd1, st.scope.probe1, out.ch1Connected, out.ch1InputDc);
    std::vector<double> raw2;
    if (st.scope.ch2On) {
        raw2 = extractRawDiff(st.scope.tip2, st.scope.gnd2, st.scope.probe2, out.ch2Connected, out.ch2InputDc);
    }

    const size_t totalPts = std::max(raw1.size(), raw2.size());
    const size_t winPts = (out.dt > 0.0 && totalPts > 0)
        ? std::min(totalPts, std::max<size_t>(64, static_cast<size_t>(std::llround(tSpan / out.dt))))
        : 200;

    // Buscar cruce real de trigger en el canal seleccionado
    size_t winStart = (totalPts > winPts) ? (totalPts - winPts) / 2 : 0;
    bool trigFound = false;
    {
        const bool useCh2Trig = (st.scope.trigSource == 2);
        const auto& trigRaw = useCh2Trig ? raw2 : raw1;
        const int couplingTrig = useCh2Trig ? st.scope.coupling2 : st.scope.coupling1;
        const int scrAttnTrig = useCh2Trig ? st.scope.screenAttn2 : st.scope.screenAttn1;
        const std::string& prTrig = useCh2Trig ? st.scope.probe2 : st.scope.probe1;
        const double physAttnTrig = (prTrig == "10x") ? 10.0 : 1.0;
        const double scaleTrig = double(scrAttnTrig) / physAttnTrig;

        if (!trigRaw.empty() && couplingTrig != 2 && trigRaw.size() >= winPts) {
            double meanTrig = 0.0;
            if (couplingTrig == 1) {
                for (double v : trigRaw) meanTrig += v * scaleTrig;
                meanTrig /= static_cast<double>(trigRaw.size());
            }
            const size_t halfW = winPts / 2;
            const size_t scanBeg = std::max<size_t>(1, halfW+static_cast<size_t>(std::llround(settling/out.dt)));
            const size_t scanEnd = trigRaw.size() - (winPts - halfW);
            for (size_t i = scanBeg; i <= scanEnd; ++i) {
                double vPrev = trigRaw[i - 1] * scaleTrig - (couplingTrig == 1 ? meanTrig : 0.0);
                double vCurr = trigRaw[i] * scaleTrig - (couplingTrig == 1 ? meanTrig : 0.0);
                bool hit = (st.scope.trigSlope == 0)
                    ? (vPrev < st.scope.trigLevel && vCurr >= st.scope.trigLevel)
                    : (vPrev > st.scope.trigLevel && vCurr <= st.scope.trigLevel);
                if (hit) {
                    long long shiftPts = static_cast<long long>(std::llround((st.scope.hPosDiv / 10.0) * winPts));
                    long long base = static_cast<long long>(i) - static_cast<long long>(halfW) - shiftPts;
                    long long maxStart = static_cast<long long>(std::max<size_t>(0, totalPts - winPts));
                    winStart = static_cast<size_t>(std::max<long long>(0, std::min(maxStart, base)));
                    trigFound = true;
                    out.triggerCrossed = true;
                    break;
                }
            }
        }
    }

    auto acquireWindow = [&](const std::vector<double>& rawAll, bool isConn, double dcIn,
                             const std::string& probe, int screenAttn, double vdiv, int coupling,
                             bool invert, double offsetDiv, ScopeAcqResult& acq, double& dcOut, double& dispDcOut) {
        dcOut = dcIn;
        if (!isConn || rawAll.empty()) {
            dcOut = 0.0;
            dispDcOut = 0.0;
            std::vector<double> flat(winPts, 0.0);
            ScopeAcqConfig cfg;
            cfg.voltsPerDiv = vdiv;
            cfg.coupling = static_cast<ScopeCoupling>(coupling);
            cfg.trigLevel = st.scope.trigLevel;
            cfg.trigSlope = static_cast<TrigSlope>(st.scope.trigSlope);
            cfg.trigMode = static_cast<TrigMode>(st.scope.trigMode);
            acq = acquireScopeChannel(flat, out.dt > 0.0 ? out.dt : (tSpan / winPts), cfg);
            acq.triggered = false;
            return;
        }
        std::vector<double> win(winPts, 0.0);
        for (size_t k = 0; k < winPts && (winStart + k) < rawAll.size(); ++k) {
            win[k] = rawAll[winStart + k];
        }
        const bool second=&acq==&out.ch2Acq;
        (second ? out.physical2 : out.physical1)=win;
        double physAttn = (probe == "10x") ? 10.0 : 1.0;
        double scale = double(screenAttn) / physAttn;
        dispDcOut = (coupling == 2 || coupling == 1) ? 0.0 : dcIn * scale * (invert ? -1.0 : 1.0);
        ScopeAcqConfig cfg;
        cfg.voltsPerDiv = vdiv;
        cfg.coupling = static_cast<ScopeCoupling>(coupling);
        cfg.bwLimit20MHz = st.scope.bwLimit;
        cfg.probeScale = scale;
        cfg.invert = invert;
        cfg.offsetDiv = offsetDiv;
        cfg.seed=second?2:1; // independent front ends; subtraction does not cancel identical pseudo-noise
        cfg.acqMode = (st.scope.acqMode > 0)
            ? static_cast<ScopeAcqMode>(std::clamp(st.scope.acqMode, 0, 3))
            : (st.scope.highResAcq ? ScopeAcqMode::HighRes : ScopeAcqMode::Sample);
        cfg.noiseSigmaDiv = st.scope.highResAcq ? 0.004 : 0.012;
        cfg.trigLevel = st.scope.trigLevel;
        cfg.trigSlope = static_cast<TrigSlope>(st.scope.trigSlope);
        cfg.trigMode = static_cast<TrigMode>(st.scope.trigMode);
        cfg.expectedSignalMaxFreqHz = maxGenFrequency;
        acq = acquireScopeChannel(win, out.dt, cfg);
        acq.triggered = trigFound || (rawAll.empty() ? false : acq.triggered);
    };

    acquireWindow(raw1, out.ch1Connected, out.ch1InputDc, st.scope.probe1, st.scope.screenAttn1,
                  st.scope.vdiv1, st.scope.coupling1, st.scope.invert1, st.scope.offset1Div,
                  out.ch1Acq, out.ch1Dc, out.ch1DisplayedDc);
    if (st.scope.ch2On) {
        acquireWindow(raw2, out.ch2Connected, out.ch2InputDc, st.scope.probe2, st.scope.screenAttn2,
                      st.scope.vdiv2, st.scope.coupling2, st.scope.invert2, st.scope.offset2Div,
                      out.ch2Acq, out.ch2Dc, out.ch2DisplayedDc);
    }
    evaluateScopeMath(st.scope,out);
    if (st.scope.cursorsOn) {
        out.cursorDeltaT = (st.scope.cx2Div - st.scope.cx1Div) * st.scope.sdiv;
        out.cursorFreqHz = std::fabs(out.cursorDeltaT) > 1e-12 ? 1.0 / std::fabs(out.cursorDeltaT) : 0.0;
        out.cursorDeltaV = (st.scope.cy2Div - st.scope.cy1Div) * st.scope.vdiv1;
    }
    if (out.ch1Acq.aliased) {
        out.warnings.push_back("Osciloscopio: frecuencia de señal supera límite Nyquist de f_s/2 (reduzca s/div)");
    }

    // DMM GDM-8341 reading
    if (out.dmmConnected) {
        std::string nr = CN(st.dmm.probeR), nb = CN(st.dmm.probeB);
        double vdc = out.dc.V(nr) - out.dc.V(nb);
        out.dmmRawV = vdc;
        std::vector<double> diff;
        auto itA = out.tr.traces.find(nr), itB = out.tr.traces.find(nb);
        if (itA != out.tr.traces.end()) {
            size_t settleSkip = (settling > 0.0 && out.dt > 0.0)
                ? static_cast<size_t>(std::llround(settling / out.dt))
                : 0;
            size_t skip = std::min(itA->second.size() > 8 ? itA->second.size() - 8 : 0,
                                   std::max(itA->second.size() / 100, settleSkip));
            for (size_t i = skip; i < itA->second.size(); ++i) {
                double vb = (nb == "0" || itB == out.tr.traces.end()) ? 0.0 : itB->second[i];
                diff.push_back(itA->second[i] - vb);
            }
        }
        TraceStats ts = diff.size() >= 4 ? analyzeTrace(diff, out.dt) : TraceStats{};
        // GDM-834X manual pp.50-52,57,154. Use the measured trace, never the source dial.
        // The RMS sine sensitivity table is a conservative educational validity gate;
        // no calibrated counter, current input or extrapolation beyond supported cells.
        auto counter = [&](bool period, const DmmReading& volts) {
            auto reading = measureDmm(ts.freq, DmmMode::FREQ);
            const double fs = volts.fullScale;
            const int col = ts.freq <= 100000. ? 0 : ts.freq <= 500000. ? 1 : 2;
            const int row = fs <= .5 ? 0 : fs <= 5 ? 1 : fs <= 50 ? 2 : fs <= 500 ? 3 : 4;
            constexpr double sensitivity[][3] = {{.035,.2,.5},{.25,.5,1.},{2.5,5.,5.},{25.,-1.,-1.},{50.,-1.,-1.}};
            const double minRms = sensitivity[row][col];
            reading.fullScale = fs;   // nominal input range in V, not frequency or period
            reading.rangeLabel = volts.rangeLabel;
            if (volts.overload || !(fs > 0.) || minRms < 0. || ts.rmsAc < minRms ||
                reading.formatted == "----" || ts.freq * out.dt >= .5) {
                reading.value = 0.; reading.formatted = "----"; reading.unit = period ? "ms" : "Hz";
                out.warnings.push_back("GDM: contador fuera de banda, sin ciclos válidos o sensibilidad insuficiente en ese rango V");
            } else if (period) {
                reading.value = 1. / ts.freq;
                const bool milli = reading.value >= .001;
                reading.unit = milli ? "ms" : "us";
                const double disp = reading.value * (milli ? 1e3 : 1e6);
                char buf[48];
                std::snprintf(buf, sizeof(buf), "%.*f", disp >= 100. ? 2 : disp >= 10. ? 3 : 4, disp);
                reading.formatted = buf;
            }
            return reading;
        };
        if (dm == DmmMode::DCV) {
            // En rectificadores AC no lineales, un multímetro de banco integrador mide el promedio temporal DC real (ts.mean).
            const bool rectifiedAc = anyDiode && st.genPower && (st.gen.on || st.gen2.on) && diff.size() >= 16;
            const double dcMeasured = rectifiedAc ? ts.mean : vdc;
            out.dmmRawV = dcMeasured;
            out.dmmMain = measureDmm(dcMeasured, DmmMode::DCV, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(ts.rmsAc, DmmMode::ACV, 0.0);
        } else if (dm == DmmMode::ACV) {
            out.dmmMain = measureDmm(ts.rmsAc, DmmMode::ACV, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(vdc, DmmMode::DCV, 0.0);
        } else if (dm == DmmMode::OHM || dm == DmmMode::CONT) {
            out.dmmMain = measureDmm(vdc / testCurrent, dm, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(vdc, DmmMode::DCV, 0.0);
        } else if (dm == DmmMode::DIODE) {
            out.dmmMain = measureDmm(vdc, DmmMode::DIODE, 5.0);
        } else if (dm == DmmMode::DCI) {
            double i = out.dc.currents.count("DMM_BURDEN") ? out.dc.currents.at("DMM_BURDEN") : 0.0;
            out.dmmMain = measureDmm(i, DmmMode::DCI, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(ts.rmsAc / shunt, DmmMode::ACI, 0.0);
        } else if (dm == DmmMode::ACI) {
            double sh = shunt;
            out.dmmMain = measureDmm(ts.rmsAc / sh, DmmMode::ACI, st.dmm.manualFullScale);
        } else if (dm == DmmMode::FREQ) {
            out.dmmSub = measureDmm(ts.rmsAc, DmmMode::ACV, st.dmm.manualFullScale);
            out.dmmMain = counter(st.dmm.mode == "PERIOD", out.dmmSub);
        } else if (dm == DmmMode::DBM) {
            out.dmmMain = measureDmmDbm(ts.rmsAc, st.dmm.dbmRefOhms);
            out.dmmSub = measureDmm(ts.rmsAc, DmmMode::ACV, 0.0);
        } else if (dm == DmmMode::DCACV) {
            const double trueRms = (diff.size() >= 4) ? ts.rms : std::fabs(vdc);
            out.dmmMain = measureDmm(trueRms, DmmMode::DCACV, st.dmm.manualFullScale);
            out.dmmSub = measureDmm(ts.rmsAc, DmmMode::ACV, 0.0);
        } else if (dm == DmmMode::CAP) {
            // Medición eléctrica real de capacitancia por inyección de corriente constante en red desenergizada:
            // C = I_test * (t4 - t2) / (V(t4) - V(t2)) cancelando la caída constante I_test * ESR.
            double cMeas = -1.0;
            std::vector<Element> capEls;
            for (const auto& e : els) {
                if (e.kind == Element::Kind::VSource || e.kind == Element::Kind::ISource) continue;
                if (e.id == "DMM_RIN" || e.id == "DMM_CIN" || e.id == "DMM_BURDEN" || e.id == "DMM_ITEST") continue;
                if (e.id == "PSU_CH1_RS" || e.id == "PSU_CH2_RS" || e.id == "GEN_RS" || e.id == "GEN2_RS") continue;
                capEls.push_back(e);
            }
            const double iTest = 100e-6; // 100 uA
            Element it; it.id = "DMM_CAP_I"; it.kind = Element::Kind::ISource;
            it.a = nb; it.b = nr; it.I = iTest; // inyecta +iTest hacia nr
            Element rb; rb.id = "DMM_CAP_BLEED"; rb.kind = Element::Kind::Resistor;
            rb.a = nr; rb.b = nb; rb.R = 1e8;
            capEls.push_back(it); capEls.push_back(rb);
            const double dtCap = 25e-6;
            TransientResult ctr = solveTransient(capEls, 4.0 * dtCap, 4, {nr, nb});
            if (ctr.ok && ctr.traces[nr].size() >= 5) {
                auto vAt = [&](size_t k) {
                    const double va = ctr.traces[nr][k];
                    const double vb = (nb == "0" || !ctr.traces.count(nb)) ? 0.0 : ctr.traces[nb][k];
                    return va - vb;
                };
                const double dv = vAt(4) - vAt(2);
                const double dvInit = vAt(2) - vAt(1);
                // Verificar rampa capacitiva genuina (dv positivo y lineal)
                if (dv > 1e-9 && dvInit > 0.0) {
                    const double cEst = iTest * (2.0 * dtCap) / dv;
                    if (std::isfinite(cEst) && cEst >= 1e-12 && cEst <= 0.1) cMeas = cEst;
                }
            }
            out.dmmMain = measureDmm(cMeas, DmmMode::CAP, st.dmm.manualFullScale);
        }
        // GDM 834x pp.57-59. Both readings must come from this pair of terminals.
        if ((st.dmm.secondary == "FREQ" || st.dmm.secondary == "PERIOD") && dm == DmmMode::ACV)
            out.dmmSub = counter(st.dmm.secondary == "PERIOD", out.dmmMain);
        // REL is a delta after conversion, not the DC node voltage subtracted from an AC reading.
        if (st.dmm.rel && !out.dmmMain.overload && (dm == DmmMode::DCV || dm == DmmMode::ACV ||
                                                dm == DmmMode::DCI || dm == DmmMode::ACI))
            out.dmmMain = measureDmm(out.dmmMain.value - st.dmm.relRef, dm, out.dmmMain.fullScale);
    } else {
        out.dmmMain.formatted = "----";
        out.dmmMain.unit = (dm == DmmMode::DCI || dm == DmmMode::ACI) ? "mA" : (dm == DmmMode::OHM ? "Ω" : "V");
        out.dmmMain.rangeLabel = "AUTO";
    }

    // Gen preview (240 puntos, 2 periodos)
    auto preview = [&](const GenState& cfg, std::vector<double>& y) {
        Element e; e.kind = Element::Kind::VSource;
        e.source.type = parseWaveType(cfg.wave);
        e.source.freq = cfg.freq; e.source.vpp = cfg.vpp;
        e.source.offset = cfg.offset; e.source.phaseDeg = cfg.phaseDeg; e.source.duty = cfg.duty;
        const double span = cfg.freq > 0.0 ? 2.0 / cfg.freq : 1.0;
        y.resize(240);
        for (int i=0; i<240; ++i) y[i] = st.genPower && cfg.on ? sourceValue(e, span*i/239.) : 0.;
    };
    preview(st.gen, out.genPreview);
    preview(st.gen2, out.genPreview2);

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
        if (c.kind=="NTC") d.sensorOhms=ntcResistance(c.actual>0?c.actual:c.nominal,st.sensorC);
        else if (c.kind=="LDR") d.sensorOhms=ldrResistance(c.actual>0?c.actual:c.nominal,st.lightLux);
        double va = out.dc.V(CN(c.a)), vb = out.dc.V(CN(c.b));
        d.voltageV = va - vb;
        if (!c.lifted.empty() || !c.failure.empty()) {
            d.openBranch=true;
            d.voltageV=0.; // voltage across the free lead is undefined
            std::string reason = ": patilla al aire, rama abierta";
            if (c.lifted.empty()) {
                if (c.failure == "burned") reason = ": resistencia quemada por sobrecarga termica, rama abierta";
                else if (c.failure == "led_burned") reason = ": LED quemado por sobrecorriente/potencia, rama abierta";
                else if (c.failure == "fuse_blown") reason = ": fusible fundido (" + fmtNum(c.ratingA, 2) + " A), rama abierta";
                else reason = ": capacitor averiado, rama abierta";
            }
            out.warnings.push_back(c.id + reason);
            out.compDiags.push_back(d); continue;
        }
        if (c.kind == "POT") {
            double ia = out.dc.currents.count(c.id + "_A") ? out.dc.currents.at(c.id + "_A") : 0.0;
            d.currentA = ia;
        } else {
            d.currentA = out.dc.currents.count(c.id) ? out.dc.currents.at(c.id) : 0.0;
        }
        if (c.kind=="LED") {
            d.ledLight=std::clamp(d.currentA/.01,0.,1.);
            if (d.currentA>.020) out.warnings.push_back(c.id+": corriente alta en el modelo de LED");
        }
        double rated = c.kind == "D" ? 0.2 : (c.kind=="C" || c.kind=="CP" ? 1e6 : (c.ratedPowerW > 0.0 ? c.ratedPowerW : 0.25));
        if (c.kind == "LED" && (c.ratedPowerW <= 0.0 || std::fabs(c.ratedPowerW - 0.25) < 1e-9)) rated = 0.08;
        d.thermal = computeThermal(d.voltageV, d.currentA, rated);
        // Potencia activa promedio P_avg = (1/T) * integral(v(t)*i(t) dt) para cargas AC/transitorias (p.ej. RL Lab 10)
        if (out.tr.ok && (c.kind == "R" || c.kind == "NTC" || c.kind == "LDR" || c.kind == "FUSE")) {
            const std::string na = CN(c.a), nb = CN(c.b);
            auto itA = out.tr.traces.find(na), itB = out.tr.traces.find(nb);
            if (itA != out.tr.traces.end() && itA->second.size() >= 4) {
                double rEff = c.actual > 0.0 ? c.actual : c.nominal;
                if (c.kind == "NTC") rEff = ntcResistance(rEff, st.sensorC);
                else if (c.kind == "LDR") rEff = ldrResistance(rEff, st.lightLux);
                else if (c.kind == "FUSE") rEff = 0.05;
                rEff = std::max(1e-3, rEff);
                const size_t nPts = itA->second.size();
                const size_t k0 = nPts / 10;
                double pIntegral = 0.0;
                double v2Sum = 0.0;
                size_t segs = 0;
                for (size_t k = k0 + 1; k < nPts; ++k) {
                    const double vPrev = itA->second[k - 1] - ((nb == "0" || itB == out.tr.traces.end()) ? 0.0 : itB->second[k - 1]);
                    const double vCurr = itA->second[k] - ((nb == "0" || itB == out.tr.traces.end()) ? 0.0 : itB->second[k]);
                    const double pPrev = (vPrev * vPrev) / rEff;
                    const double pCurr = (vCurr * vCurr) / rEff;
                    pIntegral += 0.5 * (pPrev + pCurr);
                    v2Sum += vCurr * vCurr;
                    ++segs;
                }
                if (segs > 0) {
                    const double pAvg = pIntegral / static_cast<double>(segs);
                    if (pAvg > d.thermal.powerW) {
                        const double vRms = std::sqrt(v2Sum / static_cast<double>(segs));
                        d.thermal = computeThermal(vRms, vRms / rEff, rated);
                        if (std::fabs(d.currentA) < 1e-9 && vRms > 1e-6) {
                            d.currentA = vRms / rEff;
                        }
                    }
                }
            }
        }
        if (c.kind=="NTC") d.thermal.tempC=st.sensorC; // imposed externally, no self-heating feedback
        if (c.kind == "CP" && d.voltageV < -0.1) {
            d.reverseCap = true;
            out.warnings.push_back(c.id + ": polaridad inversa (" + fmtNum(d.voltageV, 2) + " V)");
        }
        if (d.thermal.damaged) out.warnings.push_back(c.id + ": sobrecarga (" + fmtNum(d.thermal.powerW, 3) + " W, Tj=" + fmtNum(d.thermal.tempC, 0) + " C)");
        else if (d.thermal.hot) out.warnings.push_back(c.id + ": calentamiento (" + fmtNum(d.thermal.tempC, 0) + " C)");
        out.compDiags.push_back(d);
    }
    if (st.psu.on && st.psu.ch1On && out.psuCC)
        out.warnings.push_back(out.psuVout < 0.5 ? "Cortocircuito CH1: GPE-2323 en CC (Vout~0 V)" : "GPE-2323 CH1 limitando corriente (CC)");
    if (st.psu.on && st.psu.ch2On && out.psuCh2CC)
        out.warnings.push_back(out.psuCh2Vout < 0.5 ? "Cortocircuito CH2: GPE-2323 en CC (Vout~0 V)" : "GPE-2323 CH2 limitando corriente (CC)");
    return out;
}

LabBenchOutput advanceBench(LabBenchState& st) {
    // Normalize legacy state imports and CLI overrides before reporting or serializing.
    st.psu.ilimit = PsuState::limitA(st.psu.ilimit);
    st.psu.ch2Ilimit = PsuState::limitA(st.psu.ch2Ilimit);
    // Educational latch; no claim about a real fuse curve, venting or timing.
    // At most one new fuse and N open branches can be latched in a step.
    for (size_t pass=0;pass<=st.comps.size()+1;++pass) {
        LabBenchOutput out=solveBench(st);
        if (!out.dc.ok || !out.dc.converged) {
            out.warnings.push_back("Sin convergencia: no se aplican nuevos fallos");
            return out;
        }
        if (st.dmm.lowJack && !st.dmm.fuseOpen && out.shuntRms>.5) {
            st.dmm.fuseOpen=true;
            st.dmm.hold=false;
            continue; // restamp without shunt; do not expose stale measurements
        }
        bool opened=false;
        for (size_t i=0;i<st.comps.size();++i) {
            auto& c=st.comps[i];
            if (!c.failure.empty() || !c.lifted.empty()) continue;
            const auto& d=out.compDiags[i];
            if (c.kind=="CP") {
                if (d.voltageV<-.5 || d.voltageV>c.ratingV) {
                    c.failure=d.voltageV<0 ? "reverse" : "overvoltage";
                    opened=true;
                }
            } else if (c.kind=="FUSE") {
                const double maxI = c.ratingA > 0.01 ? c.ratingA : 1.0;
                if (std::fabs(d.currentA) > maxI) {
                    c.failure = "fuse_blown";
                    opened = true;
                }
            } else if (c.kind=="LED") {
                const double maxI = (c.ratingA > 0.0 && c.ratingA < 0.5) ? c.ratingA : 0.030;
                const double maxP = (c.ratedPowerW > 0.0 && std::fabs(c.ratedPowerW - 0.25) > 1e-9) ? c.ratedPowerW : 0.080;
                if (d.currentA > maxI || d.thermal.powerW > maxP) {
                    c.failure = "led_burned";
                    opened = true;
                }
            } else if (c.kind=="R") {
                const double maxP = c.ratedPowerW > 0.01 ? c.ratedPowerW : 0.25;
                if (d.thermal.powerW > maxP * 1.5 || d.thermal.tempC > 175.0) {
                    c.failure = "burned";
                    opened = true;
                }
            }
        }
        if (!opened) {
            if (st.dmm.minMaxActive && out.dmmConnected && !out.dmmMain.overload) {
                st.dmm.minVal = std::min(st.dmm.minVal, out.dmmMain.value);
                st.dmm.maxVal = std::max(st.dmm.maxVal, out.dmmMain.value);
            }
            return out;
        }
    }
    return solveBench(st);
}

bool replaceVirtualFuse(LabBenchState& st) {
    if (!st.dmm.fuseOpen || !st.dmm.probeR.empty() || !st.dmm.probeB.empty()) return false;
    st.dmm.fuseOpen=false;
    return true;
}

bool replaceVirtualCap(LabBenchState& st, const std::string& id) {
    if (st.psu.on || (st.genPower && (st.gen.on || st.gen2.on))) return false;
    for (auto& c : st.comps) if (c.id==id && c.kind=="CP" && !c.failure.empty()) {
        c.failure.clear();
        return true;
    }
    return false;
}

bool repairComponent(LabBenchState& st, const std::string& id) {
    if (st.opMode == 0 && (st.psu.on || (st.genPower && (st.gen.on || st.gen2.on)))) return false;
    for (auto& c : st.comps) {
        if (c.id == id && !c.failure.empty()) {
            c.failure.clear();
            return true;
        }
    }
    return false;
}

int repairAllFaults(LabBenchState& st) {
    int count = 0;
    if (st.dmm.fuseOpen) { st.dmm.fuseOpen = false; ++count; }
    for (auto& c : st.comps) {
        if (!c.failure.empty()) { c.failure.clear(); ++count; }
    }
    return count;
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
    os << "  \"solver\": {\n"
       << "    \"requested\": " << jsonEscape(out.solverCheck.requested) << ",\n"
       << "    \"active\": " << jsonEscape(out.solverCheck.active) << ",\n"
       << "    \"ngspice_available\": " << (out.solverCheck.ngspiceAvailable ? "true" : "false") << ",\n"
       << "    \"fallback_used\": " << (out.solverCheck.fallbackUsed ? "true" : "false") << ",\n"
       << "    \"ngspice_version\": " << jsonEscape(out.solverCheck.ngspiceVersion) << ",\n"
       << "    \"ngspice_dll\": " << jsonEscape(out.solverCheck.ngspiceDllPath) << ",\n"
       << "    \"error\": " << jsonEscape(out.solverCheck.solverError) << ",\n"
       << "    \"crosscheck_ran\": " << (out.solverCheck.crosscheckRan ? "true" : "false") << ",\n"
       << "    \"max_abs_diff_v\": " << fmtNum(out.solverCheck.maxAbsDiffV, 6) << ",\n"
       << "    \"rms_diff_v\": " << fmtNum(out.solverCheck.rmsDiffV, 6) << ",\n"
       << "    \"max_rel_pct\": " << fmtNum(out.solverCheck.maxRelPct, 4) << ",\n"
       << "    \"within_1pct\": " << (out.solverCheck.within1Pct ? "true" : "false") << "\n"
       << "  },\n";
    os << "  \"preset_id\": " << st.presetId << ",\n";
    os << "  \"tec_lab_id\": " << jsonEscape(st.tecLabId) << ",\n";
    os << "  \"sensor_c\": " << st.sensorC << ",\n";
    os << "  \"light_lux\": " << st.lightLux << ",\n";
    os << "  \"op_mode\": " << st.opMode << ",\n";
    os << "  \"solver_backend\": " << jsonEscape(st.solverBackend.empty() ? "mna" : st.solverBackend) << ",\n";
    os << "  \"loaded\": " << (out.ch1Connected ? "true" : "false") << ",\n";
    os << "  \"probe_mode\": " << jsonEscape(st.scope.probe1) << ",\n";
    os << "  \"v_mid_dc\": " << fmtNum(out.nodeMidVoltage, 6) << ",\n";
    os << "  \"v_ideal_no_load\": " << fmtNum(out.hasDivisor ? out.divNoLoadV : out.nodeMidVoltage, 6) << ",\n";
    os << "  \"loading_error_pct\": " << fmtNum(out.divLoadErrPct, 4) << ",\n";
    os << "  \"circuit\": {\"node_mid_label\": " << jsonEscape(out.nodeMidLabel)
       << ", \"node_mid_v\": " << fmtNum(out.nodeMidVoltage, 6) << ", \"theoretical_only\": true},\n";
    os << "  \"dt\": " << out.dt << ",\n";
    os << "  \"trace\": "; writeArr(out.ch1Acq.samples, 200); os << ",\n";
    os << "  \"scope\": {\n";
    os << "    \"run\": " << (st.scope.run ? "true" : "false") << ",\n";
    os << "    \"single_armed\": " << (st.scope.singleArmed ? "true" : "false") << ",\n";
    os << "    \"ch1_on\": " << (st.scope.ch1On ? "true" : "false") << ",\n";
    os << "    \"ch2_on\": " << (st.scope.ch2On ? "true" : "false") << ",\n";
    os << "    \"ch1_connected\": " << (out.ch1Connected ? "true" : "false") << ",\n";
    os << "    \"ch2_connected\": " << (out.ch2Connected ? "true" : "false") << ",\n";
    os << "    \"probe1\": " << jsonEscape(st.scope.probe1) << ",\n";
    os << "    \"probe2\": " << jsonEscape(st.scope.probe2) << ",\n";
    os << "    \"screen_attn1\": " << st.scope.screenAttn1 << ",\n";
    os << "    \"screen_attn2\": " << st.scope.screenAttn2 << ",\n";
    os << "    \"vdiv1\": " << st.scope.vdiv1 << ",\n";
    os << "    \"vdiv2\": " << st.scope.vdiv2 << ",\n";
    os << "    \"sdiv\": " << st.scope.sdiv << ",\n";
    os << "    \"trig_level\": " << st.scope.trigLevel << ",\n";
    os << "    \"trig_slope\": " << st.scope.trigSlope << ",\n";
    os << "    \"trig_mode\": " << st.scope.trigMode << ",\n";
    os << "    \"trig_source\": " << st.scope.trigSource << ",\n";
    os << "    \"triggered\": " << (out.ch1Acq.triggered ? "true" : "false") << ",\n";
    os << "    \"coupling1\": " << st.scope.coupling1 << ",\n";
    os << "    \"coupling2\": " << st.scope.coupling2 << ",\n";
    os << "    \"bw_limit\": " << (st.scope.bwLimit ? "true" : "false") << ",\n";
    os << "    \"invert1\": " << (st.scope.invert1 ? "true" : "false") << ",\n";
    os << "    \"invert2\": " << (st.scope.invert2 ? "true" : "false") << ",\n";
    os << "    \"offset1_div\": " << st.scope.offset1Div << ",\n";
    os << "    \"offset2_div\": " << st.scope.offset2Div << ",\n";
    os << "    \"hpos_div\": " << st.scope.hPosDiv << ",\n";
    os << "    \"acq_highres\": " << (st.scope.highResAcq ? "true" : "false") << ",\n";
    os << "    \"acq_mode\": " << st.scope.acqMode << ",\n";
    os << "    \"xy_mode\": " << (st.scope.xyMode ? "true" : "false") << ",\n";
    os << "    \"xy_count\": " << out.xyPoints.size() << ",\n";
    os << "    \"measure_menu\": " << (st.scope.measureMenu ? "true" : "false") << ",\n";
    os << "    \"fft_on\": " << (st.scope.fftOn ? "true" : "false") << ",\n";
    os << "    \"fft_peak_freq\": " << fmtNum(out.ch1Fft.peakFreq, 3) << ",\n";
    os << "    \"fft_peak_db\": " << fmtNum(out.ch1Fft.peakDb, 2) << ",\n";
    os << "    \"cursors_on\": " << (st.scope.cursorsOn ? "true" : "false") << ",\n";
    os << "    \"cursor_dt\": " << out.cursorDeltaT << ",\n";
    os << "    \"cursor_freq_hz\": " << fmtNum(out.cursorFreqHz, 3) << ",\n";
    os << "    \"cursor_dv\": " << fmtNum(out.cursorDeltaV, 4) << ",\n";
    os << "    \"dt\": " << out.ch1Acq.dt << ",\n";
    os << "    \"sample_rate_hz\": " << fmtNum(out.ch1Acq.sampleRateHz, 3) << ",\n";
    os << "    \"nyquist_hz\": " << fmtNum(out.ch1Acq.nyquistHz, 3) << ",\n";
    os << "    \"record_length\": " << out.ch1Acq.recordLength << ",\n";
    os << "    \"aliased\": " << (out.ch1Acq.aliased ? "true" : "false") << ",\n";
    os << "    \"ch1_input_dc\": " << fmtNum(out.ch1InputDc, 6) << ",\n";
    os << "    \"ch1_displayed_dc\": " << fmtNum(out.ch1DisplayedDc, 6) << ",\n";
    os << "    \"ch2_input_dc\": " << fmtNum(out.ch2InputDc, 6) << ",\n";
    os << "    \"ch2_displayed_dc\": " << fmtNum(out.ch2DisplayedDc, 6) << ",\n";
    os << "    \"ch1_dc\": " << fmtNum(out.ch1Dc, 6) << ",\n";
    os << "    \"ch2_dc\": " << fmtNum(out.ch2Dc, 6) << ",\n";
    os << "    \"ch1_vpp\": " << fmtNum(out.ch1Acq.stats.vpp, 4) << ",\n";
    os << "    \"ch1_vmax\": " << fmtNum(out.ch1Acq.stats.vmax, 4) << ",\n";
    os << "    \"ch1_vmin\": " << fmtNum(out.ch1Acq.stats.vmin, 4) << ",\n";
    os << "    \"ch1_mean\": " << fmtNum(out.ch1Acq.stats.mean, 4) << ",\n";
    os << "    \"ch1_rms\": " << fmtNum(out.ch1Acq.stats.rms, 4) << ",\n";
    os << "    \"ch1_freq\": " << fmtNum(out.ch1Acq.stats.freq, 3) << ",\n";
    os << "    \"ch1_rise_time\": " << out.ch1Acq.stats.riseTime << ",\n";
    os << "    \"ch1_fall_time\": " << out.ch1Acq.stats.fallTime << ",\n";
    os << "    \"ch1_duty\": " << fmtNum(out.ch1Acq.stats.duty, 4) << ",\n";
    os << "    \"ch2_vpp\": " << fmtNum(out.ch2Acq.stats.vpp, 4) << ",\n";
    os << "    \"ch2_mean\": " << fmtNum(out.ch2Acq.stats.mean, 4) << ",\n";
    os << "    \"ch2_rms\": " << fmtNum(out.ch2Acq.stats.rms, 4) << ",\n";
    os << "    \"math_mode\": " << st.scope.mathMode << ",\n";
    os << "    \"earth_isolated\": " << (st.scope.earthIsolated ? "true" : "false") << ",\n";
    os << "    \"math_a\": " << st.scope.mathA << ", \"math_b\": " << st.scope.mathB << ",\n";
    os << "    \"math_vdiv\": " << st.scope.mathVdiv << ", \"math_y\": " << st.scope.mathY << ",\n";
    os << "    \"math_vpp\": " << (out.mathSamples.empty() ? "null" : fmtNum(out.mathStats.vpp,5)) << ",\n";
    os << "    \"math_rms\": " << (out.mathSamples.empty() ? "0.0000" : fmtNum(out.mathStats.rms,5)) << ",\n";
    os << "    \"phase_21_deg\": " << (out.phaseValid ? fmtNum(out.phase21Deg,5) : "null") << ",\n";
    os << "    \"shared_ground\": " << (out.sharedGround?"true":"false") << ",\n";
    os << "    \"math_trace\": "; writeArr(out.mathSamples,200); os << ",\n";
    os << "    \"ch1_trace\": "; writeArr(out.ch1Acq.samples, 200); os << ",\n";
    os << "    \"ch2_trace\": "; writeArr(out.ch2Acq.samples, 200); os << "\n";
    os << "  },\n";
    os << "  \"dmm\": {\n";
    os << "    \"input\": " << jsonEscape(st.dmm.lowJack?"mA":"V") << ",\n";
    os << "    \"fuse_open\": " << (st.dmm.fuseOpen?"true":"false") << ",\n";
    os << "    \"jack_mismatch\": " << (out.jackMismatch?"true":"false") << ",\n";
    os << "    \"shunt_rms_A\": " << fmtNum(out.shuntRms,8) << ",\n";
    os << "    \"connected\": " << (out.dmmConnected ? "true" : "false") << ",\n";
    os << "    \"mode\": " << jsonEscape(st.dmm.mode) << ",\n";
    os << "    \"hold\": " << (st.dmm.hold ? "true" : "false") << ",\n";
    os << "    \"rel\": " << (st.dmm.rel ? "true" : "false") << ",\n";
    os << "    \"min_max_active\": " << (st.dmm.minMaxActive ? "true" : "false") << ",\n";
    os << "    \"min_val\": " << (st.dmm.minVal < 1e20 ? fmtNum(st.dmm.minVal, 6) : "null") << ",\n";
    os << "    \"max_val\": " << (st.dmm.maxVal > -1e20 ? fmtNum(st.dmm.maxVal, 6) : "null") << ",\n";
    os << "    \"dbm_ref_ohms\": " << fmtNum(st.dmm.dbmRefOhms, 1) << ",\n";
    os << "    \"continuity_beep\": " << (out.dmmMain.continuityBeep ? "true" : "false") << ",\n";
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
    const char* psuModeStr = st.psu.mode == 1 ? "SERIES" : (st.psu.mode == 2 ? "PARALLEL" : "INDEP");
    os << "  \"psu\": {\n";
    os << "    \"model\": \"GW Instek GPE-2323\",\n";
    os << "    \"provisional\": false,\n"; // model selected for simulation
    os << "    \"tec_unit_confirmed\": false,\n";
    os << "    \"on\": " << (st.psu.on ? "true" : "false") << ",\n";
    os << "    \"ch1_on\": " << (st.psu.ch1On ? "true" : "false") << ",\n";
    os << "    \"ch2_on\": " << (st.psu.ch2On ? "true" : "false") << ",\n";
    os << "    \"mode\": " << st.psu.mode << ",\n";
    os << "    \"mode_name\": " << jsonEscape(psuModeStr) << ",\n";
    os << "    \"connected\": " << (out.psuConnected ? "true" : "false") << ",\n";
    os << "    \"ch1_connected\": " << (out.psuCh1Connected ? "true" : "false") << ",\n";
    os << "    \"ch2_connected\": " << (out.psuCh2Connected ? "true" : "false") << ",\n";
    os << "    \"cc_mode\": " << (out.psuCC ? "true" : "false") << ",\n";
    os << "    \"ch2_cc_mode\": " << (out.psuCh2CC ? "true" : "false") << ",\n";
    os << "    \"set_v\": " << fmtNum(st.psu.voltage, 3) << ",\n";
    os << "    \"set_ilim\": " << fmtNum(st.psu.ilimit, 4) << ",\n";
    os << "    \"vout\": " << fmtNum(out.psuVout, 4) << ",\n";
    os << "    \"iout\": " << fmtNum(out.psuIout, 5) << ",\n";
    os << "    \"ch2_set_v\": " << fmtNum(st.psu.mode == 0 ? st.psu.ch2Voltage : st.psu.voltage, 3) << ",\n";
    os << "    \"ch2_set_ilim\": " << fmtNum(st.psu.mode != 2 ? st.psu.ch2Ilimit : st.psu.ilimit, 4) << ",\n";
    os << "    \"ch2_vout\": " << fmtNum(out.psuCh2Vout, 4) << ",\n";
    os << "    \"ch2_iout\": " << fmtNum(out.psuCh2Iout, 5) << ",\n";
    os << "    \"series_vout\": " << fmtNum(out.psuSeriesVout, 4) << "\n";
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
    os << "  \"gen2\": {\n";
    os << "    \"on\": " << (st.gen2.on ? "true" : "false") << ",\n";
    os << "    \"wave\": " << jsonEscape(st.gen2.wave) << ",\n";
    os << "    \"freq\": " << fmtNum(st.gen2.freq, 3) << ",\n";
    os << "    \"vpp\": " << fmtNum(st.gen2.vpp, 3) << ",\n";
    os << "    \"offset\": " << fmtNum(st.gen2.offset, 3) << ",\n";
    os << "    \"phase\": " << fmtNum(st.gen2.phaseDeg, 2) << ",\n";
    os << "    \"duty\": " << fmtNum(st.gen2.duty, 3) << ",\n";
    os << "    \"load50\": " << (st.gen2.load50 ? "true" : "false") << ",\n";
    os << "    \"trace\": "; writeArr(out.genPreview2, 240); os << "\n";
    os << "  },\n";
    os << "  \"gen_power\": " << (st.genPower ? "true" : "false") << ",\n";
    os << "  \"diagnostics\": [\n";
    for (size_t i = 0; i < out.compDiags.size(); ++i) {
        const auto& d = out.compDiags[i];
        os << "    {\"id\": " << jsonEscape(d.id) << ", \"v\": " << fmtNum(d.voltageV, 4)
           << ", \"i\": " << fmtNum(d.currentA, 6) << ", \"power_w\": " << fmtNum(d.thermal.powerW, 5)
           << ", \"temp_c\": " << fmtNum(d.thermal.tempC, 1)
           << ", \"open_branch\": " << (d.openBranch ? "true":"false")
           << ", \"ntc_ohms\": " << (d.sensorOhms>0 ? fmtNum(d.sensorOhms,5):"null")
           << ", \"led_light\": " << fmtNum(d.ledLight,6)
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
    os << "  \"tec_lab_id\": " << jsonEscape(st.tecLabId) << ",\n";
    os << "  \"sensor_c\": " << st.sensorC << ",\n";
    os << "  \"light_lux\": " << st.lightLux << ",\n";
    os << "  \"op_mode\": " << st.opMode << ",\n";
    os << "  \"solver_backend\": " << jsonEscape(st.solverBackend.empty() ? "mna" : st.solverBackend) << ",\n";
    os << "  \"psu\": {\"on\": " << (st.psu.on ? "true" : "false")
       << ", \"ch1_on\": " << (st.psu.ch1On ? "true" : "false")
       << ", \"ch2_on\": " << (st.psu.ch2On ? "true" : "false")
       << ", \"mode\": " << st.psu.mode
       << ", \"voltage\": " << st.psu.voltage << ", \"ilimit\": " << st.psu.ilimit
       << ", \"ch2_voltage\": " << st.psu.ch2Voltage << ", \"ch2_ilimit\": " << st.psu.ch2Ilimit
       << ", \"ripple_vrms\": " << st.psu.rippleVrms << "},\n";
    os << "  \"gen\": {\"on\": " << (st.gen.on ? "true" : "false") << ", \"wave\": " << jsonEscape(st.gen.wave)
       << ", \"freq\": " << st.gen.freq << ", \"vpp\": " << st.gen.vpp << ", \"offset\": " << st.gen.offset
       << ", \"phase\": " << st.gen.phaseDeg << ", \"duty\": " << st.gen.duty << ", \"load50\": " << (st.gen.load50 ? "true" : "false") << "},\n";
    os << "  \"gen2\": {\"on\": " << (st.gen2.on ? "true" : "false") << ", \"wave\": " << jsonEscape(st.gen2.wave)
       << ", \"freq\": " << st.gen2.freq << ", \"vpp\": " << st.gen2.vpp << ", \"offset\": " << st.gen2.offset
       << ", \"phase\": " << st.gen2.phaseDeg << ", \"duty\": " << st.gen2.duty << ", \"load50\": " << (st.gen2.load50 ? "true" : "false") << "},\n";
    os << "  \"gen_power\": " << (st.genPower ? "true" : "false") << ",\n";
    os << "  \"scope\": {\"run\": " << (st.scope.run ? "true" : "false")
       << ", \"single_armed\": " << (st.scope.singleArmed ? "true" : "false")
       << ", \"ch1_on\": " << (st.scope.ch1On ? "true" : "false")
       << ", \"ch2_on\": " << (st.scope.ch2On ? "true" : "false") << ", \"probe1\": " << jsonEscape(st.scope.probe1)
       << ", \"probe2\": " << jsonEscape(st.scope.probe2) << ", \"screen_attn1\": " << st.scope.screenAttn1
       << ", \"screen_attn2\": " << st.scope.screenAttn2 << ", \"vdiv1\": " << st.scope.vdiv1
       << ", \"vdiv2\": " << st.scope.vdiv2 << ", \"sdiv\": " << st.scope.sdiv
       << ", \"trig\": " << st.scope.trigLevel << ", \"trig_slope\": " << st.scope.trigSlope
       << ", \"trig_mode\": " << st.scope.trigMode << ", \"trig_source\": " << st.scope.trigSource
       << ", \"coupling1\": " << st.scope.coupling1 << ", \"coupling2\": " << st.scope.coupling2
       << ", \"bw_limit\": " << (st.scope.bwLimit ? "true" : "false")
       << ", \"invert1\": " << (st.scope.invert1 ? "true" : "false") << ", \"invert2\": " << (st.scope.invert2 ? "true" : "false")
       << ", \"offset1_div\": " << st.scope.offset1Div << ", \"offset2_div\": " << st.scope.offset2Div
       << ", \"hpos_div\": " << st.scope.hPosDiv
       << ", \"acq_highres\": " << (st.scope.highResAcq ? "true" : "false")
       << ", \"acq_mode\": " << st.scope.acqMode
       << ", \"xy_mode\": " << (st.scope.xyMode ? "true" : "false")
       << ", \"measure_menu\": " << (st.scope.measureMenu ? "true" : "false")
       << ", \"math_mode\": " << st.scope.mathMode
       << ", \"earth_isolated\": " << (st.scope.earthIsolated ? "true" : "false")
       << ", \"math_a\": " << st.scope.mathA << ", \"math_b\": " << st.scope.mathB
       << ", \"math_vdiv\": " << st.scope.mathVdiv << ", \"math_y\": " << st.scope.mathY
       << ", \"fft_on\": " << (st.scope.fftOn ? "true" : "false")
       << ", \"cursors_on\": " << (st.scope.cursorsOn ? "true" : "false")
       << ", \"cx1_div\": " << st.scope.cx1Div << ", \"cx2_div\": " << st.scope.cx2Div
       << ", \"cy1_div\": " << st.scope.cy1Div << ", \"cy2_div\": " << st.scope.cy2Div
       << ", \"tip1\": " << jsonEscape(st.scope.tip1) << ", \"gnd1\": " << jsonEscape(st.scope.gnd1)
       << ", \"tip2\": " << jsonEscape(st.scope.tip2) << ", \"gnd2\": " << jsonEscape(st.scope.gnd2) << "},\n";
    os << "  \"dmm\": {\"mode\": " << jsonEscape(st.dmm.mode) << ", \"manual_fs\": " << st.dmm.manualFullScale
       << ", \"low_jack\": " << (st.dmm.lowJack?"true":"false") << ", \"fuse_open\": " << (st.dmm.fuseOpen?"true":"false")
       << ", \"rel_ref\": " << st.dmm.relRef << ", \"secondary\": " << jsonEscape(st.dmm.secondary) << ", \"hold_pct\": " << st.dmm.holdPct
       << ", \"hold\": " << (st.dmm.hold ? "true" : "false") << ", \"rel\": " << (st.dmm.rel ? "true" : "false")
       << ", \"min_max_active\": " << (st.dmm.minMaxActive ? "true" : "false")
       << ", \"dbm_ref_ohms\": " << st.dmm.dbmRefOhms
       << ", \"probe_r\": " << jsonEscape(st.dmm.probeR) << ", \"probe_b\": " << jsonEscape(st.dmm.probeB) << "},\n";
    os << "  \"comps\": [\n";
    for (size_t i = 0; i < st.comps.size(); ++i) {
        const auto& c = st.comps[i];
        os << "    {\"id\": " << jsonEscape(c.id) << ", \"kind\": " << jsonEscape(c.kind)
           << ", \"a\": " << jsonEscape(c.a) << ", \"b\": " << jsonEscape(c.b)
           << ", \"c\": " << jsonEscape(c.c) << ", \"d\": " << jsonEscape(c.d) << ", \"e\": " << jsonEscape(c.e)
           << ", \"nominal\": " << c.nominal << ", \"tol_pct\": " << c.tolPct
           << ", \"actual\": " << c.actual << ", \"esr\": " << c.esr
           << ", \"lifted\": " << jsonEscape(c.lifted) << ", \"failure\": " << jsonEscape(c.failure)
           << ", \"pin_a_disc\": " << ((c.pinADisconnected || c.lifted == "a") ? "true" : "false")
           << ", \"pin_b_disc\": " << ((c.pinBDisconnected || c.lifted == "b") ? "true" : "false")
           << ", \"rating_v\": " << c.ratingV << ", \"rated_power_w\": " << c.ratedPowerW
           << ", \"rating_a\": " << c.ratingA << ", \"param2\": " << c.param2
           << ", \"subtype\": " << jsonEscape(c.subtype)
           << ", \"led_hex\": " << jsonEscape(c.ledHex)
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

std::expected<LabBenchState, std::string> parseBenchStateJson(const std::string& jsonText) {
    JParser p{jsonText, 0};
    JVal root;
    if (!p.parse(root) || root.type != JVal::Obj) return std::unexpected(std::string{"JSON invalido"});
    int pid = static_cast<int>(root.getNum("preset_id", 0));
    auto outState = makePresetBench(pid);
    outState.tecLabId = root.getStr("tec_lab_id", outState.tecLabId);
    outState.sensorC=std::clamp(root.getNum("sensor_c",25.),-20.,80.);
    outState.lightLux=std::clamp(root.getNum("light_lux",500.),0.1,100000.);
    outState.opMode = static_cast<int>(root.getNum("op_mode", outState.opMode));
    outState.solverBackend = root.getStr("solver_backend", outState.solverBackend);
    if (auto* psu = root.get("psu")) {
        outState.psu.on = psu->getBool("on", outState.psu.on);
        outState.psu.ch1On = psu->getBool("ch1_on", outState.psu.ch1On);
        outState.psu.ch2On = psu->getBool("ch2_on", outState.psu.ch2On);
        outState.psu.mode = static_cast<int>(psu->getNum("mode", outState.psu.mode));
        outState.psu.voltage = psu->getNum("voltage", outState.psu.voltage);
        outState.psu.ilimit = psu->getNum("ilimit", outState.psu.ilimit);
        outState.psu.ch2Voltage = psu->getNum("ch2_voltage", outState.psu.ch2Voltage);
        outState.psu.ch2Ilimit = psu->getNum("ch2_ilimit", outState.psu.ch2Ilimit);
        outState.psu.rippleVrms = std::clamp(psu->getNum("ripple_vrms", outState.psu.rippleVrms), 0.0, 0.5);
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
    if (auto* gen = root.get("gen2")) {
        outState.gen2.on = gen->getBool("on", outState.gen2.on);
        outState.gen2.wave = gen->getStr("wave", outState.gen2.wave);
        outState.gen2.freq = gen->getNum("freq", outState.gen2.freq);
        outState.gen2.vpp = gen->getNum("vpp", outState.gen2.vpp);
        outState.gen2.offset = gen->getNum("offset", outState.gen2.offset);
        outState.gen2.phaseDeg = gen->getNum("phase", outState.gen2.phaseDeg);
        outState.gen2.duty = gen->getNum("duty", outState.gen2.duty);
        outState.gen2.load50 = gen->getBool("load50", outState.gen2.load50);
    }
    else outState.gen2.on = false; // older files have no second output
    outState.genPower = root.getBool("gen_power",true);
    if (auto* sc = root.get("scope")) {
        outState.scope.run = sc->getBool("run", outState.scope.run);
        outState.scope.singleArmed = sc->getBool("single_armed", outState.scope.singleArmed);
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
        outState.scope.trigSlope = static_cast<int>(sc->getNum("trig_slope", outState.scope.trigSlope));
        outState.scope.trigMode = static_cast<int>(sc->getNum("trig_mode", outState.scope.trigMode));
        outState.scope.trigSource = static_cast<int>(sc->getNum("trig_source", outState.scope.trigSource));
        outState.scope.coupling1 = static_cast<int>(sc->getNum("coupling1", outState.scope.coupling1));
        outState.scope.coupling2 = static_cast<int>(sc->getNum("coupling2", outState.scope.coupling2));
        outState.scope.bwLimit = sc->getBool("bw_limit", outState.scope.bwLimit);
        outState.scope.invert1 = sc->getBool("invert1", outState.scope.invert1);
        outState.scope.invert2 = sc->getBool("invert2", outState.scope.invert2);
        outState.scope.offset1Div = sc->getNum("offset1_div", outState.scope.offset1Div);
        outState.scope.offset2Div = sc->getNum("offset2_div", outState.scope.offset2Div);
        outState.scope.hPosDiv = sc->getNum("hpos_div", outState.scope.hPosDiv);
        outState.scope.highResAcq = sc->getBool("acq_highres", outState.scope.highResAcq);
        outState.scope.acqMode = static_cast<int>(std::clamp(sc->getNum("acq_mode", outState.scope.highResAcq ? 3.0 : 0.0), 0.0, 3.0));
        outState.scope.xyMode = sc->getBool("xy_mode", outState.scope.xyMode);
        outState.scope.measureMenu = sc->getBool("measure_menu", outState.scope.measureMenu);
        outState.scope.fftOn = sc->getBool("fft_on", outState.scope.fftOn);
        auto& s=outState.scope;
        s.mathMode=s.fftOn?0:static_cast<int>(std::clamp(sc->getNum("math_mode",s.mathMode),0.,3.));
        s.earthIsolated = sc->getBool("earth_isolated", s.earthIsolated);
        s.mathA=sc->getNum("math_a",1.)==2.?2:1;
        s.mathB=sc->getNum("math_b",2.)==1.?1:2;
        s.mathVdiv=std::clamp(sc->getNum("math_vdiv",1.),.005,10.);
        s.mathY=std::clamp(sc->getNum("math_y",0.),-12.,12.);
        outState.scope.cursorsOn = sc->getBool("cursors_on", outState.scope.cursorsOn);
        outState.scope.cx1Div = sc->getNum("cx1_div", outState.scope.cx1Div);
        outState.scope.cx2Div = sc->getNum("cx2_div", outState.scope.cx2Div);
        outState.scope.cy1Div = sc->getNum("cy1_div", outState.scope.cy1Div);
        outState.scope.cy2Div = sc->getNum("cy2_div", outState.scope.cy2Div);
        outState.scope.tip1 = sc->getStr("tip1", outState.scope.tip1);
        outState.scope.gnd1 = sc->getStr("gnd1", outState.scope.gnd1);
        outState.scope.tip2 = sc->getStr("tip2", outState.scope.tip2);
        outState.scope.gnd2 = sc->getStr("gnd2", outState.scope.gnd2);
    }
    if (auto* dm = root.get("dmm")) {
        outState.dmm.mode = dm->getStr("mode", outState.dmm.mode);
        outState.dmm.manualFullScale = dm->getNum("manual_fs", outState.dmm.manualFullScale);
        outState.dmm.lowJack=dm->getBool("low_jack",outState.dmm.mode=="DCI" || outState.dmm.mode=="ACI");
        outState.dmm.fuseOpen=dm->getBool("fuse_open",false);
        outState.dmm.hold = dm->getBool("hold", outState.dmm.hold);
        const double h = dm->getNum("hold_pct",1.);
        outState.dmm.holdPct = h==.01 || h==.1 || h==10. ? h : 1.;
        auto& d = outState.dmm;
        const auto sub = dm->getStr("secondary","");
        if ((d.mode=="ACV" && (sub=="DCV" || sub=="FREQ" || sub=="PERIOD")) ||
            ((d.mode=="DCV" || d.mode=="FREQ" || d.mode=="PERIOD") && sub=="ACV")) d.secondary = sub;
        else d.secondary.clear();
        d.relRef = dm->getNum("rel_ref",0.);
        d.rel = dm->getBool("rel",false) && (d.mode=="DCV" || d.mode=="ACV" || d.mode=="DCI" || d.mode=="ACI");
        d.minMaxActive = dm->getBool("min_max_active", false);
        d.dbmRefOhms = std::clamp(dm->getNum("dbm_ref_ohms", 600.0), 50.0, 10000.0);
        outState.dmm.probeR = dm->getStr("probe_r", outState.dmm.probeR);
        outState.dmm.probeB = dm->getStr("probe_b", outState.dmm.probeB);
    }
    if (auto* cs = root.get("comps"); cs && cs->type == JVal::Arr) {
        outState.comps.clear();
        for (const auto& item : cs->arr) {
            BenchComp c;
            c.id = item.getStr("id", "R1"); c.kind = item.getStr("kind", "R");
            c.a = item.getStr("a"); c.b = item.getStr("b");
            c.c = item.getStr("c"); c.d = item.getStr("d"); c.e = item.getStr("e");
            c.nominal = item.getNum("nominal", 1000.0);
            c.tolPct = item.getNum("tol_pct", 0.0);
            c.actual = item.getNum("actual", c.nominal);
            c.esr = item.getNum("esr", 0.2);
            c.potPos = item.getNum("pot_pos", 0.5);
            c.tag = item.getStr("tag");
            c.lifted=item.getStr("lifted");
            if (c.lifted!="a" && c.lifted!="b") c.lifted.clear();
            c.pinADisconnected = item.getBool("pin_a_disc", c.lifted == "a");
            c.pinBDisconnected = item.getBool("pin_b_disc", c.lifted == "b");
            if (item.get("pin_a_disc") && !c.pinADisconnected && c.lifted == "a") c.lifted.clear();
            if (item.get("pin_b_disc") && !c.pinBDisconnected && c.lifted == "b") c.lifted.clear();
            if (c.lifted.empty() && c.pinADisconnected) c.lifted = "a";
            else if (c.lifted.empty() && c.pinBDisconnected) c.lifted = "b";
            c.failure = item.getStr("failure");
            c.ratingV=std::clamp(item.getNum("rating_v",10.),.1,100.);
            c.ratedPowerW = std::clamp(item.getNum("rated_power_w", 0.25), 0.001, 1000.0);
            c.ratingA = std::clamp(item.getNum("rating_a", 1.0), 0.001, 100.0);
            c.param2 = item.getNum("param2", 0.0);
            c.subtype = item.getStr("subtype");
            c.ledHex=item.getStr("led_hex","#F13E36");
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
    return outState;
}

bool loadBenchStateFromJson(const std::string& jsonText, LabBenchState& outState, std::string& err) {
    auto result = parseBenchStateJson(jsonText);
    if (!result) {
        err = std::move(result.error());
        return false;
    }
    outState = std::move(*result);
    return true;
}

std::string exportBenchSpiceNetlist(const LabBenchState& st) {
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
    for (const char* t : {"PSU_CH1_POS", "PSU_CH1_NEG", "PSU_CH2_POS", "PSU_CH2_NEG", "PSU_GND", "GEN_OUT", "GEN2_OUT", "GEN_GND"})
        reg(t);

    bool psuCh1Neg = false, psuCh2Neg = false, genGnd = false;
    for (const auto& w : st.wires) {
        std::string wa = rawNetOfEndpoint(w.a), wb = rawNetOfEndpoint(w.b);
        if (wa == "PSU_CH1_NEG" || wb == "PSU_CH1_NEG") psuCh1Neg = true;
        if (wa == "PSU_CH2_NEG" || wb == "PSU_CH2_NEG") psuCh2Neg = true;
        if (wa == "GEN_GND" || wb == "GEN_GND") genGnd = true;
    }
    std::string refCanon = "0";
    if (st.psu.mode == 1 && psuCh2Neg) refCanon = canonOf["PSU_CH2_NEG"];
    else if (psuCh1Neg) refCanon = canonOf["PSU_CH1_NEG"];
    else if (psuCh2Neg) refCanon = canonOf["PSU_CH2_NEG"];
    else if (genGnd) refCanon = canonOf["GEN_GND"];

    auto CN = [&](const std::string& ep) -> std::string {
        std::string raw = rawNetOfEndpoint(ep);
        auto it = canonOf.find(raw);
        std::string c = (it == canonOf.end()) ? uf.find(raw) : it->second;
        return c == refCanon ? std::string("0") : c;
    };

    std::vector<Element> els;
    if (st.psu.on && st.psu.ch1On) {
        Element vs; vs.id = "PSU_CH1_V"; vs.kind = Element::Kind::VSource;
        vs.a = "PSU_CH1_INT"; vs.b = CN("PSU_CH1_NEG");
        vs.source.type = SourceDesc::Type::Dc; vs.source.value = std::clamp(st.psu.voltage, 0.0, 32.0);
        els.push_back(vs);
        Element rs; rs.id = "PSU_CH1_RS"; rs.kind = Element::Kind::Resistor;
        rs.a = "PSU_CH1_INT"; rs.b = CN("PSU_CH1_POS"); rs.R = 0.05;
        els.push_back(rs);
    }
    if (st.genPower && st.gen.on) {
        Element g; g.id = "GEN_V"; g.kind = Element::Kind::VSource;
        g.a = "GEN_INT"; g.b = CN("GEN_GND");
        const double sc = st.gen.load50 ? 2.0 : 1.0;
        g.source.type = parseWaveType(st.gen.wave); g.source.freq = st.gen.freq;
        g.source.vpp = st.gen.vpp * sc; g.source.offset = st.gen.offset * sc;
        g.source.phaseDeg = st.gen.phaseDeg; g.source.duty = st.gen.duty;
        els.push_back(g);
        Element rg; rg.id = "GEN_RS"; rg.kind = Element::Kind::Resistor;
        rg.a = "GEN_INT"; rg.b = CN("GEN_OUT"); rg.R = 50.0;
        els.push_back(rg);
    }
    for (const auto& c : st.comps) {
        if (c.pinADisconnected || c.pinBDisconnected || !c.lifted.empty() || !c.failure.empty()) continue;
        std::string na = CN(c.a), nb = CN(c.b);
        double val = c.actual > 0.0 ? c.actual : c.nominal;
        if (c.kind == "R" || c.kind == "NTC" || c.kind == "LDR") {
            if (c.kind == "NTC") val = ntcResistance(val, st.sensorC);
            else if (c.kind == "LDR") val = ldrResistance(val, st.lightLux);
            Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = std::max(1e-3, val);
            els.push_back(e);
        } else if (c.kind == "FUSE") {
            Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = 0.05;
            els.push_back(e);
        } else if (c.kind == "SW") {
            Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = (c.param2 >= 0.5 ? 0.05 : 1e9);
            els.push_back(e);
        } else if (c.kind == "POT") {
            double p = std::clamp(c.potPos, 0.01, 0.99);
            std::string mid = c.c.empty() ? (c.id + "_WIPER") : CN(c.c);
            Element r1; r1.id = c.id + "_A"; r1.kind = Element::Kind::Resistor; r1.a = na; r1.b = mid; r1.R = std::max(1e-3, val * p);
            Element r2; r2.id = c.id + "_B"; r2.kind = Element::Kind::Resistor; r2.a = mid; r2.b = nb; r2.R = std::max(1e-3, val * (1.0 - p));
            els.push_back(r1); els.push_back(r2);
        } else if (c.kind == "C" || c.kind == "CP") {
            std::string mid = c.id + "_ESR";
            Element es; es.id = mid + "_r"; es.kind = Element::Kind::Resistor; es.a = na; es.b = mid; es.R = c.esr;
            Element e; e.id = c.id; e.kind = Element::Kind::Capacitor; e.a = mid; e.b = nb; e.C = val;
            els.push_back(es); els.push_back(e);
        } else if (c.kind == "L") {
            Element e; e.id = c.id; e.kind = Element::Kind::Inductor; e.a = na; e.b = nb; e.L = val;
            els.push_back(e);
        } else if (c.kind == "D") {
            Element e; e.id = c.id; e.kind = Element::Kind::Diode; e.a = na; e.b = nb;
            if (c.subtype == "1N4004" || c.subtype == "1N4001G") { e.Is = 1.41e-8; e.n = 1.98; }
            els.push_back(e);
        } else if (c.kind == "ZENER") {
            Element e; e.id = c.id; e.kind = Element::Kind::Zener; e.a = na; e.b = nb;
            e.Vz = c.param2 > 0.5 ? c.param2 : (c.nominal > 0.5 ? c.nominal : 5.1);
            els.push_back(e);
        } else if (c.kind == "LED") {
            Element e; e.id = c.id; e.kind = Element::Kind::Diode; e.a = na; e.b = c.id + "_LED_K"; e.n = 3.0;
            e.Is = 0.01 / std::expm1(std::clamp(c.nominal, 1.5, 3.6) / (e.n * kVt));
            Element rs; rs.id = c.id + "_RS"; rs.kind = Element::Kind::Resistor; rs.a = e.b; rs.b = nb; rs.R = 8.0;
            els.push_back(e); els.push_back(rs);
        } else if (c.kind == "BJT_NPN" || c.kind == "BJT_PNP") {
            Element e; e.id = c.id; e.kind = (c.kind == "BJT_NPN") ? Element::Kind::BjtNpn : Element::Kind::BjtPnp;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.Is = 1e-14; e.betaF = c.param2 > 1.0 ? c.param2 : (c.nominal > 1.0 ? c.nominal : 150.0);
            els.push_back(e);
        } else if (c.kind == "NMOS") {
            Element e; e.id = c.id; e.kind = Element::Kind::Nmos;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.vth = c.param2 > 0.1 ? c.param2 : (c.nominal > 0.1 ? c.nominal : 2.0);
            els.push_back(e);
        } else if (c.kind == "OPAMP") {
            Element e; e.id = c.id; e.kind = Element::Kind::OpAmp;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.gain = c.param2 > 10.0 ? c.param2 : 1e5;
            els.push_back(e);
        } else if (c.kind == "GATE") {
            Element e; e.id = c.id; e.kind = Element::Kind::LogicGate;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.subtype = c.subtype.empty() ? "AND" : c.subtype;
            els.push_back(e);
        }
    }
    auto addProbe = [&](const char* pid, const std::string& tip, const std::string& gnd, const std::string& mode) {
        if (mode == "off" || tip.empty() || gnd.empty()) return;
        std::string nt = CN(tip), ng = CN(gnd);
        if (nt == ng) return;
        Element r; r.id = std::string(pid) + "_R"; r.kind = Element::Kind::Resistor; r.a = nt; r.b = ng;
        r.R = (mode == "10x") ? 10.0e6 : 1.0e6;
        Element c; c.id = std::string(pid) + "_C"; c.kind = Element::Kind::Capacitor; c.a = nt; c.b = ng;
        c.C = ((mode == "10x") ? 10.0 : (mode == "bnc" ? 14.0 : 46.0)) * 1e-12;
        els.push_back(r); els.push_back(c);
    };
    addProbe("SC1", st.scope.tip1, st.scope.gnd1, st.scope.probe1);
    if (st.scope.ch2On) addProbe("SC2", st.scope.tip2, st.scope.gnd2, st.scope.probe2);
    const double tSpan = std::max(60e-6, std::min(10.0, 10.0 * st.scope.sdiv));
    std::string net = buildSpiceNetlist(els, tSpan, 1200, false,
        "TEC EL-2110 Emulador de Laboratorio (netlist SPICE estandar verificada en ngspice-47 -b)");
    std::string watchNode;
    if (!st.scope.tip1.empty() && CN(st.scope.tip1) != "0") watchNode = spiceSanitizeNode(CN(st.scope.tip1));
    else if (!st.comps.empty() && CN(st.comps.front().b) != "0") watchNode = spiceSanitizeNode(CN(st.comps.front().b));
    if (!watchNode.empty()) {
        size_t pos = net.rfind(".end");
        if (pos != std::string::npos) {
            net.insert(pos, ".print tran v(" + watchNode + ")\n");
        }
    }
    return net;
}

std::string scopeOutputToCsv(const LabBenchState& st, const LabBenchOutput& out) {
    std::ostringstream os;
    os << "# GW Instek GDS-1202B - Emulador Laboratorio TEC EL-2110\n";
    os << "# solver=" << out.solverCheck.active << ", sdiv_s=" << st.scope.sdiv
       << ", vdiv1=" << st.scope.vdiv1 << ", vdiv2=" << st.scope.vdiv2
       << ", math_mode=" << st.scope.mathMode << ", iso_trafo=" << (st.scope.earthIsolated ? 1 : 0) << "\n";
    os << "time_s,ch1_V,ch2_V,math_V\n";
    os << std::setprecision(9);
    const size_t n = std::max({out.ch1Acq.samples.size(), out.ch2Acq.samples.size(), out.mathSamples.size()});
    const double dt = out.ch1Acq.dt > 0.0 ? out.ch1Acq.dt : out.dt;
    for (size_t i = 0; i < n; ++i) {
        os << (static_cast<double>(i) * dt) << ","
           << (i < out.ch1Acq.samples.size() ? out.ch1Acq.samples[i] : 0.0) << ","
           << (i < out.ch2Acq.samples.size() ? out.ch2Acq.samples[i] : 0.0) << ","
           << (i < out.mathSamples.size() ? out.mathSamples[i] : 0.0) << "\n";
    }
    return os.str();
}

} // namespace lab
