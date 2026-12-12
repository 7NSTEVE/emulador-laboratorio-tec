// Pruebas del motor eléctrico (C++). Ejecutar: engine_tests.exe
// Las mismas expectativas se verificaron en el prototipo JS (ver prototipo-web/).
#include "../src/engine.h"
#include "../src/lab_circuit.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <string_view>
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

int main(int argc, char** argv) {
    if (argc != 1 && (argc != 3 || std::string_view(argv[1]) != "--rc-step-csv" || !*argv[2])) {
        std::fprintf(stderr, "usage: engine_tests [--rc-step-csv path.csv]\n");
        return 2;
    }
    std::printf("CXX_MODE __cplusplus=%ld __cpp_lib_expected=%ld", long(__cplusplus), long(__cpp_lib_expected));
#ifdef _MSVC_LANG
    std::printf(" _MSVC_LANG=%ld _MSC_VER=%d", long(_MSVC_LANG), int(_MSC_VER));
#endif
    std::printf("\n");
    {
        const auto malformed = parseBenchStateJson("{");
        LabBenchState running = makePresetBench(10);
        running.dmm.fuseOpen = true;
        const auto saved = benchStateToJson(running);
        std::string err;
        check("JSON invalid: typed and legacy API; preserve running bench", !malformed &&
              !loadBenchStateFromJson("{", running, err) && err == malformed.error() &&
              err == "JSON invalido" && saved == benchStateToJson(running));
        const auto next = parseBenchStateJson(saved);
        LabBenchState compat;
        check("JSON typed result and compatibility agree", next && next->presetId == 10 &&
              next->dmm.fuseOpen && loadBenchStateFromJson(saved, compat, err) &&
              benchStateToJson(*next) == benchStateToJson(compat));
    }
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
    // Ideal step before the instrument chain. Check every timestamp, including
    // t=0: this solver stamps one backward-Euler interval at the first sample.
    {
        Element step = V("V1","in","0",5);
        step.source.type=SourceDesc::Type::Step;
        step.source.v0=0; step.source.v1=5; step.source.t0=0;
        Element cap; cap.id="C1"; cap.kind=Element::Kind::Capacitor;
        cap.a="c"; cap.b="0"; cap.C=100e-6;
        constexpr int steps=1000;
        constexpr double end=0.5, tau=0.1;
        const auto tr = solveTransient({step, R("R1","in","c",1000), cap}, end, steps, {"c"});
        const auto it=tr.traces.find("c");
        const std::vector<double> empty;
        const auto& y=(it!=tr.traces.end()) ? it->second : empty;
        bool shape=tr.ok && y.size()==steps+1 && approx(tr.dt, end/steps, 1.e-15);
        double peak=0, worstAt=0;
        for (size_t i=0;i<y.size();++i) {
            const double t=i*tr.dt;
            const double ref=-5*std::expm1(-t/tau);
            const double err=std::abs(y[i]-ref);
            if (err>peak) {peak=err;worstAt=t;}
            shape=shape && std::isfinite(y[i]) && y[i]>=0. && y[i]<=5. &&
                  (i==0 || y[i]>=y[i-1]);
        }
        if (argc == 3 && shape) {
            // Native time grid, including the existing first-sample offset.
            // Export actual solutions rather than interpolating a display trace.
            std::ofstream csv(argv[2]);
            csv << "t_s,vc_v,analytic_v\n" << std::setprecision(std::numeric_limits<double>::max_digits10);
            for (size_t i = 0; i < y.size(); ++i) {
                const double t = i * tr.dt;
                csv << t << ',' << y[i] << ',' << -5 * std::expm1(-t/tau) << '\n';
            }
            csv.close();
            if (!csv) {
                std::fprintf(stderr, "failed to write RC step CSV\n");
                return 2;
            }
        }
        check("RC step 5V 1k 100uF: 1001 samples, monotone and bounded",shape,tr.error);
        check("RC step max absolute error <= 0.050 V",shape && peak<=.05,
              "peak_V="+num(peak,9)+" at_s="+num(worstAt,6));
        check("RC step tau and 5*tau",shape && approx(y[200],-5*std::expm1(-1.),.05)
              && approx(y[1000],-5*std::expm1(-5.),.05),
              shape ? "Vc0="+num(y[0],9)+" Vc_tau="+num(y[200],9)+" Vc_5tau="+num(y[1000],9)
                    : "invalid record: samples="+std::to_string(y.size()));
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
        check("R8 ACV 750 V span and 765.0 ceiling",
            measureDmm(765.,DmmMode::ACV).fullScale == 750. && measureDmm(765.1,DmmMode::ACV).overload);
        check("R8 DCV 5.1000 and 1020 V ceilings",
            !measureDmm(5.10,DmmMode::DCV,5.).overload && measureDmm(5.101,DmmMode::DCV,5.).overload &&
            !measureDmm(1020.,DmmMode::DCV).overload && measureDmm(1021.,DmmMode::DCV).overload);
        check("R8 CAP auto nF and uF and overload",
            measureDmm(10e-9,DmmMode::CAP).formatted=="10.00" && measureDmm(33e-6,DmmMode::CAP).unit=="uF" &&
            measureDmm(52e-6,DmmMode::CAP).overload && measureDmm(10e-9,DmmMode::CAP,5e-9).overload);
        check("R8 FREQ 10 Hz to 1 MHz only",
            measureDmm(9.,DmmMode::FREQ).formatted=="----" && measureDmm(1e6,DmmMode::FREQ).value==1e6 &&
            measureDmm(1e6+1,DmmMode::FREQ).formatted=="----" && measureDmm(10.,DmmMode::FREQ).value==10.);
        const auto below = measureDmm(9.,DmmMode::CONT);
        const auto above = measureDmm(11.,DmmMode::CONT);
        check("GDM CONT fixed 5000 ohm and 10 ohm default",
            below.fullScale==5000. && below.formatted=="9.0" && below.continuityBeep &&
            !above.continuityBeep && measureDmm(5101.,DmmMode::CONT).overload);
        LabBenchState meter; meter.gen.on=false; meter.psu.on=false;
        meter.wires={{"ref","GEN_GND","H:1:2"}};
        meter.dmm.probeR="H:1:1"; meter.dmm.probeB="H:1:2"; meter.dmm.mode="CONT";
        meter.comps={{"Rx","R","H:1:1","H:1:2",9.,0.,9.}};
        const auto cont=solveBench(meter);
        check("GDM 9 ohm test sees 7.47 mV and PASS",cont.dmmConnected && cont.dmmMain.continuityBeep &&
            approx(cont.dmmRawV,.00747,1e-6) && approx(cont.dmmMain.value,9.,.01),num(cont.dmmRawV));
        meter.dmm.mode="DIODE"; meter.comps[0].actual=1000.;
        const auto diode=solveBench(meter);
        check("GDM diode source 0.83 mA into test resistor",approx(diode.dmmMain.value,.83,.0001),num(diode.dmmMain.value));
        meter.dmm.mode="ACV"; meter.gen.on=true; meter.gen.vpp=4.; meter.gen.freq=10000.;
        meter.scope.sdiv=.00005;
        meter.comps={{"Rx","R","GEN_OUT","H:1:1",1.e6,0.,1.e6}};
        const auto ac=solveBench(meter);
        const double rs=1.e6+50.;
        const double prediction=(4./std::sqrt(8.))/std::hypot(1.+rs/1.e6,2.*M_PI*1.e4*rs*100.e-12);
        check("GDM ACV MNA 1M parallel 100pF, 10 kHz with 1M source",
            ac.dmmMain.inputOhms==1.e6 && approx(ac.dmmMain.value,prediction,.012),num(ac.dmmMain.value)+" vs "+num(prediction));
        meter.dmm.secondary="FREQ";
        check("GDM second counter does not load ACV twice",solveBench(meter).dmmMain.value==ac.dmmMain.value);
        auto th = computeThermal(10.0, 0.1, 0.25);
        check("Termico: 1W > 0.25W dañado", th.damaged && th.hot && th.tempC > 150.0, num(th.tempC, 1));
    }
    std::printf("== GPE-2323 dual canal / serie / paralelo / CC (H05) ==\n");
    {
        // Independiente: CH1=10V, CH2=5V sobre cargas separadas
        Element v1 = V("CH1", "p1", "0", 10.0); v1.ilimit = 0.5;
        Element v2 = V("CH2", "p2", "0", 5.0);  v2.ilimit = 0.5;
        Solution sInd = solveDC({v1, R("R1", "p1", "0", 100.0), v2, R("R2", "p2", "0", 100.0)});
        check("GPE indep: CH1=10V y CH2=5V", approx(sInd.V("p1"), 10.0, 1e-6) && approx(sInd.V("p2"), 5.0, 1e-6));
        // Serie: CH1- unido a CH2+ -> V(CH1+) - V(CH2-) = 20 V
        Element vs1 = V("CH1", "c1p", "c1n", 10.0); vs1.ilimit = 0.5;
        Element vs2 = V("CH2", "c2p", "0", 10.0);   vs2.ilimit = 0.5;
        Solution sSer = solveDC({vs1, vs2, R("REL", "c1n", "c2p", 1e-3), R("RL", "c1p", "0", 1000.0)});
        check("GPE serie: 10V+10V = 20 V", approx(sSer.V("c1p"), 20.0, 1e-3), num(sSer.V("c1p"), 4));
        // Paralelo: dos canales 10V/0.5A en paralelo alimentan RL=12 Ohm (~0.833A < 1.0A -> CV!)
        Element vp1 = V("CH1", "pi1", "0", 10.0); vp1.ilimit = 0.5;
        Element vp2 = V("CH2", "pi2", "0", 10.0); vp2.ilimit = 0.5;
        Solution sParCV = solveDC({vp1, R("Rs1", "pi1", "out", 0.05), vp2, R("Rs2", "pi2", "out", 0.05), R("RL", "out", "0", 12.0)});
        check("GPE paralelo CV (0.83A < 1A): sin limitar y ~10 V", sParCV.limited.empty() && sParCV.V("out") > 9.9, num(sParCV.V("out"), 4));
        Solution sParCC = solveDC({vp1, R("Rs1", "pi1", "out", 0.05), vp2, R("Rs2", "pi2", "out", 0.05), R("RL", "out", "0", 5.0)});
        check("GPE paralelo CC (RL=5 Ohm): ambos limitan ~5 V", sParCC.limited.size() == 2 && approx(sParCC.V("out"), 5.0, 0.05), num(sParCC.V("out"), 4));
    }
    std::printf("== GDS-1202B disparo, Nyquist, invert y carga capacitiva (H07) ==\n");
    {
        std::vector<double> raw; const double dt = 2e-6;
        for (int i = 0; i < 512; ++i) raw.push_back(2.0 * std::sin(2 * M_PI * 1000.0 * i * dt));
        ScopeAcqConfig trigOk; trigOk.voltsPerDiv = 1.0; trigOk.trigLevel = 1.0; trigOk.trigSlope = TrigSlope::Rising;
        trigOk.expectedSignalMaxFreqHz = 1000.0;
        auto rOk = acquireScopeChannel(raw, dt, trigOk);
        check("Trigger real detecta cruce +1V", rOk.triggered && rOk.trigIndex > 0 && approx(rOk.sampleRateHz, 5e5, 1.0));
        check("Sin aliasing a 1kHz vs 250kHz Nyquist", !rOk.aliased);
        ScopeAcqConfig trigHi = trigOk; trigHi.trigLevel = 5.0;
        auto rNo = acquireScopeChannel(raw, dt, trigHi);
        check("Trigger > pico no dispara", !rNo.triggered);
        ScopeAcqConfig ali = trigOk; ali.expectedSignalMaxFreqHz = 300e3; // > 250 kHz Nyquist
        auto rAli = acquireScopeChannel(raw, dt, ali);
        check("Detecta aliasing >= Nyquist", rAli.aliased);
        ScopeAcqConfig inv = trigOk; inv.invert = true;
        auto rInv = acquireScopeChannel(raw, dt, inv);
        check("Invert invierte fase de muestras", approx(rInv.samples[125], -rOk.samples[125], 0.05));
    }
    std::printf("== Protoboard split-rail, hPosDiv y highResAcq ==\n");
    {
        check("Segunda tira aislada de la primera",
              rawNetOfEndpoint("H:14:6") != rawNetOfEndpoint("H:4:6") &&
              rawNetOfEndpoint("H:14:6") != rawNetOfEndpoint("H:9:6"));
        check("Segunda tira: clips de cinco, con ranura central aislada",
              rawNetOfEndpoint("H:10:6") == rawNetOfEndpoint("H:14:6") &&
              rawNetOfEndpoint("H:14:6") != rawNetOfEndpoint("H:15:6") &&
              rawNetOfEndpoint("H:15:6") == rawNetOfEndpoint("H:19:6"));
        check("Riel 8 independiente de riel 4",
              rawNetOfEndpoint("RAIL:7:11") != rawNetOfEndpoint("RAIL:3:11"));
        check("Etiquetas de orificios distinguen las dos tiras",
              endpointLabel("H:14:6") == "II:e7" && endpointLabel("H:4:6") == "e7");
        check("Riel dividido por bloque /21: RAIL:0:1 != RAIL:0:25",
              rawNetOfEndpoint("RAIL:0:1") != rawNetOfEndpoint("RAIL:0:25"),
              rawNetOfEndpoint("RAIL:0:1") + " vs " + rawNetOfEndpoint("RAIL:0:25"));
        check("Mismo bloque de riel comparte nodo: RAIL:0:1 == RAIL:0:10",
              rawNetOfEndpoint("RAIL:0:1") == rawNetOfEndpoint("RAIL:0:10"));
        check("Columna vertical comparte nodo: H:1:6 == H:4:6",
              rawNetOfEndpoint("H:1:6") == rawNetOfEndpoint("H:4:6"));
        check("Tira vertical distinta: H:4:6 != H:5:6",
              rawNetOfEndpoint("H:4:6") != rawNetOfEndpoint("H:5:6"));

        LabBenchState st0 = makePresetBench(1);
        st0.scope.hPosDiv = 0.0;
        LabBenchState stShift = st0;
        stShift.scope.hPosDiv = 1.5;
        auto out0 = solveBench(st0);
        auto outShift = solveBench(stShift);
        bool shiftedDiffers = (out0.ch1Acq.samples.size() == outShift.ch1Acq.samples.size() &&
                               !out0.ch1Acq.samples.empty() &&
                               std::fabs(out0.ch1Acq.samples[10] - outShift.ch1Acq.samples[10]) > 0.02);
        check("hPosDiv=1.5 desplaza muestras del osciloscopio en tiempo",
              shiftedDiffers,
              num(out0.ch1Acq.samples.empty() ? 0.0 : out0.ch1Acq.samples[10], 4) + " vs " +
              num(outShift.ch1Acq.samples.empty() ? 0.0 : outShift.ch1Acq.samples[10], 4));

        LabBenchState stHiRes = makePresetBench(3);
        stHiRes.scope.highResAcq = true;
        auto outHi = solveBench(stHiRes);
        check("highResAcq adquiere sin degradar frecuencia fundamental (100 Hz)",
              approx(outHi.ch1Acq.stats.freq, 100.0, 10.0), num(outHi.ch1Acq.stats.freq, 1));

        LabBenchState stNoiseLo = makePresetBench(0);
        stNoiseLo.scope.probe1 = "1x";
        stNoiseLo.scope.vdiv1 = 1.0; // 3.33V dentro de +-4.2V (sin recorte) -> ruido ADC visible
        stNoiseLo.scope.highResAcq = false;
        LabBenchState stNoiseHi = stNoiseLo;
        stNoiseHi.scope.highResAcq = true;
        auto outNLo = solveBench(stNoiseLo);
        auto outNHi = solveBench(stNoiseHi);
        check("CC con ruido no inventa frecuencia o periodo",
              outNLo.ch1Acq.stats.freq == 0 && outNLo.ch1Acq.stats.period == 0 &&
              outNHi.ch1Acq.stats.freq == 0 && outNHi.ch1Acq.stats.period == 0 &&
              outNLo.ch1Acq.stats.vpp > 0, num(outNLo.ch1Acq.stats.freq, 1));
        std::vector<double> tone(1000);
        for (int i = 0; i < 1000; ++i) tone[i] = 2.0 * std::sin(2 * M_PI * 1000 * i * 1e-5);
        ScopeAcqConfig cfgTone; cfgTone.noiseSigmaDiv = .012; cfgTone.voltsPerDiv = 1;
        auto measured = acquireScopeChannel(tone, 1e-5, cfgTone);
        check("Seno de 1 kHz por encima del ruido conserva frecuencia",
              approx(measured.stats.freq, 1000, 10), num(measured.stats.freq, 2));
        check("highResAcq reduce ruido Vpp en DC respecto a Sample",
              outNHi.ch1Acq.stats.vpp < outNLo.ch1Acq.stats.vpp,
              num(outNLo.ch1Acq.stats.vpp, 5) + " -> " + num(outNHi.ch1Acq.stats.vpp, 5));
    }
    {
        auto dual = makePresetBench(5);
        const auto both = solveBench(dual);
        check("HDG two analog outputs / two separate 50-ohm loads", both.ok &&
            approx(both.ch1Acq.stats.vpp, 2., .15) && approx(both.ch2Acq.stats.vpp, 1., .15),
            num(both.ch1Acq.stats.vpp) + " / " + num(both.ch2Acq.stats.vpp));
        check("HDG simultaneous 1000/500 Hz", approx(both.ch1Acq.stats.freq,1000.,20.) &&
            approx(both.ch2Acq.stats.freq,500.,20.),num(both.ch1Acq.stats.freq)+" / "+num(both.ch2Acq.stats.freq));
        dual.gen2.on=false;
        const auto single = solveBench(dual);
        check("OUT2 off preserves CH1", approx(single.ch1Acq.stats.vpp,both.ch1Acq.stats.vpp,.08)
            && single.ch2Acq.stats.vpp < .1, num(single.ch2Acq.stats.vpp));
        dual.gen2.on=true; dual.gen2.load50=true; dual.gen2.vpp *= .5;
        const auto scaled = solveBench(dual);
        check("50-ohm indication does not double electrical output", approx(scaled.ch2Acq.stats.vpp,both.ch2Acq.stats.vpp,.001));
        dual.genPower=false;
        auto off=solveBench(dual);
        check("Generator power off suppresses both signals",off.ch1Acq.stats.vpp<.1 && off.ch2Acq.stats.vpp<.1);
        LabBenchState restored;
        std::string err;
        check("Save and restore second output and power", loadBenchStateFromJson(benchStateToJson(dual),restored,err)
            && restored.presetId==5 && restored.gen2.on && restored.gen2.load50 && restored.gen2.phaseDeg==90 &&
            restored.gen2.freq==500 && !restored.genPower);
        check("Old files default to OUT2 off",loadBenchStateFromJson("{\"preset_id\":0}",restored,err)
            && !restored.gen2.on && restored.genPower);
        auto dc=makePresetBench(0);
        dc.scope.probe1="1x";
        check("No valid trigger from ADC noise on DC", !solveBench(dc).triggerCrossed);
        dual.genPower=true;
        check("Trigger threshold crossed on sine",solveBench(dual).triggerCrossed);
        dual.scope.trigLevel=10.;
        check("Unreachable trigger threshold",!solveBench(dual).triggerCrossed);
    }
    {
        std::printf("== R4: classroom faults, leads, and nonlinear light ==\n");
        auto normal=makePresetBench(6);
        auto good=advanceBench(normal);
        check("Low-current series: 15.1 mA",!normal.dmm.fuseOpen && good.dmmConnected &&
            std::abs(good.dmmMain.value-.01510)<.0001,num(good.dmmMain.value,6));
        auto wrong=makePresetBench(7);
        auto miss=advanceBench(wrong);
        check("Function does not move red probe",miss.jackMismatch && !miss.dmmConnected &&
            !wrong.dmm.lowJack && !miss.dc.currents.count("DMM_BURDEN"));
        wrong.dmm.lowJack=true;
        auto limited=wrong; limited.psu.ilimit=.10;
        auto safe=advanceBench(limited);
        check("Current limited parallel case does not imply blown fuse",!limited.dmm.fuseOpen &&
            safe.shuntRms>.09 && safe.shuntRms<=.101,num(safe.shuntRms,5));
        auto before=solveBench(wrong);
        check("Pure snapshot sees burden before latch",before.shuntRms>.5 &&
            before.psuCC && !wrong.dmm.fuseOpen,num(before.shuntRms,6));
        auto after=advanceBench(wrong);
        check("Open fuse removes only shunt and re-solves",wrong.dmm.fuseOpen && !after.dmmConnected &&
            !after.dc.currents.count("DMM_BURDEN") && after.psuVout>4.95 &&
            after.dc.currents.at("RL")>.0049,num(after.psuVout,6));
        std::string err; LabBenchState saved;
        bool cycle=loadBenchStateFromJson(benchStateToJson(wrong),saved,err);
        check("Fuse stays open through state save/load",cycle && saved.dmm.lowJack && saved.dmm.fuseOpen &&
            !advanceBench(saved).dc.currents.count("DMM_BURDEN"));
        saved.dmm.lowJack=false; saved.dmm.mode="DCV";
        auto volt=advanceBench(saved);
        check("Open low fuse does not disable V input",saved.dmm.fuseOpen && volt.dmmMain.value>4.95);
        check("No replacement while probes attached",!replaceVirtualFuse(saved));
        saved.dmm.probeR.clear();saved.dmm.probeB.clear();
        check("Explicit replacement with leads removed",replaceVirtualFuse(saved) && !saved.dmm.fuseOpen);
        auto reversed=makePresetBench(7); reversed.dmm.mode="DCV";reversed.dmm.lowJack=true;
        advanceBench(reversed);
        check("Wrong function does not hide shunt loading",reversed.dmm.fuseOpen);

        auto polar=makePresetBench(8);
        auto lamp=advanceBench(polar);
        check("Forward LED conducts and emits",lamp.dc.converged && lamp.compDiags[1].ledLight>.8 &&
            std::abs(lamp.compDiags[1].currentA-.0092)<.0002,num(lamp.compDiags[1].currentA,6));
        auto backward=polar;
        std::swap(backward.comps[1].a,backward.comps[1].b);
        check("Reverse LED dark",advanceBench(backward).compDiags[1].ledLight==0.);
        auto excess=polar;excess.comps[2].ratingV=3.;
        advanceBench(excess);
        check("Separate educational overvoltage latch",excess.comps[2].failure=="overvoltage");
        auto& cp=polar.comps[2];std::swap(cp.a,cp.b);
        auto vent=advanceBench(polar);
        check("CP polarity isolated open fault, LED stays on",cp.failure=="reverse" &&
            vent.compDiags[2].openBranch && vent.compDiags[1].ledLight>.8);
        std::swap(cp.a,cp.b);
        check("Correct orientation cannot revive component",advanceBench(polar).compDiags[2].openBranch &&
            !replaceVirtualCap(polar,"CP1"));
        check("CP fault survives JSON",loadBenchStateFromJson(benchStateToJson(polar),saved,err) &&
            saved.comps[2].failure=="reverse");
        polar.psu.on=false;
        bool replaced=replaceVirtualCap(polar,"CP1"); polar.psu.on=true;
        check("CP explicit replacement and recovery",replaced && !advanceBench(polar).compDiags[2].openBranch);
        auto rgb=makePresetBench(9);auto white=advanceBench(rgb);
        rgb.comps[1].lifted="b";auto magenta=advanceBench(rgb);
        check("RGB channels electrically independent",white.compDiags[4].ledLight>.7 &&
            magenta.compDiags[4].ledLight<.001 && magenta.compDiags[3].ledLight>.85 &&
            magenta.compDiags[5].ledLight>.5);
        auto board=makePresetBench(0);board.dmm.probeR.clear();board.dmm.probeB.clear();
        const double mid=advanceBench(board).nodeMidVoltage;
        auto& pin=board.comps[1];pin.b="H:3:11";
        auto same=advanceBench(board);
        check("Pin same strip unchanged",std::abs(same.nodeMidVoltage-mid)<.001,num(same.nodeMidVoltage,6));
        pin.b="H:3:1"; auto different=advanceBench(board);
        check("Wrong node changes mid, no global failure",different.nodeMidVoltage>9.9 && !different.compDiags[1].openBranch,num(different.nodeMidVoltage,6));
        pin.b="H:3:11";pin.lifted="b";auto loose=advanceBench(board);
        check("Floating leg electrically absent, connected sibling remains",loose.compDiags[1].openBranch &&
            !loose.dc.currents.count("R2") && loose.dc.currents.count("R1") && loose.nodeMidVoltage>9.9,num(loose.nodeMidVoltage,6));
        check("Floating leg persists in JSON",loadBenchStateFromJson(benchStateToJson(board),saved,err) && saved.comps[1].lifted=="b");
        pin.lifted.clear();
        check("Pin reinserted restores circuit",std::abs(advanceBench(board).nodeMidVoltage-mid)<.001);
        auto clips=board; clips.scope.probe1="1x";clips.scope.ch2On=true;clips.scope.probe2="1x";
        clips.scope.tip2="H:3:1";clips.scope.gnd2="H:3:11";
        check("Grounds on same strip need no link",!advanceBench(clips).sharedGround);
        clips.scope.gnd2="H:3:6";auto tied=advanceBench(clips);
        check("Common clips change topology, not a static warning",tied.sharedGround &&
            tied.dc.currents.count("SCOPE_GROUND_LINK") && tied.nodeMidVoltage<.001,num(tied.nodeMidVoltage,8));
    }
    {
        auto rc=makePresetBench(10);
        auto y=advanceBench(rc);
        check("RC both clips at reference; clean trigger",y.ok && y.tr.ok && !y.sharedGround &&
            y.ch1Connected && y.ch2Connected && y.triggerCrossed && !y.ch1Acq.clipped && !y.ch2Acq.clipped);
        check("RC acquired CH1 measured frequency",std::abs(y.ch1Acq.stats.freq-1.e4)<120,num(y.ch1Acq.stats.freq,2));
        check("RC loaded CH2 amplitude and phase",y.phaseValid && std::abs(y.phase21Deg+32.2)<.5 &&
            std::abs(y.ch2Acq.stats.vpp-3.33)<.06,num(y.phase21Deg,3));
        auto arithmetic=[](const auto& out,int sign){
            if (out.mathSamples.empty() || out.mathSamples.size()!=out.ch1Acq.samples.size()) return false;
            for(size_t i=0;i<out.mathSamples.size();++i)
                if (std::abs(out.mathSamples[i]-(out.ch1Acq.samples[i]+sign*out.ch2Acq.samples[i]))>1.e-12) return false;
            return true;
        };
        check("MATH ADC pointwise CH1 minus CH2",arithmetic(y,-1) && std::abs(y.mathStats.vpp-2.1)<.07,num(y.mathStats.vpp,3));
        rc.scope.mathMode=2; auto plus=advanceBench(rc);
        check("MATH ADC pointwise sum, same node traces",arithmetic(plus,1) && plus.mathStats.vpp>6.8 &&
            plus.physical2==y.physical2 && plus.physical1==y.physical1);
        rc.scope.invert2=true; auto flipped=advanceBench(rc);
        check("Inversion applied before math",arithmetic(flipped,1) && std::abs(flipped.mathStats.vpp-y.mathStats.vpp)<.08);
        rc.scope.mathA=2;rc.scope.mathB=1;rc.scope.mathY=-2.25;rc.scope.mathVdiv=.5;
        std::string err;LabBenchState copy;
        check("Scope math persists across session file",loadBenchStateFromJson(benchStateToJson(rc),copy,err) &&
            copy.scope.mathMode==2 && copy.scope.mathA==2 && copy.scope.mathB==1 &&
            copy.scope.mathY==-2.25 && copy.scope.mathVdiv==.5 && copy.scope.invert2);
        rc=makePresetBench(10);rc.scope.probe2="10x";rc.scope.screenAttn2=10;
        auto ten=advanceBench(rc);
        check("1x vs 10x changes actual RC loading even with correct screen factors",
            ten.physical2!=y.physical2 && ten.phaseValid && ten.phase21Deg>y.phase21Deg,num(ten.phase21Deg,3));
        rc.scope.screenAttn2=1;auto scale=advanceBench(rc);
        check("Display-only change preserves physical loading",scale.physical2==ten.physical2 &&
              scale.ch2Acq.stats.vpp<.38 && scale.mathStats.vpp>3.);
        rc=makePresetBench(10);rc.scope.ch2On=false;auto hidden=advanceBench(rc);
        check("Hide channel without unloading probe",hidden.physical1==y.physical1 && hidden.mathSamples.empty() && !hidden.phaseValid);
        rc.scope.gnd2="H:1:26";auto common=advanceBench(rc);
        check("Hidden channel ground still bridges nets",common.sharedGround && common.dc.currents.count("SCOPE_GROUND_LINK") &&
            common.ch1Acq.stats.vpp<y.ch1Acq.stats.vpp);
        rc.scope.probe1="off";auto solo=advanceBench(rc);
        check("CH2-only ground still common to generator",solo.sharedGround && solo.dc.currents.count("GEN_SCOPE_RETURN"));
        rc.scope.probe2="off";auto none=advanceBench(rc);
        check("Unplug both removes ground link",!none.sharedGround && !none.dc.currents.count("GEN_SCOPE_RETURN"));
        rc=makePresetBench(10);rc.scope.vdiv2=.1;auto clip=advanceBench(rc);
        check("Do not report phase after clipping",clip.ch2Acq.clipped && !clip.phaseValid);
        rc=makePresetBench(10);rc.gen.on=false;auto muted=advanceBench(rc);
        check("Do not report phase of ADC noise",!muted.phaseValid && muted.ch1Acq.stats.vpp<.07);
        rc=makePresetBench(10);rc.gen.wave="square";auto square=advanceBench(rc);
        check("Do not report sine phase for square",!square.phaseValid);
        auto temp=makePresetBench(11);
        auto ref=advanceBench(temp);
        check("NTC 10k at 25 C; GDM loads divider",ref.compDiags[1].sensorOhms==10000. &&
            std::abs(ref.dmmMain.value-2.49875)<.0001,num(ref.dmmMain.value,4));
        temp.sensorC=0.;auto cold=advanceBench(temp);
        temp.sensorC=50.;auto hot=advanceBench(temp);
        check("NTC resistance falls as imposed temperature rises",cold.compDiags[1].sensorOhms>33000. &&
            hot.compDiags[1].sensorOhms<3600. && cold.dmmMain.value>3.8 && hot.dmmMain.value<1.35,num(hot.dmmMain.value,4));
        check("NTC supply current rises, not just a label",hot.psuIout>2.9*cold.psuIout);
        check("NTC session round trip",loadBenchStateFromJson(benchStateToJson(temp),copy,err) &&
            copy.sensorC==50. && copy.comps[1].kind=="NTC" && advanceBench(copy).dmmMain.value==hot.dmmMain.value);
        temp.comps[1].lifted="b";auto loose=advanceBench(temp);
        check("NTC leg open; GDM draws residual current",loose.compDiags[1].openBranch && !loose.dc.currents.count("RT1") &&
            loose.dmmMain.value>4.99 && loose.dmmMain.value<5.,num(loose.dmmMain.value,4));
        temp.comps[1].lifted.clear();
        check("NTC reinserted restores reading",advanceBench(temp).dmmMain.value==hot.dmmMain.value);
    }
    std::printf("\nRESULTADO: %d ok, %d fallos\n", pass, fail);
    return fail ? 1 : 0;
}
