// el2110_empty_bench_guides_tests.cpp
// Verificacion ejecutable de extremo a extremo (mesa 100% vacia -> montaje -> simulacion ->
// resultado esperado vs obtenido) para las 10 guias originales de EL-2110 (Instructivos/Laboratorio_1..10.pdf)
// mas Proyecto 1 (LM3914 0-10 V). No utiliza makePresetBench() ni makeTecLabBench().

#include "bench_display_nets.h"
#include "electronics/lm3914.h"
#include "electronics/tec_labs_catalog.h"
#include "lab_circuit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct TraceRow {
    std::string course;
    std::string guide;
    std::string inciso;
    std::string components;
    std::string setup;
    std::string simulation;
    double expected = 0.0;
    double obtained = 0.0;
    std::string unit;
    std::string tolerance;
    bool passed = false;
};

std::vector<TraceRow> g_rows;
int g_pass = 0;
int g_fail = 0;

std::string jsonEsc(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 4);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    o += buf;
                } else {
                    o.push_back(static_cast<char>(c));
                }
        }
    }
    return o;
}

void recordCheck(const std::string& guide,
                 const std::string& inciso,
                 const std::string& components,
                 const std::string& setup,
                 const std::string& simulation,
                 double expected,
                 double obtained,
                 const std::string& unit,
                 const std::string& tolerance,
                 bool ok) {
    g_rows.push_back({"EL-2110", guide, inciso, components, setup, simulation,
                      expected, obtained, unit, tolerance, ok});
    if (ok) {
        ++g_pass;
    } else {
        ++g_fail;
        std::fprintf(stderr, "FAIL [%s | %s]: expected=%.6g obtained=%.6g %s (%s)\n",
                     guide.c_str(), inciso.c_str(), expected, obtained, unit.c_str(), tolerance.c_str());
    }
}

bool nearRel(double got, double exp, double relPct, double absFloor = 1e-6) {
    if (!std::isfinite(got) || !std::isfinite(exp)) return false;
    const double tol = std::max(absFloor, std::fabs(exp) * (relPct / 100.0));
    return std::fabs(got - exp) <= tol;
}

// Empieza siempre desde una mesa completamente vacia (0 componentes, 0 cables, sin preset)
lab::LabBenchState makeTrulyEmptyBench() {
    lab::LabBenchState st;
    st.presetId = -1;
    st.opMode = 1;
    st.solverBackend = "mna";
    st.tecLabId.clear();
    st.comps.clear();
    st.wires.clear();
    st.psu.on = false;
    st.psu.ch1On = false;
    st.psu.ch2On = false;
    st.psu.mode = 0;
    st.psu.voltage = 0.0;
    st.psu.ilimit = 0.5;
    st.psu.ch2Voltage = 0.0;
    st.psu.ch2Ilimit = 0.5;
    st.genPower = false;
    st.gen.on = false;
    st.gen.wave = "sine";
    st.gen.freq = 1000.0;
    st.gen.vpp = 5.0;
    st.gen.offset = 0.0;
    st.gen.load50 = false;
    st.scope.run = true;
    st.scope.ch1On = false;
    st.scope.ch2On = false;
    st.scope.probe1 = "off";
    st.scope.probe2 = "off";
    st.scope.screenAttn1 = 1;
    st.scope.screenAttn2 = 1;
    st.scope.vdiv1 = 2.0;
    st.scope.vdiv2 = 2.0;
    st.scope.sdiv = 0.001;
    st.scope.coupling1 = 0;
    st.scope.coupling2 = 0;
    st.scope.invert1 = false;
    st.scope.invert2 = false;
    st.scope.xyMode = false;
    st.scope.mathMode = 0;
    st.scope.earthIsolated = false;
    st.scope.cursorsOn = false;
    st.scope.tip1.clear();
    st.scope.gnd1.clear();
    st.scope.tip2.clear();
    st.scope.gnd2.clear();
    st.dmm.mode = "DCV";
    st.dmm.lowJack = false;
    st.dmm.fuseOpen = false;
    st.dmm.probeR.clear();
    st.dmm.probeB.clear();
    return st;
}

lab::BenchComp mkComp(const std::string& id, const std::string& kind,
                      const std::string& a, const std::string& b,
                      double nominal, const std::string& subtype = "") {
    lab::BenchComp c;
    c.id = id;
    c.kind = kind;
    c.a = a;
    c.b = b;
    c.nominal = nominal;
    c.tolPct = 0.0;
    c.actual = (kind == "D" || kind == "LED") ? 0.0 : nominal;
    c.tag = id;
    c.subtype = subtype;
    return c;
}

lab::BenchWire mkWire(const std::string& id, const std::string& a, const std::string& b, int color = 0) {
    lab::BenchWire w;
    w.id = id;
    w.a = a;
    w.b = b;
    w.color = color;
    return w;
}

void writeReportJson(const std::filesystem::path& outPath) {
    std::filesystem::create_directories(outPath.parent_path());
    std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
    ofs << "{\n"
        << "  \"suite\": \"el2110_empty_bench_guides_tests\",\n"
        << "  \"passed\": " << g_pass << ",\n"
        << "  \"failed\": " << g_fail << ",\n"
        << "  \"total\": " << (g_pass + g_fail) << ",\n"
        << "  \"rows\": [\n";
    for (std::size_t i = 0; i < g_rows.size(); ++i) {
        const auto& r = g_rows[i];
        ofs << "    {"
            << "\"course\":\"" << jsonEsc(r.course) << "\","
            << "\"guide\":\"" << jsonEsc(r.guide) << "\","
            << "\"inciso\":\"" << jsonEsc(r.inciso) << "\","
            << "\"components\":\"" << jsonEsc(r.components) << "\","
            << "\"setup\":\"" << jsonEsc(r.setup) << "\","
            << "\"simulation\":\"" << jsonEsc(r.simulation) << "\","
            << "\"expected\":" << std::setprecision(10) << (std::isfinite(r.expected) ? r.expected : 0.0) << ","
            << "\"obtained\":" << std::setprecision(10) << (std::isfinite(r.obtained) ? r.obtained : 0.0) << ","
            << "\"unit\":\"" << jsonEsc(r.unit) << "\","
            << "\"tolerance\":\"" << jsonEsc(r.tolerance) << "\","
            << "\"status\":\"" << (r.passed ? "CONFIRMED" : "FAILED") << "\""
            << "}" << (i + 1 < g_rows.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n}\n";
}

// =========================================================================
// LABORATORIO 1: Instrumentos, protoboard, DCV, OHM, DCI, falla amperimetro,
// barrido 2..12 V para 100 Ohm y 470 Ohm + pendiente V/I
// =========================================================================
void testLab1() {
    const std::string g = "Instructivos/Laboratorio_1.pdf";

    // Inciso 5.1-5.2: DCV directo de fuente 2 V
    {
        auto st = makeTrulyEmptyBench();
        st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 2.0; st.psu.ilimit = 0.5;
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:8", 1));
        st.dmm.mode = "DCV"; st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:2"; st.dmm.probeB = "H:1:8";
        auto out = lab::advanceBench(st);
        recordCheck(g, "5.1-5.2 DCV fuente 2 V", "GPE-2323 CH1 + GDM-8341",
                    "Mesa vacia -> PSU_POS/NEG a H:0:2/H:0:8", "MNA DCV",
                    2.0, out.dmmMain.value, "V", "+/-0.5%",
                    out.ok && out.dmmConnected && nearRel(out.dmmMain.value, 2.0, 0.5));
    }

    // Inciso 5.3: OHM desconectado para 100, 220, 330, 470 Ohm
    for (double rVal : {100.0, 220.0, 330.0, 470.0}) {
        auto st = makeTrulyEmptyBench();
        st.comps.push_back(mkComp("R1", "R", "H:2:4", "H:2:10", rVal));
        st.dmm.mode = "OHM"; st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:4"; st.dmm.probeB = "H:1:10";
        auto out = lab::advanceBench(st);
        recordCheck(g, "5.3 OHM R=" + std::to_string(int(rVal)), "R=" + std::to_string(int(rVal)) + " Ohm + GDM OHM",
                    "Mesa vacia -> R aislada sin fuente", "MNA OHM",
                    rVal, out.dmmMain.value, "Ohm", "+/-1.0%",
                    out.ok && out.dmmConnected && nearRel(out.dmmMain.value, rVal, 1.0));
    }

    // Inciso 4.6 (error estudiantil): amperimetro en paralelo sobre fuente -> dispara fusible o sobrecorriente
    {
        auto st = makeTrulyEmptyBench();
        st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 10.0; st.psu.ilimit = 2.0;
        st.comps.push_back(mkComp("R1", "R", "H:3:2", "H:3:10", 100.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:10", 1));
        st.dmm.mode = "DCI"; st.dmm.lowJack = true;
        st.dmm.probeR = "H:1:2"; st.dmm.probeB = "H:1:10"; // paralelo sobre R1 y fuente!
        auto out = lab::advanceBench(st);
        const bool detected = st.dmm.fuseOpen || out.psuCC || std::fabs(out.dmmMain.value) > 0.5;
        recordCheck(g, "4.6 Error estudiantil amperimetro paralelo", "R1=100 Ohm + GDM DCI paralelo",
                    "Amperimetro conectado en paralelo con 10 V", "MNA falla DCI",
                    1.0, detected ? 1.0 : 0.0, "bool", "fusible/CC/sobrecorriente",
                    detected);
    }

    // Fig. 3 / 5.5-5.8: six valid DCI measurements; 6.3 uses two measured points.
    for (double rVal : {100.0, 470.0}) {
        int valid = 0;
        double terminal2 = 0., terminal12 = 0., i2 = 0., i12 = 0.;
        std::ostringstream readings;
        readings << std::fixed << std::setprecision(2);
        for (int v = 2; v <= 12; v += 2) {
            auto st = makeTrulyEmptyBench();
            st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = double(v); st.psu.ilimit = 0.5;
            auto r1 = mkComp("R1", "R", "H:4:6", "H:4:12", rVal);
            // Protected test fixture, not a nominal wattage specified in the guide.
            // R=100 Ohm at the maximum point dissipates ~1.41 W in this circuit.
            r1.ratedPowerW = 2.0;
            st.comps.push_back(std::move(r1));
            st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:2", 0));
            st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:12", 1));
            st.dmm.mode = "DCI"; st.dmm.lowJack = true;
            st.dmm.manualFullScale = .5; // maximum selectable range of the simulated mA input
            st.dmm.probeR = "H:1:2"; st.dmm.probeB = "H:1:6"; // series
            const auto out = lab::advanceBench(st);
            const double i = out.dmmMain.value;
            // The programmed source has 0.05 Ohm in series with the 1 Ohm DMM burden.
            const double iExp = double(v) / (rVal + 1.05);
            const bool pointOk = out.ok && out.dc.ok && out.dc.converged && out.dmmConnected &&
                !out.jackMismatch && !out.dmmMain.overload && out.dmmMain.fullScale == .5 &&
                !st.dmm.fuseOpen && !out.psuCC && st.comps.front().failure.empty() &&
                std::isfinite(out.psuVout) && out.psuVout > 0. && nearRel(i, iExp, 2.0);
            if (v != 2) readings << ", ";
            readings << v << "V:";
            if (!pointOk) {
                readings << "sin lectura valida";
                std::fprintf(stderr, "Lab1 R=%.0f V=%d: lectura=%s, escala=%g A, CC=%d, fusible=%d, falla=%s\n",
                             rVal, v, out.dmmMain.formatted.c_str(), out.dmmMain.fullScale,
                             out.psuCC, st.dmm.fuseOpen, st.comps.front().failure.c_str());
                continue;
            }
            readings << i * 1000. << "mA";
            ++valid;
            if (v == 2) { terminal2 = out.psuVout; i2 = i; }
            if (v == 12) { terminal12 = out.psuVout; i12 = i; }
        }
        const bool complete = valid == 6 && i12 > i2 && terminal12 > terminal2;
        const double slope = complete ? (terminal12 - terminal2) / (i12 - i2) : -1.;
        // The plotted voltage is at the source terminals, downstream of the
        // internal 0.05 Ohm. Only the measurement shunt stays in the slope.
        const double expectedSlope = rVal + 1.0;
        recordCheck(g, "5.5-5.8 + 6.3 Barrido y pendiente R=" + std::to_string(int(rVal)),
                    "R de 2 W elegida para el banco de prueba; GDM DCI 500 mA en serie",
                    "Figura 3; " + std::to_string(valid) + "/6 puntos validos: " + readings.str(),
                    "MNA + pendiente con V terminal medida en los extremos",
                    expectedSlope, slope, "Ohm", "6/6 validos, +/-2.0%; -1 sin pendiente",
                    complete && nearRel(slope, expectedSlope, 2.0));
    }
}

// =========================================================================
// LABORATORIO 2: Ley de Ohm, 11 resistencias (1k..1M) y carga real DMM 10 MOhm
// =========================================================================
void testLab2() {
    const std::string g = "Instructivos/Laboratorio_2.pdf";
    const std::vector<double> rList = {1e3, 2e3, 3e3, 4.7e3, 5.1e3, 10e3, 20e3, 33e3, 47e3, 200e3, 1e6};
    int ohmOk = 0, ivOk = 0;
    for (double rVal : rList) {
        // 5.1 OHM desconectada
        {
            auto st = makeTrulyEmptyBench();
            st.comps.push_back(mkComp("R1", "R", "H:2:4", "H:2:10", rVal));
            st.dmm.mode = "OHM"; st.dmm.lowJack = false;
            st.dmm.probeR = "H:1:4"; st.dmm.probeB = "H:1:10";
            auto out = lab::advanceBench(st);
            if (out.ok && out.dmmConnected && nearRel(out.dmmMain.value, rVal, 1.0)) ++ohmOk;
        }
        // 5.2 DCI serie a 10 V
        {
            auto st = makeTrulyEmptyBench();
            st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 10.0; st.psu.ilimit = 0.5;
            auto r1 = mkComp("R1", "R", "H:4:6", "H:4:12", rVal);
            r1.ratedPowerW = 2.0; // 12V^2 / 100 Ohm = 1.44 W requiere resistor de potencia >= 2 W
            st.comps.push_back(std::move(r1));
            st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:2", 0));
            st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:12", 1));
            st.dmm.mode = "DCI"; st.dmm.lowJack = true;
            st.dmm.probeR = "H:1:2"; st.dmm.probeB = "H:1:6";
            auto out = lab::advanceBench(st);
            const double iExp = 10.0 / (rVal + 1.05);
            if (out.ok && out.dmmConnected && nearRel(out.dmmMain.value, iExp, 1.5, 1e-7)) ++ivOk;
        }
    }
    recordCheck(g, "5.1 Medicion OHM 11 resistencias (1k..1M)", "11 resistores E24/E12",
                "Mesa vacia -> 11 mediciones OHM aisladas", "MNA OHM",
                11.0, double(ohmOk), "resistencias", "11/11 exacto", ohmOk == 11);
    recordCheck(g, "5.2 Ley de Ohm 10V en 11 resistencias", "11 resistores + GPE 10V + GDM DCI",
                "Mesa vacia -> corriente serie a 10 V", "MNA DCI",
                11.0, double(ivOk), "resistencias", "11/11 +/-1.5%", ivOk == 11);

    // Carga metrológica del voltimetro 10 MOhm en divisor 1M / 1M
    {
        auto st = makeTrulyEmptyBench();
        st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 10.0; st.psu.ilimit = 0.5;
        st.comps.push_back(mkComp("R1", "R", "H:4:2", "H:4:8", 1e6));
        st.comps.push_back(mkComp("R2", "R", "H:3:8", "H:3:14", 1e6));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:14", 1));
        st.dmm.mode = "DCV"; st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:8"; st.dmm.probeB = "H:1:14";
        auto out = lab::advanceBench(st);
        const double vExp = 10.0 * (1e6 * 10e6 / 11e6) / (1e6 + (1e6 * 10e6 / 11e6)); // 4.761905 V
        recordCheck(g, "4.4 Carga real 10 MOhm en divisor 1M/1M", "2x 1MOhm + GDM DCV 10MOhm",
                    "Mesa vacia -> divisor 1M/1M medido por GDM", "MNA carga DMM",
                    vExp, out.dmmMain.value, "V", "+/-0.5%",
                    out.ok && nearRel(out.dmmMain.value, vExp, 0.5));
    }
}

// =========================================================================
// LABORATORIO 3: LKV serie, LKC paralelo y falla Fig. 7 (amperimetro paralelo)
// =========================================================================
void testLab3() {
    const std::string g = "Instructivos/Laboratorio_3.pdf";
    // Fig. 2: Circuito serie R1=1k, R2=2.2k, R3=5k con Vs=10 V
    {
        auto st = makeTrulyEmptyBench();
        st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 10.0; st.psu.ilimit = 0.5;
        st.comps.push_back(mkComp("R1", "R", "H:4:2", "H:4:8", 1000.0));
        st.comps.push_back(mkComp("R2", "R", "H:4:8", "H:4:14", 2200.0));
        st.comps.push_back(mkComp("R3", "R", "H:4:14", "H:4:20", 5000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:20", 1));
        st.dmm.mode = "DCV"; st.dmm.lowJack = false;
        auto measure = [&](const std::string& pR, const std::string& pB) {
            st.dmm.probeR = pR; st.dmm.probeB = pB;
            return lab::advanceBench(st).dmmMain.value;
        };
        const double v1 = measure("H:1:2", "H:1:8");
        const double v2 = measure("H:1:8", "H:1:14");
        const double v3 = measure("H:1:14", "H:1:20");
        const double sumV = v1 + v2 + v3;
        recordCheck(g, "5.6-5.7 LKV circuito serie (1k+2.2k+5k)", "R1=1k, R2=2.2k, R3=5k, Vs=10V",
                    "Mesa vacia -> 3 mediciones DCV individuales", "MNA LKV",
                    10.0, sumV, "V", "+/-0.5%", nearRel(sumV, 10.0, 0.5));

        // Fig. 7: error estudiantil (amperimetro conectado en paralelo con R1 en circuito serie!)
        st.dmm.mode = "DCI"; st.dmm.lowJack = true;
        st.dmm.probeR = "H:1:2"; st.dmm.probeB = "H:1:8";
        auto outFault = lab::advanceBench(st);
        const double iNormal = 10.0 / 8200.0;
        const double iBypass = 10.0 / (7200.0 + 1.0); // R1 cortocircuitada por shunt 1 Ohm!
        recordCheck(g, "Fig.7 Error amperimetro paralelo sobre R1", "R1=1k cortocircuitada por shunt 1 Ohm",
                    "Amperimetro mal puesto en paralelo con R1", "MNA falla Fig.7",
                    iBypass, outFault.dmmMain.value, "A", "+/-2.0% y > I_normal",
                    outFault.ok && outFault.dmmMain.value > iNormal * 1.1 && nearRel(outFault.dmmMain.value, iBypass, 2.0));
    }

    // Fig. 1: Circuito paralelo R1=1k, R2=2.2k, R3=5k con Vs=10 V -> LKC
    {
        auto measureBranch = [](int branchIdx) {
            auto st = makeTrulyEmptyBench();
            st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 10.0; st.psu.ilimit = 0.5;
            st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:2", 0));
            st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:20", 1));
            const double vals[3] = {1000.0, 2200.0, 5000.0};
            for (int k = 0; k < 3; ++k) {
                const int col = 6 + k * 4;
                if (k == branchIdx) {
                    st.comps.push_back(mkComp("R" + std::to_string(k + 1), "R", "H:3:" + std::to_string(col), "H:3:20", vals[k]));
                    st.dmm.mode = "DCI"; st.dmm.lowJack = true;
                    st.dmm.probeR = "H:1:2"; st.dmm.probeB = "H:1:" + std::to_string(col);
                } else {
                    st.comps.push_back(mkComp("R" + std::to_string(k + 1), "R", "H:3:2", "H:3:20", vals[k]));
                }
            }
            return lab::advanceBench(st).dmmMain.value;
        };
        const double i1 = measureBranch(0);
        const double i2 = measureBranch(1);
        const double i3 = measureBranch(2);
        const double iSum = i1 + i2 + i3;
        const double iExp = 10.0 * (1.0 / 1000.0 + 1.0 / 2200.0 + 1.0 / 5000.0); // 16.5455 mA
        recordCheck(g, "5.3-5.5 LKC circuito paralelo (1k||2.2k||5k)", "R1=1k, R2=2.2k, R3=5k, Vs=10V",
                    "Mesa vacia -> 3 mediciones DCI por rama", "MNA LKC",
                    iExp, iSum, "A", "+/-1.5%", nearRel(iSum, iExp, 1.5));
    }
}

// =========================================================================
// LABORATORIO 4: Puente de Wheatstone (pot + quitar RL + OHM) + Superposicion 2 fuentes
// =========================================================================
void testLab4() {
    const std::string g = "Instructivos/Laboratorio_4.pdf";

    // Fig. 1: Puente de Wheatstone con R1=R2=R3=RL=1k, R4=pot 2k (equilibrio en potPos=0.5 -> 1k)
    {
        auto st = makeTrulyEmptyBench();
        st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 10.0; st.psu.ilimit = 0.5;
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:20", 1));
        st.comps.push_back(mkComp("R1", "R", "H:4:2", "H:4:8", 1000.0));
        st.comps.push_back(mkComp("R2", "R", "H:3:2", "H:3:14", 1000.0));
        st.comps.push_back(mkComp("R3", "R", "H:4:8", "H:4:20", 1000.0));
        auto pot = mkComp("R4", "POT", "H:3:14", "H:3:20", 2000.0);
        pot.c = "H:2:14"; // reostato entre A/B y GND: wiper unido a nodo B (H:2:14) -> R(wiper..b) = 2000 * 0.5 = 1000 Ohm
        pot.potPos = 0.5;
        st.comps.push_back(pot);
        st.comps.push_back(mkComp("RL", "R", "H:2:8", "H:1:14", 1000.0));
        st.dmm.mode = "DCV"; st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:8"; st.dmm.probeB = "H:0:14";
        auto outBal = lab::advanceBench(st);
        const double vabBal = outBal.dmmMain.value;

        // 5.6 Retirar RL y verificar VAB sigue en ~0 V
        st.comps.pop_back();
        auto outNoRl = lab::advanceBench(st);
        const double vabNoRl = outNoRl.dmmMain.value;
        recordCheck(g, "5.3-5.6 Puente Wheatstone equilibrado y sin RL", "R1=R2=R3=RL=1k, POT=2k@50%",
                    "Mesa vacia -> equilibrio VAB y retiro RL", "MNA Wheatstone",
                    0.0, std::max(std::fabs(vabBal), std::fabs(vabNoRl)), "V", "<=0.02 V",
                    outBal.ok && outNoRl.ok && std::fabs(vabBal) <= 0.02 && std::fabs(vabNoRl) <= 0.02);
    }

    // Fig. 2: Circuito con 2 fuentes independientes (GPE CH1=10V, CH2=5V) -> Superposicion exacta
    {
        auto solveTwoSrc = [](bool ch1Active, bool ch2Active) {
            auto st = makeTrulyEmptyBench();
            st.psu.on = true; st.psu.mode = 0; // Independiente
            st.psu.ch1On = true; st.psu.voltage = ch1Active ? 10.0 : 0.0; st.psu.ilimit = 0.5;
            st.psu.ch2On = true; st.psu.ch2Voltage = ch2Active ? 5.0 : 0.0; st.psu.ch2Ilimit = 0.5;
            st.wires.push_back(mkWire("W1", "PSU_CH1_POS", "H:0:2", 0));
            st.wires.push_back(mkWire("W2", "PSU_CH1_NEG", "H:0:20", 1));
            st.wires.push_back(mkWire("W3", "PSU_CH2_POS", "H:0:14", 2));
            st.wires.push_back(mkWire("W4", "PSU_CH2_NEG", "H:1:20", 1));
            st.comps.push_back(mkComp("R1", "R", "H:4:2", "H:4:8", 1000.0));
            st.comps.push_back(mkComp("R2", "R", "H:3:8", "H:3:20", 2200.0));
            st.comps.push_back(mkComp("R3", "R", "H:4:14", "H:2:8", 510.0));
            st.dmm.mode = "DCV"; st.dmm.lowJack = false;
            st.dmm.probeR = "H:1:8"; st.dmm.probeB = "H:2:20";
            return lab::advanceBench(st).dmmMain.value;
        };
        const double vBoth = solveTwoSrc(true, true);
        const double v1Only = solveTwoSrc(true, false);
        const double v2Only = solveTwoSrc(false, true);
        const double vSuper = v1Only + v2Only;
        recordCheck(g, "5.10-5.13 Superposicion 2 fuentes (CH1+CH2)", "GPE CH1=10V, CH2=5V, R=1k/2.2k/510",
                    "Mesa vacia -> ambas vs CH1=0 vs CH2=0", "MNA Superposicion",
                    vBoth, vSuper, "V", "+/-0.5%",
                    vBoth > 4.0 && nearRel(vSuper, vBoth, 0.5));
    }
}

// =========================================================================
// LABORATORIO 5: Senales AC sinusoidales 1 kHz, ajuste 4 Vrms, KVL/KCL RMS
// =========================================================================
void testLab5() {
    const std::string g = "Instructivos/Laboratorio_5.pdf";
    // 5.2 Ajuste directo generador 1 kHz a 4 Vrms (11.3137 Vpp en Hi-Z)
    {
        auto st = makeTrulyEmptyBench();
        st.genPower = true; st.gen.on = true; st.gen.wave = "sine";
        st.gen.freq = 1000.0; st.gen.vpp = 4.0 * 2.0 * std::sqrt(2.0); st.gen.load50 = false;
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:12", 1));
        st.dmm.mode = "ACV"; st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:2"; st.dmm.probeB = "H:1:12";
        auto out = lab::advanceBench(st);
        recordCheck(g, "5.2 Ajuste generador 1 kHz a 4 Vrms", "Hantek 1kHz + GDM ACV",
                    "Mesa vacia -> generador directo a GDM ACV", "MNA transitorio + ACV",
                    4.0, out.dmmMain.value, "Vrms", "+/-2.0%",
                    out.ok && nearRel(out.dmmMain.value, 4.0, 2.0));
    }
    // 5.3-5.5 Red 1k + (1k || 2.2k) con carga real de 50 Ohm del generador
    {
        auto st = makeTrulyEmptyBench();
        st.genPower = true; st.gen.on = true; st.gen.wave = "sine";
        st.gen.freq = 1000.0; st.gen.vpp = 4.0 * 2.0 * std::sqrt(2.0); st.gen.load50 = false;
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:14", 1));
        st.comps.push_back(mkComp("R1", "R", "H:4:2", "H:4:8", 1000.0));
        st.comps.push_back(mkComp("R2", "R", "H:3:8", "H:3:14", 1000.0));
        st.comps.push_back(mkComp("R3", "R", "H:2:8", "H:2:14", 2200.0));
        st.dmm.mode = "ACV"; st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:8"; st.dmm.probeB = "H:1:14";
        auto out = lab::advanceBench(st);
        const double rPar = (1000.0 * 2200.0) / 3200.0; // 687.5 Ohm
        const double vParExp = 4.0 * rPar / (50.0 + 1000.0 + rPar); // incluye 50 Ohm salida Hantek!
        recordCheck(g, "5.3-5.4 Tension RMS en paralelo (1k||2.2k)", "Hantek 50 Ohm + R=1k,1k,2.2k + GDM ACV",
                    "Mesa vacia -> red AC 1 kHz con R_out=50 Ohm", "MNA ACV RMS",
                    vParExp, out.dmmMain.value, "Vrms", "+/-2.5%",
                    out.ok && nearRel(out.dmmMain.value, vParExp, 2.5));
    }
}

// =========================================================================
// LABORATORIO 6: Osciloscopio GDS-1202B (DC vs AC coupling, offset +2V, triangular Tr 10-90%)
// =========================================================================
void testLab6() {
    const std::string g = "Instructivos/Laboratorio_6.pdf";
    // 5.1-5.7 Onda cuadrada 1 kHz 4 Vpp + 2 V offset: DC coupling vs AC coupling
    {
        auto st = makeTrulyEmptyBench();
        st.genPower = true; st.gen.on = true; st.gen.wave = "square";
        st.gen.freq = 1000.0; st.gen.vpp = 4.0; st.gen.offset = 2.0; st.gen.load50 = false;
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:10", 1));
        st.scope.ch1On = true; st.scope.probe1 = "10x"; st.scope.screenAttn1 = 10;
        st.scope.vdiv1 = 1.0; st.scope.sdiv = 0.0002; st.scope.coupling1 = 0; // DC
        st.scope.tip1 = "H:1:2"; st.scope.gnd1 = "H:1:10";
        auto outDc = lab::advanceBench(st);
        const double meanDc = outDc.ch1Acq.stats.mean;

        st.scope.coupling1 = 1; // AC coupling quita offset DC de +2 V
        auto outAc = lab::advanceBench(st);
        const double meanAc = outAc.ch1Acq.stats.mean;
        const double vppAc = outAc.ch1Acq.stats.vpp;
        recordCheck(g, "5.2-5.7 Acoplamiento DC (+2V) vs AC (0V)", "Hantek 1kHz 4Vpp+2V + GDS CH1 10x",
                    "Mesa vacia -> cambio acoplamiento DC a AC", "MNA + cadena ADC GDS",
                    2.0, meanDc, "V (DC mean)", "+/-5% y |mean_AC|<0.15V, Vpp~4V",
                    outDc.ok && outAc.ok && nearRel(meanDc, 2.0, 5.0) &&
                    std::fabs(meanAc) < 0.15 && nearRel(vppAc, 4.0, 6.0));
    }

    // 5.8-5.10 Onda triangular 1 kHz +2V offset -> tiempo de subida 10%-90% (400 us) y cursores dT
    {
        auto st = makeTrulyEmptyBench();
        st.genPower = true; st.gen.on = true; st.gen.wave = "triangle";
        st.gen.freq = 1000.0; st.gen.vpp = 4.0; st.gen.offset = 2.0; st.gen.load50 = false;
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:10", 1));
        st.scope.ch1On = true; st.scope.probe1 = "10x"; st.scope.screenAttn1 = 10;
        st.scope.vdiv1 = 1.0; st.scope.sdiv = 0.0002; st.scope.coupling1 = 0;
        st.scope.tip1 = "H:1:2"; st.scope.gnd1 = "H:1:10";
        st.scope.cursorsOn = true; st.scope.cx1Div = -2.5; st.scope.cx2Div = 2.5; // 5 div * 200 us = 1.0 ms
        auto out = lab::advanceBench(st);
        // En onda triangular simetrica de T=1ms, semiciclo=500us, tr(10%-90%)=0.8*500us=400us
        recordCheck(g, "5.8-5.10 Triangular 1kHz: Tr 10-90% y cursores dT", "Hantek tri 1kHz + GDS cursores",
                    "Mesa vacia -> cursores +/-2.5 div (1 ms) + Tr", "MNA + estadisticas GDS",
                    400e-6, out.ch1Acq.stats.riseTime, "s", "+/-15% y dT=1.0ms",
                    out.ok && out.cursorTimeValid && nearRel(out.cursorDeltaT, 1e-3, 1.0) &&
                    nearRel(out.ch1Acq.stats.riseTime, 400e-6, 15.0));
    }
}

// =========================================================================
// LABORATORIO 7: Osciloscopio Parte 2 (tierra aislada 0/180 deg + Modo XY diodo)
// =========================================================================
void testLab7() {
    const std::string g = "Instructivos/Laboratorio_7.pdf";
    // Parte B (5.8-5.9): Trazador XY de diodo (R1=1k + D 1N4148, 20 Vpp @ 100 Hz, CH2 invertido, XY ON)
    {
        auto st = makeTrulyEmptyBench();
        st.genPower = true; st.gen.on = true; st.gen.wave = "sine";
        st.gen.freq = 100.0; st.gen.vpp = 20.0; st.gen.load50 = false;
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:14", 1));
        st.comps.push_back(mkComp("D1", "D", "H:4:2", "H:4:8", 0.0, "1N4148"));
        st.comps.push_back(mkComp("R1", "R", "H:3:8", "H:3:14", 1000.0));
        st.scope.ch1On = true; st.scope.ch2On = true;
        st.scope.probe1 = "10x"; st.scope.probe2 = "10x";
        st.scope.screenAttn1 = 10; st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 2.0; st.scope.vdiv2 = 2.0; st.scope.sdiv = 0.002;
        st.scope.earthIsolated = true;
        st.scope.invert2 = true;
        st.scope.xyMode = true;
        // Referencia comun en el nodo entre D1 y R1 (H:8): CH1 mide V_D, -CH2 mide V_R = I*1k
        st.scope.tip1 = "H:1:2"; st.scope.gnd1 = "H:1:8";
        st.scope.tip2 = "H:1:14"; st.scope.gnd2 = "H:2:8";
        auto out = lab::advanceBench(st);
        double maxFwdX = -1e9, minRevX = 1e9, maxFwdY = -1e9, maxRevAbsY = 0.0;
        for (const auto& pt : out.xyPoints) {
            maxFwdX = std::max(maxFwdX, pt.first);
            minRevX = std::min(minRevX, pt.first);
            if (pt.first > 0.3) maxFwdY = std::max(maxFwdY, pt.second);
            if (pt.first < -2.0) maxRevAbsY = std::max(maxRevAbsY, std::fabs(pt.second));
        }
        const bool diodeCurveOk = out.ok && out.xyPoints.size() >= 100 &&
                                  maxFwdX > 0.55 && maxFwdX < 1.15 &&
                                  minRevX < -8.0 && maxFwdY > 6.0 && maxRevAbsY < 0.35;
        recordCheck(g, "5.8-5.9 Modo XY curva I-V diodo silicio", "D1 1N4148 + R1=1k + 20Vpp@100Hz + XY",
                    "Mesa vacia -> tierra aislada, CH2 invertido, XY", "MNA XY curva diodo",
                    0.75, maxFwdX, "V (Vf max)", "0.55..1.15V, I_fwd>6mA, I_rev<0.35mA", diodeCurveOk);
    }
}

// =========================================================================
// LABORATORIO 8: Funcion Math (CH1-CH2 y CH1+CH2) + exportacion CSV real para Excel
// =========================================================================
void testLab8(const std::filesystem::path& evidDir) {
    const std::string g = "Instructivos/Laboratorio_8.pdf";
    // Parte A (4.3-4.6): R=1k + C=10nF a 10 kHz, Math CH1 - CH2 + CSV real
    {
        auto st = makeTrulyEmptyBench();
        st.genPower = true; st.gen.on = true; st.gen.wave = "sine";
        st.gen.freq = 10000.0; st.gen.vpp = 10.0; st.gen.load50 = false;
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:14", 1));
        st.comps.push_back(mkComp("R1", "R", "H:4:2", "H:4:8", 1000.0));
        st.comps.push_back(mkComp("C1", "C", "H:3:8", "H:3:14", 10e-9));
        st.scope.ch1On = true; st.scope.ch2On = true;
        st.scope.probe1 = "10x"; st.scope.probe2 = "10x";
        st.scope.screenAttn1 = 10; st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 2.0; st.scope.vdiv2 = 2.0; st.scope.sdiv = 20e-6;
        st.scope.coupling1 = 1; st.scope.coupling2 = 1;
        st.scope.mathMode = 1; // CH1 - CH2 = V_R
        st.scope.tip1 = "H:1:2"; st.scope.gnd1 = "H:1:14";
        st.scope.tip2 = "H:1:8"; st.scope.gnd2 = "H:2:14";
        auto out = lab::advanceBench(st);
        const std::string csv = lab::scopeOutputToCsv(st, out);
        const auto csvPath = evidDir / "lab8_partA_math.csv";
        std::filesystem::create_directories(evidDir);
        std::ofstream ofs(csvPath, std::ios::binary | std::ios::trunc);
        ofs << csv;
        ofs.close();

        // Parsear CSV real como lo haria Excel y verificar math_V == ch1_V - ch2_V
        std::istringstream iss(csv);
        std::string line;
        bool headerOk = false;
        int dataRows = 0;
        double maxErr = 0.0, mathMin = 1e9, mathMax = -1e9;
        while (std::getline(iss, line)) {
            if (line.empty() || line[0] == '#') continue;
            if (!headerOk) {
                headerOk = (line.find("time_s,ch1_V,ch2_V,math_V") != std::string::npos);
                continue;
            }
            double t = 0, c1 = 0, c2 = 0, m = 0;
            if (std::sscanf(line.c_str(), "%lf,%lf,%lf,%lf", &t, &c1, &c2, &m) == 4) {
                ++dataRows;
                maxErr = std::max(maxErr, std::fabs(m - (c1 - c2)));
                mathMin = std::min(mathMin, m);
                mathMax = std::max(mathMax, m);
            }
        }
        // Teoria a 10 kHz: Xc = 1/(2*pi*10k*10n) = 1591.55 Ohm; |Z| = sqrt(1050^2 + 1591.55^2) = 1906.7 Ohm
        // V_R_pp = 10 * 1000 / 1906.7 = 5.245 Vpp
        const double vrExp = 10.0 * 1000.0 / std::hypot(1050.0, 1.0 / (2.0 * 3.14159265358979323846 * 10000.0 * 10e-9));
        const double vrGot = mathMax - mathMin;
        recordCheck(g, "4.5-4.6 RC 10kHz Math CH1-CH2 + CSV Excel", "R1=1k + C1=10nF + GDS Math + CSV",
                    "Mesa vacia -> exportacion real lab8_partA_math.csv", "MNA + CSV parseado",
                    vrExp, vrGot, "Vpp", "+/-6% y max|m-(c1-c2)|<1e-6",
                    out.ok && headerOk && dataRows >= 200 && maxErr < 1e-6 && nearRel(vrGot, vrExp, 6.0));
    }

    // Parte B (4.7-4.8): referencia central + tierra aislada + Math CH1 + CH2 + CSV
    {
        auto st = makeTrulyEmptyBench();
        st.genPower = true; st.gen.on = true; st.gen.wave = "sine";
        st.gen.freq = 10000.0; st.gen.vpp = 10.0; st.gen.load50 = false;
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:2", 0));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:14", 1));
        st.comps.push_back(mkComp("R1", "R", "H:4:2", "H:4:8", 1000.0));
        st.comps.push_back(mkComp("C1", "C", "H:3:8", "H:3:14", 10e-9));
        st.scope.ch1On = true; st.scope.ch2On = true;
        st.scope.probe1 = "10x"; st.scope.probe2 = "10x";
        st.scope.screenAttn1 = 10; st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 5.0; st.scope.vdiv2 = 5.0; st.scope.sdiv = 20e-6;
        st.scope.earthIsolated = true;
        st.scope.invert2 = true;
        st.scope.mathMode = 2; // CH1 + CH2 (con CH2 invertido reconstruye V_in = V_R + V_C)
        st.scope.tip1 = "H:1:2"; st.scope.gnd1 = "H:1:8";
        st.scope.tip2 = "H:1:14"; st.scope.gnd2 = "H:2:8";
        auto out = lab::advanceBench(st);
        const std::string csv = lab::scopeOutputToCsv(st, out);
        std::ofstream(evidDir / "lab8_partB_math.csv", std::ios::binary | std::ios::trunc) << csv;
        const double zTot = std::hypot(1050.0, 1.0 / (2.0 * 3.14159265358979323846 * 10000.0 * 10e-9));
        const double vinLoadedExp = 10.0 * std::hypot(1000.0, 1.0 / (2.0 * 3.14159265358979323846 * 10000.0 * 10e-9)) / zTot;
        double mMin = 1e9, mMax = -1e9;
        for (double v : out.mathSamples) { mMin = std::min(mMin, v); mMax = std::max(mMax, v); }
        const double gotVpp = mMax - mMin;
        recordCheck(g, "4.7-4.8 Tierra aislada Math CH1+CH2 + CSV", "R1=1k + C1=10nF + tierra aislada",
                    "Mesa vacia -> nodo central + CH2 inv + CH1+CH2", "MNA Math + CSV",
                    vinLoadedExp, gotVpp, "Vpp", "+/-6%",
                    out.ok && !out.mathSamples.empty() && nearRel(gotVpp, vinLoadedExp, 6.0));
    }
}

// =========================================================================
// LABORATORIO 9: Interruptor S1, Potenciometro 10k, LED azul, edicion en vivo
// =========================================================================
void testLab9() {
    const std::string g = "Instructivos/Laboratorio_9.pdf";
    // Figure 1 (page 2) differs from the 10 kOhm POT of Figure 2.
    // No catalog preset or evaluation rubric is used to construct this bench.
    auto st = makeTrulyEmptyBench();
    st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 12.0; st.psu.ilimit = 0.5;
    auto f1 = mkComp("F1", "FUSE", "H:2:1", "H:2:6", 0.05); f1.ratingA = 1.0;
    auto s1 = mkComp("S1", "SW", "H:3:6", "H:3:11", 0.01); s1.param2 = 0.0;
    auto c1 = mkComp("C1", "C", "H:1:11", "H:5:11", 10e-6); c1.ratingV = 25.0;
    auto r1 = mkComp("R1", "R", "H:4:11", "H:1:17", 1000.0);
    auto r2 = mkComp("R2", "POT", "H:0:19", "H:0:17", 1000.0);
    r2.c = "H:0:18"; // A is return, B is LED node, C is separate wiper.
    auto c2 = mkComp("C2", "CP", "H:3:17", "H:3:19", 1e-6); c2.ratingV = 25.0; c2.esr = 0.5;
    auto r3 = mkComp("R3", "R", "H:1:18", "H:1:24", 100.0);
    auto led = mkComp("U1", "LED", "H:5:23", "H:5:24", 3.0);
    led.actual = 3.0; led.ledHex = "#2979FF"; led.ratedPowerW = 0.010; led.ratingA = 0.020;
    st.comps = {f1, s1, c1, r1, r2, c2, r3, led};
    st.wires = {
        mkWire("W1", "PSU_POS", "H:0:1", 0), mkWire("W2", "PSU_NEG", "H:9:11", 1),
        mkWire("W3", "H:8:11", "H:8:24", 1), mkWire("W4", "H:3:24", "H:7:24", 1),
        mkWire("W5", "H:2:19", "H:2:24", 1), mkWire("W6", "H:2:17", "H:7:23", 0)
    };
    st.dmm.mode = "OHM"; st.dmm.lowJack = false;
    st.dmm.probeR = "H:9:23"; st.dmm.probeB = "H:9:24";

    // At DC, S1 isolates the source; C2 and the unlit LED do not provide
    // a significant conduction path.  Table 2: R2*(1-x) + (R2*x || R3).
    for (int i = 0; i <= 10; ++i) {
        const double x = double(i) / 10.0;
        st.comps[4].potPos = x;
        const double lower = 1000.0 * x;
        const double expected = 1000.0 * (1.0 - x) + lower * 100.0 / (lower + 100.0);
        const auto out = lab::solveBench(st);
        recordCheck(g, "5.5-5.6 Tabla 2 Fig.1, cursor " + std::to_string(i*10) + "%",
                    "R2 POT 1k + R3 100 Ohm, LED/C2 paralelos",
                    "Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno",
                    "MNA DC por posicion; sin UI ni transitorio",
                    expected, out.dmmMain.value, "Ohm", "error absoluto <0.12 Ohm",
                    out.ok && !out.dmmMain.overload && std::isfinite(out.dmmMain.value) &&
                    std::abs(out.dmmMain.value - expected) < 0.12);
    }

    const auto diagLed = [](const lab::LabBenchOutput& out) -> const lab::CompDiag* {
        const auto it = std::find_if(out.compDiags.begin(), out.compDiags.end(),
                                     [](const auto& d) { return d.id == "U1"; });
        return it == out.compDiags.end() ? nullptr : &*it;
    };
    st.comps[1].param2 = 1.0;
    st.comps[4].potPos = 0.7;
    st.dmm.mode = "DCV";
    const auto lit = lab::solveBench(st);
    const auto* diag = diagLed(lit);
    recordCheck(g, "5.7 parcial: lectura DCV del LED al 70%",
                "F1/S1/R1/R2/R3/C1/C2/U1 de Fig.1",
                "Misma placa, S1 cerrado, probes en paralelo; no busca umbral de encendido",
                "MNA DCV + diagnostico del LED del modelo nativo",
                2.9, lit.dmmMain.value, "V", "2.9 V +/-10%, LED activo y P<10mW",
                lit.ok && !lit.dmmMain.overload && nearRel(lit.dmmMain.value, 2.9, 10.) &&
                diag && !diag->openBranch && diag->ledLight > 0.0 &&
                diag->thermal.powerW > 0.0 && diag->thermal.powerW < 0.010);

    // Isolate the rating edit: do not edit the topology, cursor, source, or
    // LED current rating between the two settled states.
    st.comps[4].potPos = 0.5;
    st.comps.back().ratedPowerW = 0.100;
    auto optical = st;
    const auto highRating = lab::advanceBench(st);
    const auto* high = diagLed(highRating);
    const double wattsBefore = high ? high->thermal.powerW : 0.0;
    const bool beforeIntact = st.comps.back().failure.empty();
    st.comps.back().ratedPowerW = 0.010;
    const auto lowRating = lab::advanceBench(st);
    const auto* low = diagLed(lowRating);
    recordCheck(g, "5.11 parcial: reducir potencia nominal U1 a 10 mW",
                "U1 azul 20mA + Fig.1 intacta, cursor fijo en 50%",
                "Misma placa: editar solo Maximum rated power de 100 a 10 mW",
                "MNA estados asentados y falla termica persistente; no control visual On current",
                0.010, wattsBefore, "W antes de editar",
                "10 mW<P<100 mW e I<20mA; rama abre solo tras editar rating",
                highRating.ok && lowRating.ok && high && low && beforeIntact &&
                !high->openBranch && wattsBefore > 0.010 && wattsBefore < 0.100 &&
                std::abs(high->currentA) < 0.020 && st.comps.back().failure == "led_burned" &&
                low->openBranch && st.comps.front().failure.empty());

    // 5.9–5.10 optical threshold is not an electrical branch or a new
    // maximum current. Keep the pre-5.11 100 mW rating while moving R2.
    for (const double x : {0.4,0.6}) {
        optical.comps[4].potPos=x;
        optical.comps.back().ledOnCurrentA=0.;
        const auto baseline=lab::solveBench(optical);
        optical.comps.back().ledOnCurrentA=.004;
        const auto threshold=lab::advanceBench(optical);
        const auto* before=diagLed(baseline);
        const auto* after=diagLed(threshold);
        const bool on=x<.5;
        const double expectMa=on ? 4.6422 : 3.0312; // Shockley + 8 Ω from nominal model, not a reading of hardware
        const double gotMa=after ? 1000.*after->currentA : 0.;
        recordCheck(g, on ? "5.9 Fig.1: 4 mA, LED encendido al 40%" : "5.10 parcial Fig.1: LED apagado al 60%",
                    "LED azul antes de bajar Maximum rated power a 10 mW, R2=1k",
                    "Mismo montaje y cursor, antes y despues de cambiar solo On current",
                    "MNA DC y emision nativa; no un segundo DMM ni una lectura fisica",
                    expectMa, gotMa, "mA", "±0.03 mA, voltaje/corriente/potencia invariantes al editar",
                    baseline.ok && threshold.ok && before && after && before->ledLight>0. &&
                    std::abs(gotMa-expectMa)<.03 && before->currentA==after->currentA &&
                    before->voltageV==after->voltageV && before->thermal.powerW==after->thermal.powerW &&
                    optical.comps.back().failure.empty() && (on ? after->ledLight>0. : after->ledLight==0.));
    }
    // Fig. 2(a), §§5.12–5.14: independent board and two simultaneously
    // loaded probes. The virtual isolated input never models real PE removal.
    {
        auto fig = makeTrulyEmptyBench();
        fig.genPower = fig.gen.on = true;
        fig.gen2.on = false;
        fig.gen.freq = 100.; fig.gen.vpp = 20.; fig.gen.load50 = false;
        fig.scope.ch1On = fig.scope.ch2On = true;
        fig.scope.probe1 = fig.scope.probe2 = "10x";
        fig.scope.screenAttn1 = fig.scope.screenAttn2 = 10;
        fig.scope.sdiv = .001; fig.scope.vdiv1 = fig.scope.vdiv2 = 2.;
        fig.scope.trigMode = 1; fig.scope.trigSlope = 0; fig.scope.trigSource = 1; fig.scope.trigLevel = 0.;
        fig.scope.earthIsolated = true;
        fig.scope.tip1 = "H:3:2"; fig.scope.gnd1 = "H:3:8";
        fig.scope.tip2 = "H:3:19"; fig.scope.gnd2 = "H:4:8";
        auto pot = mkComp("R2", "POT", "H:2:2", "H:2:14", 10000.);
        pot.c = "H:2:19"; // 0% is the top terminal A, 100% the low terminal B.
        fig.comps = {mkComp("R3","R","H:1:2","H:1:8",1000.),
                     mkComp("R1","R","H:2:8","H:1:14",1000.), pot};
        fig.wires = {mkWire("GEN_HI","GEN_OUT","H:0:2",0),
                     mkWire("GEN_LO","GEN_GND","H:0:14",1)};
        struct Phasors { bool valid = false; double aPeak = 0., bSignedPeak = 0., bPeak = 0.; };
        const auto extract = [](const lab::LabBenchOutput& out, bool midpoint) {
            Phasors p;
            const auto& tr = out.tr;
            if (!out.ok || !tr.ok || !tr.final.ok || !tr.final.converged ||
                !std::isfinite(tr.dt) || tr.dt <= 0. || out.solverCheck.fallbackUsed ||
                !tr.traces.contains("S2L") || !tr.traces.contains("S8L") || !tr.traces.contains("S19L"))
                return p;
            const double spp = .01 / tr.dt;
            if (spp < 100. || spp > 10000.) return p;
            const size_t n = static_cast<size_t>(std::llround(spp));
            if (std::abs(spp - static_cast<double>(n)) > 1e-8) return p;
            const auto& top = tr.traces.at("S2L");
            const auto& mid = tr.traces.at("S8L");
            const auto& w = tr.traces.at("S19L");
            if (top.size() < 2*n || top.size() != mid.size() || top.size() != w.size()) return p;
            double ar = 0., ai = 0., br = 0., bi = 0.;
            const size_t first = top.size() - n;
            for (size_t i = 0; i < n; ++i) {
                const double phase = 2. * std::acos(-1.) * static_cast<double>(i) / static_cast<double>(n);
                const double com = midpoint ? mid[first+i] : 0.;
                const double a = top[first+i] - com, b = w[first+i] - com;
                if (!std::isfinite(a) || !std::isfinite(b)) return p;
                ar += a*std::cos(phase); ai -= a*std::sin(phase);
                br += b*std::cos(phase); bi -= b*std::sin(phase);
            }
            const double an = std::hypot(ar, ai), scale = 2. / static_cast<double>(n);
            if (an < 1e-9) return p;
            p.valid = true; p.aPeak = scale * an;
            p.bSignedPeak = scale * (ar*br + ai*bi) / an;
            p.bPeak = scale * std::hypot(br, bi);
            return p;
        };

        // Independent 3-node sinusoidal KCL; 50 ohm source and both
        // 10 MOhm || 10 pF probes; excludes ADC quantization.
        struct Point { double x, ap, bp; };
        for (const auto& q : {Point{0.,4.853871764,4.853870792},
                              Point{.5,4.854120347,-.000242634},
                              Point{.55,4.854144552,-.485534559},
                              Point{1.,4.854357150,-4.854356178}}) {
            fig.comps.back().potPos = q.x;
            const auto out = lab::solveBench(fig);
            const auto p = extract(out, true);
            const bool raw = p.valid && std::abs(p.aPeak-q.ap) < .001 &&
                             std::abs(p.bSignedPeak-q.bp) < .001 &&
                             std::abs(p.bPeak-std::abs(q.bp)) < .001;
            const bool adc = out.ch1Connected && out.ch2Connected && out.triggerCrossed &&
                             out.ch1Acq.triggered && !out.ch1Acq.clipped && !out.ch2Acq.clipped &&
                             !out.ch1Acq.samples.empty() && !out.ch2Acq.samples.empty() &&
                             std::abs(out.ch1Acq.stats.vpp-2.*q.ap) <= .125 &&
                             std::abs(out.ch2Acq.stats.vpp-2.*std::abs(q.bp)) <= .125;
            recordCheck(g, "5.12-5.14 Fig.2a cursor " + std::to_string(int(100*q.x)) + "%",
                        "R1/R3 1k, POT 10k; Hantek 20 Vpp 100 Hz; GDS 10x",
                        "Banco independiente; 1 ms/div Normal; COM en centro; CH2 2 V/div",
                        "MNA fasor sobre un ciclo crudo y GDS cuantizado; sin captura UI", q.bp,
                        p.bSignedPeak, "V pico firmado", "crudo <1 mV; Vpp ADC <=2 LSB",
                        raw && adc && (q.x != .5 || !out.phaseValid));
        }
        fig.comps.back().potPos = .55;
        auto wrongCom = fig;
        wrongCom.scope.gnd1 = "H:3:14"; wrongCom.scope.gnd2 = "H:4:14";
        auto halfAmplitude = fig; halfAmplitude.gen.vpp = 10.;
        const auto low = extract(lab::solveBench(wrongCom), false);
        const auto half = extract(lab::solveBench(halfAmplitude), true);
        recordCheck(g, "Fig.2a control COM y amplitud", "Dos mutaciones separadas",
                    "COM bajo o 10 Vpp en vez de 10 V pico", "Sondas con carga en MNA; fasor crudo",
                    9.708681193, low.aPeak, "V pico CH1", "COM bajo y mitad de amplitud: error <1 mV",
                    low.valid && half.valid && std::abs(low.aPeak-9.708681193) < .001 &&
                    std::abs(half.aPeak-2.427072276) < .001 && low.bSignedPeak > 4.3 && half.bSignedPeak < -.24);
    }

    // Fig. 2(b), §§5.17–5.19: diode K is at the bottom of the pot and A
    // at generator LOW. XY comes from the two GDS ADC buffers (X=A, Y=B).
    // The isolated common is only a virtual model; no physical PE change.
    {
        auto fig = makeTrulyEmptyBench();
        fig.genPower = fig.gen.on = true;
        fig.gen2.on = false;
        fig.gen.wave = "sine";
        fig.gen.freq = 100.; fig.gen.vpp = 20.; fig.gen.load50 = false;
        fig.scope.ch1On = fig.scope.ch2On = true;
        fig.scope.probe1 = fig.scope.probe2 = "10x";
        fig.scope.screenAttn1 = fig.scope.screenAttn2 = 10;
        fig.scope.sdiv = .001; fig.scope.vdiv1 = fig.scope.vdiv2 = 2.;
        // CH2 keeps a true zero crossing at every cursor position.
        fig.scope.trigMode = 1; fig.scope.trigSlope = 0; fig.scope.trigSource = 2;
        fig.scope.trigLevel = 0.; fig.scope.earthIsolated = true;
        fig.scope.xyMode = true;
        fig.scope.tip1 = "H:3:19"; fig.scope.gnd1 = "H:3:8";
        fig.scope.tip2 = "H:3:14"; fig.scope.gnd2 = "H:4:8";
        auto pot = mkComp("R2", "POT", "H:2:2", "H:2:23", 10000.);
        pot.c = "H:2:19";
        fig.comps = {mkComp("R3","R","H:1:2","H:1:8",1000.),
                     mkComp("R1","R","H:2:8","H:1:14",1000.),
                     mkComp("D2","D","H:2:14","H:1:23",0.,"1N4001G"), pot};
        fig.wires = {mkWire("GEN_HI","GEN_OUT","H:0:2",0),
                     mkWire("GEN_LO","GEN_GND","H:0:14",1)};

        // Sample X at both extrema of Y (Y>0 corresponds to V1<0).
        // Independent 4-node static KCL + Shockley (IS=14.1 nA, n=1.98),
        // including 50 Ohm source and both 10 MOhm probes. At 100 Hz the
        // 10/26 pF reactances exceed 60 MOhm; 40 mV raw permits their residual
        // and finite time sampling, not ADC quantization (separate gate).
        struct Extrema {
            bool valid = false;
            double xAtYMax=0., yMax=0., xAtYMin=0., yMin=0.;
        };
        const auto extrema = [](const lab::LabBenchOutput& out) {
            Extrema e;
            const auto& tr = out.tr;
            if (!out.ok || !tr.ok || !tr.final.ok || !tr.final.converged ||
                out.solverCheck.fallbackUsed || !tr.traces.contains("S8L") ||
                !tr.traces.contains("S19L") || !std::isfinite(tr.dt) || tr.dt<=0.)
                return e;
            const auto& m = tr.traces.at("S8L");
            const auto& w = tr.traces.at("S19L");
            const auto n = static_cast<size_t>(std::llround(.01/tr.dt));
            if (n < 100 || m.size() != w.size() || m.size() < 2*n) return e;
            const size_t start = m.size()-n;
            size_t hi=start, lo=start;
            for (size_t j=start; j<m.size(); ++j) {
                if (!std::isfinite(m[j]) || !std::isfinite(w[j])) return e;
                if (m[j]<m[hi]) hi=j;
                if (m[j]>m[lo]) lo=j;
            }
            return Extrema{true,w[hi]-m[hi],-m[hi],w[lo]-m[lo],-m[lo]};
        };
        struct Sweep { double pos, xHi, yHi, xLo, yLo; };
        for (const auto& expected : {Sweep{0.,-4.855733,4.855734,4.878037,-4.878037},
                                     Sweep{.5,-.283730,4.855511,4.875528,-4.878036},
                                     Sweep{1.,4.288106,4.855277,4.873023,-4.878036}}) {
            fig.comps.back().potPos = expected.pos;
            const auto normal = lab::solveBench(fig);
            const auto e = extrema(normal);
            auto flippedDisplay = fig;
            flippedDisplay.scope.invert2 = true;
            const auto inverted = lab::solveBench(flippedDisplay);
            const auto eInv = extrema(inverted);
            const bool raw = e.valid && eInv.valid &&
                std::abs(e.xAtYMax-expected.xHi)<.04 && std::abs(e.yMax-expected.yHi)<.04 &&
                std::abs(e.xAtYMin-expected.xLo)<.04 && std::abs(e.yMin-expected.yLo)<.04 &&
                std::abs(e.xAtYMax-eInv.xAtYMax)<1e-8 && std::abs(e.yMax-eInv.yMax)<1e-8 &&
                std::abs(e.xAtYMin-eInv.xAtYMin)<1e-8 && std::abs(e.yMin-eInv.yMin)<1e-8;
            const auto has_xy = [](const lab::LabBenchOutput& out) {
                return out.ok && out.ch1Connected && out.ch2Connected &&
                       out.triggerCrossed && !out.ch1Acq.clipped && !out.ch2Acq.clipped && out.xyPoints.size()>=100 &&
                       out.xyPoints.size()==out.ch1Acq.samples.size() &&
                       out.xyPoints.size()==out.ch2Acq.samples.size();
            };
            bool xy=has_xy(normal) && has_xy(inverted) && normal.xyPoints.size()==inverted.xyPoints.size();
            // Metamorphic reference: explicitly negate the unchanged physical
            // input window with INVert off. Acquisition adds the same seeded
            // noise *after* the sign, so comparing Y+Yinv to a fixed ADC-code
            // budget would falsely treat that doubled noise as wrong polarity.
            lab::ScopeAcqConfig ch2Reference;
            ch2Reference.voltsPerDiv=2.;
            ch2Reference.bwLimitHz=200e6;
            ch2Reference.noiseSigmaDiv=.012;
            ch2Reference.seed=2;
            std::vector<double> negatedInput;
            negatedInput.reserve(normal.physical2.size());
            for (double v:normal.physical2) negatedInput.push_back(-v);
            const auto reference=lab::acquireScopeChannel(negatedInput,normal.dt,ch2Reference);
            const bool codes = normal.physical2==inverted.physical2 &&
                !reference.clipped && reference.samples==inverted.ch2Acq.samples &&
                reference.samples!=normal.ch2Acq.samples;
            double xyMaxXError=0., xyMaxYError=0., xyRmsYError=0.;
            size_t xyYOverTwoLsb=0;
            if (xy) {
                double ymin=0., ymax=0.;
                for (size_t i=0; i<normal.xyPoints.size(); ++i) {
                    const auto [x,y]=normal.xyPoints[i];
                    const auto [xi,yi]=inverted.xyPoints[i];
                    ymin=std::min(ymin,y); ymax=std::max(ymax,y);
                    const double ex=std::abs(x-xi), ey=std::abs(y+yi);
                    xyMaxXError=std::max(xyMaxXError,ex);
                    xyMaxYError=std::max(xyMaxYError,ey);
                    xyRmsYError+=ey*ey;
                    if (ey>.125) ++xyYOverTwoLsb;
                    xy=xy && std::isfinite(x) && std::isfinite(y) &&
                       x==normal.ch1Acq.samples[i] && y==normal.ch2Acq.samples[i] &&
                       xi==inverted.ch1Acq.samples[i] && yi==inverted.ch2Acq.samples[i] &&
                       x==xi;
                }
                xyRmsYError=std::sqrt(xyRmsYError/static_cast<double>(normal.xyPoints.size()));
                xy=xy && ymin<-4.6 && ymax>4.6;
            }
            std::printf("[Lab9 Fig2b] pos=%.2f raw=%d, ADC reference=%d, valid=%d/%d, connected=%d%d/%d%d, trigger=%d/%d, clipped=%d%d/%d%d, XY=%zu/%zu; max align X=%.6g Y=%.6g, rms Y=%.6g, Y >2 LSB=%zu\n",
                        expected.pos, int(raw), int(codes), int(e.valid), int(eInv.valid),
                        int(normal.ch1Connected), int(normal.ch2Connected), int(inverted.ch1Connected), int(inverted.ch2Connected),
                        int(normal.triggerCrossed), int(inverted.triggerCrossed),
                        int(normal.ch1Acq.clipped), int(normal.ch2Acq.clipped), int(inverted.ch1Acq.clipped), int(inverted.ch2Acq.clipped),
                        normal.xyPoints.size(), inverted.xyPoints.size(), xyMaxXError, xyMaxYError,
                        xyRmsYError, xyYOverTwoLsb);
            recordCheck(g, "5.17-5.19 Fig.2b XY cursor "+std::to_string(int(100*expected.pos))+"%",
                        "R1/R3 1k, POT 10k, D2 1N4001G, V1 20 Vpp 100 Hz",
                        "X=cursor-MID, Y=LOW-MID; prueba separada de INVert B",
                        "MNA crudo y pares GDS XY cuantizados; sin captura UI", expected.xHi,
                        e.xAtYMax, "V pico X al máximo de Y", "crudo <40 mV; códigos Y exactos contra entrada negada",
                        raw && xy && codes);
        }
        // Wire mutation: reversing A/K changes the two raw half-cycle endpoints;
        // display inversion does not. This must not pass on a generic XY line.
        fig.comps.back().potPos=1.;
        std::swap(fig.comps[2].a,fig.comps[2].b);
        const auto mut = extrema(lab::solveBench(fig));
        recordCheck(g, "Fig.2b control ánodo/cátodo", "D2 físicamente invertido, cursor 100%",
                    "No confundir con INVert canal B", "MNA crudo de semiperíodos",
                    -4.873023, mut.xAtYMax, "V pico X al máximo de Y", "ambos extremos X <0, error <40 mV",
                    mut.valid && std::abs(mut.xAtYMax+4.873023)<.04 &&
                    std::abs(mut.xAtYMin+4.288106)<.04 && mut.yMax>4.6 && mut.yMin<-4.6);
    }

    std::printf("PENDING [Lab 9]: 5.2-5.4 control continuo y stop a 5 s; "
                "5.7 secuencia completa de encendido; 5.8/5.10 segundo DMM en serie; "
                "5.15 color, 5.16/5.18-5.20 capturas y barrido XY continuo, 5.21-5.23 cotejo fisico.\n");
}

// =========================================================================
// LABORATORIO 10: Puente rectificador 4x 1N4004 + 1500 uF comparando RL=1k vs RL=5k
// + exportacion CSV comparativa multi-carga + cotejo ngspice-47
// =========================================================================
void testLab10(const std::filesystem::path& evidDir) {
    const std::string g = "Instructivos/Laboratorio_10.pdf";
    auto buildBridge = [] {
        auto st = makeTrulyEmptyBench();
        st.solverBackend = "mna";
        st.genPower = true; st.gen.on = true; st.gen.wave = "sine";
        st.gen.freq = 60.0; st.gen.vpp = 20.0; st.gen.load50 = false; // 10 Vp @ 60 Hz
        st.wires.push_back(mkWire("W_AC1", "GEN_OUT", "H:0:2", 0));
        st.wires.push_back(mkWire("W_AC2", "GEN_GND", "H:0:8", 1));
        // AC1/AC2 por las tiras 2/8, DC+/DC− por 14/20. Extender ambas
        // salidas para no encajar dos terminales en un mismo agujero.
        st.wires.push_back(mkWire("W_DC1", "H:0:14", "H:0:30", 0));
        st.wires.push_back(mkWire("W_DC2", "H:0:20", "H:0:35", 1));
        st.comps.push_back(mkComp("D1", "D", "H:4:2",  "H:4:14", 0.0, "1N4004"));
        st.comps.push_back(mkComp("D2", "D", "H:3:8",  "H:3:14", 0.0, "1N4004"));
        st.comps.push_back(mkComp("D3", "D", "H:4:20", "H:3:2",  0.0, "1N4004"));
        st.comps.push_back(mkComp("D4", "D", "H:3:20", "H:2:8",  0.0, "1N4004"));
        auto cap = mkComp("C1", "CP", "H:2:14", "H:2:20", 1500e-6);
        cap.ratingV = 25.0; cap.esr = 0.25;
        st.comps.push_back(cap);
        auto rl = mkComp("RL", "R", "H:1:14", "H:1:20", 1000.0);
        rl.ratedPowerW = 0.5;
        st.comps.push_back(rl);

        st.scope.ch1On = true; st.scope.ch2On = true;
        st.scope.probe1 = "10x"; st.scope.probe2 = "10x";
        st.scope.screenAttn1 = 10; st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 5.0; st.scope.vdiv2 = 2.0; st.scope.offset2Div = -2.0; st.scope.sdiv = 0.005;
        st.scope.earthIsolated = true;
        st.scope.tip1 = "H:1:2"; st.scope.gnd1 = "H:1:8";
        st.scope.tip2 = "H:1:30"; st.scope.gnd2 = "H:1:35";
        st.dmm.mode = "DCV"; st.dmm.lowJack = false;
        st.dmm.probeR = "H:2:30"; st.dmm.probeB = "H:2:35";
        return st;
    };

    auto st = buildBridge();
    const auto st1k = st;
    const auto out1k = lab::advanceBench(st);
    const auto load = std::find_if(st.comps.begin(), st.comps.end(), [](const auto& c) { return c.id == "RL"; });
    if (load == st.comps.end()) {
        recordCheck(g, "4.8 y 5.5 Sustituir RL", "RL", "Fixture C++", "Configuración",
                    1., 0., "bool", "RL presente", false);
        return;
    }
    load->actual = load->nominal = 5000.0;  // en el mismo banco, sin cargar otro preset
    const auto out5k = lab::advanceBench(st);
    auto normalized = st;
    // advanceBench can commit a different state (e.g. when latching a
    // fault); don't reuse an iterator from before the second solve.
    const auto normLoad = std::find_if(normalized.comps.begin(), normalized.comps.end(),
                                      [](const auto& c) {return c.id == "RL";});
    const bool r5k = normLoad != normalized.comps.end() && normLoad->actual == 5000.0 && normLoad->nominal == 5000.0;
    if (r5k) normLoad->actual = normLoad->nominal = 1000.0;
    const bool onlyRL = r5k && lab::benchStateToJson(normalized) == lab::benchStateToJson(st1k);

    std::vector<std::string> holes;
    const auto occupy = [&](const auto& k) { if (k.starts_with("H:")) holes.push_back(k); };
    for (const auto& c : st1k.comps) { occupy(c.a); occupy(c.b); }
    for (const auto& w : st1k.wires) { occupy(w.a); occupy(w.b); }
    for (const auto* p : {&st1k.scope.tip1,&st1k.scope.gnd1,&st1k.scope.tip2,&st1k.scope.gnd2,
                          &st1k.dmm.probeR,&st1k.dmm.probeB}) occupy(*p);
    std::sort(holes.begin(), holes.end());
    const auto distinct = std::distance(holes.begin(), std::unique(holes.begin(), holes.end()));
    recordCheck(g, "4.6, 4.8 y 5.5 Topología y cambio de RL", "4x 1N4004 + 1500uF/25V + RL 1k o 5k/0.5W",
                "Construcción de fixture C++ desde estado vacío; no montaje Qt", "Comparación de estados",
                24., double(distinct), "agujeros", "24 distintos; cambia solamente RL",
                holes.size() == 24 && distinct == 24 && onlyRL);

    struct Capture { double ripple=0., drift=0.; std::size_t cycles=0, n=0; };
    const auto inspect = [](const lab::LabBenchOutput& out) {
        Capture r;
        const auto& a=out.physical1;
        const auto& b=out.physical2;
        const double dt=out.ch1Acq.dt;
        if (!out.ok || !out.dc.ok || !out.dc.converged || !out.tr.ok || !out.tr.final.ok ||
            !out.tr.final.converged || !out.ch1Connected || !out.ch2Connected ||
            out.solverCheck.active!="mna" || out.solverCheck.fallbackUsed ||
            out.ch1Acq.clipped || out.ch2Acq.clipped || out.ch1Acq.aliased || out.ch2Acq.aliased ||
            !std::isfinite(dt) || dt<=0. || dt!=out.ch2Acq.dt ||
            a.size()<100 || a.size()!=b.size() || a.size()!=out.ch1Acq.samples.size() ||
            b.size()!=out.ch2Acq.samples.size()) return r;
        const auto allFinite=[](const auto& xs){
            return std::all_of(xs.begin(),xs.end(),[](double v){return std::isfinite(v);});
        };
        if(!allFinite(a) || !allFinite(b) || !allFinite(out.ch1Acq.samples) || !allFinite(out.ch2Acq.samples)) return r;
        r.n=a.size();
        std::vector<double> crossed;
        for(std::size_t k=1;k<a.size();++k)
            if(a[k-1]<0. && a[k]>=0.) crossed.push_back(double(k-1)-a[k-1]/(a[k]-a[k-1]));
        const auto at=[&](double i){
            const auto k=static_cast<std::size_t>(i);
            return k+1<b.size() ? std::lerp(b[k],b[k+1],i-k) : b[k];
        };
        // Anchor every pair of 120 Hz rectifier periods to real line
        // zero crossings. Detrend the slowly charging reservoir only
        // within each period; preserve the actual traces unchanged.
        for(std::size_t k=1;k<crossed.size();++k) {
            const double a0=crossed[k-1], b0=crossed[k], len=b0-a0;
            if(std::abs(len*dt-1./60.)>.00075) continue;
            for(int half=0;half<2;++half) {
                const double left=a0+half*.5*len, right=left+.5*len;
                const double first=at(left), last=at(right);
                double bot=0.,top=0.;
                for(std::size_t j=static_cast<std::size_t>(std::ceil(left)); j<=right && j<b.size();++j) {
                    const double y=b[j]-std::lerp(first,last,(j-left)/(right-left));
                    bot=std::min(bot,y);top=std::max(top,y);
                }
                r.ripple+=top-bot;
                r.drift+=last-first;
                ++r.cycles;
            }
        }
        if(r.cycles>0) {r.ripple/=r.cycles; r.drift/=r.cycles;}
        return r;
    };
    const auto one=inspect(out1k), five=inspect(out5k);
    std::filesystem::create_directories(evidDir);
    std::ofstream csv(evidDir / "lab10_rl_comparison.csv", std::ios::binary | std::ios::trunc);
    csv << "# Fixture C++ Lab10, cargas sucesivas en el mismo banco. Prerroll; no se afirma regimen estacionario.\n";
    csv << "# Fisico=antes del ADC; ADC=trazas del instrumento del emulador. Tiempos relativos a cada oscilograma.\n";
    csv << "time_1k_s,vg_1k_V_fisico,vl_1k_V_fisico,vg_1k_V_ADC,vl_1k_V_ADC,"
           "time_5k_s,vg_5k_V_fisico,vl_5k_V_fisico,vg_5k_V_ADC,vl_5k_V_ADC\n";
    const auto writePair=[&](const lab::LabBenchOutput& o,std::size_t n,std::size_t j) {
        if(j>=n) {csv << ",,,,";return;}
        csv << std::setprecision(12) << j*o.ch1Acq.dt << ',' << o.physical1[j] << ',' << o.physical2[j]
            << ',' << o.ch1Acq.samples[j] << ',' << o.ch2Acq.samples[j];
    };
    for(std::size_t j=0;j<std::max(one.n,five.n);++j) {
        writePair(out1k,one.n,j); csv << ','; writePair(out5k,five.n,j); csv << '\n';
    }
    csv.close();
    recordCheck(g, "4.9 Dos pares simultáneos Vg/VL", "GDS CH1/CH2 CC, 1k y 5k",
                "CSV de dos oscilogramas por fixture; no captura Qt", "Cruda y ADC en columnas separadas",
                100., double(std::min(one.n,five.n)), "muestras por par",
                ">=100 con ambos CH y cuatro semiperíodos completos en cada captura",
                bool(csv) && one.n>=100 && five.n>=100 && one.cycles>=4 && five.cycles>=4);

    // Oráculo independiente de dos nodos: diodos Shockley apareados,
    // Rs=50ohm, carga de las dos sondas y del GDM, ESR=.25 y C=1500uF.
    // En esta captura (.9 s de pre-roll, dt=.975/3600), al remover la
    // deriva por semiperíodo da 29.3316 y 11.6375 mVpp, razón .396755.
    const double ratio=one.ripple>0. ? five.ripple/one.ripple : 99.;
    const bool cmpOk=one.cycles>=4 && five.cycles>=4 && nearRel(one.ripple,.0293316,8.0) &&
        nearRel(five.ripple,.0116375,8.0) && ratio<.55 && std::abs(ratio-.396755)<.04 &&
        out5k.ch2Acq.stats.mean>out1k.ch2Acq.stats.mean;
    recordCheck(g, "4.8 y 5.5 Rizado relativo de las dos cargas", "Puente 4x 1N4004 + RL 1k/5k",
                "Rizado por semiperíodo sin deriva; modelo, no resolución de pantalla", "MNA físico pre-ADC",
                .396755, ratio, "razon rizado 5k/1k", "<.55 y ±.04 del oráculo, VDC(5k)>VDC(1k)", cmpOk);
    const auto volt=[&](const lab::LabBenchOutput& o, const char* label, double expected) {
        const bool ok=o.ok && o.dmmConnected && !o.dmmMain.overload && !o.jackMismatch &&
            nearRel(o.dmmMain.value,expected,1.0);
        recordCheck(g,std::string("4.7 y 5.7 VL con GDM en DCV, ")+label,"GDM en paralelo con RL",
                    "Fixture C++ con referencia diferencial virtual","MNA DCV con carga del GDM",
                    expected, o.dmmMain.value, "V", "+/-1.0 % frente a referencia transitoria, no hardware", ok);
    };
    volt(out1k,"1 kΩ",7.035);
    volt(out5k,"5 kΩ",7.910);
    std::printf("[Lab10] ADC Vpp 1k=%g 5k=%g; LSB=62.5 mV; cruda por ciclo 1k=%g 5k=%g Vpp, deriva por ciclo 1k=%g 5k=%g V. No es regimen estacionario.\n",
                out1k.ch2Acq.stats.vpp,out5k.ch2Acq.stats.vpp,one.ripple,five.ripple,one.drift,five.drift);

    // §§4.7/5.6: remove the parallel voltmeter and open just one branch
    // before inserting its ammeter. Within each insertion the only change
    // between records is RL. These are simulation fixtures, not Qt or hardware.
    enum class Branch { Generator, Capacitor, Load };
    struct CurrentCase {
        Branch branch;
        const char* name;
        bool ac;
        double fs, quantum;
        double expected1k, expected5k, tolerance;
    };
    // Independent two-node Shockley/companion solution for 50 Ω source,
    // 10x probes, and a REAL 1 Ω meter burden in that branch; no voltage
    // meter in parallel. 278 grid points after nominal .9 s preroll.
    // Ic denotes signed charging current in this record, not steady state.
    const CurrentCase cases[] = {
        {Branch::Generator, "Ig AAC", true,  .5, 1e-5, .01288281, .00510696, .00010},
        {Branch::Capacitor, "Ic ADC", false, .5, 1e-5, .00023001, .00087460, .000035},
        {Branch::Load,      "IL ADC", false,.05, 1e-6, .00702552, .00157991, .000025}
    };
    const auto insert = [&](const CurrentCase& c) {
        auto q=st1k;
        q.dmm.mode=c.ac ? "ACI" : "DCI";
        q.dmm.lowJack=true;
        q.dmm.manualFullScale=c.fs;
        switch (c.branch) {
            case Branch::Generator:
                q.wires[0].b="H:0:1";        // wire upstream of Ig
                q.dmm.probeR="H:1:1"; q.dmm.probeB="H:0:2"; break;
            case Branch::Capacitor:
                q.comps[4].a="H:2:15";       // move only CP positive
                q.dmm.probeR="H:2:14"; q.dmm.probeB="H:1:15"; break;
            case Branch::Load:
                q.comps[5].a="H:1:13";       // move only RL inlet
                q.dmm.probeR="H:1:14"; q.dmm.probeB="H:0:13"; break;
        }
        return q;
    };
    const auto seriesContact = [](const lab::LabBenchState& q, Branch branch) {
        std::vector<std::string> holes;
        const auto hole=[&](const std::string& s){if(s.starts_with("H:")) holes.push_back(s);};
        for(const auto& c:q.comps) {hole(c.a);hole(c.b);}
        for(const auto& w:q.wires) {hole(w.a);hole(w.b);}
        for(auto p:{&q.scope.tip1,&q.scope.gnd1,&q.scope.tip2,&q.scope.gnd2,&q.dmm.probeR,&q.dmm.probeB}) hole(*p);
        std::sort(holes.begin(),holes.end());
        if (holes.size()!=24 || std::adjacent_find(holes.begin(),holes.end())!=holes.end()) return false;
        const lab::BoardNets board(q);
        const auto net=[&](const std::string& end){return board.node(end);};
        const auto red=net(q.dmm.probeR), black=net(q.dmm.probeB);
        if (red==black) return false;
        if (branch==Branch::Generator) return red==net("GEN_OUT") && black==net(q.comps[0].a);
        return red==net(q.comps[0].b) && black==net(q.comps[branch==Branch::Capacitor ? 4 : 5].a);
    };
    std::ofstream currents(evidDir / "lab10_branch_currents.csv",std::ios::binary|std::ios::trunc);
    currents << "# Fixture C++: caída de shunt físico de 1 ohm; muestras usadas por el GDM virtual, no régimen estacionario\n"
             << "rl_ohm,quantity,time_s,i_shunt_A\n";
    struct ShuntCheck { bool valid=false; double statistic=0., display=0., first=0., last=0.; std::size_t n=0; };
    const auto inspectShunt=[&](const lab::LabBenchState& q,const lab::LabBenchOutput& o,
                                const CurrentCase& c,bool exportSamples){
        ShuntCheck s;
        if(!o.ok || !o.dc.ok || !o.dc.converged || !o.tr.ok || !o.tr.final.ok || !o.tr.final.converged ||
           o.solverCheck.fallbackUsed || o.solverCheck.active!="mna" || !o.dmmConnected ||
           q.dmm.fuseOpen || o.jackMismatch || o.dmmMain.overload || o.dmmMain.fullScale!=c.fs ||
           o.dmmMain.shuntOhms!=1. || o.tr.steps!=3600 || !std::isfinite(o.dt) ||
           std::abs(o.dt-.975/3600.)>1.e-9) return s;
        const lab::BoardNets board(q);
        const auto a=o.tr.traces.find(board.node(q.dmm.probeR));
        const auto b=o.tr.traces.find(board.node(q.dmm.probeB));
        const auto skip=static_cast<std::size_t>(std::llround(.9/o.dt));
        if(a==o.tr.traces.end() || b==o.tr.traces.end() || a->second.size()!=b->second.size() ||
           a->second.size()!=3601 || skip>=a->second.size()) return s;
        const auto amps=[&](std::size_t i) {return a->second[i]-b->second[i];}; // 1 Ω
        double sum=0.;
        s.n=a->second.size()-skip; s.first=skip*o.dt; s.last=(a->second.size()-1)*o.dt;
        for(std::size_t i=skip;i<a->second.size();++i) {
            const double x=amps(i);
            if(!std::isfinite(x)) return s;
            sum+=x;
        }
        const double mean=sum/s.n;
        double squares=0.;
        for(std::size_t i=skip;i<a->second.size();++i) {
            const double ac=amps(i)-mean;
            squares+=ac*ac;
            if(exportSamples) currents << std::setprecision(12) << q.comps[5].actual << ',' << c.name << ','
                                       << i*o.dt << ',' << amps(i) << '\n';
        }
        s.statistic=c.ac ? std::sqrt(squares/s.n) : mean;
        s.display=o.dmmMain.value;
        s.valid=std::isfinite(s.statistic) && std::isfinite(s.display) &&
                std::abs(s.statistic-s.display)<=.50001*c.quantum;
        return s;
    };
    for(const auto& c:cases) {
        auto q=insert(c);
        const auto original=q;
        for(const double rl:{1000.,5000.}) {
            q.comps[5].actual=q.comps[5].nominal=rl;
            const auto o=lab::advanceBench(q);
            const auto shot=inspectShunt(q,o,c,true);
            auto unchanged=q;
            unchanged.comps[5].actual=unchanged.comps[5].nominal=1000.;
            const double expected=rl==1000. ? c.expected1k : c.expected5k;
            const bool topology=seriesContact(q,c.branch) &&
                lab::benchStateToJson(original)==lab::benchStateToJson(unchanged);
            recordCheck(g, std::string("4.7 y 5.6 ")+c.name+(rl==1000. ? " RL=1k" : " RL=5k"),
                        "GDM en serie, 1 Ω de carga; sondas GDS 10x",
                        "Fixture C++; abre solamente la rama medida y conserva el puente",
                        c.ac ? "RMS AC de la corriente del shunt" : "Media DC de corriente del shunt en esa ventana",
                        expected*1000.,shot.display*1000.,"mA",
                        "24 agujeros, sin fallback, coincide con traza y oráculo cargado",
                        topology && shot.valid && std::abs(shot.display-expected)<=c.tolerance);
            if (shot.n>0) {
                std::printf("[Lab10] %s %.0f ohm: %.6f mA mostrados, %.6f mA crudos (%zu muestras %.9f–%.9f s).\n",
                            c.name,rl,shot.display*1000.,shot.statistic*1000.,shot.n,shot.first,shot.last);
            }
        }
        auto reversed=original;
        std::swap(reversed.dmm.probeR,reversed.dmm.probeB);
        const auto switched=inspectShunt(reversed,lab::advanceBench(reversed),c,false);
        const double signedExpected=c.ac ? c.expected1k : -c.expected1k;
        recordCheck(g,std::string("Control de polaridad ")+c.name,"Intercambio rojo/COM sin cambiar la rama",
                    "Fixture C++; la corriente DC cambia signo, RMS AC no cambia","Control independiente",
                    signedExpected*1000.,switched.display*1000.,"mA","mismo fondo de escala y tolerancia",
                    switched.valid && std::abs(switched.display-signedExpected)<=c.tolerance);
    }
    currents.close();
    auto wrongJack=insert(cases[2]);
    wrongJack.dmm.lowJack=false;
    const auto wrong=lab::advanceBench(wrongJack);
    recordCheck(g,"5.6 Control negativo: borne V en DCI","GDM con rojo en borne equivocado",
                "No mover automáticamente la punta ni acreditar cero","Guardia de medición",1.,wrong.jackMismatch?1.:0.,
                "bool","sin lectura de corriente válida",wrong.jackMismatch && !wrong.dmmConnected && bool(currents));

    auto stNg = st1k;
    stNg.solverBackend="ngspice";
    auto outNg = lab::advanceBench(stNg);
    if (outNg.ok && !outNg.solverCheck.fallbackUsed &&
        outNg.solverCheck.active.find("ngspice") != std::string::npos) {
        const double vdcNg = outNg.ch2Acq.stats.mean;
        recordCheck(g, "Cotejo ngspice-47 puente rectificador RL=1k", "4x 1N4004 + 1500uF + RL=1k",
                    "Fixture de 1k evaluado por otro motor", "ngspice-47 vs MNA",
                    out1k.ch2Acq.stats.mean, vdcNg, "V (VL_DC)", "+/-8.0%",
                    nearRel(vdcNg,out1k.ch2Acq.stats.mean,8.0));
    } else {
        std::printf("[Lab10] Cotejo ngspice no ejecutado de forma válida, sin acreditarlo: %s\n",
                    outNg.solverCheck.solverError.c_str());
    }
}

// =========================================================================
// PROYECTO 1: Voltimetro optico 0-10 V con LM3914 desde mesa vacia
// =========================================================================
void testProyecto1() {
    const std::string g = "Proyectos_Proyecto_1 I PRIMER SEMESTRE 2026.pdf";
    auto buildLmBench = [](double vinV, bool barMode) {
        auto st = makeTrulyEmptyBench();
        st.psu.on = true; st.psu.mode = 0;
        st.psu.ch1On = true; st.psu.voltage = 12.0; st.psu.ilimit = 0.5;
        st.psu.ch2On = true; st.psu.ch2Voltage = vinV; st.psu.ch2Ilimit = 0.5;
        // Nodos en protoboard: supply=col 2, gnd=col 6, sig=col 10, ref=col 14, adj=col 18, drive=col 22
        st.wires.push_back(mkWire("W_V+", "PSU_CH1_POS", "H:0:2", 0));
        st.wires.push_back(mkWire("W_G1", "PSU_CH1_NEG", "H:0:6", 1));
        st.wires.push_back(mkWire("W_G2", "PSU_CH2_NEG", "H:1:6", 1));
        st.wires.push_back(mkWire("W_IN", "PSU_CH2_POS", "H:0:22", 2));
        auto u1 = mkComp("U1", "LM3914", "H:4:10", "H:4:6", 10.0, "LM3914");
        u1.c = "H:4:2"; u1.d = "H:4:14"; u1.e = "H:4:18";
        u1.param2 = barMode ? 1.0 : 0.0;
        auto cdec = mkComp("C_DEC", "CP", "H:3:2", "H:3:6", 10e-6); cdec.ratingV = 25.0;
        auto r1 = mkComp("R1", "R", "H:3:14", "H:3:18", 1210.0);
        auto r2 = mkComp("R2", "R", "H:2:18", "H:2:6", 8470.0);
        auto rprot = mkComp("R_PROT", "R", "H:3:22", "H:3:10", 39000.0);
        st.comps = {u1, cdec, r1, r2, rprot};
        st.dmm.mode = "DCV"; st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:22"; st.dmm.probeB = "H:2:6";
        return st;
    };

    auto st5Bar = buildLmBench(5.5, true);
    auto out5Bar = lab::advanceBench(st5Bar);
    auto ev5Bar = lab::electronics::evaluateTecLab("proyecto1_lm3914", st5Bar, out5Bar);

    auto st5Dot = buildLmBench(5.0, false);
    auto out5Dot = lab::advanceBench(st5Dot);
    lab::electronics::Lm3914Config dotCfg = lab::electronics::kDefaultConfig;
    dotCfg.inputVoltage = 5.0;
    dotCfg.supplyVoltage = 12.0;
    dotCfg.displayMode = lab::electronics::DisplayMode::Dot;
    dotCfg.scaleMode = lab::electronics::ScaleMode::Project10V;
    dotCfg.r1Ohms = 1210.0;
    dotCfg.r2Ohms = 8470.0;
    dotCfg.inputSeriesResistanceOhms = 39000.0;
    auto lmDot = lab::electronics::solveLm3914DcOperatingPoint(dotCfg);
    const auto lit = std::find_if(ev5Bar.checks.begin(), ev5Bar.checks.end(), [](const auto& check) {
        return check.metricId == "lm3914.lit_count";
    });
    const double leds = lit != ev5Bar.checks.end() && std::isfinite(lit->measured) ? lit->measured : -1.;
    recordCheck(g, "Fixture LM3914 Barra Vin=5.5 V (no verifica el proyecto portatil)",
                "LM3914 + 10uF/25V + R1=1.21k + R2=8.47k + 39k",
                "GPE dual, V+=12 V y Vin=5.5 V, sin bateria; " + ev5Bar.summary,
                "Punto DC + macromodelo LM3914",
                5., leds, "LEDs encendidos", "Rubrica tecnica 5/5; -1 sin lectura",
                out5Bar.ok && ev5Bar.passed && leds == 5.);
    recordCheck(g, "Fixture LM3914 Punto, 5.0 V en SIG ideal", "Macromodelo LM3914 modo Dot",
                "Banco MNA comprobado por separado; SIG ideal en el modelo directo, sin bateria",
                "LM3914 Dot",
                1.0, lmDot ? double(lmDot->litCount) : -1.0, "LEDs encendidos", "exactamente 1 LED (LED5)",
                out5Dot.ok && lmDot.has_value() && lmDot->litCount == 1 && lmDot->activeLed == 5);
    // The official guide does not mandate LM3914 or the catalog's 5.5 V.
    // Report this separately without incrementing either the PASS or fail counters.
    std::printf("PENDING [Proyecto final EL-2110, III.1-5]: verificar 1 V/LED en 0..5 V, "
                "alimentacion portatil con bateria y montaje fisico; sin calificar.\n");
}

} // namespace

int main() {
    const std::filesystem::path evidDir = "evidencias/trazabilidad_curricular";
    testLab1();
    testLab2();
    testLab3();
    testLab4();
    testLab5();
    testLab6();
    testLab7();
    testLab8(evidDir);
    testLab9();
    testLab10(evidDir);
    testProyecto1();

    writeReportJson(evidDir / "el2110_empty_bench_results.json");
    std::printf("EL2110_EMPTY_BENCH_GUIDES: passed=%d failed=%d total=%d\n",
                g_pass, g_fail, g_pass + g_fail);
    return (g_fail == 0) ? 0 : 1;
}
