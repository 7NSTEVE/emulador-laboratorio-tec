// Pruebas del motor eléctrico (C++). Ejecutar: engine_tests.exe
// Las mismas expectativas se verificaron en el prototipo JS (ver prototipo-web/).
#include "../src/engine.h"
#include <cmath>
#include <cstdio>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

using namespace lab;
static int pass = 0, fail = 0;
static void check(const char* name, bool cond, const std::string& detail = "") {
    if (cond) { ++pass; std::printf("  ok   %s %s\n", name, detail.c_str()); }
    else { ++fail; std::printf("  FAIL %s %s\n", name, detail.c_str()); }
}
static bool approx(double a, double b, double tol) { return std::fabs(a - b) <= tol; }
static std::string num(double v, int d = 6) { char buf[64]; std::snprintf(buf, sizeof(buf), "%.*f", d, v); return buf; }
static Element R(const char* id, const char* a, const char* b, double r) { Element e; e.id=id; e.kind=Element::Kind::Resistor; e.a=a; e.b=b; e.R=r; return e; }
static Element V(const char* id, const char* a, const char* b, double v) { Element e; e.id=id; e.kind=Element::Kind::VSource; e.a=a; e.b=b; e.source.type=SourceDesc::Type::Dc; e.source.value=v; return e; }

int main() {
    std::printf("== Hito obligatorio: divisor 10 V, R1=R2=1 MOhm ==\n");
    {
        std::vector<Element> base = { V("V1","in","0",10), R("R1","in","mid",1e6), R("R2","mid","0",1e6) };
        Solution s = solveDC(base);
        check("sin instrumento: Vmid = 5.000000 V (tol Gmin)", approx(s.V("mid"), 5, 1e-5), num(s.V("mid")));
        auto loaded = base; loaded.push_back(R("LOAD","mid","0",1e6));
        s = solveDC(loaded);
        check("con carga 1 MOhm (sonda 1x): Vmid = 3.333333 V", approx(s.V("mid"), 10.0/3, 1e-5), num(s.V("mid")));
        check("error por carga = 33.33 %", approx((5 - s.V("mid"))/5*100, 33.33333, 1e-3));
        auto m10 = base; m10.push_back(R("LOAD","mid","0",10e6));
        s = solveDC(m10);
        check("con carga 10 MOhm (sonda 10x): Vmid = 4.761905 V", approx(s.V("mid"), 100.0/21, 1e-5), num(s.V("mid")));
    }
    std::printf("== Kirchhoff / Ohm / potencia ==\n");
    {
        std::vector<Element> els = { V("V1","in","0",12), R("R1","in","a",100), R("R2","a","0",200),
                                     R("R3","a","b",300), R("R4","b","0",300) };
        Solution s = solveDC(els);
        // Rama derecha 300+300=600 en paralelo con 200 = 120; Va = 12*120/220 = 6.5454? No:
        // R2 (200) va de a a tierra y la rama R3+R4 (600) tambien: paralelo 150. Va=12*150/250=7.2
        check("Va nodal = 7.2 V", approx(s.V("a"), 7.2, 1e-6), num(s.V("a"),4));
        check("Vb nodal = 3.6 V", approx(s.V("b"), 3.6, 1e-6), num(s.V("b"),4));
        double kcl = s.currents["R1"] - s.currents["R2"] - s.currents["R3"];
        check("KCL en a (suma ~0)", approx(kcl, 0, 1e-9), num(kcl,9));
        double pSrc = 12 * s.currents["V1"];
        double pLoad = 100*std::pow(s.currents["R1"],2) + 200*std::pow(s.currents["R2"],2)
                     + 300*std::pow(s.currents["R3"],2) + 300*std::pow(s.currents["R4"],2);
        check("balance de potencia", approx(pSrc, pLoad, 1e-7), num(pSrc,5)+" vs "+num(pLoad,5));
    }
    std::printf("== Puente de Wheatstone equilibrado ==\n");
    {
        std::vector<Element> els = { V("V1","top","bot",10), R("R1","top","L",1000), R("R2","L","bot",2000),
                                     R("R3","top","R",500), R("R4","R","bot",1000), R("RG","L","R",10000) };
        Solution s = solveDC(els);
        check("VL == VR (equilibrado)", approx(s.V("L"), s.V("R"), 1e-6), num(s.V("L"))+" vs "+num(s.V("R")));
        check("I galvanometro ~0", approx(std::fabs(s.currents["RG"]), 0, 1e-9));
    }
    std::printf("== Fuente CV/CC y cortocircuito ==\n");
    {
        auto mk = [](double RL, double ilim) {
            Element vs = V("V1","pi","0",10); vs.ilimit = ilim;
            return std::vector<Element>{ vs, R("Rs","pi","out",0.05), R("RL","out","0",RL) };
        };
        Solution s = solveDC(mk(1000, 0.1));
        check("CV: Vout ~10 V", approx(s.V("out"), 10*1000/1000.05, 1e-6), num(s.V("out"),4));
        check("CV: sin limitar", s.limited.empty());
        s = solveDC(mk(10, 0.1));
        check("CC: limitada", std::find(s.limited.begin(), s.limited.end(), "V1") != s.limited.end());
        check("CC: Vout = Ilim*RL ~1 V", approx(s.V("out"), 1, 1e-3), num(s.V("out"),4));
        s = solveDC(mk(0.06, 0.5));
        check("Corto: Vout = Ilim*RL = 0.03 V", approx(s.V("out"), 0.03, 1e-4), num(s.V("out"),4));
        check("Corto: en CC", std::find(s.limited.begin(), s.limited.end(), "V1") != s.limited.end());
    }
    std::printf("== Diodo 1N4148 (Shockley, NR) ==\n");
    {
        Element d; d.id="D1"; d.kind=Element::Kind::Diode; d.a="a"; d.b="0"; d.Is=2.52e-9; d.n=1.752;
        std::vector<Element> els = { V("V1","in","0",5), R("R1","in","a",1000), d };
        Solution s = solveDC(els);
        double Id = s.currents["D1"], Vd = s.V("a");
        double IdCheck = d.Is * (std::exp(Vd/(d.n*kVt)) - 1.0);
        check("NR converge y satisface Shockley", approx(Id, IdCheck, 1e-9), "Vd="+num(Vd,4));
        check("Vd tipico 0.55-0.75 V", Vd > 0.5 && Vd < 0.8, num(Vd,3));
        check("KVL: 5 = I*R + Vd", approx(1000*Id + Vd, 5, 1e-6));
    }
    std::printf("== RC transitorio: tau = RC ==\n");
    {
        Element vs; vs.id="V1"; vs.kind=Element::Kind::VSource; vs.a="in"; vs.b="0";
        vs.source.type=SourceDesc::Type::Step; vs.source.v0=0; vs.source.v1=5; vs.source.t0=0;
        Element c; c.id="C1"; c.kind=Element::Kind::Capacitor; c.a="c"; c.b="0"; c.C=100e-6;
        auto tr = solveTransient({vs, R("R1","in","c",10000), c}, 5.0, 500, {"c"});
        check("transitorio ok", tr.ok, tr.error);
        const auto& y = tr.traces["c"];
        auto at = [&](double t){ return y[static_cast<size_t>(std::llround(t/tr.dt))]; };
        check("Vc(tau=1s) ~ 3.1606", approx(at(1.0), 5*(1-std::exp(-1.0)), 0.05), num(at(1.0),4));
        check("Vc(5s) ~ 4.966", approx(at(5.0), 5*(1-std::exp(-5.0)), 0.02), num(at(5.0),4));
    }
    std::printf("== RL transitorio ==\n");
    {
        Element vs; vs.id="V1"; vs.kind=Element::Kind::VSource; vs.a="in"; vs.b="0";
        vs.source.type=SourceDesc::Type::Step; vs.source.v0=0; vs.source.v1=10; vs.source.t0=0;
        Element l; l.id="L1"; l.kind=Element::Kind::Inductor; l.a="l"; l.b="0"; l.L=0.1;
        auto tr = solveTransient({vs, R("R1","in","l",100), l}, 0.005, 250, {"l"}, {"L1"});
        check("transitorio ok", tr.ok, tr.error);
        check("V_L(5tau) ~ 0", std::fabs(tr.traces["l"].back()) < 0.1, num(tr.traces["l"].back(),4));
        double iTau = tr.elemTraces["L1"][static_cast<size_t>(std::llround(0.001/tr.dt))];
        check("I_L(tau) ~ 0.0632 A", approx(iTau, 0.1*(1-std::exp(-1.0)), 0.005), num(iTau,4));
    }
    std::printf("== Generador con impedancia de salida 50 Ohm ==\n");
    {
        const double inf = 1e18;
        auto mk = [&](double RL) {
            std::vector<Element> els = { V("G1","gi","0",10), R("Rg","gi","out",50) };
            if (RL < inf/2) els.push_back(R("RL","out","0",RL));
            return els;
        };
        check("en vacio: 10 V", approx(solveDC(mk(inf)).V("out"), 10, 1e-9));
        check("con RL=50: 5 V", approx(solveDC(mk(50)).V("out"), 5, 1e-9), num(solveDC(mk(50)).V("out"),4));
        check("con RL=1M: ~10 V", approx(solveDC(mk(1e6)).V("out"), 10, 1e-3));
    }
    std::printf("== Multimetro: carga 10 MOhm y burden ==\n");
    {
        std::vector<Element> els = { V("V1","in","0",10), R("R1","in","mid",1e6), R("R2","mid","0",1e6), R("DMM","mid","0",10e6) };
        check("DMM 10M: Vmid = 4.761905", approx(solveDC(els).V("mid"), 100.0/21, 1e-5), num(solveDC(els).V("mid")));
        std::vector<Element> els2 = { V("V1","in","0",10), R("RL","in","x",99), R("BURDEN","x","0",1) };
        check("burden 1 Ohm: I = 0.1 A", approx(solveDC(els2).currents["BURDEN"], 0.1, 1e-9));
    }
    std::printf("== Rectificador media onda ==\n");
    {
        Element g; g.id="G1"; g.kind=Element::Kind::VSource; g.a="in"; g.b="0";
        g.source.type=SourceDesc::Type::Sine; g.source.vpp=10; g.source.freq=1000; g.source.offset=0;
        Element d; d.id="D1"; d.kind=Element::Kind::Diode; d.a="in"; d.b="out";
        auto tr = solveTransient({g, d, R("RL","out","0",1000)}, 0.002, 400, {"out"});
        double mx = -1e300, mn = 1e300;
        for (double v : tr.traces["out"]) { mx = std::max(mx, v); mn = std::min(mn, v); }
        check("semionda: max ~4.35 V", mx > 4.0 && mx < 4.7, num(mx,3));
        check("semionda: min ~0 V", mn > -0.05 && mn < 0.05, num(mn,4));
    }
    std::printf("== Analisis de traza ==\n");
    {
        std::vector<double> y; const double dt = 1e-5;
        for (int i = 0; i < 2000; ++i) y.push_back(3 + 2*std::sin(2*M_PI*1000*i*dt));
        TraceStats a = analyzeTrace(y, dt);
        check("mean = offset 3", approx(a.mean, 3, 1e-6), num(a.mean,4));
        check("Vpp = 4", approx(a.vpp, 4, 0.01), num(a.vpp,3));
        check("RMS = sqrt(9+2)", approx(a.rms, std::sqrt(11.0), 0.01), num(a.rms,3));
        check("frecuencia ~1000 Hz", approx(a.freq, 1000, 5), num(a.freq,1));
    }
    std::printf("== Cadena instrumental GDS-1202B (AC/GND/ADC 8-bit/FFT) ==\n");
    {
        std::vector<double> raw; const double dt = 2e-6;
        for (int i = 0; i < 512; ++i) raw.push_back(2.5 + 1.0 * std::sin(2 * M_PI * 1000.0 * i * dt));
        ScopeAcqConfig dcCfg; dcCfg.voltsPerDiv = 1.0; dcCfg.coupling = ScopeCoupling::DC;
        auto dcAcq = acquireScopeChannel(raw, dt, dcCfg);
        check("DC coupling conserva offset ~2.5 V", approx(dcAcq.stats.mean, 2.5, 0.05), num(dcAcq.stats.mean, 3));
        ScopeAcqConfig acCfg; acCfg.voltsPerDiv = 1.0; acCfg.coupling = ScopeCoupling::AC;
        auto acAcq = acquireScopeChannel(raw, dt, acCfg);
        check("AC coupling remueve DC (~0 V)", approx(acAcq.stats.mean, 0.0, 0.05), num(acAcq.stats.mean, 4));
        check("AC coupling conserva Vpp ~2.0 V", approx(acAcq.stats.vpp, 2.0, 0.08), num(acAcq.stats.vpp, 3));
        ScopeAcqConfig gndCfg; gndCfg.voltsPerDiv = 1.0; gndCfg.coupling = ScopeCoupling::GND;
        auto gndAcq = acquireScopeChannel(raw, dt, gndCfg);
        check("GND coupling = 0 V", approx(gndAcq.stats.vpp, 0.0, 1e-9));
        auto fft = computeFFT(raw, dt);
        check("FFT pico ~976-1000 Hz", approx(fft.peakFreq, 1000.0, 100.0), num(fft.peakFreq, 1));
    }
    std::printf("== Metrologia GDM-8341 (50000 cuentas y shunt por rango) ==\n");
    {
        auto d1 = measureDmm(10.0 / 3.0, DmmMode::DCV);
        check("DCV 5V formatea 3.3333", d1.formatted == "3.3333" && d1.unit == "V", d1.formatted + " " + d1.unit);
        check("DCV 5V Rin = 10 MOhm", approx(d1.inputOhms, 10e6, 1.0));
        auto d2 = measureDmm(0.0047440, DmmMode::DCI);
        check("DCI 5mA shunt = 100 Ohm", approx(d2.shuntOhms, 100.0, 1e-6) && d2.formatted == "4.7440", d2.formatted);
        auto d3 = measureDmm(0.012492, DmmMode::DCI);
        check("DCI 50mA shunt = 1 Ohm", approx(d3.shuntOhms, 1.0, 1e-6), num(d3.shuntOhms, 2));
        auto dOv = measureDmm(1500.0, DmmMode::DCV);
        check("DCV >1000V -> OL", dOv.overload && dOv.formatted == "OL");
        auto th = computeThermal(10.0, 0.1, 0.25);
        check("Termico: 1W > 0.25W dañado", th.damaged && th.hot && th.tempC > 150.0, num(th.tempC, 1));
    }
    std::printf("\nRESULTADO: %d ok, %d fallos\n", pass, fail);
    return fail ? 1 : 0;
}
