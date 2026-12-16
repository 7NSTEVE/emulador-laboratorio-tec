#include "lab_circuit.h"
#include "instruments/hdg3000b/Out1Fsk.h"
#include "breadboard_verify.h"
#include <numbers>
#include "GdmPeakPanel.h"
#include "GdmReferencePanel.h"
#include "catalog/master_catalog_db.h"
#include "ngspice_backend.h"
#include "physics/galvanometer.h"
#include "spice_netlist.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>
#include <iomanip>
#include <limits>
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
    if (m == "DCACV" || m == "DC+AC" || m == "DC+ACV") return DmmMode::DCACV;
    if (m == "DCACI" || m == "DC+ACI") return DmmMode::DCACI;
    return DmmMode::DCV;
}

SourceDesc::Type parseWaveType(const std::string& w) {
    if (w == "square") return SourceDesc::Type::Square;
    if (w == "pulse") return SourceDesc::Type::Pulse;
    if (w == "dc") return SourceDesc::Type::Dc;
    if (w == "triangle") return SourceDesc::Type::Triangle;
    if (w == "ramp") return SourceDesc::Type::Ramp;
    if (w == "noise") return SourceDesc::Type::Noise;
    if (w == "arb") return SourceDesc::Type::Arb;
    if (w == "harmonic") return SourceDesc::Type::Harmonic;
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

bool validDmm2Endpoint(std::string_view endpoint) {
    bool rail = false;
    int column = 0, row = 0;
    return endpoint.empty() || breadboard::verify_detail::decode(endpoint, rail, column, row);
}

bool dmm2ElementIdReserved(std::string_view id) {
    return spiceSanitizeId(std::string(id)) == "dmm_aux_burden";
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
        // One physical contact per hole. A..E of strip 7 share S6L:
        // CH1, R2, meter, free for the parallel R3, and R1 respectively.
        // Strip 12 mirrors that order with PSU- and the scope ground at its ends.
        mkC("R1", "R", "H:4:1", "H:4:6", 1e6, 0.0, "R1");
        mkC("R2", "R", "H:1:6", "H:1:11", 1e6, 0.0, "R2");
        mkW("W1", "PSU_POS", "H:0:1", 0);
        mkW("W2", "PSU_NEG", "H:0:11", 1);
        st.dmm.mode = "DCV";
        st.dmm.probeR = "H:2:6"; st.dmm.probeB = "H:2:11";
        st.scope.probe1 = "off"; st.scope.screenAttn1 = 1;
        st.scope.tip1 = "H:0:6"; st.scope.gnd1 = "H:4:11";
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
        // Cada contacto ocupa su propio orificio de las tiras 2 y 12.
        // A: fuente, B: carga, C: multímetro; sonda en E2 y masa en D12.
        mkC("RL", "R", "H:1:1", "H:1:11", 10.0, 0.0, "RL");
        mkW("W1", "PSU_POS", "H:0:1", 0);
        mkW("W2", "PSU_NEG", "H:0:11", 1);
        st.dmm.mode = "DCV"; st.dmm.probeR = "H:2:1"; st.dmm.probeB = "H:2:11";
        st.scope.probe1 = "1x"; st.scope.tip1 = "H:4:1"; st.scope.gnd1 = "H:3:11";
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

// A change of source or scale in STOP must use the held samples, not the
// live circuit. Recalculate cursor metadata after every Math return path.
static void evaluateScopeMathTraces(const ScopeState& sc, LabBenchOutput& out) {
    out.mathAcq={}; // no stale stats after Math OFF or a lost channel
    out.mathSamples.clear(); out.mathStats={}; out.ch1Fft={};
    out.xyPoints.clear();
    out.phaseValid=false; out.phase21Deg=0.;
    if (sc.fftOn) {
        const bool useCh2 = (sc.fftSource == 2 && sc.ch2On && out.ch2Connected && !out.ch2Acq.samples.empty());
        const auto& fftSrc = useCh2 ? out.ch2Acq.samples : out.ch1Acq.samples;
        const bool srcOk = useCh2 || (out.ch1Connected && !out.ch1Acq.samples.empty());
        if (srcOk) {
            const auto win = static_cast<FftWindow>(std::clamp(sc.fftWindow, 0, 3));
            out.ch1Fft = computeFFT(fftSrc, out.dt, win);
        }
    }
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
    // This path only represents V and V². An uncalibrated current input
    // must not be reported as voltage, power or a squared voltage.
    if (sc.ch1CurrentProbe || sc.ch2CurrentProbe) return;
    if (sc.fftOn || sc.mathMode<1 || sc.mathMode>4 ||
        (sc.mathA!=1 && sc.mathA!=2) || (sc.mathB!=1 && sc.mathB!=2)) return;
    const auto& a=(sc.mathA==1?out.ch1Acq:out.ch2Acq).samples;
    const auto& b=(sc.mathB==1?out.ch1Acq:out.ch2Acq).samples;
    out.mathSamples.resize(a.size());
    for (size_t i=0;i<a.size();++i) {
        if (sc.mathMode == 1) out.mathSamples[i] = a[i] - b[i];
        else if (sc.mathMode == 2) out.mathSamples[i] = a[i] + b[i];
        else if (sc.mathMode == 3) out.mathSamples[i] = a[i] * b[i];
        else {
            const double den = std::fabs(b[i]) < 1e-4 ? (b[i] < 0.0 ? -1e-4 : 1e-4) : b[i];
            out.mathSamples[i] = std::clamp(a[i] / den, -1e4, 1e4);
        }
    }
    out.mathStats=analyzeTrace(out.mathSamples,out.dt);
    out.mathAcq.samples = out.mathSamples;
    out.mathAcq.stats = out.mathStats;
    out.mathAcq.dt = out.dt;
    out.mathAcq.recordLength = out.mathSamples.size();
}

void evaluateScopeCursors(const ScopeState& sc, LabBenchOutput& out) {
    out.cursorDeltaT=out.cursorFreqHz=out.cursorDeltaV=out.cursorDeltaY=0.;
    out.cursorTimeValid=out.cursorFreqValid=out.cursorYValid=out.cursorSquared=false;
    out.cursorStatus="off";
    if (!sc.cursorsOn) return;
    if (!isCursorMode(sc.cursorMode)) { out.cursorStatus="invalid_mode"; return; }
    const auto axis=cursorAxis(sc);
    if (!axis) { out.cursorStatus=axis.error; return; }
    const bool c1=out.ch1Connected && !out.ch1Acq.samples.empty();
    const bool c2=out.ch2Connected && !out.ch2Acq.samples.empty();
    const bool trace=sc.cursorSource=="CH1" ? c1 : sc.cursorSource=="CH2" ? c2 :
        c1 && c2 && !out.mathSamples.empty() &&
        out.mathSamples.size()==out.ch1Acq.samples.size() &&
        out.mathSamples.size()==out.ch2Acq.samples.size();
    if (!trace) { out.cursorStatus="no_trace"; return; }

    if (cursorHasX(sc)) {
        const double dt=(sc.cx2Div-sc.cx1Div)*sc.sdiv;
        if (std::abs(sc.cx1Div)<=5. && std::abs(sc.cx2Div)<=5. &&
            sc.sdiv>0. && std::isfinite(dt)) {
            out.cursorTimeValid=true;
            out.cursorDeltaT=dt;
            if (std::abs(dt)>1e-12) {
                out.cursorFreqValid=true;
                out.cursorFreqHz=1./std::abs(dt);
            }
        }
    }
    if (cursorHasY(sc) && std::abs(sc.cy1Div)<=4. && std::abs(sc.cy2Div)<=4.) {
        out.cursorDeltaY=axis.delta(sc.cy1Div,sc.cy2Div);
        out.cursorSquared=axis.squared;
        out.cursorYValid=true;
        if (!axis.squared) out.cursorDeltaV=out.cursorDeltaY;
    }
    out.cursorStatus=((cursorHasX(sc) && !out.cursorTimeValid) ||
                      (cursorHasY(sc) && !out.cursorYValid)) ? "invalid_grid" : "valid";
}

void evaluateScopeMath(const ScopeState& sc, LabBenchOutput& out) {
    evaluateScopeMathTraces(sc,out);
    evaluateScopeCursors(sc,out);
}

// A wired "0" may have any union-find representative. Never silently
// short it to a supply return or turn a floating DMM probe into a jumper.
// If no explicit datum exists, retain the bench's instrument convention.
static std::string benchReference(const LabBenchState& st,
                                  const std::map<std::string,std::string>& nodes,
                                  bool ch1, bool ch2, bool gen, bool arduino=false) {
    if (const auto zero=nodes.find("0"); zero!=nodes.end()) return zero->second;
    if (ch2 && st.psu.mode==1) return nodes.at("PSU_CH2_NEG");
    if (ch1) return nodes.at("PSU_CH1_NEG");
    if (ch2) return nodes.at("PSU_CH2_NEG");
    if (gen) return nodes.at("GEN_GND");
    if (arduino) return nodes.at("ARD:GND");
    return "0";
}

// Shared DC/transient and SPICE-export stamp. Preserve the two 50 mOhm
// resistances and the explicit relay(s) in every mode.
template<class Canonical>
static void stampBenchGpe(std::vector<Element>& els, const LabBenchState& st, Canonical& CN) {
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
}

// GPE-2323, manual 82GP343230E01 pp.37-40: one master without COM;
// with a loaded COM the two branches retain separate current limits.
// Two independent CC sources in an untapped series loop either leave the
// midpoint indeterminate or drive their current difference through gmin.
// A unity-gain follower constrains this midpoint during both CV and CC.
// When CH2 is not set to maximum, min(I1,I2) and symmetric voltage sharing
// are a conservative model, not a measurement of the hardware.
static bool trackUntappedSeries(std::vector<Element>& els, const PsuState& psu, size_t gpeCount) {
    if (!psu.on || !psu.ch1On || !psu.ch2On || psu.mode != 1 || gpeCount < 4) return false;
    auto& master = els[0];
    auto& follower = els[2];
    const auto& com1 = master.b;
    const auto& com2 = els[3].b;
    auto atCom = [&](const std::string& n) { return !n.empty() && (n == com1 || n == com2); };
    if (atCom(els[1].b) || atCom(follower.b)) return false; // one output is bridged
    for (size_t k = gpeCount; k < els.size(); ++k) {
        const auto& e = els[k];
        // A resistor between already merged nodes (e.g. a wire stub) has
        // exactly zero voltage and is not a COM load. Keep it in the netlist.
        if (e.kind == Element::Kind::Resistor && e.a == e.b) continue;
        if (atCom(e.a) || atCom(e.b) || atCom(e.c) || atCom(e.d) || atCom(e.e)) return false;
    }
    master.ilimit = std::min(*master.ilimit, *follower.ilimit);
    follower.kind = Element::Kind::Vcvs;
    follower.ilimit.reset();
    follower.c = master.a;
    follower.d = master.b;
    follower.gain = 1.0;
    return true;
}

// Range-dependent loading shared by the DC stamp and the series export.
// A floor of zero invokes the initial input range, not an ideal voltmeter.
static double dcvBenchLoad(double manualFullScale, double autoFloor = 0.0, bool highInputZ = false) {
    return dmmInputOhms(manualFullScale > 0.0 ? manualFullScale : autoFloor, highInputZ);
}

// El cursor recorre todo el elemento. La resistencia mínima evita un
// cortocircuito ideal en los topes, no una zona muerta del 1 % del recorrido.
// Convención del banco: 0 = extremo A; 1 = extremo B.
static std::pair<double, double> potTrack(const BenchComp& c) {
    constexpr double contact = 1e-3;
    const double total = std::max(2.0 * contact, c.actual > 0.0 ? c.actual : c.nominal);
    const double aw = std::clamp(total * std::clamp(c.potPos, 0.0, 1.0), contact, total - contact);
    return {aw, std::max(contact, total - aw)};
}

static void stampPot(std::vector<Element>& els, const BenchComp& c,
                     const std::string& a, const std::string& w, const std::string& b) {
    const auto [aw, wb] = potTrack(c);
    Element r; r.kind = Element::Kind::Resistor;
    r.id = c.id + "_A"; r.a = a; r.b = w; r.R = aw; els.push_back(r);
    r.id = c.id + "_B"; r.a = w; r.b = b; r.R = wb; els.push_back(r);
}

// A probe or a voltmeter on the centre tap is a load, however small.
// Never decide this from a component name or a resistance threshold.
enum class SeriesPolicy { Normal, Untapped, Checked, FixedCv, Master1, Master2, Invalid };

// Use the same educational model to form the DC operating point, its AC
// Jacobian and the exported SPICE deck. Subtype defaults are set once here.
static Element benchMosfet(const BenchComp& c, const std::string& drain,
                           const std::string& gate, const std::string& source) {
    Element e;
    e.id = c.id;
    e.a = drain; e.b = gate; e.c = source;
    if (c.kind == "PMOS") {
        e.kind = Element::Kind::Pmos;
        e.subtype = c.subtype.empty() ? "BS250" : c.subtype;
        e.vth = c.nominal > 0.05 ? std::fabs(c.nominal) : 1.2;
        e.kp = c.param2 > 1e-4 ? c.param2 : 0.2;
        e.lambda = 0.02;
    } else {
        e.kind = Element::Kind::Nmos;
        e.subtype = c.subtype.empty() ? "2N7000" : c.subtype;
        const bool isIrf540 = e.subtype == "IRF540N" || e.subtype == "IRF540";
        const bool is2N7000 = e.subtype == "2N7000";
        const double defVth = isIrf540 ? 3.0 : (is2N7000 ? 2.1 : 2.0);
        e.vth = c.param2 > 0.1 ? c.param2 : (c.nominal > 0.1 ? c.nominal : defVth);
        e.kp = isIrf540 ? 8.0 : (is2N7000 ? 0.12 : 0.2);
        e.lambda = isIrf540 ? 0.01 : 0.02;
    }
    return e;
}

static bool passiveGpeSeries(const LabBenchState& st) {
    if (!st.psu.on || !st.psu.ch1On || !st.psu.ch2On || st.psu.mode != 1 ||
        st.psu.rippleVrms != 0.0 || !st.externalPinVoltages.empty() ||
        (st.genPower && (st.gen.on || st.gen2.on))) return false;
    if (!st.dmm.probeR.empty() && !st.dmm.probeB.empty()) {
        const auto mode = parseDmmMode(st.dmm.mode);
        if (mode != DmmMode::DCV && mode != DmmMode::DCI) return false;
    }
    for (const auto& c : st.comps) {
        if (c.kind != "R" && c.kind != "SW" && c.kind != "POT" && c.kind != "NTC" &&
            c.kind != "LDR" && c.kind != "FUSE") return false;
        if (!c.lifted.empty() && c.lifted != "a" && c.lifted != "b") return false;
    }
    return true;
}

static double gpeLineCurrent(const std::vector<Element>& els, const Solution& dc, size_t src) {
    const auto& rs = els[src + 1];
    return (dc.V(rs.a) - dc.V(rs.b)) / rs.R;
}

// Check the *original* two limits even when trying a different active set.
// Probe capacitance is open at DC only. KCL includes the contact resistance,
// the probes' resistive paths, the meter, and shared return leads.
static bool gpeDcFeasible(const std::vector<Element>& els, const PsuState& psu, const Solution& dc) {
    if (!dc.ok || !dc.converged || els.size() < 4) return false;
    constexpr double volts = 1.e-8, amps = 1.e-9;
    std::map<std::string, double> balance;
    for (const size_t k : {0u, 2u}) {
        const auto& src = els[k];
        const auto& rs = els[k + 1];
        const double i = gpeLineCurrent(els, dc, k);
        const double e = dc.V(src.a) - dc.V(src.b);
        const double u = dc.V(rs.b) - dc.V(src.b);
        const double lim = PsuState::limitA(k == 0 ? psu.ilimit : psu.ch2Ilimit);
        if (!std::isfinite(i) || !std::isfinite(e) || !std::isfinite(u) ||
            i < -amps || i > lim + amps || u < -volts || e < -volts ||
            e > std::clamp(psu.voltage, 0.0, 32.0) + volts) return false;
        if (src.kind == Element::Kind::VSource) {
            const bool cc = std::find(dc.limited.begin(), dc.limited.end(), src.id) != dc.limited.end();
            if (cc ? std::abs(i - lim) > amps : std::abs(e - src.source.value) > volts) return false;
        } else if (src.kind != Element::Kind::Vcvs ||
                   std::abs(e - (dc.V(src.c) - dc.V(src.d))) > volts) return false;
        balance[src.a] -= i;
        balance[src.b] += i;
    }
    const double vLoad = dc.V(els[1].b) - dc.V(els[2].b);
    if (!std::isfinite(vLoad) || vLoad < -volts) return false;
    for (const auto& r : els) {
        if (r.kind != Element::Kind::Resistor || r.a == r.b) continue;
        const double i = (dc.V(r.a) - dc.V(r.b)) / r.R;
        if (!std::isfinite(i)) return false;
        balance[r.a] += i;
        balance[r.b] -= i;
    }
    // The reference node also absorbs the numerical 1 pS shunts in MNA.
    for (const auto& [node, residue] : balance)
        if (!std::isfinite(residue) || (node != "0" && std::abs(residue) > amps)) return false;
    return true;
}

static SeriesPolicy regulateSeries(std::vector<Element>& els, const LabBenchState& st, size_t gpeCount) {
    if (gpeCount >= 4 && st.psu.mode == 1 &&
        (!std::isfinite(st.psu.voltage) || !std::isfinite(st.psu.ilimit) ||
         !std::isfinite(st.psu.ch2Ilimit))) return SeriesPolicy::Invalid;
    if (trackUntappedSeries(els, st.psu, gpeCount)) return SeriesPolicy::Untapped;
    if (gpeCount < 4 || !passiveGpeSeries(st)) return SeriesPolicy::Normal;
    for (size_t k = gpeCount; k < els.size(); ++k) {
        const auto& r = els[k];
        if (r.kind == Element::Kind::Capacitor && (r.id == "SC1_C" || r.id == "SC2_C")) continue;
        if (r.kind != Element::Kind::Resistor || !std::isfinite(r.R) || r.R <= 0.0)
            return SeriesPolicy::Invalid;
    }
    if (gpeDcFeasible(els, st.psu, solveDC(els))) return SeriesPolicy::Checked;

    // The global limiter latches CC channels simultaneously. One can return
    // to CV when the other backs off. Try each such case; never accept a CV
    // candidate whose actual current exceeds its own original limit.
    for (const size_t cv : {0u, 2u}) {
        auto candidate = els;
        candidate[cv].ilimit.reset();
        if (gpeDcFeasible(candidate, st.psu, solveDC(candidate))) {
            els = std::move(candidate);
            return SeriesPolicy::FixedCv;
        }
    }

    // Neither independent regime is admissible. For this *linear DC network*
    // only, excite both EMFs at the same setpoint and choose the limiting
    // channel by the greater I_CV / I_limit. The other follows the master's
    // internal voltage; its output current still includes its distinct load.
    auto trial = els;
    trial[0].ilimit.reset();
    trial[2].ilimit.reset();
    const auto cv = solveDC(trial);
    if (!cv.ok || !cv.converged) return SeriesPolicy::Invalid;
    const double demand1 = gpeLineCurrent(els, cv, 0) / *els[0].ilimit;
    const double demand2 = gpeLineCurrent(els, cv, 2) / *els[2].ilimit;
    if (!std::isfinite(demand1) || !std::isfinite(demand2) ||
        std::max(demand1, demand2) <= 1.0) return SeriesPolicy::Invalid;
    const size_t master = demand1 >= demand2 ? 0u : 2u;
    trial = els;
    auto& follower = trial[2 - master];
    follower.kind = Element::Kind::Vcvs;
    follower.c = trial[master].a;
    follower.d = trial[master].b;
    follower.gain = 1.0;
    follower.ilimit.reset();
    if (!gpeDcFeasible(trial, st.psu, solveDC(trial))) return SeriesPolicy::Invalid;
    els = std::move(trial);
    return master == 0 ? SeriesPolicy::Master1 : SeriesPolicy::Master2;
}

// A trial is side-effect free. In DCV AUTO the next trial may require
// a different physical input resistor, not just a new display scale.
static SourceDesc makeGenSourceDesc(const GenState& cfg, double scale) {
    SourceDesc sd;
    sd.type = parseWaveType(cfg.wave);
    sd.freq = cfg.freq;
    sd.value = cfg.offset * scale;
    sd.vpp = cfg.vpp * scale;
    sd.offset = cfg.offset * scale;
    sd.phaseDeg = cfg.phaseDeg;
    sd.duty = cfg.duty;
    std::string mm = cfg.modMode;
    for (char& ch : mm) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (mm == "am") sd.modMode = SourceDesc::ModMode::AM;
    else if (mm == "dsbam" || mm == "dsb-am" || mm == "dsb_am") sd.modMode = SourceDesc::ModMode::DSBAM;
    else if (mm == "fm") sd.modMode = SourceDesc::ModMode::FM;
    else if (mm == "pm") sd.modMode = SourceDesc::ModMode::PM;
    else if (mm == "ask" || mm == "2ask") sd.modMode = SourceDesc::ModMode::ASK;
    else if (mm == "fsk" || mm == "2fsk") sd.modMode = SourceDesc::ModMode::FSK;
    else if (mm == "3fsk" || mm == "fsk3") sd.modMode = SourceDesc::ModMode::FSK3;
    else if (mm == "4fsk" || mm == "fsk4") sd.modMode = SourceDesc::ModMode::FSK4;
    else if (mm == "psk" || mm == "2psk") sd.modMode = SourceDesc::ModMode::PSK;
    else if (mm == "bpsk") sd.modMode = SourceDesc::ModMode::BPSK;
    else if (mm == "qpsk") sd.modMode = SourceDesc::ModMode::QPSK;
    else if (mm == "osk") sd.modMode = SourceDesc::ModMode::OSK;
    else if (mm == "pwm") sd.modMode = SourceDesc::ModMode::PWM;
    else sd.modMode = SourceDesc::ModMode::None;
    sd.modShape = cfg.modShape;
    sd.modFreqHz = cfg.modFreqHz;
    sd.modDepthPct = cfg.modDepthPct;
    sd.fmDevHz = cfg.fmDevHz;
    sd.pmDevDeg = cfg.pmDevDeg;
    sd.fskHopFreqHz = cfg.fskHopFreqHz;
    sd.fskHop2FreqHz = cfg.fskHop2FreqHz;
    sd.fskHop3FreqHz = cfg.fskHop3FreqHz;
    sd.askAmpVpp = cfg.askAmpVpp * scale;
    sd.oskTimeS = cfg.oskTimeS;
    sd.pwmDevDuty = cfg.pwmDevDuty;
    sd.rampSymmetry = cfg.rampSymmetry;
    sd.leadEdgeS = cfg.leadEdgeS;
    sd.trailEdgeS = cfg.trailEdgeS;
    sd.sweepOn = cfg.sweepOn;
    sd.sweepLog = cfg.sweepLog;
    sd.sweepStartHz = cfg.sweepStartHz;
    sd.sweepStopHz = cfg.sweepStopHz;
    sd.sweepTimeS = cfg.sweepTimeS;
    sd.sweepRetTimeS = cfg.sweepRetTimeS;
    sd.sweepHoldTimeS = cfg.sweepHoldTimeS;
    sd.burstOn = cfg.burstOn;
    sd.burstCycles = cfg.burstCycles;
    sd.burstPeriodS = cfg.burstPeriodS;
    sd.burstPhaseDeg = cfg.burstPhaseDeg;
    sd.burstMode = cfg.burstMode;
    sd.gatePolarityPos = cfg.gatePolarityPos;
    sd.trigSource = cfg.trigSource;
    sd.manualTrigSeq = cfg.manualTrigSeq;
    sd.arbPreset = cfg.arbPreset;
    sd.harmonicOrder = cfg.harmonicOrder;
    sd.harmonicType = cfg.harmonicType;
    sd.harmonicAmpRatio = cfg.harmonicAmpRatio;
    sd.harmonicPhaseDeg = cfg.harmonicPhaseDeg;
    return sd;
}

template<class Canonical>
static void stampBenchGenerators(std::vector<Element>& els, const LabBenchState& st, Canonical& CN) {
    auto stampGenerator = [&](const GenState& cfg, const std::string& id) {
        if (!st.genPower || !cfg.on) return;
        Element g; g.id = id + "_V"; g.kind = Element::Kind::VSource;
        g.a = id + "_INT"; g.b = CN("GEN_GND");
        const double scale = cfg.load50 ? 2.0 : 1.0;
        g.source = makeGenSourceDesc(cfg, scale);
        els.push_back(g);
        Element rg; rg.id = id + "_RS"; rg.kind = Element::Kind::Resistor;
        rg.a = g.a; rg.b = CN(id + "_OUT"); rg.R = 50.0;
        els.push_back(rg);
    };
    stampGenerator(st.gen, "GEN");
    stampGenerator(st.gen2, "GEN2");
}

// GDM-834X Rev D p.153: 500 ohm and 5 kOhm share a source. Only
// 50 MOhm has a parallel 10 MOhm path; it loads the DUT and must
// be de-embedded when converting terminal voltage back to resistance.
struct MeterExcitation {
    double current;
    double compliance;
    double parallel;
    double resistance(double voltage) const {
        const double atDut=current-(parallel>0. ? voltage/parallel : 0.);
        return atDut>0. ? voltage/atDut : std::numeric_limits<double>::infinity();
    }
};
static MeterExcitation ohmsDrive(double fs) {
    if (fs<=5.e3) return {.00083,6.,0.};
    if (fs<=5.e4) return {83.e-6,6.,0.};
    if (fs<=5.e5) return {8.3e-6,6.,0.};
    if (fs<=5.e6) return {830.e-9,6.,0.};
    return {560.e-9,5.5,1.e7};
}

static constexpr char kDmm2BurdenId[] = "DMM_AUX_BURDEN";
static constexpr double kDmm2FullScaleA = .05;
static constexpr double kDmm2ShuntOhms = 1.;

template<class Canonical>
static bool stampDmm2(std::vector<Element>& els, const Dmm2State& d, Canonical& CN,
                      LabBenchOutput& out) {
    if (!d.installed) return false;
    if (d.fuseOpen) {
        out.warnings.push_back("GDM 2: fusible virtual de mA abierto");
        return false;
    }
    if (d.probeR.empty() && d.probeB.empty()) return false;
    if (d.probeR.empty() || d.probeB.empty() ||
        !validDmm2Endpoint(d.probeR) || !validDmm2Endpoint(d.probeB)) {
        out.warnings.push_back("GDM 2: hacen falta dos contactos válidos de protoboard");
        return false;
    }
    const auto hi = CN(d.probeR), com = CN(d.probeB);
    if (hi == com) {
        out.warnings.push_back("GDM 2: puntas en el mismo nodo; no está en serie");
        return false;
    }
    if (std::any_of(els.begin(), els.end(), [](const Element& e) {
        return dmm2ElementIdReserved(e.id);
    })) {
        out.warnings.push_back("GDM 2: una pieza o cable usa la identificación reservada DMM_AUX_BURDEN");
        return false;
    }
    Element burden;
    burden.id=kDmm2BurdenId; burden.kind=Element::Kind::Resistor;
    burden.a=hi; burden.b=com; burden.R=kDmm2ShuntOhms;
    els.push_back(std::move(burden));
    return true;
}

struct MeterLoads {
    DmmMode mode;
    MeterExcitation probeDrive;
    double shunt;
    bool dmm2Stamped;
};

// Same physical clips, probe RC, test source and jack burden in the bench,
// exported deck and AC linearization. Hiding CH2 is not unplugging it.
template<class Canonical>
static MeterLoads stampBenchMeters(std::vector<Element>& els, const LabBenchState& st, Canonical& CN,
                                   bool genGndWired, double autoFloor, LabBenchOutput& out) {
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

    // DMM GDM-8341 dentro del circuito (con impedancia o shunt real del rango; borne V, 0.5 A o 10 A/12 A)
    DmmMode dm = parseDmmMode(st.dmm.mode);
    const bool wantsI = dm==DmmMode::DCI || dm==DmmMode::ACI || dm==DmmMode::DCACI;
    const bool freqCurrentJack = (dm == DmmMode::FREQ) && (st.dmm.freqInJack == "500mA" || st.dmm.freqInJack == "10A");
    const bool highJack = st.dmm.highJack && !st.dmm.lowJack;
    const bool lowJack = st.dmm.lowJack;
    const bool currentJack = lowJack || highJack;
    const double fs=dm==DmmMode::OHM && st.dmm.manualFullScale>0.
        ? measureDmm(0.,dm,st.dmm.manualFullScale).fullScale : autoFloor;
    const MeterExcitation probeDrive=dm==DmmMode::OHM ? ohmsDrive(fs) : MeterExcitation{.00083,6.,0.};
    const bool bothLeads = !st.dmm.probeR.empty() && !st.dmm.probeB.empty();
    const bool wantsCurrentJack = wantsI || freqCurrentJack;
    const bool freqJackMismatch = freqCurrentJack &&
        ((st.dmm.freqInJack == "500mA" && !lowJack) || (st.dmm.freqInJack == "10A" && !highJack));
    out.jackMismatch = bothLeads && ((wantsCurrentJack != currentJack) || freqJackMismatch);
    const double shunt = highJack
        ? dmmShuntOhms(10.0) // 0.01 Ohm (GDM-8341 Rev. D p. 151)
        : dmmShuntOhms(st.dmm.manualFullScale>0 && st.dmm.manualFullScale<=.5 && wantsI
                       ? st.dmm.manualFullScale : .05);
    const bool activeFuseOpen = (lowJack && st.dmm.fuseOpen) || (highJack && st.dmm.fuse12AOpen);
    if (st.dmm.fuseOpen) out.warnings.push_back("Fusible virtual de mA abierto");
    if (st.dmm.fuse12AOpen) out.warnings.push_back("Fusible virtual de 12 A abierto");
    if (out.jackMismatch) out.warnings.push_back("Función y borne no coinciden: revise las puntas");
    if (st.dmm.probeR.empty()!=st.dmm.probeB.empty()) out.warnings.push_back("Falta una punta del multímetro");
    if (bothLeads) {
        std::string nr = CN(st.dmm.probeR), nb = CN(st.dmm.probeB);
        if (nr != nb) {
            out.dmmConnected = !out.jackMismatch && !activeFuseOpen;
            if (currentJack) {
                if (!activeFuseOpen) {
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
                e.R = dcvBenchLoad(st.dmm.manualFullScale, autoFloor, st.dmm.highInputZ);
                if (dm == DmmMode::ACV || dm == DmmMode::DBM || dm == DmmMode::DCACV) {
                    // GW Instek GDM-834X p.152: primary ACV 1 MΩ || 100 pF.
                    // Stamp once, independently of range/REL and secondary display selection.
                    e.R = 1.e6;
                    Element c; c.id="DMM_CIN"; c.kind=Element::Kind::Capacitor;
                    c.a=nr; c.b=nb; c.C=100.e-12; els.push_back(c);
                }
                els.push_back(e);
            } else if (dm == DmmMode::DIODE || dm == DmmMode::CONT || dm == DmmMode::OHM) {
                // GDM-834X Rev D p.153: DIODE and CONT use 0.83 mA with ~6 V
                // open-circuit voltage (5.5 V belongs to the 50 MOhm range).
                // The series ballast is a model parameter, not a specified burden.
                const std::string nInt = "DMM_ITEST_INT";
                Element vs; vs.id = "DMM_ITEST"; vs.kind = Element::Kind::VSource; vs.a = nInt; vs.b = nb;
                vs.source.type = SourceDesc::Type::Dc; vs.source.value=probeDrive.compliance; vs.ilimit=probeDrive.current;
                Element rs; rs.id = "DMM_ITEST_RS"; rs.kind = Element::Kind::Resistor; rs.a = nInt; rs.b = nr; rs.R = 10.0;
                els.push_back(vs); els.push_back(rs);
                if (probeDrive.parallel>0.) {
                    Element rp; rp.id="DMM_ITEST_RP"; rp.kind=Element::Kind::Resistor;
                    rp.a=nr; rp.b=nb; rp.R=probeDrive.parallel;
                    els.push_back(rp);
                }
            }
        } else {
            // Two tips on the same continuous strip measure a short, not an
            // unplugged lead. No probe branch is needed across an ideal wire.
            // Do not turn two unresolved labels (or atoi aliases) into a PASS.
            const auto contact = [&](const std::string& ep) {
                if (!breadboard::verify_detail::label(ep)) return false;
                if (ep.starts_with("H:") || ep.starts_with("RAIL:")) {
                    bool rail=false;
                    int column=0, row=0;
                    return breadboard::verify_detail::decode(ep,rail,column,row);
                }
                if (st.externalPinVoltages.contains(ep)) return true;
                for (const auto& w : st.wires)
                    if (ep==w.a || ep==w.b) return true;
                for (const auto& c : st.comps)
                    if ((ep==c.a && !c.pinADisconnected && c.lifted!="a") ||
                        (ep==c.b && !c.pinBDisconnected && c.lifted!="b") ||
                        ep==c.c || ep==c.d || ep==c.e) return true;
                return false;
            };
            const bool canReadZero=(dm==DmmMode::DCV && st.dmm.mode=="DCV") ||
                dm==DmmMode::ACV || dm==DmmMode::OHM || dm==DmmMode::CONT || dm==DmmMode::DIODE;
            out.dmmConnected = !currentJack && !out.jackMismatch && canReadZero &&
                contact(st.dmm.probeR) && contact(st.dmm.probeB);
            out.warnings.push_back(out.dmmConnected ? "Puntas en el mismo nodo: diferencia nula"
                                                    : "Puntas sin par de medida válido");
        }
    }
    const bool dmm2Stamped = stampDmm2(els, st.dmm2, CN, out);
    return {dm, probeDrive, shunt, dmm2Stamped};
}

// AUTO may change the DCV input impedance or the resistance test current.
// Use the converged range before freezing an exported or linearized circuit.
template<class Canonical>
static bool stampResolvedMeters(std::vector<Element>& els, const LabBenchState& st, Canonical& CN,
                                bool genGndWired) {
    const auto& dmm = st.dmm;
    double floor = 0.0;
    const bool ohms=parseDmmMode(dmm.mode)==DmmMode::OHM;
    std::optional<LabBenchOutput> operatingPoint;
    if (!dmm.lowJack && (dmm.mode=="DCV" || ohms) && dmm.manualFullScale<=0. &&
        !dmm.probeR.empty() && !dmm.probeB.empty() && CN(dmm.probeR) != CN(dmm.probeB)) {
        operatingPoint=solveBench(st);
        const auto& measured=*operatingPoint;
        if (!measured.ok || !measured.dc.ok || !measured.dc.converged || !measured.dmmConnected) return false;
        if (!ohms && (!std::isfinite(measured.dmmMain.inputOhms) || measured.dmmMain.inputOhms<=0.)) return false;
        floor=measured.dmmMain.fullScale>0. ? measured.dmmMain.fullScale : (ohms ? 5.e7 : 1000.);
    }
    LabBenchOutput unused;
    const auto firstMeter = els.size();
    stampBenchMeters(els, st, CN, genGndWired, floor, unused);
    // SPICE voltage cards and AC linearization do not implement Element::ilimit.
    // Freeze the GDM in the actual DC regime, just like the embedded backend.
    // Otherwise a 1 kOhm DUT would see ~5.94 mA instead of 0.83 mA.
    for (size_t k = firstMeter; k < els.size(); ++k) {
        auto& test = els[k];
        if (test.id != "DMM_ITEST" || test.kind != Element::Kind::VSource || !test.ilimit) continue;
        if (!operatingPoint) operatingPoint=solveBench(st);
        const auto& measured=*operatingPoint;
        const auto& dc = measured.dc;
        if (!measured.ok || !measured.dmmConnected || !dc.ok || !dc.converged) return false;
        if (std::find(dc.limited.begin(),dc.limited.end(),test.id) != dc.limited.end()) {
            const auto current = dc.currents.find(test.id);
            if (current == dc.currents.end() || !std::isfinite(current->second)) return false;
            test.kind = Element::Kind::ISource;
            test.I = -current->second; // SPICE: positive current flows from a to b.
        }
        test.ilimit.reset();
    }
    return true;
}

// A missing terminal is not an ideal return. Both endpoints must exist in the
// solved netlist, not merely in a preallocated zero-filled acquisition vector.
static bool hasTraceAt(const TransientResult& tr, const std::string& node, int steps) {
    const auto it = tr.traces.find(node);
    return tr.ok && tr.final.ok && tr.final.converged && !node.empty() &&
           tr.final.nodeV.contains(node) && it != tr.traces.end() &&
           it->second.size() == static_cast<size_t>(steps) + 1 &&
           std::all_of(it->second.begin(), it->second.end(), [](double v) { return std::isfinite(v); });
}

static LabBenchOutput solveBenchAtMeterFloor(const LabBenchState& st, double autoFloor,
                                            const hdg3000b::Out1Fsk* fsk) {
    LabBenchOutput out;
    out.solverCheck.within1Pct = false;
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
    const auto refCanon = benchReference(st, canonOf, psuCh1NegWired, psuCh2NegWired,
                                         genGndWired, ardGndWired);

    auto CN = [&](const std::string& ep) -> std::string {
        std::string raw = rawNetOfEndpoint(ep);
        auto it = canonOf.find(raw);
        std::string c = it == canonOf.end() ? uf.find(raw) : it->second;
        return c == refCanon ? std::string("0") : c;
    };

    std::vector<Element> els;
    stampBenchGpe(els, st, CN);
    // GPE-2323 green GND binding post is bonded to chassis PE ("0") when wired.
    {
        bool psuGndWired = false;
        for (const auto& w : st.wires) {
            if (rawNetOfEndpoint(w.a) == "PSU_GND" || rawNetOfEndpoint(w.b) == "PSU_GND") {
                psuGndWired = true;
                break;
            }
        }
        const std::string nPe = CN("PSU_GND");
        if (psuGndWired && nPe != "0") {
            Element pe; pe.id = "PSU_PE_BOND"; pe.kind = Element::Kind::Resistor;
            pe.a = nPe; pe.b = "0"; pe.R = 0.01;
            els.push_back(pe);
        }
    }
    const size_t gpeCount = els.size();
    stampBenchGenerators(els, st, CN);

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

    auto isOpenCircuitFault = [](const std::string& f) {
        return f == "burned" || f == "led_burned" || f == "fuse_blown" ||
               f == "reverse" || f == "overvoltage" ||
               f == "fault_resistor_burned" || f == "fault_fuse_blown" ||
               f == "fault_broken_trace" || f == "fault_reverse_polarity";
    };

    bool anyDiode = false;
    for (const auto& c : st.comps) {
        const bool discA = c.pinADisconnected || c.lifted == "a";
        const bool discB = c.pinBDisconnected || c.lifted == "b";
        if (discA || discB) {
            out.warnings.push_back("Componente " + c.id + ": patilla desconectada (circuito abierto en rama)");
            continue;
        }
        std::string na = CN(c.a), nb = CN(c.b);
        double val = c.actual > 0.0 ? c.actual : c.nominal;
        double effEsr = c.esr;
        if (!c.failure.empty()) {
            if (isOpenCircuitFault(c.failure)) {
                continue;
            }
            if (c.failure == "fault_solder_bridge") {
                Element sh; sh.id = c.id; sh.kind = Element::Kind::Resistor;
                sh.a = na; sh.b = nb; sh.R = 0.08;
                els.push_back(sh);
                continue;
            }
            if (c.failure == "fault_transistor_failed" || c.failure == "fault_mosfet_overheat") {
                const std::string nTarget = !c.c.empty() ? CN(c.c) : nb;
                Element sh; sh.id = c.id; sh.kind = Element::Kind::Resistor;
                sh.a = na; sh.b = nTarget;
                sh.R = (c.failure == "fault_mosfet_overheat") ? 0.15 : 2.0;
                els.push_back(sh);
                continue;
            }
            if (c.failure == "fault_cold_solder") {
                const std::string coldNode = c.id + "_COLD";
                Element rCold; rCold.id = c.id + "_COLD_R"; rCold.kind = Element::Kind::Resistor;
                rCold.a = na; rCold.b = coldNode; rCold.R = 47.0;
                els.push_back(rCold);
                na = coldNode;
            } else if (c.failure == "fault_capacitor_damaged") {
                effEsr = std::max(0.2, c.esr) * 15.0;
                Element rLeak; rLeak.id = c.id + "_LEAK"; rLeak.kind = Element::Kind::Resistor;
                rLeak.a = na; rLeak.b = nb; rLeak.R = 500.0;
                els.push_back(rLeak);
            } else if (c.failure == "fault_esd_damage") {
                const std::string nLeakA = !c.c.empty() ? nb : na;
                const std::string nLeakB = !c.c.empty() ? CN(c.c) : nb;
                Element rEsd; rEsd.id = c.id + "_ESD"; rEsd.kind = Element::Kind::Resistor;
                rEsd.a = nLeakA; rEsd.b = nLeakB; rEsd.R = 2200.0;
                els.push_back(rEsd);
            } else if (c.failure == "fault_battery_degraded" || c.failure == "fault_transformer_damaged") {
                const std::string degNode = c.id + "_DEG";
                Element rDeg; rDeg.id = c.id + "_DEG_R"; rDeg.kind = Element::Kind::Resistor;
                rDeg.a = na; rDeg.b = degNode;
                rDeg.R = (c.failure == "fault_battery_degraded") ? 12.0 : 25.0;
                els.push_back(rDeg);
                na = degNode;
            } else if (c.failure == "fault_motor_stalled") {
                Element rStall; rStall.id = c.id; rStall.kind = Element::Kind::Resistor;
                rStall.a = na; rStall.b = nb; rStall.R = 2.0;
                els.push_back(rStall);
                continue;
            } else if (c.failure == "fault_emi_noise") {
                Element vEmi; vEmi.id = c.id + "_EMI"; vEmi.kind = Element::Kind::VSource;
                const std::string emiNode = c.id + "_EMI_N";
                vEmi.a = emiNode; vEmi.b = na;
                vEmi.source.type = SourceDesc::Type::Sine;
                vEmi.source.vpp = 2.0 * 0.15 * 1.41421356237;
                vEmi.source.freq = 60.0;
                els.push_back(vEmi);
                na = emiNode;
            } else {
                continue;
            }
        }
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
            stampPot(els, c, na, c.c.empty() ? c.id + "_WIPER" : CN(c.c), nb);
        } else if (c.kind == "C" || c.kind == "CP") {
            std::string mid = c.id + "_ESR";
            Element es; es.id = mid + "_r"; es.kind = Element::Kind::Resistor; es.a = na; es.b = mid; es.R = effEsr;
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
            const bool is1N400x = (c.subtype == "1N4001" || c.subtype == "1N4001G" || c.subtype == "1N4002" ||
                                   c.subtype == "1N4003" || c.subtype == "1N4004" || c.subtype == "1N4005" ||
                                   c.subtype == "1N4006" || c.subtype == "1N4007");
            if (is1N400x) {
                e.Is = 1.41e-8;
                e.n = 1.98;
                e.cjo = 26e-12;
            } else if (c.subtype == "1N4148" || c.subtype == "1N914" || c.subtype.empty()) {
                e.Is = 2.52e-9;
                e.n = 1.752;
                e.cjo = 4e-12;
            }
            els.push_back(e);
        } else if (c.kind == "ZENER") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Zener; e.a = na; e.b = nb;
            e.Vz = c.param2 > 0.5 ? c.param2 : (c.nominal > 0.5 ? c.nominal : 5.1);
            e.subtype = c.subtype.empty() ? "1N4733A" : c.subtype;
            if (e.subtype == "1N4733A") {
                e.Rz = 7.0;
                e.cjo = 180e-12;
            }
            els.push_back(e);
        } else if (c.kind == "BJT_NPN" || c.kind == "BJT_PNP") {
            anyDiode = true;
            Element e; e.id = c.id;
            e.kind = (c.kind == "BJT_NPN") ? Element::Kind::BjtNpn : Element::Kind::BjtPnp;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.Is = 1e-14;
            e.subtype = c.subtype.empty() ? (c.kind == "BJT_NPN" ? "2N2222" : "2N3906") : c.subtype;
            double defaultBeta = 150.0;
            if (e.subtype == "2N3904" || e.subtype == "2N2222" || e.subtype == "2N2222A" || e.subtype == "P2N2222A") defaultBeta = 180.0;
            else if (e.subtype == "BC547" || e.subtype == "BC547B") defaultBeta = 260.0;
            else if (e.subtype == "2N3906") defaultBeta = 160.0;
            e.betaF = c.param2 > 1.0 ? c.param2 : (c.nominal > 1.0 ? c.nominal : defaultBeta);
            els.push_back(e);
        } else if (c.kind == "NMOS" || c.kind == "PMOS") {
            anyDiode = true;
            els.push_back(benchMosfet(c, na, nb, c.c.empty() ? "0" : CN(c.c)));
        } else if (c.kind == "VCVS" || c.kind == "VCCS" || c.kind == "CCVS" || c.kind == "CCCS") {
            Element e; e.id = c.id;
            if (c.kind == "VCVS") e.kind = Element::Kind::Vcvs;
            else if (c.kind == "VCCS") e.kind = Element::Kind::Vccs;
            else if (c.kind == "CCVS") e.kind = Element::Kind::Ccvs;
            else e.kind = Element::Kind::Cccs;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? "0" : CN(c.c);
            e.d = c.d.empty() ? "0" : CN(c.d);
            e.gain = (c.param2 != 0.0) ? c.param2 : c.nominal;
            e.subtype = c.subtype.empty() ? c.kind : c.subtype;
            els.push_back(e);
        } else if (c.kind == "TRAFO") {
            Element e; e.id = c.id; e.kind = Element::Kind::Transformer;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? (c.id + "_S1") : CN(c.c);
            e.d = c.d.empty() ? "0" : CN(c.d);
            e.turnsRatio = c.nominal > 1e-4 ? c.nominal : 0.5;
            e.kCoupling = (c.param2 > 0.0 && c.param2 < 1.0) ? c.param2 : 0.995;
            e.L = 2.0;
            e.L2 = e.L * e.turnsRatio * e.turnsRatio;
            e.rWinding = std::max(0.05, c.esr);
            e.subtype = c.subtype.empty() ? "TRAFO" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "SCR") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Scr;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? "" : CN(c.c);
            e.iGateTrig = (c.nominal > 1e-6 && c.nominal < 0.5) ? c.nominal : 5e-4;
            e.iHold = (c.param2 > 1e-6 && c.param2 < 0.5) ? c.param2 : 5e-3;
            e.subtype = c.subtype.empty() ? "2N5060" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "SCHOTTKY") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::SchottkyDiode;
            e.a = na; e.b = nb;
            e.subtype = c.subtype.empty() ? "1N5819" : c.subtype;
            if (e.subtype == "1N5817") { e.Is = 3.2e-5; e.n = 1.06; e.cjo = 110e-12; }
            else if (e.subtype == "1N5818") { e.Is = 2.4e-5; e.n = 1.07; e.cjo = 110e-12; }
            else if (e.subtype == "1N5819") { e.Is = 1.8e-5; e.n = 1.08; e.cjo = 110e-12; }
            els.push_back(e);
        } else if (c.kind == "VARACTOR") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Varactor;
            e.a = na; e.b = nb;
            if (c.nominal > 1e-15 && c.nominal < 1e-6) e.cjo = c.nominal;
            e.subtype = c.subtype.empty() ? "BB139" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "JFET") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::JfetN;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.subtype = c.subtype.empty() ? "2N5457" : c.subtype;
            const double defVth = (e.subtype == "J201") ? 0.8 : (e.subtype == "J113") ? 1.8 : 2.5;
            e.vth = c.param2 > 0.1 ? c.param2 : defVth;
            const double defKp = (e.subtype == "2N5457") ? 4.8e-4
                               : (e.subtype == "J201")   ? 9.375e-4
                               : (e.subtype == "J113")   ? 1.54e-3
                                                         : 1.5e-3;
            e.kp = (c.nominal > 1e-7 && c.nominal < 1.0) ? c.nominal : defKp;
            els.push_back(e);
        } else if (c.kind == "IGBT") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Igbt;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.vth = c.param2 > 0.5 ? c.param2 : 4.0;
            e.kp = c.nominal > 1e-3 ? c.nominal : 1.0;
            e.vDrop = 1.2;
            e.subtype = c.subtype.empty() ? "IRG4BC20U" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "TRIAC") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Triac;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "" : CN(c.c);
            e.iGateTrig = (c.nominal > 1e-6 && c.nominal < 0.5) ? c.nominal : 5e-4;
            e.iHold = (c.param2 > 1e-6 && c.param2 < 0.5) ? c.param2 : 5e-3;
            e.subtype = c.subtype.empty() ? "BT136" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "REGULATOR") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Regulator;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            e.subtype = c.subtype.empty() ? "LM7805" : c.subtype;
            double defVreg = 5.0;
            double defDrop = 1.7;
            if (e.subtype == "LM7805") { defVreg = 5.0; defDrop = 2.0; }
            else if (e.subtype == "LM7809") { defVreg = 9.0; defDrop = 2.0; }
            else if (e.subtype == "LM7812") { defVreg = 12.0; defDrop = 2.0; }
            else if (e.subtype == "LM7815") { defVreg = 15.0; defDrop = 2.0; }
            else if (e.subtype == "LM317") { defVreg = 1.25; defDrop = 2.0; }
            else if (e.subtype == "TL431") { defVreg = 2.495; defDrop = 0.5; }
            e.vReg = c.nominal > 0.5 ? c.nominal : defVreg;
            e.vDrop = c.param2 > 0.05 ? c.param2 : defDrop;
            if (st.transistorLevelIcs && (e.subtype == "LM7805_TX" || e.subtype == "LM7812_TX" || e.subtype == "LM7809_TX" || e.subtype == "LM7815_TX")) {
                auto expanded = expandCircuitToTransistorLevel({e});
                els.insert(els.end(), expanded.begin(), expanded.end());
            } else {
                els.push_back(e);
            }
        } else if (c.kind == "SHUNT") {
            const double rShunt = std::max(1e-4, c.actual > 0.0 ? c.actual : (c.nominal > 0.0 ? c.nominal : 0.1));
            const bool kelvin = !c.c.empty() || !c.d.empty();
            if (kelvin) {
                // 4-wire Kelvin shunt: force terminals (a,b) carry 5 mOhm lead resistance;
                // sense terminals (c,d) tap directly across the precision manganin element.
                const std::string mA = c.id + "_KA";
                const std::string mB = c.id + "_KB";
                Element rfa; rfa.id = c.id + "_FA"; rfa.kind = Element::Kind::Resistor; rfa.a = na; rfa.b = mA; rfa.R = 5e-3;
                Element rfb; rfb.id = c.id + "_FB"; rfb.kind = Element::Kind::Resistor; rfb.a = mB; rfb.b = nb; rfb.R = 5e-3;
                Element rs; rs.id = c.id; rs.kind = Element::Kind::Resistor; rs.a = mA; rs.b = mB; rs.R = rShunt;
                rs.subtype = c.subtype.empty() ? "KELVIN_4W" : c.subtype;
                els.push_back(rfa); els.push_back(rfb); els.push_back(rs);
                if (!c.c.empty()) {
                    Element rsc; rsc.id = c.id + "_SC"; rsc.kind = Element::Kind::Resistor; rsc.a = CN(c.c); rsc.b = mA; rsc.R = 1e-3;
                    els.push_back(rsc);
                }
                if (!c.d.empty()) {
                    Element rsd; rsd.id = c.id + "_SD"; rsd.kind = Element::Kind::Resistor; rsd.a = CN(c.d); rsd.b = mB; rsd.R = 1e-3;
                    els.push_back(rsd);
                }
            } else {
                Element e; e.id = c.id; e.kind = Element::Kind::Resistor;
                e.a = na; e.b = nb; e.R = rShunt;
                e.subtype = c.subtype.empty() ? "KELVIN_4W" : c.subtype;
                els.push_back(e);
            }
        } else if (c.kind == "XTAL") {
            // Butterworth-Van Dyke (BVD) quartz resonator: series motional Rm-Lm-Cm || shunt C0.
            const double f0 = (c.nominal > 1e3 && std::isfinite(c.nominal)) ? c.nominal : 16e6;
            const double w0 = 6.28318530717958647692 * f0;
            const double rm = (c.esr > 1.0 && std::isfinite(c.esr)) ? c.esr : 25.0;
            const double q = (c.param2 > 100.0 && std::isfinite(c.param2)) ? c.param2 : 20000.0;
            const double lm = (q * rm) / w0;
            const double cm = 1.0 / (w0 * w0 * lm);
            const double c0 = 5e-12;
            const std::string n1 = c.id + "_XM1";
            const std::string n2 = c.id + "_XM2";
            Element er; er.id = c.id + "_RM"; er.kind = Element::Kind::Resistor; er.a = na; er.b = n1; er.R = rm;
            Element el; el.id = c.id + "_LM"; el.kind = Element::Kind::Inductor; el.a = n1; el.b = n2; el.L = lm;
            Element ec; ec.id = c.id + "_CM"; ec.kind = Element::Kind::Capacitor; ec.a = n2; ec.b = nb; ec.C = cm;
            Element e0; e0.id = c.id + "_C0"; e0.kind = Element::Kind::Capacitor; e0.a = na; e0.b = nb; e0.C = c0;
            // High-impedance shunt leakage across pins only (never across Cm, where X_Cm^2/R adds spurious motional ESR;
            // n2 is already DC-anchored to na via Rm + Lm).
            Element rb2; rb2.id = c.id + "_BLEED"; rb2.kind = Element::Kind::Resistor; rb2.a = na; rb2.b = nb; rb2.R = 1e12;
            els.push_back(er); els.push_back(el); els.push_back(ec); els.push_back(e0); els.push_back(rb2);
        } else if (c.kind == "BATTERY") {
            // Portable DC cell/battery (e.g. Proyecto 1 0..5 V / 9 V) with internal resistance.
            const double vb = (c.nominal >= 0.0 && std::isfinite(c.nominal)) ? c.nominal : 9.0;
            const double rInt = (c.param2 > 1e-3 && std::isfinite(c.param2)) ? c.param2 : 0.25;
            const std::string nInt = c.id + "_BINT";
            Element vs; vs.id = c.id; vs.kind = Element::Kind::VSource; vs.a = nInt; vs.b = nb;
            vs.source.type = SourceDesc::Type::Dc; vs.source.value = vb;
            vs.ilimit = (c.ratingA > 0.05 && std::isfinite(c.ratingA)) ? c.ratingA : 2.0;
            Element rs; rs.id = c.id + "_RINT"; rs.kind = Element::Kind::Resistor; rs.a = nInt; rs.b = na; rs.R = rInt;
            els.push_back(vs); els.push_back(rs);
        } else if (c.kind == "PV_PANEL") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::PvCell;
            e.a = na; e.b = nb;
            e.iPhoto = c.nominal > 1e-4 ? c.nominal : 1.0;
            e.cellsSeries = (c.param2 > 0.5) ? std::max(1.0, std::round(c.param2 / 0.6)) : 36.0;
            e.irradianceWm2 = std::max(0.0, st.irradianceWm2);
            e.tempC = st.sensorC;
            e.rSeries = std::max(0.05, c.esr > 0.0 ? c.esr : 0.35);
            e.rShunt = 200.0;
            e.subtype = c.subtype.empty() ? "36CELL" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "OPAMP") {
            anyDiode = true;
            const std::string nOut = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            const std::string nVpp = c.d.empty() ? (c.id + "_VPP") : CN(c.d);
            const std::string nVmm = c.e.empty() ? (c.id + "_VMM") : CN(c.e);
            if (st.transistorLevelIcs &&
                (c.subtype == "LM741_20BJT" || c.subtype == "TL081" || c.subtype == "TL072" || c.subtype == "TL081_16T") &&
                !c.a.empty() && !c.b.empty() && !c.c.empty() && !c.d.empty() && !c.e.empty()) {
                // Full catalog transistor core: 20-BJT uA741 or 16-T JFET/BJT TL081/TL072.
                Element oa;
                oa.id = c.id; oa.kind = Element::Kind::OpAmp;
                oa.subtype = (c.subtype == "LM741_20BJT") ? "LM741" : "TL081";
                oa.a = na; oa.b = nb; oa.c = nOut; oa.d = nVpp; oa.e = nVmm;
                const auto expanded = expandCircuitToTransistorLevel({oa});
                els.insert(els.end(), expanded.begin(), expanded.end());
            } else if (st.transistorLevelIcs) {
                // Real-time opt-in transistor-level differential pair + VAS + class-AB push-pull stage
                const std::string p = c.id + "_TX_";
                if (c.d.empty()) {
                    Element vp; vp.id = p + "VP"; vp.kind = Element::Kind::VSource; vp.a = nVpp; vp.b = "0";
                    vp.source.type = SourceDesc::Type::Dc; vp.source.value = 15.0; els.push_back(vp);
                }
                if (c.e.empty()) {
                    Element vm; vm.id = p + "VM"; vm.kind = Element::Kind::VSource; vm.a = nVmm; vm.b = "0";
                    vm.source.type = SourceDesc::Type::Dc; vm.source.value = -15.0; els.push_back(vm);
                }
                const std::string nTail = p + "TAIL", nC1 = p + "C1", nC2 = p + "C2", nVas = p + "VAS";
                // Input differential pair Q1/Q2 (NPN) with resistive tail & collector loads
                Element q1; q1.id = p + "Q1"; q1.kind = Element::Kind::BjtNpn; q1.a = nC1; q1.b = na; q1.c = nTail; q1.betaF = 200.0; els.push_back(q1);
                Element q2; q2.id = p + "Q2"; q2.kind = Element::Kind::BjtNpn; q2.a = nC2; q2.b = nb; q2.c = nTail; q2.betaF = 200.0; els.push_back(q2);
                Element rTail; rTail.id = p + "RT"; rTail.kind = Element::Kind::Resistor; rTail.a = nTail; rTail.b = nVmm; rTail.R = 15000.0; els.push_back(rTail);
                Element rC1; rC1.id = p + "RC1"; rC1.kind = Element::Kind::Resistor; rC1.a = nVpp; rC1.b = nC1; rC1.R = 10000.0; els.push_back(rC1);
                Element rC2; rC2.id = p + "RC2"; rC2.kind = Element::Kind::Resistor; rC2.a = nVpp; rC2.b = nC2; rC2.R = 10000.0; els.push_back(rC2);
                // Voltage Amplification Stage Q3 (PNP common-emitter driven by nC1: Q1 inverts V+, Q3 inverts again -> non-inverting V+ to OUT)
                Element q3; q3.id = p + "Q3"; q3.kind = Element::Kind::BjtPnp; q3.a = nVas; q3.b = nC1; q3.c = nVpp; q3.betaF = 150.0; els.push_back(q3);
                Element rVas; rVas.id = p + "RVAS"; rVas.kind = Element::Kind::Resistor; rVas.a = nVas; rVas.b = nVmm; rVas.R = 10000.0; els.push_back(rVas);
                // Class-AB push-pull output stage Q4 (NPN) + Q5 (PNP)
                Element q4; q4.id = p + "Q4"; q4.kind = Element::Kind::BjtNpn; q4.a = nVpp; q4.b = nVas; q4.c = nOut; q4.betaF = 120.0; els.push_back(q4);
                Element q5; q5.id = p + "Q5"; q5.kind = Element::Kind::BjtPnp; q5.a = nVmm; q5.b = nVas; q5.c = nOut; q5.betaF = 120.0; els.push_back(q5);
            } else {
                Element e; e.id = c.id; e.kind = Element::Kind::OpAmp;
                e.a = na; e.b = nb; e.c = nOut;
                if (!c.d.empty()) e.d = nVpp;
                if (!c.e.empty()) e.e = nVmm;
                e.subtype = c.subtype.empty() ? "LM741" : c.subtype;
                double defGain = 2e5;
                if (e.subtype == "TL081" || e.subtype == "TL072") { e.rin = 1e12; e.rout = 75.0; e.vDrop = 1.5; defGain = 2e5; }
                else if (e.subtype == "LM358") { e.rin = 2e6; e.rout = 50.0; e.vDrop = 1.2; defGain = 1e5; }
                else { e.rin = 2e6; e.rout = 75.0; e.vDrop = 1.5; defGain = 2e5; }
                e.gain = c.param2 > 10.0 ? c.param2 : defGain;
                els.push_back(e);
            }
        } else if (c.kind == "NE555") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::Ne555;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.subtype = "NE555";
            if (st.transistorLevelIcs) {
                auto expanded = expandCircuitToTransistorLevel({e});
                els.insert(els.end(), expanded.begin(), expanded.end());
            } else {
                els.push_back(e);
            }
        } else if (c.kind == "GATE") {
            anyDiode = true;
            const std::string nOut = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            const std::string nVdd = c.d.empty() ? (c.id + "_VDD") : CN(c.d);
            const std::string nGnd = c.e.empty() ? "0" : CN(c.e);
            const std::string sub = c.subtype.empty() ? "AND" : c.subtype;
            if (st.transistorLevelIcs &&
                (sub == "NOT" || sub == "BUF" || sub == "NAND" || sub == "AND" ||
                 sub == "NOR" || sub == "OR" || sub == "XOR" || sub == "XNOR")) {
                Element e; e.id = c.id; e.kind = Element::Kind::LogicGate;
                e.a = na; e.b = nb; e.c = nOut;
                if (!c.d.empty()) e.d = nVdd;
                if (!c.e.empty()) e.e = nGnd;
                e.subtype = sub;
                auto expanded = expandCircuitToTransistorLevel({e});
                els.insert(els.end(), expanded.begin(), expanded.end());
            } else {
                Element e; e.id = c.id; e.kind = Element::Kind::LogicGate;
                e.a = na; e.b = nb; e.c = nOut;
                if (!c.d.empty()) e.d = nVdd;
                if (!c.e.empty()) e.e = nGnd;
                e.subtype = sub;
                els.push_back(e);
            }
        } else if (c.kind == "PHOTODIODE") {
            Element e; e.id = c.id; e.kind = Element::Kind::Photodiode; e.a = na; e.b = nb;
            e.responsivityAW = (c.nominal > 0.0 && std::isfinite(c.nominal)) ? c.nominal : 0.6;
            e.opticalPowerW = (c.param2 >= 0.0 && std::isfinite(c.param2)) ? c.param2 : std::max(0.0, st.lightLux * 1e-6);
            e.rSeries = (c.esr > 0.1 && std::isfinite(c.esr)) ? c.esr : 5.0;
            els.push_back(e);
        } else if (c.kind == "TUNNEL_DIODE") {
            Element e; e.id = c.id; e.kind = Element::Kind::TunnelDiode; e.a = na; e.b = nb;
            if (c.nominal > 0.0 && std::isfinite(c.nominal)) e.tunnelIp = c.nominal;
            if (c.param2 > 0.0 && std::isfinite(c.param2)) e.tunnelVp = c.param2;
            els.push_back(e);
        } else if (c.kind == "ANALOG_SWITCH") {
            anyDiode = true;
            Element e; e.id = c.id; e.kind = Element::Kind::AnalogSwitch;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? (c.id + "_CTRL") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.rOn = (c.nominal > 0.5 && std::isfinite(c.nominal)) ? c.nominal : 80.0;
            if (st.transistorLevelIcs) {
                auto expanded = expandCircuitToTransistorLevel({e});
                els.insert(els.end(), expanded.begin(), expanded.end());
            } else {
                els.push_back(e);
            }
        } else if (c.kind == "LM3914") {
            // Carga de entrada de pin 5 (SIG -> GND 10 MOhm), corriente de reposo V+ -> GND,
            // y regulador bandgap interno 1.25 V entre REF_OUT (d) y REF_ADJ (e) + escalera 10 kOhm.
            Element rin; rin.id = c.id + "_SIG"; rin.kind = Element::Kind::Resistor; rin.a = na; rin.b = nb; rin.R = 10e6;
            els.push_back(rin);
            const std::string& vPlusEp = !c.c.empty() ? c.c : c.d;
            if (!vPlusEp.empty()) {
                Element rsup; rsup.id = c.id + "_SUP"; rsup.kind = Element::Kind::Resistor;
                rsup.a = CN(vPlusEp); rsup.b = nb; rsup.R = 1500.0;
                els.push_back(rsup);
            }
            if (!c.c.empty() && !c.d.empty() && !c.e.empty()) {
                const std::string nVplus = CN(c.c);
                const std::string nRefOut = CN(c.d);
                const std::string nRefAdj = CN(c.e);
                if (st.transistorLevelIcs) {
                    // Live transistor-level LM3914 core (24 BJTs, zero ideal VSource):
                    // 4-BJT Vbe-multiplier/mirror bandgap generating ~1.25 V across REF_OUT..REF_ADJ
                    // + 10x1 kOhm resistive ladder + 10 differential BJT comparator pairs.
                    anyDiode = true;
                    const std::string p = c.id + "_TX_";
                    auto pushR = [&](const std::string& id, const std::string& a, const std::string& b, double r) {
                        Element el; el.id = id; el.kind = Element::Kind::Resistor; el.a = a; el.b = b; el.R = r;
                        els.push_back(el);
                    };
                    auto pushNpn = [&](const std::string& id, const std::string& col, const std::string& bas, const std::string& em) {
                        Element el; el.id = id; el.kind = Element::Kind::BjtNpn; el.a = col; el.b = bas; el.c = em; el.betaF = 150.0;
                        els.push_back(el);
                    };
                    auto pushPnp = [&](const std::string& id, const std::string& col, const std::string& bas, const std::string& em) {
                        Element el; el.id = id; el.kind = Element::Kind::BjtPnp; el.a = col; el.b = bas; el.c = em; el.betaF = 100.0;
                        els.push_back(el);
                    };
                    pushR(p + "ADJBLEED", nRefAdj, nb, 1e7);
                    // Unconditionally stable 4-BJT mirror + shunt Vbe-multiplier bandgap (~1.25 V across REF_OUT..REF_ADJ)
                    pushPnp(p + "Q_BG3", p + "bg_c1", p + "bg_c1", nVplus);
                    pushPnp(p + "Q_BG4", nRefOut, p + "bg_c1", nVplus);
                    pushNpn(p + "Q_BG2", p + "bg_c1", p + "bg_c1", p + "bg_e2");
                    pushR(p + "R_BG_E", p + "bg_e2", nb, 15000.0);
                    pushNpn(p + "Q_BG1", nRefOut, p + "bg_b", nRefAdj);
                    pushR(p + "R_BG_TOP", nRefOut, p + "bg_b", 9800.0);
                    pushR(p + "R_BG_BOT", p + "bg_b", nRefAdj, 10000.0);
                    // 10-stage 1 kOhm resistor ladder + 10 PNP-input differential BJT comparator pairs (GND-sensing, TI LM3914 architecture)
                    std::string prev = nRefOut;
                    for (int k = 10; k >= 1; --k) {
                        const std::string next = (k == 1) ? nb : (p + "tap_" + std::to_string(k - 1));
                        const std::string ks = std::to_string(k);
                        pushR(p + "R_LAD_" + ks, prev, next, 1000.0);
                        const std::string outNode = p + "led_drv_" + ks;
                        // PNP differential pair: V(SIG) > V(tap_k) -> Q_CMP_B conducts -> drives NPN open-collector LED sink Q_LED_k ON
                        pushPnp(p + "Q_CMP_A" + ks, nb, na, p + "cmp_tail_" + ks);
                        pushPnp(p + "Q_CMP_B" + ks, outNode, prev, p + "cmp_tail_" + ks);
                        pushR(p + "R_CMP_TAIL" + ks, nVplus, p + "cmp_tail_" + ks, 10000.0);
                        pushR(p + "R_CMP_CB" + ks, outNode, nb, 2200.0);
                        // Open-collector LED sink stage exposing real collector current on c.id_LED_k
                        const std::string ledPin = c.id + "_LED_" + ks;
                        pushNpn(p + "Q_LED_" + ks, ledPin, outNode, nb);
                        pushR(p + "R_LED_LOAD_" + ks, nVplus, ledPin, 680.0);
                        prev = next;
                    }
                } else {
                    const std::string nBg = c.id + "_BG";
                    Element rlad; rlad.id = c.id + "_LADDER"; rlad.kind = Element::Kind::Resistor;
                    rlad.a = nRefOut; rlad.b = nb; rlad.R = 10000.0;
                    els.push_back(rlad);
                    Element radj; radj.id = c.id + "_ADJBLEED"; radj.kind = Element::Kind::Resistor;
                    radj.a = nRefAdj; radj.b = nb; radj.R = 1e7;
                    els.push_back(radj);
                    Element vbg; vbg.id = c.id + "_VBG"; vbg.kind = Element::Kind::VSource;
                    vbg.a = nBg; vbg.b = nRefAdj;
                    vbg.source.type = SourceDesc::Type::Dc; vbg.source.value = 1.25;
                    els.push_back(vbg);
                    Element oaref; oaref.id = c.id + "_REFAMP"; oaref.kind = Element::Kind::OpAmp;
                    oaref.a = nBg; oaref.b = nRefOut; oaref.c = nRefOut;
                    oaref.d = nVplus; oaref.e = nb;
                    oaref.gain = 1e4; oaref.rin = 1e8; oaref.rout = 5.0; oaref.vDrop = 1.5;
                    els.push_back(oaref);
                }
            }
        }
    }
    for (const auto& w : st.wires) {
        Element e; e.id = w.id; e.kind = Element::Kind::Resistor;
        e.a = CN(w.a); e.b = CN(w.b); e.R = 0.2 * 0.053 + 0.005;
        els.push_back(e);
    }

    const auto [dm, probeDrive, shunt, dmm2Stamped] = stampBenchMeters(els, st, CN, genGndWired, autoFloor, out);

    const SeriesPolicy series = regulateSeries(els, st, gpeCount);
    if (series == SeriesPolicy::Invalid) {
        out.warnings.push_back("GPE-2323: sin punto de operacion DC factible en serie (KCL, polaridad o limites).");
        return out;
    }
    const bool seriesFollower = series == SeriesPolicy::Untapped;
    if (series == SeriesPolicy::Master1 || series == SeriesPolicy::Master2)
        out.warnings.push_back(series == SeriesPolicy::Master1
            ? "GPE-2323 con COM: seguimiento DC aproximado, CH1 limita; CH2 sigue la tension interna."
            : "GPE-2323 con COM: seguimiento DC aproximado, CH2 limita; CH1 sigue la tension interna.");
    if (series == SeriesPolicy::FixedCv)
        out.warnings.push_back("GPE-2323 con COM: par CV/CC seleccionado en DC, no es control transitorio.");
    if (seriesFollower && st.psu.ch2Ilimit < PsuState::ratedA)
        out.warnings.push_back("GPE-2323 serie sin COM: CH2 no esta al maximo; se aproxima con el menor limite y reparto simetrico.");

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
    if (dmm2Stamped) {
        watch.insert(CN(st.dmm2.probeR));
        watch.insert(CN(st.dmm2.probeB));
    }

    const double tSpan = std::max(60e-6, std::min(10.0, 10.0 * st.scope.sdiv));
    double tSim = tSpan;
    double maxGenFrequency = 0;
    for (const GenState* gen : {&st.gen, &st.gen2}) {
        if (!st.genPower || !gen->on || gen->freq <= 0) continue;
        double effFreq = gen->freq;
        if (gen->sweepOn) effFreq = std::max({effFreq, gen->sweepStartHz, gen->sweepStopHz});
        if (gen->modMode == "fm" || gen->modMode == "FM") effFreq = std::max(effFreq, gen->freq + std::fabs(gen->fmDevHz));
        if (gen->modMode == "fsk" || gen->modMode == "FSK") effFreq = std::max(effFreq, gen->fskHopFreqHz);
        maxGenFrequency = std::max(maxGenFrequency, effFreq);
        tSim = std::min(15., std::max(tSim, tSpan + 1.5 / gen->freq));
    }
    int steps=1200;
    double settling=0.;
    // A single sine through a linear RC network: reserve three cycles for the
    // startup transient and refine backward Euler. Never key this on MATH or
    // channel visibility: reading or hiding a trace must not change the load.
    // When SINGLE is armed, capture from t=0 so the uncharged capacitor startup
    // transient is observable on the first centered rising crossing.
    const auto& gen=st.gen;
    if (!fsk && !anyDiode && st.genPower && gen.on && !st.gen2.on && gen.wave=="sine" &&
        gen.freq>0. && tSpan*gen.freq>=1.5 && tSpan*gen.freq<=8. &&
        std::any_of(st.comps.begin(),st.comps.end(),[](const auto& c){return c.kind=="C";})) {
        if (!st.scope.singleArmed) {
            settling=3./gen.freq;
            tSim=std::min(15.,tSim+settling);
        }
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
    if (fsk) {
        // Only solveOut1FskMna reaches this branch. The graph keeps the ordinary
        // GEN_RS and the stamp has already converted display Vpp/offset to HighZ.
        const auto source = std::find_if(els.begin(), els.end(),
            [](const Element& e) { return e.id == "GEN_V" && e.kind == Element::Kind::VSource; });
        if (source == els.end() || source->source.type != SourceDesc::Type::Sine) {
            out.tr.error = "E_FSK_STAMP";
            return out;
        }
        maxGenFrequency = std::max(maxGenFrequency, fsk->hopHz);
        const double need = std::ceil(tSim * std::max(32. * maxGenFrequency, 64. * fsk->rateHz));
        if (!(need >= 1. && need <= 8192.) || steps > 8192) {
            out.tr.error = "E_FSK_RESOLUTION";
            return out;
        }
        steps = std::max(steps, static_cast<int>(need));
        const auto& sine = source->source;
        const double dt = tSim / steps;
        std::vector<double> drive(static_cast<std::size_t>(steps) + 1);
        for (int i = 0; i <= steps; ++i) {
            const double turns = sine.phaseDeg / 360. + fsk->cycles(sine.freq, i * dt);
            drive[static_cast<std::size_t>(i)] = sine.offset + .5 * sine.vpp *
                std::sin(2. * std::numbers::pi * (turns - std::floor(turns)));
        }
        out.dc = solveDC(els); // phase at t=0 includes the carry exactly once
        out.tr = detail::solveTransientVoltageSamples(els, tSim, watchVec, "GEN_V", drive);
        if (!out.tr.ok) return out;
    } else if (wantNgspice) {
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
                    if (mnaDc.ok && mnaDc.converged && out.dc.converged && mnaTr.ok) {
                        std::string cmpA, cmpB;
                        const bool sc1A = (st.scope.probe1 != "off" && !st.scope.tip1.empty() && !st.scope.gnd1.empty());
                        if (sc1A) { cmpA = CN(st.scope.tip1); cmpB = CN(st.scope.gnd1); }
                        else if (st.scope.probe2 != "off" && !st.scope.tip2.empty() && !st.scope.gnd2.empty()) {
                            cmpA = CN(st.scope.tip2); cmpB = CN(st.scope.gnd2);
                        } else if (out.dmmConnected) {
                            cmpA = CN(st.dmm.probeR); cmpB = CN(st.dmm.probeB);
                        } else if (dmm2Stamped) {
                            cmpA = CN(st.dmm2.probeR); cmpB = CN(st.dmm2.probeB);
                        } else if (!st.comps.empty()) {
                            cmpA = CN(st.comps.front().a); cmpB = CN(st.comps.front().b);
                        }
                        bool hasUserReactive = false;
                        for (const auto& c : st.comps) {
                            if (c.kind == "C" || c.kind == "CP" || c.kind == "L") { hasUserReactive = true; break; }
                        }
                        double maxDiff = 0.0, sumSq = 0.0, maxObs = 0.0;
                        size_t cnt = 0;
                        auto itNgA = out.tr.traces.find(cmpA), itMnA = mnaTr.traces.find(cmpA);
                        auto itNgB = out.tr.traces.find(cmpB), itMnB = mnaTr.traces.find(cmpB);
                        const auto comparable = [&](const std::string& node) {
                            return hasTraceAt(out.tr, node, steps) && hasTraceAt(mnaTr, node, steps) &&
                                   (hasUserReactive || (out.dc.nodeV.contains(node) && mnaDc.nodeV.contains(node) &&
                                    std::isfinite(out.dc.V(node)) && std::isfinite(mnaDc.V(node))));
                        };
                        if (cmpA != cmpB && comparable(cmpA) && comparable(cmpB)) {
                            const size_t n = static_cast<size_t>(steps) + 1;
                            const size_t kBeg = hasUserReactive ? 1 : std::max<size_t>(1, n / 50);
                            for (size_t k = kBeg; k < n; ++k) {
                                double vNg = itNgA->second[k] - itNgB->second[k];
                                double vMn = itMnA->second[k] - itMnB->second[k];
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
                        if (cnt && std::isfinite(sumSq) && std::isfinite(maxDiff) && std::isfinite(refScale)) {
                            out.solverCheck.crosscheckRan = true;
                            out.solverCheck.maxAbsDiffV = maxDiff;
                            out.solverCheck.rmsDiffV = std::sqrt(sumSq / static_cast<double>(cnt));
                            out.solverCheck.maxRelPct = (maxDiff / refScale) * 100.0;
                            out.solverCheck.within1Pct = (out.solverCheck.maxRelPct < 1.0);
                        }
                    }
                    if (!out.solverCheck.crosscheckRan) {
                        out.solverCheck.solverError = "Sin cotejo: " + (mnaTr.error.empty()
                            ? std::string("sin pares validos o DC no convergente") : mnaTr.error);
                        out.warnings.push_back(out.solverCheck.solverError);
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
    if (series != SeriesPolicy::Normal && series != SeriesPolicy::Untapped &&
        !gpeDcFeasible(els, st.psu, out.dc)) {
        // Do not let a failed backend's impossible numbers trigger damage.
        out.dc = Solution{};
        out.tr = TransientResult{};
        out.ok = false;
        out.warnings.push_back("GPE-2323: el motor DC no respeta KCL o los limites de las dos salidas.");
        return out;
    }
    const auto rejectMeasurement = [&](const std::string& reason) {
        out.ok = false;
        out.dmmConnected = false;
        out.dmmMain.formatted = "----";
        out.dmm2Connected = false;
        out.dmm2Main.formatted = "----";
        out.dmm2Main.value = out.dmm2RawA = out.dmm2ShuntRms = 0.;
        out.dmm2Main.overload = false;
        out.solverCheck.crosscheckRan = out.solverCheck.within1Pct = false;
        if (!out.solverCheck.solverError.empty()) out.solverCheck.solverError += "; ";
        out.solverCheck.solverError += reason;
        out.warnings.push_back(reason);
    };
    if (!out.dc.ok || !out.dc.converged || !out.tr.ok || !out.tr.final.ok || !out.tr.final.converged) {
        std::string reason = !out.tr.error.empty() ? out.tr.error : "Sin convergencia del punto de operacion DC";
        if (st.transistorLevelIcs && std::any_of(st.comps.begin(), st.comps.end(), [](const BenchComp& c) {
                return c.kind == "OPAMP" && c.subtype == "LM741_20BJT";
            }))
            reason = "LM741_20BJT: " + reason;
        rejectMeasurement(reason);
        return out;
    }
    const auto usablePair = [&](const std::string& a, const std::string& b) {
        if (a.empty() || b.empty() || CN(a) == CN(b)) return true; // detached or shorted
        for (const auto& node : {CN(a), CN(b)})
            if (!hasTraceAt(out.tr, node, steps) || !out.dc.nodeV.contains(node) ||
                !std::isfinite(out.dc.V(node))) return false;
        return true;
    };
    if ((st.scope.probe1 != "off" && !usablePair(st.scope.tip1, st.scope.gnd1)) ||
        (st.scope.probe2 != "off" && !usablePair(st.scope.tip2, st.scope.gnd2)) ||
        (out.dmmConnected && dm != DmmMode::CAP && !usablePair(st.dmm.probeR, st.dmm.probeB)) ||
        (dmm2Stamped && !usablePair(st.dmm2.probeR, st.dmm2.probeB))) {
        rejectMeasurement("Medicion no disponible: falta un terminal resuelto o una traza completa");
        return out;
    }
    out.dt = out.tr.dt;
    out.ok = true;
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

    if (dmm2Stamped) {
        const auto hi = CN(st.dmm2.probeR), com = CN(st.dmm2.probeB);
        // Use the actual shunt drop, identically for MNA and ngspice. No LED
        // diagnostic, primary jack or display rounding replaces branch current.
        const double raw = (out.dc.V(hi) - out.dc.V(com)) / kDmm2ShuntOhms;
        const auto& x = out.tr.traces.at(hi);
        const auto& y = out.tr.traces.at(com);
        double norm = 0.;
        for (size_t i=0; i<x.size(); ++i)
            norm = std::hypot(norm, (x[i] - y[i]) / kDmm2ShuntOhms);
        const double rms = norm / std::sqrt(double(x.size()));
        if (!std::isfinite(raw) || !std::isfinite(rms)) {
            rejectMeasurement("GDM 2: corriente de la rama no verificable");
            return out;
        }
        out.dmm2Main = measureDmm(raw, DmmMode::DCI, kDmm2FullScaleA);
        out.dmm2RawA = raw;
        out.dmm2ShuntRms = std::max(std::fabs(raw), rms);
        out.dmm2Connected = true;
    }

    // GPE-2323 readouts (CH1, CH2 y serie)
    out.psuCC = std::find(out.dc.limited.begin(), out.dc.limited.end(), "PSU_CH1_V") != out.dc.limited.end();
    out.psuCh2CC = seriesFollower ? out.psuCC :
        std::find(out.dc.limited.begin(), out.dc.limited.end(), "PSU_CH2_V") != out.dc.limited.end();
    if (out.dc.ok && (seriesFollower || series == SeriesPolicy::Master1 || series == SeriesPolicy::Master2)) {
        // ngspice does not return VCVS branch currents here. Use the actual
        // drop across each winding, not the master's current on both sides.
        out.dc.currents["PSU_CH1_V"] = gpeLineCurrent(els, out.dc, 0);
        out.dc.currents["PSU_CH2_V"] = gpeLineCurrent(els, out.dc, 2);
    }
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
    const bool counterConnected =
        (st.scope.trigSource == 1 && st.scope.ch1On && out.ch1Connected && st.scope.coupling1 != 2) ||
        (st.scope.trigSource == 2 && st.scope.ch2On && out.ch2Connected && st.scope.coupling2 != 2);
    {
        const bool useCh2Trig = (st.scope.trigSource == 2);
        const auto& trigRaw = useCh2Trig ? raw2 : raw1;
        const int couplingTrig = useCh2Trig ? st.scope.coupling2 : st.scope.coupling1;
        const int scrAttnTrig = useCh2Trig ? st.scope.screenAttn2 : st.scope.screenAttn1;
        const std::string& prTrig = useCh2Trig ? st.scope.probe2 : st.scope.probe1;
        const double physAttnTrig = (prTrig == "10x") ? 10.0 : 1.0;
        const double scaleTrig = double(scrAttnTrig) / physAttnTrig;
        if (counterConnected) {
            out.triggerCounter = gds1202b::countTriggerEdges(
                trigRaw, out.dt, st.scope.trigLevel, st.scope.trigSlope == 1,
                scaleTrig, couplingTrig == 1, settling);
        }

        if (!trigRaw.empty() && couplingTrig != 2 && trigRaw.size() >= winPts) {
            double meanTrig = 0.0;
            const bool acTrig = (couplingTrig == 1 || st.scope.trigCoupling == 1 || st.scope.trigCoupling == 3);
            if (acTrig) {
                for (double v : trigRaw) meanTrig += v * scaleTrig;
                meanTrig /= static_cast<double>(trigRaw.size());
            }
            const double hystTrig = (st.scope.trigCoupling == 4)
                ? std::max(0.15 * (useCh2Trig ? st.scope.vdiv2 : st.scope.vdiv1), 1e-4) : 0.0;
            const size_t halfW = winPts / 2;
            const size_t holdoffPts = (st.scope.trigHoldoffS > 0.0 && out.dt > 0.0)
                ? static_cast<size_t>(std::llround(st.scope.trigHoldoffS / out.dt)) : size_t(0);
            const size_t scanBeg = std::max<size_t>(1, halfW + static_cast<size_t>(std::llround(settling / out.dt)) + std::min(holdoffPts, winPts / 4));
            const size_t scanEnd = trigRaw.size() - (winPts - halfW);
            for (size_t i = scanBeg; i <= scanEnd; ++i) {
                double vPrev = trigRaw[i - 1] * scaleTrig - (acTrig ? meanTrig : 0.0);
                double vCurr = trigRaw[i] * scaleTrig - (acTrig ? meanTrig : 0.0);
                const bool rise = (vPrev < st.scope.trigLevel - hystTrig && vCurr >= st.scope.trigLevel + hystTrig);
                const bool fall = (vPrev > st.scope.trigLevel + hystTrig && vCurr <= st.scope.trigLevel - hystTrig);
                const bool hit = (st.scope.trigSlope == 0) ? rise : (st.scope.trigSlope == 1 ? fall : (rise || fall));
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
        cfg.bwLimit20MHz = (!second && st.scope.bwLimit);
        const double chBw = second ? st.scope.bwLimit2Hz : st.scope.bwLimit1Hz;
        cfg.bwLimitHz = cfg.bwLimit20MHz ? std::min(20e6, chBw > 0.0 ? chBw : 20e6) : (chBw > 0.0 ? chBw : 200e6);
        cfg.probeScale = scale;
        cfg.invert = invert;
        cfg.offsetDiv = offsetDiv;
        cfg.seed=second?2:1; // independent front ends; subtraction does not cancel identical pseudo-noise
        cfg.acqMode = (st.scope.acqMode > 0)
            ? static_cast<ScopeAcqMode>(std::clamp(st.scope.acqMode, 0, 3))
            : (st.scope.highResAcq ? ScopeAcqMode::HighRes : ScopeAcqMode::Sample);
        cfg.averageCount = std::clamp(st.scope.averageCount, 2, 256);
        cfg.noiseSigmaDiv = st.scope.highResAcq ? 0.004 : 0.012;
        cfg.trigLevel = st.scope.trigLevel;
        cfg.trigSlope = static_cast<TrigSlope>(std::clamp(st.scope.trigSlope, 0, 2));
        cfg.trigMode = static_cast<TrigMode>(st.scope.trigMode);
        cfg.trigCoupling = st.scope.trigCoupling;
        cfg.trigHoldoffS = st.scope.trigHoldoffS;
        cfg.trigType = st.scope.trigType;
        cfg.trigPulseWidthS = st.scope.trigPulseWidthS;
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
    if (counterConnected && (st.scope.trigSource == 2 ? out.ch2Acq : out.ch1Acq).aliased)
        out.triggerCounter = {gds1202b::TriggerCounterStatus::Aliased};
    evaluateScopeMath(st.scope,out);
    if (out.ch1Acq.aliased) {
        out.warnings.push_back("Osciloscopio: frecuencia de señal supera límite Nyquist de f_s/2 (reduzca s/div)");
    }

    // DMM GDM-8341 reading
    if (out.dmmConnected) {
        std::string nr = CN(st.dmm.probeR), nb = CN(st.dmm.probeB);
        double vdc = out.dc.V(nr) - out.dc.V(nb);
        out.dmmRawV = vdc;
        std::vector<double> diff;
        double dmmDt = out.dt;
        // GDM-8341 tiene su propia base de tiempo de integración AC/FREQ, independiente
        // del selector s/div del osciloscopio. Cuando hay una fuente periódica única
        // activa en modo lineal (sin diodos ni FSK/sweep/modulación), integramos sobre
        // exactamente 4 ciclos completos tras pre-estabilización.
        const GenState* singleGen = (st.genPower && (st.gen.on != st.gen2.on))
            ? (st.gen.on ? &st.gen : &st.gen2)
            : nullptr;
        const bool dmmNeedsAcWindow =
            (dm == DmmMode::ACV || dm == DmmMode::ACI || dm == DmmMode::FREQ ||
             dm == DmmMode::DCV || dm == DmmMode::DCI || dm == DmmMode::DBM || dm == DmmMode::DCACV);
        if (singleGen && !fsk && !anyDiode && dmmNeedsAcWindow &&
            singleGen->freq >= 10.0 && singleGen->freq <= 1e6 &&
            !singleGen->sweepOn && (singleGen->modMode.empty() || singleGen->modMode == "none") &&
            (singleGen->wave == "sine" || singleGen->wave == "square" ||
             singleGen->wave == "triangle" || singleGen->wave == "ramp" || singleGen->wave == "pulse")) {
            const int settleCycles = std::any_of(st.comps.begin(), st.comps.end(),
                [](const auto& c) { return c.kind == "C" || c.kind == "CP" || c.kind == "L"; }) ? 3 : 1;
            constexpr int measCycles = 4;
            constexpr int ptsPerCycle = 100;
            const int dmmSteps = (settleCycles + measCycles) * ptsPerCycle;
            const double tDmm = static_cast<double>(settleCycles + measCycles) / singleGen->freq;
            if (tDmm > 0.0 && tDmm <= 2.0) {
                std::vector<std::string> dmmWatch = {nr};
                if (nb != "0" && nb != nr) dmmWatch.push_back(nb);
                TransientResult dmmTr;
                if (out.solverCheck.active != "mna") {
                    dmmTr = solveTransientNgspice(els, tDmm, dmmSteps, dmmWatch);
                }
                if (!dmmTr.ok) {
                    dmmTr = solveTransient(els, tDmm, dmmSteps, dmmWatch);
                }
                auto itDA = dmmTr.traces.find(nr), itDB = dmmTr.traces.find(nb);
                if (dmmTr.ok && itDA != dmmTr.traces.end() &&
                    static_cast<int>(itDA->second.size()) >= dmmSteps + 1) {
                    const size_t kStart = static_cast<size_t>(settleCycles * ptsPerCycle);
                    const size_t kEnd = static_cast<size_t>((settleCycles + measCycles) * ptsPerCycle);
                    diff.reserve(kEnd - kStart);
                    for (size_t i = kStart; i < kEnd; ++i) {
                        const double vb = (nb == "0" || itDB == dmmTr.traces.end()) ? 0.0 : itDB->second[i];
                        diff.push_back(itDA->second[i] - vb);
                    }
                    dmmDt = tDmm / static_cast<double>(dmmSteps);
                }
            }
        }
        if (diff.empty()) {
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
        }
        TraceStats ts = diff.size() >= 4 ? analyzeTrace(diff, dmmDt) : TraceStats{};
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
                reading.formatted == "----" || ts.freq * dmmDt >= .5) {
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
        // An integrating meter reports the DC component of the valid
        // transient record in an AC-fed nonlinear circuit. The static DC
        // point alone would report zero across an AC-fed rectifier's load.
        const bool rectifiedAc = anyDiode && st.genPower && (st.gen.on || st.gen2.on) && diff.size() >= 16;
        if (dm == DmmMode::DCV) {
            const double dcMeasured = rectifiedAc ? ts.mean : vdc;
            out.dmmRawV = dcMeasured;
            out.dmmMain = measureDmm(dcMeasured, DmmMode::DCV, st.dmm.manualFullScale);
            if (st.dmm.highInputZ && out.dmmMain.fullScale <= 5.5) out.dmmMain.inputOhms = 10.0e9;
            if (autoFloor>0. && !out.dmmMain.overload && out.dmmMain.fullScale<autoFloor) {
                // Changing the input load can move the voltage back across
                // a boundary. Retain the larger range for this one snapshot.
                out.dmmMain = measureDmm(dcMeasured,DmmMode::DCV,autoFloor);
                if (st.dmm.highInputZ && out.dmmMain.fullScale <= 5.5) out.dmmMain.inputOhms = 10.0e9;
                out.dmmMain.rangeLabel="AUTO";
            }
            out.dmmSub = (st.dmm.secondary == "DCV") ? out.dmmMain : measureDmm(ts.rmsAc, DmmMode::ACV, 0.0);
        } else if (dm == DmmMode::ACV) {
            out.dmmMain = measureDmm(ts.rmsAc, DmmMode::ACV, st.dmm.manualFullScale);
            const double dcMeasured = rectifiedAc ? ts.mean : vdc;
            out.dmmSub = (st.dmm.secondary == "ACV") ? out.dmmMain : measureDmm(dcMeasured, DmmMode::DCV, 0.0);
        } else if (dm == DmmMode::OHM || dm == DmmMode::CONT) {
            const double ohms=probeDrive.resistance(vdc);
            out.dmmMain=measureDmm(ohms,dm,st.dmm.manualFullScale,st.dmm.contThresholdOhms);
            if (dm==DmmMode::OHM && autoFloor>0. && !out.dmmMain.overload &&
                out.dmmMain.fullScale<autoFloor) {
                out.dmmMain=measureDmm(ohms,dm,autoFloor,st.dmm.contThresholdOhms);
                out.dmmMain.rangeLabel="AUTO";
            }
            out.dmmSub = (st.dmm.secondary == "OHM") ? out.dmmMain : measureDmm(vdc, DmmMode::DCV, 0.0);
        } else if (dm == DmmMode::DIODE) {
            out.dmmMain = measureDmm(vdc, DmmMode::DIODE, 5.0);
        } else if (dm == DmmMode::DCI) {
            const auto dc = out.dc.currents.find("DMM_BURDEN");
            const double i = rectifiedAc ? ts.mean / shunt : (dc != out.dc.currents.end() ? dc->second : 0.0);
            const double fsReq = (st.dmm.highJack && !st.dmm.lowJack && st.dmm.manualFullScale <= 0.0)
                ? (std::fabs(i) <= 5.1 ? 5.0 : 10.0) : st.dmm.manualFullScale;
            out.dmmMain = measureDmm(i, DmmMode::DCI, fsReq);
            if (st.dmm.highJack && !st.dmm.lowJack && st.dmm.manualFullScale <= 0.0) out.dmmMain.rangeLabel = "AUTO";
            out.dmmSub = (st.dmm.secondary == "DCI") ? out.dmmMain : measureDmm(ts.rmsAc / shunt, DmmMode::ACI, 0.0);
        } else if (dm == DmmMode::ACI) {
            double sh = shunt;
            const double iAc = ts.rmsAc / sh;
            const double fsReq = (st.dmm.highJack && !st.dmm.lowJack && st.dmm.manualFullScale <= 0.0)
                ? (std::fabs(iAc) <= 5.1 ? 5.0 : 10.0) : st.dmm.manualFullScale;
            out.dmmMain = measureDmm(iAc, DmmMode::ACI, fsReq);
            if (st.dmm.highJack && !st.dmm.lowJack && st.dmm.manualFullScale <= 0.0) out.dmmMain.rangeLabel = "AUTO";
            const auto dc = out.dc.currents.find("DMM_BURDEN");
            const double iDc = rectifiedAc ? ts.mean / sh : (dc != out.dc.currents.end() ? dc->second : 0.0);
            out.dmmSub = (st.dmm.secondary == "ACI") ? out.dmmMain : measureDmm(iDc, DmmMode::DCI, 0.0);
        } else if (dm == DmmMode::DCACI) {
            double sh = shunt;
            const double iRms = (diff.size() >= 4) ? (ts.rms / sh) : std::fabs(vdc / sh);
            const double fsReq = (st.dmm.highJack && !st.dmm.lowJack && st.dmm.manualFullScale <= 0.0)
                ? (std::fabs(iRms) <= 5.1 ? 5.0 : 10.0) : st.dmm.manualFullScale;
            out.dmmMain = measureDmm(iRms, DmmMode::DCACI, fsReq);
            if (st.dmm.highJack && !st.dmm.lowJack && st.dmm.manualFullScale <= 0.0) out.dmmMain.rangeLabel = "AUTO";
            out.dmmSub = measureDmm(ts.rmsAc / sh, DmmMode::ACI, 0.0);
        } else if (dm == DmmMode::FREQ) {
            const bool isCurrentFreq = (st.dmm.freqInJack == "500mA" || st.dmm.freqInJack == "10A") && (st.dmm.lowJack || st.dmm.highJack);
            if (isCurrentFreq) {
                const double iAc = ts.rmsAc / shunt;
                out.dmmSub = measureDmm(iAc, DmmMode::ACI, st.dmm.manualFullScale);
                auto reading = measureDmm(ts.freq, DmmMode::FREQ);
                reading.fullScale = out.dmmSub.fullScale;
                reading.rangeLabel = out.dmmSub.rangeLabel;
                if (iAc < 1e-4 || reading.formatted == "----" || ts.freq * dmmDt >= .5) {
                    reading.value = 0.; reading.formatted = "----"; reading.unit = (st.dmm.mode == "PERIOD") ? "ms" : "Hz";
                } else if (st.dmm.mode == "PERIOD" && ts.freq > 0.) {
                    reading.value = 1. / ts.freq;
                    const bool milli = reading.value >= .001;
                    reading.unit = milli ? "ms" : "us";
                    const double disp = reading.value * (milli ? 1e3 : 1e6);
                    char buf[48];
                    std::snprintf(buf, sizeof(buf), "%.*f", disp >= 100. ? 2 : disp >= 10. ? 3 : 4, disp);
                    reading.formatted = buf;
                }
                out.dmmMain = reading;
            } else {
                out.dmmSub = measureDmm(ts.rmsAc, DmmMode::ACV, st.dmm.manualFullScale);
                out.dmmMain = counter(st.dmm.mode == "PERIOD", out.dmmSub);
            }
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
            if (!hasTraceAt(ctr, nr, 4) || !hasTraceAt(ctr, nb, 4)) {
                rejectMeasurement("GDM CAP: " + (ctr.error.empty() ? std::string("traza incompleta") : ctr.error));
                return out;
            }
            {
                auto vAt = [&](size_t k) {
                    const double va = ctr.traces[nr][k];
                    const double vb = ctr.traces.at(nb)[k];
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
        else if ((st.dmm.secondary == "FREQ" || st.dmm.secondary == "PERIOD") && dm == DmmMode::ACI) {
            auto reading = measureDmm(ts.freq, DmmMode::FREQ);
            if (st.dmm.secondary == "PERIOD" && ts.freq >= 10.) {
                reading.value = 1. / ts.freq;
                const bool milli = reading.value >= .001;
                reading.unit = milli ? "ms" : "us";
                const double disp = reading.value * (milli ? 1e3 : 1e6);
                char buf[48];
                std::snprintf(buf, sizeof(buf), "%.*f", disp >= 100. ? 2 : disp >= 10. ? 3 : 4, disp);
                reading.formatted = buf;
            }
            out.dmmSub = reading;
        } else if ((st.dmm.secondary == "FREQ" || st.dmm.secondary == "PERIOD") && dm == DmmMode::FREQ) {
            out.dmmSub = counter(st.dmm.secondary == "PERIOD", measureDmm(ts.rmsAc, DmmMode::ACV, st.dmm.manualFullScale));
        }
        // REL is a delta after conversion, not the DC node voltage subtracted from an AC reading.
        if (st.dmm.rel) out.dmmMain = gdmRelativeDelta(st.dmm,out.dmmMain,out.dmmConnected);
    } else {
        out.dmmMain.formatted = "----";
        out.dmmMain.unit = (dm == DmmMode::DCI || dm == DmmMode::ACI || dm == DmmMode::DCACI) ? "mA" : (dm == DmmMode::OHM ? "Ω" : "V");
        out.dmmMain.rangeLabel = "AUTO";
    }

    // Gen preview (240 puntos; refleja modulación, barrido, ráfaga, simetría, flancos, Arb y armónicos)
    auto preview = [&](const GenState& cfg, std::vector<double>& y) {
        Element e; e.kind = Element::Kind::VSource;
        e.source = makeGenSourceDesc(cfg, 1.0);
        // En preview manual-triggered mostramos una ráfaga/barrido representativo si el usuario está editando
        if (e.source.trigSource == "MAN" && e.source.manualTrigSeq <= 0 && (e.source.burstOn || e.source.sweepOn)) {
            e.source.manualTrigSeq = 1;
        }
        double span = cfg.freq > 0.0 ? 2.0 / cfg.freq : 1.0;
        if (cfg.burstOn) span = std::max(span, cfg.burstPeriodS * 1.2);
        else if (cfg.sweepOn) span = std::max(span, cfg.sweepTimeS);
        else if (e.source.modMode != SourceDesc::ModMode::None && cfg.modFreqHz > 0.0)
            span = std::max(span, 2.0 / cfg.modFreqHz);
        y.resize(240);
        for (int i=0; i<240; ++i) y[i] = st.genPower && cfg.on ? sourceValue(e, span*i/239.) : 0.;
    };
    if (!fsk) preview(st.gen, out.genPreview); // MNA trial does not publish an LCD preview.
    preview(st.gen2, out.genPreview2);

    // HDG3000B 80 MHz Frequency Counter (User Manual ch. 11, rear BNC / active bench signal)
    out.genCounterValid = false;
    out.genCounterHz = 0.0;
    out.genCounterPeriodS = 0.0;
    out.genCounterDutyPct = 50.0;
    if (st.genPower && st.genCounterOn) {
        double fMeas = 0.0;
        double dutyPct = 50.0;
        if (out.ch1Connected && out.ch1Acq.stats.freq >= 0.1 && out.ch1Acq.stats.freq <= 80e6) {
            fMeas = out.ch1Acq.stats.freq;
            if (out.ch1Acq.stats.duty > 0.0 && out.ch1Acq.stats.duty <= 1.0)
                dutyPct = out.ch1Acq.stats.duty * 100.0;
        } else if (st.gen.on && st.gen.wave != "dc" && st.gen.wave != "noise" && st.gen.freq >= 0.1 && st.gen.freq <= 80e6) {
            fMeas = st.gen.freq;
            dutyPct = (st.gen.wave == "square" || st.gen.wave == "pulse") ? st.gen.duty * 100.0 : 50.0;
        } else if (st.gen2.on && st.gen2.wave != "dc" && st.gen2.wave != "noise" && st.gen2.freq >= 0.1 && st.gen2.freq <= 80e6) {
            fMeas = st.gen2.freq;
            dutyPct = (st.gen2.wave == "square" || st.gen2.wave == "pulse") ? st.gen2.duty * 100.0 : 50.0;
        }
        if (fMeas >= 0.1 && fMeas <= 80e6) {
            out.genCounterValid = true;
            out.genCounterHz = fMeas;
            out.genCounterPeriodS = 1.0 / fMeas;
            out.genCounterDutyPct = std::clamp(dutyPct, 0.1, 99.9);
        }
    }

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

    // Diagnósticos térmicos y net volts (Strip I, Strip II B2S*, rieles RAIL*, bornes e instrumentos)
    const Solution& netSol = out.tr.ok ? out.tr.final : out.dc;
    for (const auto& [raw, root] : canonOf) {
        const std::string cn = (root == refCanon) ? "0" : root;
        out.netVolts[raw] = netSol.V(cn);
    }
    for (const auto& c : st.comps) {
        CompDiag d; d.id = c.id;
        if (c.kind=="NTC") d.sensorOhms=ntcResistance(c.actual>0?c.actual:c.nominal,st.sensorC);
        else if (c.kind=="LDR") d.sensorOhms=ldrResistance(c.actual>0?c.actual:c.nominal,st.lightLux);
        double va = out.dc.V(CN(c.a)), vb = out.dc.V(CN(c.b));
        d.voltageV = va - vb;
        const bool openFault = !c.failure.empty() && isOpenCircuitFault(c.failure);
        if (c.pinADisconnected || c.pinBDisconnected || !c.lifted.empty() || openFault) {
            d.openBranch=true;
            d.voltageV=0.; // voltage across the free lead is undefined
            std::string reason = ": patilla al aire, rama abierta";
            if (c.lifted.empty() && !c.failure.empty()) {
                if (c.failure == "burned" || c.failure == "fault_resistor_burned") reason = ": resistencia quemada por sobrecarga termica, rama abierta";
                else if (c.failure == "led_burned") reason = ": LED quemado por sobrecorriente/potencia, rama abierta";
                else if (c.failure == "fuse_blown" || c.failure == "fault_fuse_blown") reason = ": fusible fundido (" + fmtNum(c.ratingA, 2) + " A), rama abierta";
                else if (c.failure == "fault_broken_trace") reason = ": pista/conexion abierta, rama abierta";
                else if (c.failure == "fault_reverse_polarity") reason = ": polaridad invertida, rama abierta";
                else reason = ": capacitor averiado, rama abierta";
            }
            out.warnings.push_back(c.id + reason);
            out.compDiags.push_back(d); continue;
        }
        if (!c.failure.empty()) {
            out.warnings.push_back(c.id + ": averia activa (" + c.failure + ")");
        }
        if (c.kind == "POT") {
            double ia = out.dc.currents.count(c.id + "_A") ? out.dc.currents.at(c.id + "_A") : 0.0;
            d.currentA = ia;
        } else {
            d.currentA = out.dc.currents.count(c.id) ? out.dc.currents.at(c.id) : 0.0;
        }
        if (c.kind=="LED") {
            d.ledLight=d.currentA>=c.ledOnCurrentA ? std::clamp(d.currentA/.01,0.,1.) : 0.;
            if (d.currentA>.020) out.warnings.push_back(c.id+": corriente alta en el modelo de LED");
        }
        if (c.subtype == physics::galvanometerSubtype) {
            const bool sameNet = CN(c.a) == CN(c.b);
            const auto meter = physics::readGalvanometerDc(c, out.dc, sameNet);
            if (sameNet) out.warnings.push_back(c.id + ": galvanometro puenteado; no indica equilibrio");
            else if (!meter.readable) out.warnings.push_back(c.id + ": lectura CC del galvanometro no disponible");
            else if (meter.overrange) out.warnings.push_back(c.id + ": galvanometro fuera de escala; aguja al tope");
        }
        double rated = c.kind == "D" ? 0.2
                     : (c.kind == "C" || c.kind == "CP" || c.kind == "VCVS" || c.kind == "VCCS" || c.kind == "CCVS" || c.kind == "CCCS" ? 1e6
                     : (c.kind == "PV_PANEL" ? 100.0
                     : (c.kind == "TRAFO" ? 50.0
                     : (c.kind == "SCR" ? 25.0
                     : (c.kind == "PMOS" || c.kind == "NMOS" ? 2.0
                     : (c.ratedPowerW > 0.0 ? c.ratedPowerW : 0.25))))));
        if (c.kind == "LED" && (c.ratedPowerW <= 0.0 || std::fabs(c.ratedPowerW - 0.25) < 1e-9)) rated = 0.08;
        const auto profile = catalog::resistorProfile(rated);
        const double rTheta = c.kind=="R" ? profile.thetaKW :
                              std::clamp(55.0 / std::max(0.05, rated), 1.0, 260.0);
        d.thermal = computeThermal(d.voltageV, d.currentA, rated, rTheta);
        if (c.kind == "POT") {
            // Una carga conectada al cursor hace que I(A-W) e I(W-B) difieran.
            // P_total no es V(A-B) por I(A-W), sino la suma en ambas pistas.
            const auto [aw, wb] = potTrack(c);
            const auto it = out.dc.currents.find(c.id + "_B");
            const double ib = it == out.dc.currents.end() ? 0.0 : it->second;
            const double watts = d.currentA * d.currentA * aw + ib * ib * wb;
            d.thermal = computeThermal(watts, 1.0, rated, rTheta);
        }
        // Potencia activa promedio P_avg = (1/T) * integral(v(t)*i(t) dt) para cargas AC/transitorias (p.ej. RL Lab 10)
        if (out.tr.ok && (c.kind == "R" || c.kind == "NTC" || c.kind == "LDR" || c.kind == "FUSE")) {
            const std::string na = CN(c.a), nb = CN(c.b);
            auto itA = out.tr.traces.find(na), itB = out.tr.traces.find(nb);
            // Either end can be the reference. A missing non-ground trace
            // must not be silently interpreted as zero volts.
            const auto *a=na=="0" || itA==out.tr.traces.end() ? nullptr : &itA->second;
            const auto *b=nb=="0" || itB==out.tr.traces.end() ? nullptr : &itB->second;
            const size_t nPts=a ? a->size() : b ? b->size() : 0;
            if ((a || na=="0") && (b || nb=="0") && (!b || b->size()==nPts) && nPts>=4) {
                double rEff = c.actual > 0.0 ? c.actual : c.nominal;
                if (c.kind == "NTC") rEff = ntcResistance(rEff, st.sensorC);
                else if (c.kind == "LDR") rEff = ldrResistance(rEff, st.lightLux);
                else if (c.kind == "FUSE") rEff = 0.05;
                rEff = std::max(1e-3, rEff);
                const size_t k0 = nPts / 10;
                double pIntegral = 0.0;
                size_t segs = 0;
                for (size_t k = k0 + 1; k < nPts; ++k) {
                    const double vPrev = (a ? (*a)[k-1] : 0.) - (b ? (*b)[k-1] : 0.);
                    const double vCurr = (a ? (*a)[k] : 0.) - (b ? (*b)[k] : 0.);
                    const double pPrev = (vPrev * vPrev) / rEff;
                    const double pCurr = (vCurr * vCurr) / rEff;
                    pIntegral += 0.5 * (pPrev + pCurr);
                    ++segs;
                }
                if (segs > 0) {
                    const double pAvg = pIntegral / static_cast<double>(segs);
                    if (pAvg > d.thermal.powerW) {
                        const double vRms = std::sqrt(pAvg*rEff);
                        d.thermal = computeThermal(vRms, vRms / rEff, rated, rTheta);
                        if (std::fabs(d.currentA) < 1e-9 && vRms > 1e-6) {
                            d.currentA = vRms / rEff;
                        }
                    }
                }
            }
        }
        if (c.kind=="R") {
            d.thermal.hot=d.thermal.powerW>rated*.6 || d.thermal.tempC>85.;
            d.thermal.damaged=d.thermal.powerW>rated || d.thermal.tempC>profile.limitC;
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
    if (st.psu.on && st.psu.ch2On && out.psuCh2CC && !seriesFollower)
        out.warnings.push_back(out.psuCh2Vout < 0.5 ? "Cortocircuito CH2: GPE-2323 en CC (Vout~0 V)" : "GPE-2323 CH2 limitando corriente (CC)");
    if (seriesFollower && out.psuCh2CC)
        out.warnings.push_back("GPE-2323 serie sin COM: CH2 sigue el lazo de corriente de la salida combinada (CC).");
    return out;
}

static LabBenchOutput solveBenchWindow(const LabBenchState& st, const hdg3000b::Out1Fsk* fsk) {
    // GDM-834X Rev D p.151. The 500 mV and 5 V ranges share the normal
    // 10 MOhm input. Higher ranges use 11.1, 10.1 and 10 MOhm respectively.
    // Keep all input paths, including MNA and ngspice, on the same stamp.
    // The optional >10 GOhm mode is not selected by this profile.
    double autoFloor=0.;
    for (int pass=0; ; ++pass) {
        auto out=solveBenchAtMeterFloor(st,autoFloor,fsk);
        if (!out.ok) {
            out.solverCheck.crosscheckRan = out.solverCheck.within1Pct = false;
            return out;
        }
        const bool ohms=parseDmmMode(st.dmm.mode)==DmmMode::OHM;
        if ((!ohms && st.dmm.mode!="DCV") || st.dmm.manualFullScale>0. || !out.dmmConnected ||
            !out.dc.ok || !out.dc.converged || !std::isfinite(out.dmmRawV)) return out;
        // Use the measured voltage before REL, never the delta, HOLD value
        // or peak readout. On overload the top range is the last load.
        const double next=out.dmmMain.fullScale>0. ? out.dmmMain.fullScale : (ohms ? 5.e7 : 1000.);
        const bool sameLoad=ohms ? ohmsDrive(next).current==ohmsDrive(autoFloor).current
                                 : dmmInputOhms(next, st.dmm.highInputZ)==dmmInputOhms(autoFloor, st.dmm.highInputZ);
        if (next<=autoFloor || sameLoad) return out;
        // Three possible upward changes for DCV, four for resistance.
        if (pass>=(ohms ? 4 : 3)) {
            out.ok=false;
            out.solverCheck.crosscheckRan = out.solverCheck.within1Pct = false;
            out.warnings.push_back(ohms ? "GDM: no convergió la selección de corriente de prueba" :
                                         "GDM: no convergió la selección de impedancia de entrada DCV");
            return out;
        }
        autoFloor=next;
    }
}

LabBenchOutput solveBench(const LabBenchState& st) {
    return solveBenchWindow(st, nullptr);
}

std::expected<TransientResult,std::string> hdg3000b::solveOut1FskMna(
    const LabBenchState& state, const hdg3000b::Out1Fsk& request) {
    if (!state.solverBackend.empty() && state.solverBackend != "mna")
        return std::unexpected(std::string{"E_FSK_BACKEND"});
    auto capture = [](LabBenchOutput out) -> std::expected<TransientResult,std::string> {
        if (!out.ok || !out.dc.ok || !out.dc.converged || !out.tr.ok)
            return std::unexpected(out.tr.error.empty() ? std::string{"E_FSK_MNA"} : out.tr.error);
        return std::move(out.tr);
    };
    if (!request.enabled) return capture(solveBench(state));
    if (!state.genPower || !state.gen.on) return std::unexpected(std::string{"E_FSK_OUT1_OFF"});
    const auto& g = state.gen;
    if (g.wave != "sine") return std::unexpected(std::string{"E_FSK_WAVE"});
    const double k = g.load50 ? 2. : 1.;
    if (!request.valid() || !(g.freq >= .1 && g.freq <= 5.e6) ||
        !(g.phaseDeg >= 0. && g.phaseDeg <= 360.) || !(state.scope.sdiv > 0.) ||
        !std::isfinite(state.scope.sdiv) || !(g.vpp * k >= .01 && g.vpp * k <= 20.) ||
        !((std::abs(g.offset) + .5 * g.vpp) * k <= 10.))
        return std::unexpected(std::string{"E_FSK_STATE"});
    LabBenchState snapshot = state;
    snapshot.gen.phaseDeg = std::fmod(g.phaseDeg + 360. * request.phaseCarryTurn, 360.);
    return capture(solveBenchWindow(snapshot, &request));
}

LabBenchOutput advanceBench(LabBenchState& live) {
    // Stage only when a restamp is necessary. Normal redraws do not need a
    // copy of the bench; failed trials must not leak a fuse, HOLD or damage.
    std::optional<LabBenchState> candidate;
    const auto trial = [&]() -> LabBenchState& {
        if (!candidate) candidate.emplace(live);
        return *candidate;
    };
    const auto il1 = PsuState::limitA(live.psu.ilimit), il2 = PsuState::limitA(live.psu.ch2Ilimit);
    if (il1 != live.psu.ilimit || il2 != live.psu.ch2Ilimit) {
        trial().psu.ilimit = il1;
        trial().psu.ch2Ilimit = il2;
    }
    // Educational latch; no claim about a real fuse curve, venting or timing.
    // The two independent meter fuses and N component faults may open a branch.
    for (size_t pass=0;pass<=live.comps.size()+(live.dmm2.installed ? 2u : 1u);++pass) {
        const auto& st = candidate ? *candidate : live;
        LabBenchOutput out=solveBench(st);
        const bool noCheck = out.solverCheck.requested == "crosscheck" &&
                             !out.solverCheck.fallbackUsed && !out.solverCheck.crosscheckRan;
        if (!out.ok || !out.dc.ok || !out.dc.converged || !out.tr.ok || noCheck) {
            if (pass) {
                // Even a valid DC solution from this pass is provisional.
                LabBenchOutput rejected;
                rejected.solverCheck = std::move(out.solverCheck);
                rejected.tr.error = std::move(out.tr.error);
                rejected.tr.final.converged = false;
                rejected.dmmMain.formatted = "----";
                out = std::move(rejected);
            }
            out.solverCheck.crosscheckRan = out.solverCheck.within1Pct = false;
            out.dmm2Connected = false;
            out.dmm2Main.formatted = "----";
            out.dmm2Main.value = out.dmm2RawA = out.dmm2ShuntRms = 0.;
            out.dmm2Main.overload = false;
            out.warnings.push_back("Calculo incompleto: no se aplican nuevos fallos");
            return out;
        }
        const bool trip1 = st.dmm.lowJack && !st.dmm.fuseOpen && out.shuntRms>.5;
        const bool trip12 = st.dmm.highJack && !st.dmm.lowJack && !st.dmm.fuse12AOpen && out.shuntRms>12.0;
        const bool trip2 = st.dmm2.installed && !st.dmm2.fuseOpen &&
                           out.dmm2Connected && out.dmm2ShuntRms>.5;
        if (trip1 || trip12 || trip2) {
            if (trip1) { trial().dmm.fuseOpen=true; trial().dmm.hold=false; }
            if (trip12) { trial().dmm.fuse12AOpen=true; trial().dmm.hold=false; }
            if (trip2) trial().dmm2.fuseOpen=true;
            continue; // restamp without the opened shunt(s); do not publish provisional values
        }
        bool opened=false;
        for (size_t i=0;i<st.comps.size();++i) {
            const auto& c=st.comps[i];
            if (c.pinADisconnected || c.pinBDisconnected || !c.failure.empty() || !c.lifted.empty()) continue;
            const auto& d=out.compDiags[i];
            if (c.kind=="CP") {
                if (d.voltageV<-.5 || d.voltageV>c.ratingV) {
                    trial().comps[i].failure=d.voltageV<0 ? "reverse" : "overvoltage";
                    opened=true;
                }
            } else if (c.kind=="FUSE") {
                const double maxI = c.ratingA > 0.01 ? c.ratingA : 1.0;
                if (std::fabs(d.currentA) > maxI) {
                    trial().comps[i].failure = "fuse_blown";
                    opened = true;
                }
            } else if (c.kind=="LED") {
                const double maxI = (c.ratingA > 0.0 && c.ratingA < 0.5) ? c.ratingA : 0.030;
                const double maxP = (c.ratedPowerW > 0.0 && std::fabs(c.ratedPowerW - 0.25) > 1e-9) ? c.ratedPowerW : 0.080;
                if (d.currentA > maxI || d.thermal.powerW > maxP) {
                    trial().comps[i].failure = "led_burned";
                    opened = true;
                }
            } else if (c.kind=="R") {
                const double maxP = c.ratedPowerW > 0.0 ? c.ratedPowerW : 0.25;
                if (d.thermal.powerW > maxP * 1.25 || d.thermal.tempC > catalog::resistorProfile(maxP).limitC) {
                    trial().comps[i].failure = "burned";
                    opened = true;
                }
            }
        }
        if (!opened) {
            if (candidate) {
                live.psu.ilimit = il1;
                live.psu.ch2Ilimit = il2;
                live.dmm = std::move(candidate->dmm);
                live.dmm2 = std::move(candidate->dmm2);
                for (size_t i=0; i<live.comps.size(); ++i)
                    live.comps[i].failure.swap(candidate->comps[i].failure);
            }
            gdmUpdateExtrema(live.dmm,out.dmmMain,out.dmmConnected);
            return out;
        }
    }
    LabBenchOutput failed;
    failed.solverCheck.within1Pct = false;
    failed.warnings.push_back("Banco sin estabilizar: no se aplican nuevos fallos");
    return failed;
}

bool dmmProbesDetached(const LabBenchState& st) {
    return st.dmm.probeR.empty() && st.dmm.probeB.empty();
}

bool canReplaceVirtualFuse(const LabBenchState& st) {
    return (st.dmm.fuseOpen || st.dmm.fuse12AOpen) && dmmProbesDetached(st);
}

bool replaceVirtualFuse(LabBenchState& st) {
    if (!canReplaceVirtualFuse(st)) return false;
    st.dmm.fuseOpen = false;
    st.dmm.fuse12AOpen = false;
    return true;
}

bool canReplaceDmm2Fuse(const LabBenchState& st) {
    const auto& d = st.dmm2;
    return d.installed && d.fuseOpen && d.probeR.empty() && d.probeB.empty();
}

bool replaceDmm2Fuse(LabBenchState& st) {
    if (!canReplaceDmm2Fuse(st)) return false;
    st.dmm2.fuseOpen=false;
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

bool canRepairBoardFaults(const LabBenchState& st) {
    return st.opMode != 0 || !(st.psu.on || (st.genPower && (st.gen.on || st.gen2.on)));
}

static bool genericRepairEligible(const BenchComp& c) {
    // A cold joint belongs to the explicit resoldering workflow.
    return !c.failure.empty() && c.failure != "fault_cold_solder";
}

bool repairComponent(LabBenchState& st, const std::string& id) {
    if (!canRepairBoardFaults(st)) return false;
    for (auto& c : st.comps) {
        if (c.id == id && genericRepairEligible(c)) {
            c.failure.clear();
            return true;
        }
    }
    return false;
}

int repairAllFaults(LabBenchState& st) {
    // Each disconnected meter may be serviced independently of the board.
    int count = replaceVirtualFuse(st) ? 1 : 0;
    if (replaceDmm2Fuse(st)) ++count;
    if (!canRepairBoardFaults(st)) return count;
    for (auto& c : st.comps) {
        if (genericRepairEligible(c)) { c.failure.clear(); ++count; }
    }
    return count;
}

std::string benchOutputToJson(const LabBenchState& st, const LabBenchOutput& out) {
    std::ostringstream os;
    const auto reading = [&](double value, int precision) {
        return out.ok && std::isfinite(value) ? fmtNum(value, precision) : std::string("null");
    };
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
       << "    \"dc_valid\": " << (out.dc.ok && out.dc.converged ? "true" : "false") << ",\n"
       << "    \"transient_quality\": {\"valid\": "
       << (out.tr.ok && out.tr.final.ok && out.tr.final.converged ? "true" : "false")
       << ", \"error\": " << jsonEscape(out.tr.error) << "},\n"
       << "    \"crosscheck_quality\": {\"within_1pct\": "
       << (!out.solverCheck.crosscheckRan ? "null" : out.solverCheck.within1Pct ? "true" : "false") << "},\n"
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
    os << "  \"irradiance_wm2\": " << st.irradianceWm2 << ",\n";
    os << "  \"op_mode\": " << st.opMode << ",\n";
    os << "  \"solver_backend\": " << jsonEscape(st.solverBackend.empty() ? "mna" : st.solverBackend) << ",\n";
    os << "  \"transistor_level_ics\": " << (st.transistorLevelIcs ? "true" : "false") << ",\n";
    os << "  \"loaded\": " << (out.ch1Connected ? "true" : "false") << ",\n";
    os << "  \"probe_mode\": " << jsonEscape(st.scope.probe1) << ",\n";
    os << "  \"v_mid_dc\": " << reading(out.nodeMidVoltage, 6) << ",\n";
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
    os << "    \"trigger_counter_hz\": "
       << (out.triggerCounter.valid() ? fmtNum(out.triggerCounter.frequencyHz, 6) : "null") << ",\n";
    os << "    \"trigger_counter_status\": "
       << jsonEscape(gds1202b::triggerCounterStatusName(out.triggerCounter.status)) << ",\n";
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
    os << "    \"cursor_source\": " << jsonEscape(st.scope.cursorSource) << ",\n"
       << "    \"cursor_mode\": " << jsonEscape(st.scope.cursorsOn ? st.scope.cursorMode : "OFF") << ",\n"
       << "    \"cursor_status\": " << jsonEscape(out.cursorStatus) << ",\n"
       << "    \"cx1_div\": " << st.scope.cx1Div << ", \"cx2_div\": " << st.scope.cx2Div << ",\n"
       << "    \"cy1_div\": " << st.scope.cy1Div << ", \"cy2_div\": " << st.scope.cy2Div << ",\n";
    auto cursorNumber=[&](const char* key,bool valid,double value) {
        os << "    \"" << key << "\": ";
        if (valid && std::isfinite(value)) {
            const auto previous=os.precision();
            os << std::setprecision(17) << value;
            os.precision(previous);
        }
        else os << "null";
        os << ",\n";
    };
    cursorNumber("cursor_dt",out.cursorTimeValid,out.cursorDeltaT);
    cursorNumber("cursor_freq_hz",out.cursorFreqValid,out.cursorFreqHz);
    cursorNumber("cursor_delta",out.cursorYValid,out.cursorDeltaY);
    // Keep the legacy voltage key out of V² or unavailable results.
    cursorNumber("cursor_dv",out.cursorYValid && !out.cursorSquared,out.cursorDeltaV);
    os << "    \"cursor_unit\": " << (!out.cursorYValid ? "null" :
        (out.cursorSquared ? "\"V2\"" : "\"V\"")) << ",\n";
    os << "    \"math_unit\": " << (out.mathSamples.empty() ? "null" :
        (st.scope.mathMode==3 ? "\"V2\"" : "\"V\"")) << ",\n";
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
    // Keep math_vpp for the legacy MCP consumer. Read math_span with math_unit.
    os << "    \"math_span\": " << (out.mathSamples.empty() ? "null" : fmtNum(out.mathStats.vpp,9)) << ",\n";
    os << "    \"math_vpp\": " << (out.mathSamples.empty() ? "null" : fmtNum(out.mathStats.vpp,5)) << ",\n";
    os << "    \"math_rms\": " << (out.mathSamples.empty() ? "null" : fmtNum(out.mathStats.rms,5)) << ",\n";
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
    os << "    \"value\": " << reading(out.dmmMain.value, 6) << ",\n";
    os << "    \"shunt_ohms\": " << fmtNum(out.dmmMain.shuntOhms, 4) << ",\n";
    os << "    \"input_ohms\": " << fmtNum(out.dmmMain.inputOhms, 1) << ",\n";
    os << "    \"sub_formatted\": " << jsonEscape(out.dmmSub.formatted) << ",\n";
    os << "    \"sub_unit\": " << jsonEscape(out.dmmSub.unit) << "\n";
    os << "  },\n";
    if (st.dmm2.installed || st.dmm2.fuseOpen) {
        const bool valid = out.ok && out.dmm2Connected;
        os << "  \"dmm2\": {\"installed\": " << (st.dmm2.installed ? "true" : "false")
           << ", \"mode\": \"DCI\", \"connected\": " << (valid ? "true" : "false")
           << ", \"fuse_open\": " << (st.dmm2.fuseOpen ? "true" : "false")
           << ", \"probe_r\": " << jsonEscape(st.dmm2.probeR) << ", \"probe_b\": " << jsonEscape(st.dmm2.probeB)
           << ", \"formatted\": " << jsonEscape(valid ? out.dmm2Main.formatted : "----")
           << ", \"unit\": \"mA\", \"range\": \"50 mA\", \"shunt_ohms\": 1.0"
           << ", \"overload\": " << (valid && out.dmm2Main.overload ? "true" : "false")
           << ", \"value\": " << (valid && !out.dmm2Main.overload ? reading(out.dmm2Main.value, 6) : "null")
           << ", \"raw_a\": " << (valid ? reading(out.dmm2RawA, 10) : "null") << "},\n";
    }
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
    os << "    \"vout\": " << reading(out.psuVout, 4) << ",\n";
    os << "    \"iout\": " << reading(out.psuIout, 5) << ",\n";
    os << "    \"ch2_set_v\": " << fmtNum(st.psu.mode == 0 ? st.psu.ch2Voltage : st.psu.voltage, 3) << ",\n";
    os << "    \"ch2_set_ilim\": " << fmtNum(st.psu.mode != 2 ? st.psu.ch2Ilimit : st.psu.ilimit, 4) << ",\n";
    os << "    \"ch2_vout\": " << reading(out.psuCh2Vout, 4) << ",\n";
    os << "    \"ch2_iout\": " << reading(out.psuCh2Iout, 5) << ",\n";
    os << "    \"series_vout\": " << reading(out.psuSeriesVout, 4) << "\n";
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
    os << "  \"galvanometers\": [";
    UnionFind meterNets;
    bool firstMeter = true;
    for (const auto& c : st.comps) {
        if (c.subtype != physics::galvanometerSubtype) continue;
        if (firstMeter) {
            for (const auto& w : st.wires)
                meterNets.unite(rawNetOfEndpoint(w.a), rawNetOfEndpoint(w.b));
        } else os << ",";
        firstMeter = false;
        const bool sameNet = meterNets.find(rawNetOfEndpoint(c.a)) == meterNets.find(rawNetOfEndpoint(c.b));
        const auto m = physics::readGalvanometerDc(c, out.dc, sameNet);
        const auto precision = os.precision(15);
        os << "\n    {\"id\":" << jsonEscape(c.id) << ",\"a\":" << jsonEscape(c.a)
           << ",\"b\":" << jsonEscape(c.b) << ",\"basis\":\"dc_operating_point\""
           << ",\"status\":" << jsonEscape(m.status)
           << ",\"readable\":" << (m.readable ? "true" : "false");
        if (physics::validGalvanometer(c))
            os << ",\"coil_ohm\":" << c.actual << ",\"full_scale_a\":" << c.param2;
        if (m.readable) {
            os << ",\"current_a\":" << m.currentA << ",\"voltage_v\":" << m.voltageV
               << ",\"power_w\":" << m.powerW << ",\"fraction\":" << m.fraction
               << ",\"needle\":" << m.needle << ",\"overrange\":" << (m.overrange ? "true" : "false");
        } else {
            os << ",\"current_a\":null,\"voltage_v\":null,\"power_w\":null,"
                  "\"fraction\":null,\"needle\":null,\"overrange\":null";
        }
        os << "}";
        os.precision(precision);
    }
    os << "],\n";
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
    os << "  \"irradiance_wm2\": " << st.irradianceWm2 << ",\n";
    os << "  \"op_mode\": " << st.opMode << ",\n";
    os << "  \"solver_backend\": " << jsonEscape(st.solverBackend.empty() ? "mna" : st.solverBackend) << ",\n";
    os << "  \"transistor_level_ics\": " << (st.transistorLevelIcs ? "true" : "false") << ",\n";
    os << "  \"psu\": {\"on\": " << (st.psu.on ? "true" : "false")
       << ", \"ch1_on\": " << (st.psu.ch1On ? "true" : "false")
       << ", \"ch2_on\": " << (st.psu.ch2On ? "true" : "false")
       << ", \"mode\": " << st.psu.mode
       << ", \"voltage\": " << st.psu.voltage << ", \"ilimit\": " << st.psu.ilimit
       << ", \"ch2_voltage\": " << st.psu.ch2Voltage << ", \"ch2_ilimit\": " << st.psu.ch2Ilimit
       << ", \"ripple_vrms\": " << st.psu.rippleVrms << "},\n";
    auto dumpGenAdv = [&](const GenState& g) {
        if (g.modMode != "none" && !g.modMode.empty()) {
            os << ", \"mod_mode\": " << jsonEscape(g.modMode)
               << ", \"mod_freq\": " << g.modFreqHz
               << ", \"mod_depth_pct\": " << g.modDepthPct
               << ", \"fm_dev_hz\": " << g.fmDevHz
               << ", \"pm_dev_deg\": " << g.pmDevDeg
               << ", \"fsk_hop_hz\": " << g.fskHopFreqHz
               << ", \"pwm_dev_duty\": " << g.pwmDevDuty;
        }
        if (g.sweepOn) {
            os << ", \"sweep_on\": true, \"sweep_log\": " << (g.sweepLog ? "true" : "false")
               << ", \"sweep_start_hz\": " << g.sweepStartHz
               << ", \"sweep_stop_hz\": " << g.sweepStopHz
               << ", \"sweep_time_s\": " << g.sweepTimeS;
        }
        if (g.burstOn || (!g.burstMode.empty() && g.burstMode != "TRIG")) {
            os << ", \"burst_on\": " << (g.burstOn ? "true" : "false")
               << ", \"burst_cycles\": " << g.burstCycles
               << ", \"burst_period_s\": " << g.burstPeriodS
               << ", \"burst_mode\": " << jsonEscape(g.burstMode.empty() ? "TRIG" : g.burstMode);
        }
        if (g.trigSource != "INT" && !g.trigSource.empty()) {
            os << ", \"trig_source\": " << jsonEscape(g.trigSource);
        }
    };
    os << "  \"gen\": {\"on\": " << (st.gen.on ? "true" : "false") << ", \"wave\": " << jsonEscape(st.gen.wave)
       << ", \"freq\": " << st.gen.freq << ", \"vpp\": " << st.gen.vpp << ", \"offset\": " << st.gen.offset
       << ", \"phase\": " << st.gen.phaseDeg << ", \"duty\": " << st.gen.duty << ", \"load50\": " << (st.gen.load50 ? "true" : "false");
    dumpGenAdv(st.gen);
    os << "},\n";
    os << "  \"gen2\": {\"on\": " << (st.gen2.on ? "true" : "false") << ", \"wave\": " << jsonEscape(st.gen2.wave)
       << ", \"freq\": " << st.gen2.freq << ", \"vpp\": " << st.gen2.vpp << ", \"offset\": " << st.gen2.offset
       << ", \"phase\": " << st.gen2.phaseDeg << ", \"duty\": " << st.gen2.duty << ", \"load50\": " << (st.gen2.load50 ? "true" : "false");
    dumpGenAdv(st.gen2);
    os << "},\n";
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
       << ", \"cursor_source\": " << jsonEscape(st.scope.cursorSource)
       << ", \"cursor_mode\": " << jsonEscape(st.scope.cursorMode)
       << ", \"ch1_current_probe\": " << (st.scope.ch1CurrentProbe ? "true" : "false")
       << ", \"ch2_current_probe\": " << (st.scope.ch2CurrentProbe ? "true" : "false")
       << ", \"cx1_div\": " << st.scope.cx1Div << ", \"cx2_div\": " << st.scope.cx2Div
       << ", \"cy1_div\": " << st.scope.cy1Div << ", \"cy2_div\": " << st.scope.cy2Div
       << ", \"tip1\": " << jsonEscape(st.scope.tip1) << ", \"gnd1\": " << jsonEscape(st.scope.gnd1)
       << ", \"tip2\": " << jsonEscape(st.scope.tip2) << ", \"gnd2\": " << jsonEscape(st.scope.gnd2);
    if (!st.scope.ch1ColorHex.empty() && st.scope.ch1ColorHex != "#ffe050")
        os << ", \"ch1_color\": " << jsonEscape(st.scope.ch1ColorHex);
    if (!st.scope.ch2ColorHex.empty() && st.scope.ch2ColorHex != "#62d3ff")
        os << ", \"ch2_color\": " << jsonEscape(st.scope.ch2ColorHex);
    if (!st.scope.mathColorHex.empty() && st.scope.mathColorHex != "#ff91cf")
        os << ", \"math_color\": " << jsonEscape(st.scope.mathColorHex);
    os << "},\n";
    os << "  \"dmm\": {\"mode\": " << jsonEscape(st.dmm.mode) << ", \"manual_fs\": " << st.dmm.manualFullScale
       << ", \"low_jack\": " << (st.dmm.lowJack?"true":"false")
       << ", \"high_jack\": " << (st.dmm.highJack?"true":"false")
       << ", \"fuse_open\": " << (st.dmm.fuseOpen?"true":"false")
       << ", \"fuse_12a_open\": " << (st.dmm.fuse12AOpen?"true":"false")
       << ", \"rel_ref\": " << st.dmm.relRef << ", \"secondary\": " << jsonEscape(st.dmm.secondary) << ", \"hold_pct\": " << st.dmm.holdPct
       << ", \"hold\": " << (st.dmm.hold ? "true" : "false") << ", \"rel\": " << (st.dmm.rel ? "true" : "false")
       << ", \"min_max_active\": " << (st.dmm.minMaxActive ? "true" : "false");
    if (std::isfinite(st.dmm.minVal) && st.dmm.minVal < 1e20) os << ", \"min_val\": " << st.dmm.minVal;
    if (std::isfinite(st.dmm.maxVal) && st.dmm.maxVal > -1e20) os << ", \"max_val\": " << st.dmm.maxVal;
    os << ", \"dbm_ref_ohms\": " << st.dmm.dbmRefOhms
       << ", \"det_rate\": " << jsonEscape(std::string(1, st.dmm.detRate))
       << ", \"high_input_z\": " << (st.dmm.highInputZ ? "true" : "false")
       << ", \"cont_threshold_ohms\": " << st.dmm.contThresholdOhms
       << ", \"freq_in_jack\": " << jsonEscape(st.dmm.freqInJack)
       << ", \"trig_ext\": " << (st.dmm.trigExt ? "true" : "false")
       << ", \"vfd_light\": " << st.dmm.vfdLight
       << ", \"beep_mode\": " << jsonEscape(st.dmm.beepMode)
       << ", \"probe_r\": " << jsonEscape(st.dmm.probeR) << ", \"probe_b\": " << jsonEscape(st.dmm.probeB) << "},\n";
    if (st.dmm2.installed || st.dmm2.fuseOpen)
        os << "  \"dmm2\": {\"installed\": " << (st.dmm2.installed ? "true" : "false")
           << ", \"fuse_open\": " << (st.dmm2.fuseOpen ? "true" : "false")
           << ", \"probe_r\": " << jsonEscape(st.dmm2.probeR) << ", \"probe_b\": " << jsonEscape(st.dmm2.probeB) << "},\n";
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
           << ", \"led_hex\": " << jsonEscape(c.ledHex);
        if (c.kind=="LED" && c.ledOnCurrentA!=0.0)
            os << ", \"led_on_current_a\": " << c.ledOnCurrentA;
        os << ", \"pot_pos\": " << c.potPos << ", \"tag\": " << jsonEscape(c.tag) << "}"
           << (i + 1 < st.comps.size() ? "," : "") << "\n";
    }
    os << "  ],\n";
    os << "  \"wires\": [\n";
    for (size_t i = 0; i < st.wires.size(); ++i) {
        const auto& w = st.wires[i];
        os << "    {\"id\": " << jsonEscape(w.id) << ", \"a\": " << jsonEscape(w.a)
           << ", \"b\": " << jsonEscape(w.b) << ", \"color\": " << w.color;
        if (!w.bendGuide.empty()) os << ", \"bend_guide\": " << jsonEscape(w.bendGuide);
        os << "}" << (i + 1 < st.wires.size() ? "," : "") << "\n";
    }
    os << "  ]";
    if (!st.externalPinVoltages.empty()) {
        os << ",\n  \"external_pins\": {";
        bool firstPin = true;
        for (const auto& [pinName, volts] : st.externalPinVoltages) {
            if (!std::isfinite(volts)) continue;
            if (!firstPin) os << ", ";
            firstPin = false;
            double rOut = 25.0;
            if (auto it = st.externalPinResistances.find(pinName); it != st.externalPinResistances.end() && std::isfinite(it->second) && it->second > 0.0) {
                rOut = it->second;
            }
            os << jsonEscape(pinName) << ": {\"v\": " << volts << ", \"r\": " << rOut << "}";
        }
        os << "}";
    }
    os << "\n}\n";
    return os.str();
}

std::expected<LabBenchState, std::string> parseBenchStateJson(const std::string& jsonText) {
    JParser p{jsonText, 0};
    JVal root;
    if (!p.parse(root) || root.type != JVal::Obj) return std::unexpected(std::string{"JSON invalido"});
    p.ws();
    if (p.i != jsonText.size()) return std::unexpected(std::string{"JSON invalido"});
    // Preset-only saves inherit either collection when it is absent. Explicit
    // arrays, even empty ones, replace it. Never inherit through a wrong type.
    for (const auto* collection : {"comps", "wires"}) {
        const auto* entries = root.get(collection);
        if (!entries) continue;
        if (entries->type != JVal::Arr)
            return std::unexpected(std::string(collection) + ": se esperaba una lista");
        for (size_t i = 0; i < entries->arr.size(); ++i) {
            const auto& item = entries->arr[i];
            const auto label = item.getStr("id", std::string(collection) + "[" + std::to_string(i) + "]");
            if (item.type != JVal::Obj) return std::unexpected(label + ": se esperaba un objeto");
            // A lifted lead retains its physical position. "0" and "GND" are
            // distinct labels here; neither can be inferred from a missing pin.
            // Only require additional pins that the solver would otherwise
            // silently connect to 0 or to a synthetic transformer secondary.
            // Optional gates, potentiometer wipers and sense pairs stay optional.
            const auto kind = std::string_view(collection)=="comps" ? item.getStr("kind","R") : "";
            const bool four = kind=="TRAFO" || kind=="VCVS" || kind=="VCCS" ||
                              kind=="CCVS" || kind=="CCCS";
            const bool three = kind=="BJT_NPN" || kind=="BJT_PNP" || kind=="NMOS" ||
                               kind=="PMOS" || kind=="JFET" || kind=="IGBT";
            constexpr const char* pins[]={"a","b","c","d"};
            const int n=four ? 4 : three ? 3 : 2;
            for (int k=0;k<n;++k) {
                const auto* pin=pins[k];
                const auto* value = item.get(pin);
                const std::string where = label + "." + pin + ": ";
                if (!value) return std::unexpected(where + "falta el terminal");
                if (value->type == JVal::Null) return std::unexpected(where + "terminal nulo");
                if (value->type != JVal::Str) return std::unexpected(where + "el terminal debe ser texto");
                const auto& key = value->str;
                if (key.empty()) return std::unexpected(where + "terminal vacio");
                bool rail = false;
                int column = 0, row = 0;
                if (!breadboard::verify_detail::label(key) ||
                    ((key.starts_with("H:") || key.starts_with("RAIL:")) &&
                     !breadboard::verify_detail::decode(key, rail, column, row)))
                    return std::unexpected(where + "contacto invalido");
            }
            if (std::string_view(collection)=="wires") {
                if (const auto* guide=item.get("bend_guide")) {
                    const auto boardAddress=[](const std::string& key) {
                        bool rail=false; int col=0,row=0;
                        return breadboard::verify_detail::decode(key,rail,col,row);
                    };
                    const auto a=item.getStr("a"), b=item.getStr("b");
                    if (guide->type!=JVal::Str || !boardAddress(guide->str) ||
                        !boardAddress(a) || !boardAddress(b) ||
                        a==b || guide->str==a || guide->str==b)
                        return std::unexpected(label+".bend_guide: guia visual invalida para un puente de placa");
                }
            }
        }
    }
    int pid = static_cast<int>(root.getNum("preset_id", 0));
    auto outState = makePresetBench(pid);
    outState.tecLabId = root.getStr("tec_lab_id", outState.tecLabId);
    outState.sensorC=std::clamp(root.getNum("sensor_c",25.),-20.,80.);
    outState.lightLux=std::clamp(root.getNum("light_lux",500.),0.1,100000.);
    outState.irradianceWm2=std::clamp(root.getNum("irradiance_wm2",1000.),0.0,1500.0);
    outState.opMode = static_cast<int>(root.getNum("op_mode", outState.opMode));
    outState.solverBackend = root.getStr("solver_backend", outState.solverBackend);
    outState.transistorLevelIcs = root.getBool("transistor_level_ics", outState.transistorLevelIcs);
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
    auto parseGenAdv = [](const JVal* gen, GenState& dst) {
        dst.on = gen->getBool("on", dst.on);
        dst.wave = gen->getStr("wave", dst.wave);
        dst.freq = gen->getNum("freq", dst.freq);
        dst.vpp = gen->getNum("vpp", dst.vpp);
        dst.offset = gen->getNum("offset", dst.offset);
        dst.phaseDeg = gen->getNum("phase", dst.phaseDeg);
        dst.duty = gen->getNum("duty", dst.duty);
        dst.load50 = gen->getBool("load50", dst.load50);
        dst.modMode = gen->getStr("mod_mode", dst.modMode);
        dst.modFreqHz = gen->getNum("mod_freq", dst.modFreqHz);
        dst.modDepthPct = gen->getNum("mod_depth_pct", dst.modDepthPct);
        dst.fmDevHz = gen->getNum("fm_dev_hz", dst.fmDevHz);
        dst.pmDevDeg = gen->getNum("pm_dev_deg", dst.pmDevDeg);
        dst.fskHopFreqHz = gen->getNum("fsk_hop_hz", dst.fskHopFreqHz);
        dst.pwmDevDuty = gen->getNum("pwm_dev_duty", dst.pwmDevDuty);
        dst.sweepOn = gen->getBool("sweep_on", dst.sweepOn);
        dst.sweepLog = gen->getBool("sweep_log", dst.sweepLog);
        dst.sweepStartHz = gen->getNum("sweep_start_hz", dst.sweepStartHz);
        dst.sweepStopHz = gen->getNum("sweep_stop_hz", dst.sweepStopHz);
        dst.sweepTimeS = gen->getNum("sweep_time_s", dst.sweepTimeS);
        dst.burstOn = gen->getBool("burst_on", dst.burstOn);
        dst.burstCycles = static_cast<int>(gen->getNum("burst_cycles", dst.burstCycles));
        dst.burstPeriodS = gen->getNum("burst_period_s", dst.burstPeriodS);
        {
            const std::string bm = gen->getStr("burst_mode", dst.burstMode);
            dst.burstMode = (bm == "GAT" || bm == "GATED") ? "GAT" : "TRIG";
        }
        dst.trigSource = gen->getStr("trig_source", dst.trigSource);
    };
    if (auto* gen = root.get("gen")) parseGenAdv(gen, outState.gen);
    if (auto* gen = root.get("gen2")) parseGenAdv(gen, outState.gen2);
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
        // Compatibility: only an ABSENT key means historical CH1 + both axes.
        // Do not coerce explicit garbage to a valid-looking voltage.
        if (sc->get("cursor_source") && sc->get("cursorSource") &&
            sc->getStr("cursor_source","")!=sc->getStr("cursorSource",""))
            return std::unexpected(std::string{"Conflicting cursor source keys"});
        s.cursorSource=sc->get("cursor_source") ? sc->getStr("cursor_source","") :
            (sc->get("cursorSource") ? sc->getStr("cursorSource","") : "CH1");
        s.cursorMode=sc->get("cursor_mode") ? sc->getStr("cursor_mode","") : "BOTH";
        if (s.cursorMode=="OFF" && !sc->getBool("cursors_on",false)) {
            s.cursorMode="BOTH"; s.cursorsOn=false;
        }
        if (!isCursorSource(s.cursorSource) || !isCursorMode(s.cursorMode))
            return std::unexpected(std::string{"Invalid cursor source or mode"});
        for (auto key:{"cursors_on","ch1_current_probe","ch2_current_probe"})
            if (const auto* v=sc->get(key); v && v->type!=JVal::Bool)
                return std::unexpected(std::string{"Invalid scope flag: "}+key);
        s.ch1CurrentProbe=sc->getBool("ch1_current_probe",false);
        s.ch2CurrentProbe=sc->getBool("ch2_current_probe",false);
        for (auto key:{"cx1_div","cx2_div","cy1_div","cy2_div","offset1_div","offset2_div",
                       "vdiv1","vdiv2","sdiv","math_mode","math_a","math_b","math_vdiv","math_y"})
            if (const auto* v=sc->get(key); v && (v->type!=JVal::Num || !std::isfinite(v->num)))
                return std::unexpected(std::string{"Invalid scope number: "}+key);
        const double mode=sc->getNum("math_mode",s.mathMode);
        const double a=sc->getNum("math_a",1.), b=sc->getNum("math_b",2.);
        if (mode<0. || mode>4. || std::trunc(mode)!=mode || (a!=1. && a!=2.) || (b!=1. && b!=2.))
            return std::unexpected(std::string{"Invalid Math selection"});
        s.mathMode=s.fftOn?0:static_cast<int>(mode);
        s.earthIsolated = sc->getBool("earth_isolated", s.earthIsolated);
        s.mathA=sc->getNum("math_a",1.)==2.?2:1;
        s.mathB=sc->getNum("math_b",2.)==1.?1:2;
        s.mathVdiv=sc->getNum("math_vdiv",1.);
        s.mathY=sc->getNum("math_y",0.);
        if (!(s.vdiv1>0.) || !(s.vdiv2>0.) || !(s.sdiv>0.) || !(s.mathVdiv>0.) ||
            std::abs(s.mathY)>12. || !std::isfinite(s.mathVdiv*(8.+std::abs(s.mathY))) ||
            !std::isfinite(s.vdiv1*(8.+std::abs(s.offset1Div))) ||
            !std::isfinite(s.vdiv2*(8.+std::abs(s.offset2Div))) || !std::isfinite(s.sdiv*10.))
            return std::unexpected(std::string{"Invalid scope scale or Math offset"});
        outState.scope.cursorsOn = sc->getBool("cursors_on", outState.scope.cursorsOn);
        outState.scope.cx1Div = sc->getNum("cx1_div", outState.scope.cx1Div);
        outState.scope.cx2Div = sc->getNum("cx2_div", outState.scope.cx2Div);
        outState.scope.cy1Div = sc->getNum("cy1_div", outState.scope.cy1Div);
        outState.scope.cy2Div = sc->getNum("cy2_div", outState.scope.cy2Div);
        if (std::abs(s.cx1Div)>5. || std::abs(s.cx2Div)>5. ||
            std::abs(s.cy1Div)>4. || std::abs(s.cy2Div)>4.)
            return std::unexpected(std::string{"Cursor outside the grid"});
        outState.scope.tip1 = sc->getStr("tip1", outState.scope.tip1);
        outState.scope.gnd1 = sc->getStr("gnd1", outState.scope.gnd1);
        outState.scope.tip2 = sc->getStr("tip2", outState.scope.tip2);
        outState.scope.gnd2 = sc->getStr("gnd2", outState.scope.gnd2);
        auto validHex = [](const std::string& h) {
            if (h.size() != 7 || h[0] != '#') return false;
            for (size_t i = 1; i < 7; ++i)
                if (!std::isxdigit(static_cast<unsigned char>(h[i]))) return false;
            return true;
        };
        if (auto c1 = sc->getStr("ch1_color", ""); validHex(c1)) outState.scope.ch1ColorHex = c1;
        if (auto c2 = sc->getStr("ch2_color", ""); validHex(c2)) outState.scope.ch2ColorHex = c2;
        if (auto cm = sc->getStr("math_color", ""); validHex(cm)) outState.scope.mathColorHex = cm;
    }
    if (auto* dm = root.get("dmm")) {
        outState.dmm.mode = dm->getStr("mode", outState.dmm.mode);
        outState.dmm.manualFullScale = dm->getNum("manual_fs", outState.dmm.manualFullScale);
        outState.dmm.highJack = dm->getBool("high_jack", false);
        outState.dmm.lowJack = dm->getBool("low_jack", !outState.dmm.highJack && (outState.dmm.mode=="DCI" || outState.dmm.mode=="ACI" || outState.dmm.mode=="DCACI"));
        if (outState.dmm.lowJack && outState.dmm.highJack) outState.dmm.highJack = false;
        outState.dmm.fuseOpen = dm->getBool("fuse_open", false);
        outState.dmm.fuse12AOpen = dm->getBool("fuse_12a_open", false);
        outState.dmm.hold = dm->getBool("hold", outState.dmm.hold);
        const double h = dm->getNum("hold_pct",1.);
        outState.dmm.holdPct = h==.01 || h==.1 || h==10. ? h : 1.;
        auto& d = outState.dmm;
        const auto sub = dm->getStr("secondary","");
        const bool validSub =
            (d.mode=="ACV" && (sub=="DCV" || sub=="ACV" || sub=="FREQ" || sub=="PERIOD")) ||
            (d.mode=="DCV" && (sub=="ACV" || sub=="DCV")) ||
            ((d.mode=="FREQ" || d.mode=="PERIOD") && (sub=="ACV" || sub=="ACI" || sub=="FREQ" || sub=="PERIOD")) ||
            (d.mode=="DCI" && (sub=="ACI" || sub=="DCI")) ||
            (d.mode=="ACI" && (sub=="DCI" || sub=="ACI" || sub=="FREQ" || sub=="PERIOD")) ||
            (d.mode=="OHM" && sub=="OHM");
        if (validSub) d.secondary = sub;
        else d.secondary.clear();
        d.relRef = dm->getNum("rel_ref",0.);
        d.rel = dm->getBool("rel",false) && gdmRecordMode(d.mode) && std::isfinite(d.relRef);
        d.minMaxActive = dm->getBool("min_max_active", false);
        if (const auto* mv = dm->get("min_val"); mv && mv->type == JVal::Num && std::isfinite(mv->num)) d.minVal = mv->num;
        if (const auto* xv = dm->get("max_val"); xv && xv->type == JVal::Num && std::isfinite(xv->num)) d.maxVal = xv->num;
        d.dbmRefOhms = std::clamp(dm->getNum("dbm_ref_ohms", 600.0), 2.0, 10000.0);
        {
            const std::string dr = dm->getStr("det_rate", std::string(1, d.detRate));
            d.detRate = (!dr.empty() && (dr[0] == 'S' || dr[0] == 'M' || dr[0] == 'F')) ? dr[0] : 'M';
        }
        d.highInputZ = dm->getBool("high_input_z", false);
        d.contThresholdOhms = std::clamp(dm->getNum("cont_threshold_ohms", 10.0), 1.0, 1000.0);
        {
            const std::string fij = dm->getStr("freq_in_jack", "VOLT");
            d.freqInJack = (fij == "500mA" || fij == "10A") ? fij : "VOLT";
        }
        d.trigExt = dm->getBool("trig_ext", false);
        d.vfdLight = std::clamp(static_cast<int>(std::llround(dm->getNum("vfd_light", 5.0))), 1, 5);
        {
            const std::string bm = dm->getStr("beep_mode", "PASS");
            d.beepMode = (bm == "FAIL" || bm == "OFF") ? bm : "PASS";
        }
        outState.dmm.probeR = dm->getStr("probe_r", outState.dmm.probeR);
        outState.dmm.probeB = dm->getStr("probe_b", outState.dmm.probeB);
    }
    if (const auto* dm2 = root.get("dmm2")) {
        if (dm2->type != JVal::Obj || dm2->obj.size() != 4)
            return std::unexpected("dmm2: se esperaba installed, fuse_open, probe_r y probe_b");
        const auto* installed = dm2->get("installed");
        const auto* fuse = dm2->get("fuse_open");
        const auto* r = dm2->get("probe_r");
        const auto* b = dm2->get("probe_b");
        if (!installed || installed->type != JVal::Bool || !fuse || fuse->type != JVal::Bool ||
            !r || r->type != JVal::Str || !b || b->type != JVal::Str ||
            !validDmm2Endpoint(r->str) || !validDmm2Endpoint(b->str))
            return std::unexpected("dmm2: indicador, fusible o contacto de protoboard inválido");
        if (!installed->b && (!r->str.empty() || !b->str.empty()))
            return std::unexpected("dmm2: retire las dos puntas si el amperímetro no está instalado");
        outState.dmm2 = {installed->b, fuse->b, r->str, b->str};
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
            c.potPos = std::clamp(item.getNum("pot_pos", 0.5), 0.0, 1.0);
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
            if (const auto* onCurrent=item.get("led_on_current_a")) {
                if (c.kind!="LED" || onCurrent->type!=JVal::Num || !BenchComp::validLedOnCurrent(onCurrent->num))
                    return std::unexpected("led_on_current_a: se requiere un LED y corriente entre 0 y 1 A");
                c.ledOnCurrentA=onCurrent->num;
            }
            outState.comps.push_back(c);
        }
    }
    for (const auto& c : outState.comps) {
        if (c.subtype != physics::galvanometerSubtype) continue;
        if (!physics::validGalvanometer(c) ||
            std::count_if(outState.comps.begin(), outState.comps.end(),
                [&](const BenchComp& other) { return c.id == other.id; }) != 1) {
            return std::unexpected("Galvanometro " + c.id +
                ": use R, id unico, dos terminales, bobina >= 1 mOhm y param2 > 0 A");
        }
    }
    if (auto* ws = root.get("wires"); ws && ws->type == JVal::Arr) {
        outState.wires.clear();
        for (const auto& item : ws->arr) {
            BenchWire w;
            w.id = item.getStr("id", "W1");
            w.a = item.getStr("a"); w.b = item.getStr("b");
            w.color = static_cast<int>(item.getNum("color", 0));
            w.bendGuide = item.getStr("bend_guide");
            outState.wires.push_back(w);
        }
    }
    if (auto* ep = root.get("external_pins"); ep && ep->type == JVal::Obj) {
        outState.externalPinVoltages.clear();
        outState.externalPinResistances.clear();
        for (const auto& [pinName, entry] : ep->obj) {
            if (entry.type == JVal::Obj) {
                const double v = entry.getNum("v", NAN);
                const double r = entry.getNum("r", 25.0);
                if (std::isfinite(v)) {
                    outState.externalPinVoltages[pinName] = v;
                    outState.externalPinResistances[pinName] = (std::isfinite(r) && r > 0.0) ? r : 25.0;
                }
            }
        }
    }
    if (outState.dmm2.installed &&
        (std::any_of(outState.comps.begin(), outState.comps.end(), [](const BenchComp& c) {
            return dmm2ElementIdReserved(c.id);
        }) || std::any_of(outState.wires.begin(), outState.wires.end(), [](const BenchWire& w) {
            return dmm2ElementIdReserved(w.id);
        })))
        return std::unexpected("dmm2: identificación reservada DMM_AUX_BURDEN usada en el montaje");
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
    for (const auto& c : st.comps) { reg(c.a); reg(c.b); reg(c.c); reg(c.d); reg(c.e); }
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
    const auto refCanon = benchReference(st, canonOf, psuCh1Neg, psuCh2Neg, genGnd);

    auto CN = [&](const std::string& ep) -> std::string {
        std::string raw = rawNetOfEndpoint(ep);
        auto it = canonOf.find(raw);
        std::string c = (it == canonOf.end()) ? uf.find(raw) : it->second;
        return c == refCanon ? std::string("0") : c;
    };

    std::vector<Element> els;
    stampBenchGpe(els, st, CN);
    // GPE-2323 green GND binding post is bonded to chassis PE ("0") when wired.
    {
        bool psuGndWired = false;
        for (const auto& w : st.wires) {
            if (rawNetOfEndpoint(w.a) == "PSU_GND" || rawNetOfEndpoint(w.b) == "PSU_GND") {
                psuGndWired = true;
                break;
            }
        }
        const std::string nPe = CN("PSU_GND");
        if (psuGndWired && nPe != "0") {
            Element pe; pe.id = "PSU_PE_BOND"; pe.kind = Element::Kind::Resistor;
            pe.a = nPe; pe.b = "0"; pe.R = 0.01;
            els.push_back(pe);
        }
    }
    const size_t gpeCount = els.size();
    stampBenchGenerators(els, st, CN);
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
            stampPot(els, c, na, c.c.empty() ? c.id + "_WIPER" : CN(c.c), nb);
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
        } else if (c.kind == "NMOS" || c.kind == "PMOS") {
            els.push_back(benchMosfet(c, na, nb, c.c.empty() ? "0" : CN(c.c)));
        } else if (c.kind == "VCVS" || c.kind == "VCCS" || c.kind == "CCVS" || c.kind == "CCCS") {
            Element e; e.id = c.id;
            if (c.kind == "VCVS") e.kind = Element::Kind::Vcvs;
            else if (c.kind == "VCCS") e.kind = Element::Kind::Vccs;
            else if (c.kind == "CCVS") e.kind = Element::Kind::Ccvs;
            else e.kind = Element::Kind::Cccs;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? "0" : CN(c.c);
            e.d = c.d.empty() ? "0" : CN(c.d);
            e.gain = (c.param2 != 0.0) ? c.param2 : c.nominal;
            els.push_back(e);
        } else if (c.kind == "TRAFO") {
            Element e; e.id = c.id; e.kind = Element::Kind::Transformer;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? (c.id + "_S1") : CN(c.c);
            e.d = c.d.empty() ? "0" : CN(c.d);
            e.turnsRatio = c.nominal > 1e-4 ? c.nominal : 0.5;
            e.kCoupling = (c.param2 > 0.0 && c.param2 < 1.0) ? c.param2 : 0.995;
            e.L = 2.0; e.L2 = e.L * e.turnsRatio * e.turnsRatio;
            e.rWinding = std::max(0.05, c.esr);
            els.push_back(e);
        } else if (c.kind == "SCR") {
            Element e; e.id = c.id; e.kind = Element::Kind::Scr;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? "" : CN(c.c);
            e.iGateTrig = (c.nominal > 1e-6 && c.nominal < 0.5) ? c.nominal : 5e-4;
            e.iHold = (c.param2 > 1e-6 && c.param2 < 0.5) ? c.param2 : 5e-3;
            els.push_back(e);
        } else if (c.kind == "PV_PANEL") {
            Element e; e.id = c.id; e.kind = Element::Kind::PvCell;
            e.a = na; e.b = nb;
            e.iPhoto = c.nominal > 1e-4 ? c.nominal : 1.0;
            e.cellsSeries = (c.param2 > 0.5) ? std::max(1.0, std::round(c.param2 / 0.6)) : 36.0;
            e.irradianceWm2 = std::max(0.0, st.irradianceWm2);
            e.tempC = st.sensorC;
            e.rSeries = std::max(0.05, c.esr > 0.0 ? c.esr : 0.35);
            e.rShunt = 200.0;
            els.push_back(e);
        } else if (c.kind == "JFET") {
            Element e; e.id = c.id; e.kind = Element::Kind::JfetN;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.vth = c.nominal > 0.1 ? std::fabs(c.nominal) : 2.5;
            e.kp = c.param2 > 1e-6 ? c.param2 : 1.5e-3;
            els.push_back(e);
        } else if (c.kind == "VARACTOR") {
            Element e; e.id = c.id; e.kind = Element::Kind::Varactor; e.a = na; e.b = nb;
            if (c.nominal > 1e-15 && c.nominal < 1e-6) e.cjo = c.nominal;
            e.subtype = c.subtype.empty() ? "BB139" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "SCHOTTKY") {
            Element e; e.id = c.id; e.kind = Element::Kind::SchottkyDiode; e.a = na; e.b = nb;
            e.Is = (c.nominal > 1e-12 && c.nominal < 1e-2) ? c.nominal : 1e-5;
            e.n = (c.param2 >= 0.9 && c.param2 <= 2.5) ? c.param2 : 1.05;
            els.push_back(e);
        } else if (c.kind == "IGBT") {
            Element e; e.id = c.id; e.kind = Element::Kind::Igbt;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.vth = c.nominal > 0.5 ? c.nominal : 4.5;
            e.kp = c.param2 > 1e-3 ? c.param2 : 1.5;
            els.push_back(e);
        } else if (c.kind == "TRIAC") {
            Element e; e.id = c.id; e.kind = Element::Kind::Triac;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "" : CN(c.c);
            e.iGateTrig = (c.nominal > 1e-6 && c.nominal < 0.5) ? c.nominal : 5e-4;
            e.iHold = (c.param2 > 1e-6 && c.param2 < 0.5) ? c.param2 : 5e-3;
            els.push_back(e);
        } else if (c.kind == "REGULATOR") {
            Element e; e.id = c.id; e.kind = Element::Kind::Regulator;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            e.vReg = c.nominal > 0.5 ? c.nominal : 5.0;
            e.vDrop = c.param2 > 0.05 ? c.param2 : 1.7;
            els.push_back(e);
        } else if (c.kind == "SHUNT") {
            const double rShunt = std::max(1e-4, c.actual > 0.0 ? c.actual : (c.nominal > 0.0 ? c.nominal : 0.1));
            if (!c.c.empty() || !c.d.empty()) {
                const std::string mA = c.id + "_KA", mB = c.id + "_KB";
                Element rfa; rfa.id = c.id + "_FA"; rfa.kind = Element::Kind::Resistor; rfa.a = na; rfa.b = mA; rfa.R = 5e-3;
                Element rfb; rfb.id = c.id + "_FB"; rfb.kind = Element::Kind::Resistor; rfb.a = mB; rfb.b = nb; rfb.R = 5e-3;
                Element rs; rs.id = c.id; rs.kind = Element::Kind::Resistor; rs.a = mA; rs.b = mB; rs.R = rShunt;
                els.push_back(rfa); els.push_back(rfb); els.push_back(rs);
                if (!c.c.empty()) { Element rsc; rsc.id = c.id + "_SC"; rsc.kind = Element::Kind::Resistor; rsc.a = CN(c.c); rsc.b = mA; rsc.R = 1e-3; els.push_back(rsc); }
                if (!c.d.empty()) { Element rsd; rsd.id = c.id + "_SD"; rsd.kind = Element::Kind::Resistor; rsd.a = CN(c.d); rsd.b = mB; rsd.R = 1e-3; els.push_back(rsd); }
            } else {
                Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = rShunt;
                els.push_back(e);
            }
        } else if (c.kind == "XTAL") {
            const double f0 = (c.nominal > 1e3 && std::isfinite(c.nominal)) ? c.nominal : 16e6;
            const double w0 = 6.28318530717958647692 * f0;
            const double rm = (c.esr > 1.0 && std::isfinite(c.esr)) ? c.esr : 25.0;
            const double q = (c.param2 > 100.0 && std::isfinite(c.param2)) ? c.param2 : 20000.0;
            const double lm = (q * rm) / w0;
            const double cm = 1.0 / (w0 * w0 * lm);
            const std::string n1 = c.id + "_XM1", n2 = c.id + "_XM2";
            Element er; er.id = c.id + "_RM"; er.kind = Element::Kind::Resistor; er.a = na; er.b = n1; er.R = rm;
            Element el; el.id = c.id + "_LM"; el.kind = Element::Kind::Inductor; el.a = n1; el.b = n2; el.L = lm;
            Element ec; ec.id = c.id + "_CM"; ec.kind = Element::Kind::Capacitor; ec.a = n2; ec.b = nb; ec.C = cm;
            Element e0; e0.id = c.id + "_C0"; e0.kind = Element::Kind::Capacitor; e0.a = na; e0.b = nb; e0.C = 5e-12;
            Element rb2; rb2.id = c.id + "_BLEED"; rb2.kind = Element::Kind::Resistor; rb2.a = na; rb2.b = nb; rb2.R = 1e12;
            els.push_back(er); els.push_back(el); els.push_back(ec); els.push_back(e0); els.push_back(rb2);
        } else if (c.kind == "BATTERY") {
            const double vb = (c.nominal >= 0.0 && std::isfinite(c.nominal)) ? c.nominal : 9.0;
            const double rInt = (c.param2 > 1e-3 && std::isfinite(c.param2)) ? c.param2 : 0.25;
            const std::string nInt = c.id + "_BINT";
            Element vs; vs.id = c.id; vs.kind = Element::Kind::VSource; vs.a = nInt; vs.b = nb;
            vs.source.type = SourceDesc::Type::Dc; vs.source.value = vb;
            Element rs; rs.id = c.id + "_RINT"; rs.kind = Element::Kind::Resistor; rs.a = nInt; rs.b = na; rs.R = rInt;
            els.push_back(vs); els.push_back(rs);
        } else if (c.kind == "OPAMP") {
            Element e; e.id = c.id; e.kind = Element::Kind::OpAmp;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.gain = c.param2 > 10.0 ? c.param2 : 1e5;
            els.push_back(e);
        } else if (c.kind == "NE555") {
            Element e; e.id = c.id; e.kind = Element::Kind::Ne555;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.subtype = "NE555";
            els.push_back(e);
        } else if (c.kind == "GATE") {
            Element e; e.id = c.id; e.kind = Element::Kind::LogicGate;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.subtype = c.subtype.empty() ? "AND" : c.subtype;
            els.push_back(e);
        } else if (c.kind == "PHOTODIODE") {
            Element e; e.id = c.id; e.kind = Element::Kind::Photodiode; e.a = na; e.b = nb;
            e.responsivityAW = (c.nominal > 0.0 && std::isfinite(c.nominal)) ? c.nominal : 0.6;
            e.opticalPowerW = (c.param2 >= 0.0 && std::isfinite(c.param2)) ? c.param2 : std::max(0.0, st.lightLux * 1e-6);
            e.rSeries = (c.esr > 0.1 && std::isfinite(c.esr)) ? c.esr : 5.0;
            els.push_back(e);
        } else if (c.kind == "TUNNEL_DIODE") {
            Element e; e.id = c.id; e.kind = Element::Kind::TunnelDiode; e.a = na; e.b = nb;
            if (c.nominal > 0.0 && std::isfinite(c.nominal)) e.tunnelIp = c.nominal;
            if (c.param2 > 0.0 && std::isfinite(c.param2)) e.tunnelVp = c.param2;
            els.push_back(e);
        } else if (c.kind == "ANALOG_SWITCH") {
            Element e; e.id = c.id; e.kind = Element::Kind::AnalogSwitch;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? (c.id + "_CTRL") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.rOn = (c.nominal > 0.5 && std::isfinite(c.nominal)) ? c.nominal : 80.0;
            els.push_back(e);
        } else if (c.kind == "LM3914") {
            Element rin; rin.id = c.id + "_SIG"; rin.kind = Element::Kind::Resistor; rin.a = na; rin.b = nb; rin.R = 10e6;
            els.push_back(rin);
            const std::string& vPlusEp = !c.c.empty() ? c.c : c.d;
            if (!vPlusEp.empty()) {
                Element rsup; rsup.id = c.id + "_SUP"; rsup.kind = Element::Kind::Resistor;
                rsup.a = CN(vPlusEp); rsup.b = nb; rsup.R = 1500.0;
                els.push_back(rsup);
            }
            if (!c.c.empty() && !c.d.empty() && !c.e.empty()) {
                const std::string nVplus = CN(c.c);
                const std::string nRefOut = CN(c.d);
                const std::string nRefAdj = CN(c.e);
                const std::string nBg = c.id + "_BG";
                Element rlad; rlad.id = c.id + "_LADDER"; rlad.kind = Element::Kind::Resistor;
                rlad.a = nRefOut; rlad.b = nb; rlad.R = 10000.0;
                els.push_back(rlad);
                Element radj; radj.id = c.id + "_ADJBLEED"; radj.kind = Element::Kind::Resistor;
                radj.a = nRefAdj; radj.b = nb; radj.R = 1e7;
                els.push_back(radj);
                Element vbg; vbg.id = c.id + "_VBG"; vbg.kind = Element::Kind::VSource;
                vbg.a = nBg; vbg.b = nRefAdj;
                vbg.source.type = SourceDesc::Type::Dc; vbg.source.value = 1.25;
                els.push_back(vbg);
                Element oaref; oaref.id = c.id + "_REFAMP"; oaref.kind = Element::Kind::OpAmp;
                oaref.a = nBg; oaref.b = nRefOut; oaref.c = nRefOut;
                oaref.d = nVplus; oaref.e = nb;
                oaref.gain = 1e4; oaref.rin = 1e8; oaref.rout = 5.0; oaref.vDrop = 1.5;
                els.push_back(oaref);
            }
        }
    }
    if (!stampResolvedMeters(els, st, CN, genGnd))
        return "EL-2110 GDM-8341\n* ERROR: meter operating point not resolved; circuit not exported.\n.end\n";
    const auto invalidSeriesDeck = []() -> std::string {
        return "EL-2110 GPE-2323\n* ERROR: no feasible passive series DC operating point; circuit not exported.\n.end\n";
    };
    const SeriesPolicy series = regulateSeries(els, st, gpeCount);
    if (series == SeriesPolicy::Invalid) return invalidSeriesDeck();
    const bool seriesFollower = series == SeriesPolicy::Untapped;
    // Like the embedded ngspice transient backend, the exported .tran deck
    // freezes the CV/CC regime at its DC operating point. Re-export if the
    // load changes; this is not an analog transient controller model.
    std::string gpeNote;
    if (gpeCount != 0) {
        const Solution op = solveDC(els);
        gpeNote = "* GPE-2323: regime fixed at DC operating point; re-export after load changes.\n";
        if (seriesFollower) gpeNote += "* Series without COM: unity follower, lower current limit, symmetric sharing (model).\n";
        if (series == SeriesPolicy::Master1 || series == SeriesPolicy::Master2)
            gpeNote += series == SeriesPolicy::Master1
                ? "* Loaded COM: coupled DC approximation; CH1 limits and CH2 follows internal voltage.\n"
                : "* Loaded COM: coupled DC approximation; CH2 limits and CH1 follows internal voltage.\n";
        if (series != SeriesPolicy::Normal && !seriesFollower && !gpeDcFeasible(els, st.psu, op))
            return invalidSeriesDeck();
        if (op.ok && op.converged) {
            for (size_t k = 0; k < gpeCount; ++k) {
                auto& src = els[k];
                if (src.kind != Element::Kind::VSource || !src.ilimit ||
                    std::find(op.limited.begin(), op.limited.end(), src.id) == op.limited.end()) continue;
                const auto& rs = els[k + 1];
                src.kind = Element::Kind::ISource;
                src.I = -std::copysign(*src.ilimit, op.V(rs.a) - op.V(rs.b));
            }
        } else gpeNote += "* WARNING: GPE operating point failed; CC regime not determined.\n";
    }
    const double tSpan = std::max(60e-6, std::min(10.0, 10.0 * st.scope.sdiv));
    std::string net = buildSpiceNetlist(els, tSpan, 1200, false,
        "Emulador de Laboratorio de Electronica (netlist SPICE)");
    if (!gpeNote.empty()) net.insert(net.find('\n') + 1, gpeNote);
    std::string watchNode;
    auto watchIfPresent = [&](const std::string& endpoint) {
        if (endpoint.empty() || !watchNode.empty()) return;
        const auto n = CN(endpoint);
        if (n != "0" && std::any_of(els.begin(), els.end(), [&](const Element& e) {
            return n == e.a || n == e.b || n == e.c || n == e.d || n == e.e;
        })) watchNode = spiceSanitizeNode(n);
    };
    if (st.scope.probe1 != "off") watchIfPresent(st.scope.tip1);
    if (st.scope.probe2 != "off") watchIfPresent(st.scope.tip2);
    if (!st.comps.empty()) {
        watchIfPresent(st.comps.front().b);
        watchIfPresent(st.comps.front().a);
    }
    watchIfPresent("PSU_CH1_POS");
    watchIfPresent("PSU_CH2_POS");
    if (!watchNode.empty()) {
        size_t pos = net.rfind(".end");
        if (pos != std::string::npos) {
            net.insert(pos, ".print tran v(" + watchNode + ")\n");
        }
    }
    return net;
}

AcSweepResult solveBenchAC(const LabBenchState& st,
                           double fStartHz,
                           double fStopHz,
                           int pointsPerDecade,
                           const std::string& outputEndpoint,
                           bool useNgspice,
                           BenchAcProvenance* provenance) {
    if (provenance) *provenance = {};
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
    for (const auto* ep : {&st.scope.tip1, &st.scope.gnd1, &st.scope.tip2, &st.scope.gnd2, &st.dmm.probeR, &st.dmm.probeB})
        reg(*ep);
    for (const char* t : {"PSU_CH1_POS", "PSU_CH1_NEG", "PSU_CH2_POS", "PSU_CH2_NEG", "PSU_GND", "GEN_OUT", "GEN2_OUT", "GEN_GND"})
        reg(t);

    bool psuCh1Neg = false, psuCh2Neg = false, genGnd = false, genOut = false, psuPos = false;
    for (const auto& w : st.wires) {
        std::string wa = rawNetOfEndpoint(w.a), wb = rawNetOfEndpoint(w.b);
        if (wa == "PSU_CH1_NEG" || wb == "PSU_CH1_NEG") psuCh1Neg = true;
        if (wa == "PSU_CH2_NEG" || wb == "PSU_CH2_NEG") psuCh2Neg = true;
        if (wa == "GEN_GND" || wb == "GEN_GND") genGnd = true;
        if (wa == "GEN_OUT" || wb == "GEN_OUT") genOut = true;
        if (wa == "PSU_CH1_POS" || wb == "PSU_CH1_POS") psuPos = true;
    }
    const auto refCanon = benchReference(st, canonOf, psuCh1Neg, psuCh2Neg, genGnd);

    auto CN = [&](const std::string& ep) -> std::string {
        std::string raw = rawNetOfEndpoint(ep);
        auto it = canonOf.find(raw);
        std::string c = (it == canonOf.end()) ? uf.find(raw) : it->second;
        return c == refCanon ? std::string("0") : c;
    };

    std::vector<Element> els;
    std::string acSourceId;
    stampBenchGpe(els, st, CN);
    if (st.psu.on && st.psu.ch1On && !genOut && psuPos) acSourceId = "PSU_CH1_V";
    {
        bool psuGndWired = false;
        for (const auto& w : st.wires) {
            if (rawNetOfEndpoint(w.a) == "PSU_GND" || rawNetOfEndpoint(w.b) == "PSU_GND") {
                psuGndWired = true;
                break;
            }
        }
        const std::string nPe = CN("PSU_GND");
        if (psuGndWired && nPe != "0") {
            Element pe; pe.id = "PSU_PE_BOND"; pe.kind = Element::Kind::Resistor;
            pe.a = nPe; pe.b = "0"; pe.R = 0.01;
            els.push_back(pe);
        }
    }
    // An idle, unwired generator must not replace a wired CH1 excitation.
    if (genOut || (acSourceId.empty() && st.genPower && st.gen.on)) {
        Element g; g.id = "GEN_V"; g.kind = Element::Kind::VSource;
        g.a = "GEN_INT"; g.b = CN("GEN_GND");
        g.source.type = SourceDesc::Type::Dc; g.source.value = st.gen.offset;
        els.push_back(g);
        Element rg; rg.id = "GEN_RS"; rg.kind = Element::Kind::Resistor;
        rg.a = "GEN_INT"; rg.b = CN("GEN_OUT"); rg.R = 50.0;
        els.push_back(rg);
        acSourceId = "GEN_V";
    }
    if (acSourceId.empty()) {
        AcSweepResult err;
        err.ok = false;
        err.error = "No hay fuente de excitacion cableada (GEN_OUT o PSU_POS) para barrido AC";
        return err;
    }

    for (const auto& c : st.comps) {
        if (c.pinADisconnected || c.pinBDisconnected || !c.lifted.empty()) continue;
        std::string na = CN(c.a), nb = CN(c.b);
        double val = c.actual > 0.0 ? c.actual : c.nominal;
        double effEsr = std::max(1e-3, c.esr);
        if (!c.failure.empty()) {
            if (c.failure == "fault_solder_bridge") {
                Element sh; sh.id = c.id; sh.kind = Element::Kind::Resistor; sh.a = na; sh.b = nb; sh.R = 0.08;
                els.push_back(sh); continue;
            } else if (c.failure == "fault_transistor_failed" || c.failure == "fault_mosfet_overheat") {
                Element sh; sh.id = c.id; sh.kind = Element::Kind::Resistor; sh.a = na; sh.b = !c.c.empty() ? CN(c.c) : nb;
                sh.R = (c.failure == "fault_mosfet_overheat") ? 0.15 : 2.0;
                els.push_back(sh); continue;
            } else if (c.failure == "fault_cold_solder") {
                Element rCold; rCold.id = c.id + "_COLD_R"; rCold.kind = Element::Kind::Resistor;
                rCold.a = na; rCold.b = c.id + "_COLD"; rCold.R = 47.0;
                els.push_back(rCold); na = c.id + "_COLD";
            } else if (c.failure == "fault_capacitor_damaged") {
                effEsr = std::max(0.2, c.esr) * 15.0;
                Element rLeak; rLeak.id = c.id + "_LEAK"; rLeak.kind = Element::Kind::Resistor;
                rLeak.a = na; rLeak.b = nb; rLeak.R = 500.0;
                els.push_back(rLeak);
            } else if (c.failure == "fault_esd_damage") {
                Element rEsd; rEsd.id = c.id + "_ESD"; rEsd.kind = Element::Kind::Resistor;
                rEsd.a = !c.c.empty() ? nb : na; rEsd.b = !c.c.empty() ? CN(c.c) : nb; rEsd.R = 2200.0;
                els.push_back(rEsd);
            } else {
                continue;
            }
        }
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
            stampPot(els, c, na, c.c.empty() ? c.id + "_WIPER" : CN(c.c), nb);
        } else if (c.kind == "C" || c.kind == "CP") {
            std::string mid = c.id + "_ESR";
            Element es; es.id = mid + "_r"; es.kind = Element::Kind::Resistor; es.a = na; es.b = mid; es.R = effEsr;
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
        } else if (c.kind == "BJT_NPN" || c.kind == "BJT_PNP") {
            Element e; e.id = c.id; e.kind = (c.kind == "BJT_NPN") ? Element::Kind::BjtNpn : Element::Kind::BjtPnp;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "0" : CN(c.c);
            e.Is = 1e-14; e.betaF = c.param2 > 1.0 ? c.param2 : (c.nominal > 1.0 ? c.nominal : 150.0);
            els.push_back(e);
        } else if (c.kind == "NMOS" || c.kind == "PMOS") {
            els.push_back(benchMosfet(c, na, nb, c.c.empty() ? "0" : CN(c.c)));
        } else if (c.kind == "OPAMP") {
            Element e; e.id = c.id; e.kind = Element::Kind::OpAmp;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.gain = c.param2 > 10.0 ? c.param2 : 1e5;
            els.push_back(e);
        } else if (c.kind == "NE555") {
            Element e; e.id = c.id; e.kind = Element::Kind::Ne555;
            e.a = na; e.b = nb; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c);
            if (!c.d.empty()) e.d = CN(c.d);
            if (!c.e.empty()) e.e = CN(c.e);
            e.subtype = "NE555";
            els.push_back(e);
        } else if (c.kind == "VCVS" || c.kind == "VCCS" || c.kind == "CCVS" || c.kind == "CCCS") {
            Element e; e.id = c.id;
            if (c.kind == "VCVS") e.kind = Element::Kind::Vcvs;
            else if (c.kind == "VCCS") e.kind = Element::Kind::Vccs;
            else if (c.kind == "CCVS") e.kind = Element::Kind::Ccvs;
            else e.kind = Element::Kind::Cccs;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? "0" : CN(c.c);
            e.d = c.d.empty() ? "0" : CN(c.d);
            e.gain = (c.param2 != 0.0) ? c.param2 : c.nominal;
            els.push_back(e);
        } else if (c.kind == "TRAFO") {
            Element e; e.id = c.id; e.kind = Element::Kind::Transformer;
            e.a = na; e.b = nb;
            e.c = c.c.empty() ? (c.id + "_S1") : CN(c.c);
            e.d = c.d.empty() ? "0" : CN(c.d);
            e.turnsRatio = c.nominal > 1e-4 ? c.nominal : 0.5;
            e.kCoupling = (c.param2 > 0.0 && c.param2 < 1.0) ? c.param2 : 0.995;
            e.L = 2.0; e.L2 = e.L * e.turnsRatio * e.turnsRatio;
            e.rWinding = std::max(0.05, c.esr);
            els.push_back(e);
        } else if (c.kind == "SCR") {
            Element e; e.id = c.id; e.kind = Element::Kind::Scr;
            e.a = na; e.b = nb; e.c = c.c.empty() ? "" : CN(c.c);
            e.iGateTrig = (c.nominal > 1e-6 && c.nominal < 0.5) ? c.nominal : 5e-4;
            e.iHold = (c.param2 > 1e-6 && c.param2 < 0.5) ? c.param2 : 5e-3;
            els.push_back(e);
        } else if (c.kind == "PV_PANEL") {
            Element e; e.id = c.id; e.kind = Element::Kind::PvCell;
            e.a = na; e.b = nb;
            e.iPhoto = c.nominal > 1e-4 ? c.nominal : 1.0;
            e.cellsSeries = (c.param2 > 0.5) ? std::max(1.0, std::round(c.param2 / 0.6)) : 36.0;
            e.irradianceWm2 = std::max(0.0, st.irradianceWm2);
            e.tempC = st.sensorC;
            e.rSeries = std::max(0.05, c.esr > 0.0 ? c.esr : 0.35);
            e.rShunt = 200.0;
            els.push_back(e);
        } else if (c.kind == "SHUNT") {
            const double rShunt = std::max(1e-4, c.actual > 0.0 ? c.actual : (c.nominal > 0.0 ? c.nominal : 0.1));
            if (!c.c.empty() || !c.d.empty()) {
                const std::string mA = c.id + "_KA", mB = c.id + "_KB";
                Element rfa; rfa.id = c.id + "_FA"; rfa.kind = Element::Kind::Resistor; rfa.a = na; rfa.b = mA; rfa.R = 5e-3;
                Element rfb; rfb.id = c.id + "_FB"; rfb.kind = Element::Kind::Resistor; rfb.a = mB; rfb.b = nb; rfb.R = 5e-3;
                Element rs; rs.id = c.id; rs.kind = Element::Kind::Resistor; rs.a = mA; rs.b = mB; rs.R = rShunt;
                els.push_back(rfa); els.push_back(rfb); els.push_back(rs);
                if (!c.c.empty()) { Element rsc; rsc.id = c.id + "_SC"; rsc.kind = Element::Kind::Resistor; rsc.a = CN(c.c); rsc.b = mA; rsc.R = 1e-3; els.push_back(rsc); }
                if (!c.d.empty()) { Element rsd; rsd.id = c.id + "_SD"; rsd.kind = Element::Kind::Resistor; rsd.a = CN(c.d); rsd.b = mB; rsd.R = 1e-3; els.push_back(rsd); }
            } else {
                Element e; e.id = c.id; e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = rShunt;
                els.push_back(e);
            }
        } else if (c.kind == "XTAL") {
            const double f0 = (c.nominal > 1e3 && std::isfinite(c.nominal)) ? c.nominal : 16e6;
            const double w0 = 6.28318530717958647692 * f0;
            const double rm = (c.esr > 1.0 && std::isfinite(c.esr)) ? c.esr : 25.0;
            const double q = (c.param2 > 100.0 && std::isfinite(c.param2)) ? c.param2 : 20000.0;
            const double lm = (q * rm) / w0;
            const double cm = 1.0 / (w0 * w0 * lm);
            const std::string n1 = c.id + "_XM1", n2 = c.id + "_XM2";
            Element er; er.id = c.id + "_RM"; er.kind = Element::Kind::Resistor; er.a = na; er.b = n1; er.R = rm;
            Element el; el.id = c.id + "_LM"; el.kind = Element::Kind::Inductor; el.a = n1; el.b = n2; el.L = lm;
            Element ec; ec.id = c.id + "_CM"; ec.kind = Element::Kind::Capacitor; ec.a = n2; ec.b = nb; ec.C = cm;
            Element e0; e0.id = c.id + "_C0"; e0.kind = Element::Kind::Capacitor; e0.a = na; e0.b = nb; e0.C = 5e-12;
            Element rb2; rb2.id = c.id + "_BLEED"; rb2.kind = Element::Kind::Resistor; rb2.a = na; rb2.b = nb; rb2.R = 1e12;
            els.push_back(er); els.push_back(el); els.push_back(ec); els.push_back(e0); els.push_back(rb2);
        } else if (c.kind == "BATTERY") {
            const double vb = (c.nominal >= 0.0 && std::isfinite(c.nominal)) ? c.nominal : 9.0;
            const double rInt = (c.param2 > 1e-3 && std::isfinite(c.param2)) ? c.param2 : 0.25;
            const std::string nInt = c.id + "_BINT";
            Element vs; vs.id = c.id; vs.kind = Element::Kind::VSource; vs.a = nInt; vs.b = nb;
            vs.source.type = SourceDesc::Type::Dc; vs.source.value = vb;
            Element rs; rs.id = c.id + "_RINT"; rs.kind = Element::Kind::Resistor; rs.a = nInt; rs.b = na; rs.R = rInt;
            els.push_back(vs); els.push_back(rs);
        } else if (c.kind == "SCHOTTKY" || c.kind == "VARACTOR" || c.kind == "JFET" ||
                   c.kind == "IGBT" || c.kind == "TRIAC" || c.kind == "REGULATOR") {
            Element e; e.id = c.id; e.a = na; e.b = nb;
            if (c.kind == "SCHOTTKY") { e.kind = Element::Kind::SchottkyDiode; e.Is = 1e-5; e.n = 1.05; }
            else if (c.kind == "VARACTOR") { e.kind = Element::Kind::Varactor; if (c.nominal > 1e-15 && c.nominal < 1e-6) e.cjo = c.nominal; }
            else if (c.kind == "JFET") { e.kind = Element::Kind::JfetN; e.c = c.c.empty() ? "0" : CN(c.c); e.vth = c.nominal > 0.1 ? c.nominal : 2.5; }
            else if (c.kind == "IGBT") { e.kind = Element::Kind::Igbt; e.c = c.c.empty() ? "0" : CN(c.c); e.vth = c.nominal > 0.5 ? c.nominal : 4.5; }
            else if (c.kind == "TRIAC") { e.kind = Element::Kind::Triac; e.c = c.c.empty() ? "" : CN(c.c); }
            else { e.kind = Element::Kind::Regulator; e.c = c.c.empty() ? (c.id + "_OUT") : CN(c.c); e.vReg = c.nominal > 0.5 ? c.nominal : 5.0; }
            els.push_back(e);
        }
    }
    if (!stampResolvedMeters(els, st, CN, genGnd)) {
        AcSweepResult err;
        err.error = "No se pudo resolver el punto de operación del multímetro para el barrido AC";
        return err;
    }

    std::string outEp = outputEndpoint;
    if (outEp.empty()) {
        const auto* ch2Error = acVoltageProbeError(st.scope, 2);
        const auto* ch1Error = acVoltageProbeError(st.scope, 1);
        if (!ch2Error) outEp = st.scope.tip2;
        else if (!ch1Error) outEp = st.scope.tip1;
        else if (!st.dmm.probeR.empty()) outEp = st.dmm.probeR;
        else if (!st.scope.tip2.empty() || !st.scope.tip1.empty()) {
            // Do not substitute the last component for an unusable probe.
            AcSweepResult err;
            err.error = "Sin punta de tensión disponible. ";
            err.error += (!st.scope.tip2.empty() && (st.scope.ch2On || st.scope.tip1.empty()))
                      ? ch2Error : ch1Error;
            return err;
        } else if (!st.comps.empty()) outEp = st.comps.back().b;
    }
    const std::string outNode = CN(outEp);
    if (provenance) {
        provenance->sourceId = acSourceId;
        provenance->outputEndpoint = outEp;
        provenance->referenceNode = refCanon;
    }
    if (useNgspice) {
        std::string ngErr;
        AcSweepResult ng = solveACNgspice(els, acSourceId, outNode, fStartHz, fStopHz, pointsPerDecade, &ngErr);
        if (ng.ok) {
            if (provenance) provenance->backend = "ngspice";
            return ng;
        }
        if (provenance) provenance->fallbackReason = ngErr.empty() ? ng.error : ngErr;
    }
    auto mna = solveAC(els, acSourceId, outNode, fStartHz, fStopHz, pointsPerDecade);
    if (provenance && mna.ok) provenance->backend = "mna_ac";
    return mna;
}

BenchVnaSweep solveBenchVnaPassive50(const LabBenchState& st,
                                   const std::string& port1, const std::string& port2,
                                   const std::string& common, double startHz, double stopHz) {
    const auto fail = [](const char* why) { return BenchVnaSweep{false, why, {}}; };
    const auto hole = [](const std::string& ep) {
        int x = -1, y = -1;
        return ep.size() <= 8 && std::sscanf(ep.c_str(), "H:%2d:%2d", &x, &y) == 2 &&
               x >= 0 && x < 20 && y >= 0 && y < 63 &&
               ep == "H:" + std::to_string(x) + ":" + std::to_string(y);
    };
    if (!hole(port1) || !hole(port2) || !hole(common) ||
        port1 == port2 || port1 == common || port2 == common)
        return fail("Seleccione tres contactos fisicos distintos: P1, P2 y COM");
    if (!std::isfinite(startHz) || !std::isfinite(stopHz) ||
        startHz < 1000.0 || stopHz > 350e6 || stopHz <= startHz)
        return fail("Rango VNA invalido para el modelo fundamental");
    UnionFind uf;
    for (const auto& w : st.wires) {
        if (!hole(w.a) || !hole(w.b)) return fail("Desconecte instrumentos y utilice puentes entre contactos");
        uf.unite(rawNetOfEndpoint(w.a), rawNetOfEndpoint(w.b));
    }
    if (uf.find(rawNetOfEndpoint(port1)) == uf.find(rawNetOfEndpoint(common)) ||
        uf.find(rawNetOfEndpoint(port2)) == uf.find(rawNetOfEndpoint(common)))
        return fail("Un puerto comparte red con COM");
    if (st.scope.probe1 != "off" || st.scope.probe2 != "off" ||
        !st.dmm.probeR.empty() || !st.dmm.probeB.empty())
        return fail("Desconecte GDS y GDM para medir DUT pasivo de 50 ohm");
    if (st.dmm2.installed && (!st.dmm2.probeR.empty() || !st.dmm2.probeB.empty()))
        return fail("Desconecte GDM 2 para medir DUT pasivo de 50 ohm");
    for (const auto& c : st.comps) {
        const double val = c.actual > 0.0 ? c.actual : c.nominal;
        if ((c.kind != "R" && c.kind != "C" && c.kind != "L") ||
            !hole(c.a) || !hole(c.b) || !std::isfinite(val) || val <= 0.0 ||
            !c.failure.empty() || !std::isfinite(c.esr))
            return fail("Modelo limitado a redes RLC pasivas sin averias");
    }

    auto copy = st;
    copy.psu.on = false;
    copy.genPower = copy.gen.on = true;
    copy.gen.offset = 0.0;
    copy.gen2.on = false;
    copy.wires.push_back({"VNA_INPUT", "GEN_OUT", port1, 0});
    copy.wires.push_back({"VNA_COMMON", "GEN_GND", common, 0});
    BenchComp load;
    load.id = "VNA_TERMINATION";
    while (std::any_of(copy.comps.begin(), copy.comps.end(),
                       [&](const BenchComp& c) { return c.id == load.id; })) load.id += "_";
    load.kind = "R"; load.a = port2; load.b = common; load.nominal = load.actual = 50.0;
    copy.comps.push_back(load);
    BenchAcProvenance provenance;
    const auto ac = solveBenchAC(copy, startHz, stopHz, 30, port2, false, &provenance);
    if (!ac.ok || ac.points.size() < 2 || provenance.backend != "mna_ac" ||
        provenance.sourceId != "GEN_V" || !provenance.fallbackReason.empty())
        return {false, ac.error.empty() ? "Barrido VNA no verificable" : ac.error, {}};
    BenchVnaSweep out;
    for (const auto& p : ac.points) {
        // The source is unit open-circuit voltage behind GEN_RS=50 ohm.
        // inputImpedance includes GEN_RS; the output sees the added 50 ohm.
        if (std::abs(p.inputImpedance) < 1e-12) return fail("Impedancia de excitacion invalida");
        const auto s11 = 1.0 - 100.0 / p.inputImpedance;
        const auto s21 = 2.0 * p.gain;
        const double power = std::norm(s11) + std::norm(s21);
        if (!std::isfinite(power) || power > 1.000001 || !std::isfinite(p.freqHz) ||
            (!out.points.empty() && p.freqHz <= out.points.back().freqHz))
            return fail("Tabla VNA no pasiva o invalida");
        out.points.push_back({p.freqHz, s11, s21});
    }
    out.ok = true;
    return out;
}

std::string scopeOutputToCsv(const LabBenchState& st, const LabBenchOutput& out,
                             ScopeCsvKind kind) {
    const bool raw=kind==ScopeCsvKind::Synchronous;
    const bool product=st.scope.mathMode==3;
    std::ostringstream os;
    if (raw) {
        os << "t_s,before_ch1_v,before_ch2_v,ch1_v,ch2_v," << (product ? "math_v2" : "math_v") << '\n';
    } else {
        os << "# GW Instek GDS-1202B - Emulador Laboratorio de Electronica\n";
        os << "# solver=" << out.solverCheck.active << ", sdiv_s=" << st.scope.sdiv
           << ", vdiv1=" << st.scope.vdiv1 << ", vdiv2=" << st.scope.vdiv2
           << ", math_mode=" << st.scope.mathMode << ", missing=blank, iso_trafo=" << (st.scope.earthIsolated ? 1 : 0) << "\n";
        os << "time_s,ch1_V,ch2_V," << (product ? "math_V2" : "math_V") << '\n';
    }
    os << std::setprecision(15);
    // Missing and physically measured zero mean different things. Share the
    // same presence check between display CSV, --samples-out and the Qt file.
    const bool ch1=st.scope.ch1On && !st.scope.ch1CurrentProbe && out.ch1Connected;
    const bool ch2=st.scope.ch2On && !st.scope.ch2CurrentProbe && out.ch2Connected;
    const bool math=ch1 && ch2 && st.scope.mathMode!=0 && !st.scope.fftOn && !out.mathSamples.empty();
    const size_t n=std::max({ch1 ? out.ch1Acq.samples.size() : size_t{},
                             ch2 ? out.ch2Acq.samples.size() : size_t{},
                             math ? out.mathSamples.size() : size_t{}});
    const double dt=ch1 && out.ch1Acq.dt>0. ? out.ch1Acq.dt :
                    ch2 && out.ch2Acq.dt>0. ? out.ch2Acq.dt : out.dt;
    for (size_t i=0;i<n;++i) {
        os << static_cast<double>(i)*dt;
        const auto cell=[&](bool active,const std::vector<double>& values) {
            os << ',';
            if (active && i<values.size() && std::isfinite(values[i])) os << values[i];
        };
        if (raw) {
            cell(ch1,out.physical1);
            cell(ch2,out.physical2);
        }
        cell(ch1,out.ch1Acq.samples);
        cell(ch2,out.ch2Acq.samples);
        cell(math,out.mathSamples);
        os << '\n';
    }
    return os.str();
}

} // namespace lab
