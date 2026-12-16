// Pruebas del motor eléctrico (C++). Ejecutar: engine_tests.exe
// Las mismas expectativas se verificaron en el prototipo JS (ver prototipo-web/).
#include "../src/engine.h"
#include "../src/lab_circuit.h"
#include "../src/ngspice_backend.h"
#include "../src/electronics/tec_labs_catalog.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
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

// Practice 7 trips the meter; practice 6 uses the same latched input in series.
// Check the two single-lead cases independently: "not both" is not "neither".
static void checkGdmFuseRepair(const LabBenchState& tripped) {
    auto series = makePresetBench(6);
    series.dmm.fuseOpen = tripped.dmm.fuseOpen;
    const auto open = advanceBench(series);
    check("GDM 7->6: no shunt or reading before repair", series.dmm.fuseOpen &&
          open.dc.converged && !open.dmmConnected && !open.dc.currents.count("DMM_BURDEN"));
    struct Contacts { bool red, black; const char* label; };
    for (const auto contacts : {Contacts{true,true,"both"}, Contacts{true,false,"red only"},
                                Contacts{false,true,"black only"}, Contacts{false,false,"neither"}}) {
        auto bench = series;
        if (!contacts.red) bench.dmm.probeR.clear();
        if (!contacts.black) bench.dmm.probeB.clear();
        const bool detached = !contacts.red && !contacts.black;
        const auto imported = parseBenchStateJson(benchStateToJson(bench));
        check("GDM guard after save/load", imported && imported->dmm.fuseOpen &&
              imported->dmm.probeR == bench.dmm.probeR && imported->dmm.probeB == bench.dmm.probeB &&
              dmmProbesDetached(*imported) == detached && canReplaceVirtualFuse(*imported) == detached,
              contacts.label);
        if (!imported) continue;
        auto expected = *imported;
        if (detached) expected.dmm.fuseOpen = false;
        const auto expectedState = benchStateToJson(expected);
        for (bool global : {false, true}) {
            auto trial = *imported;
            const int count = global ? repairAllFaults(trial) : int(replaceVirtualFuse(trial));
            const std::string detail = std::string(global ? "all / " : "direct / ") + contacts.label;
            check("GDM repair changes only an eligible fuse", count == int(detached) &&
                  benchStateToJson(trial) == expectedState, detail);
            check("GDM repeated or blocked repair is a no-op", !canReplaceVirtualFuse(trial) &&
                  !replaceVirtualFuse(trial) && repairAllFaults(trial) == 0 &&
                  benchStateToJson(trial) == expectedState, detail);
            if (!detached) continue;
            const auto unplugged = advanceBench(trial);
            check("GDM repair does not reconnect leads", dmmProbesDetached(trial) &&
                  !unplugged.dmmConnected && !unplugged.dc.currents.count("DMM_BURDEN"), detail);
            trial.dmm.probeR = series.dmm.probeR;
            trial.dmm.probeB = series.dmm.probeB;
            const auto restored = advanceBench(trial);
            check("GDM 7->6: shunt and 15.1 mA recovered", !trial.dmm.fuseOpen &&
                  restored.dc.converged && restored.dmmConnected && !restored.dmmMain.overload &&
                  restored.dc.currents.count("DMM_BURDEN") &&
                  approx(restored.dmmMain.value,.0151,.0001),
                  detail + " " + num(restored.dmmMain.value,6) + " A");
        }
    }

    // The breadboard FUSE and the GDM latch are separate faults, even on a bulk repair.
    auto mixed = series;
    mixed.dmm.probeB.clear();
    BenchComp boardFuse;
    boardFuse.id = "F1"; boardFuse.kind = "FUSE"; boardFuse.failure = "fuse_blown";
    boardFuse.a = "H:4:10"; boardFuse.b = "H:4:12";
    mixed.comps.push_back(boardFuse);
    auto direct = mixed;
    direct.dmm.probeR.clear();
    check("GDM direct repair leaves board FUSE blown", replaceVirtualFuse(direct) &&
          !direct.dmm.fuseOpen && direct.comps.back().failure == "fuse_blown");
    check("GDM global repair counts board FUSE but skips attached meter", repairAllFaults(mixed) == 1 &&
          mixed.comps.back().failure.empty() && mixed.dmm.fuseOpen && !mixed.dmm.probeR.empty() &&
          repairAllFaults(mixed) == 0);
}

// Independent second ammeter: two physical contacts, one real branch load.
static void checkIndependentDmm2() {
    auto s = makePresetBench(12);
    s.psu.on=s.psu.ch1On=true; s.psu.voltage=4.5; s.psu.ilimit=2.;
    BenchComp load; load.id="R1"; load.kind="R"; load.a="H:0:2"; load.b="H:0:3";
    load.nominal=load.actual=1000.;
    s.comps={load};
    s.wires={{"PWR","PSU_POS","H:0:1",0},{"RET","PSU_NEG","H:1:3",1}};
    s.dmm.probeR="H:2:2"; s.dmm.probeB="H:2:3";
    const auto legacy=benchStateToJson(s);
    const auto fromLegacy=parseBenchStateJson(legacy);
    check("Legacy project gains no auxiliary load or new JSON field",
          fromLegacy && !fromLegacy->dmm2.installed && legacy.find("\"dmm2\"")==std::string::npos);
    s.dmm2={true,false,"H:1:1","H:1:2"};
    const double loaded=1. / (.001 + .0000001); // 1 kΩ in parallel with the primary 10 MΩ input
    const double expected=4.5 / (loaded + 1.05);
    const auto full=solveBench(s);
    check("GDM 2 series burden and GDM 1 input load solved simultaneously",
          full.ok && full.dmmConnected && full.dmm2Connected &&
          full.dc.currents.contains("DMM_AUX_BURDEN") && full.dc.currents.contains("DMM_RIN") &&
          !full.dmm2Main.overload && full.dmm2Main.shuntOhms==1. &&
          approx(full.dmmMain.value,expected*loaded,.0006) &&
          approx(full.dmm2RawA,expected,1.e-8) && approx(full.dmm2Main.value,expected,1.e-6),
          "V1=" + num(full.dmmMain.value,6) + " V; I2=" + num(full.dmm2RawA,10) +
          " A; expected I2=" + num(expected,10) + " A");
    const auto ac=solveBenchAC(s,100.,1000.,3,"H:0:2",false);
    check("GDM 2 shared AC stamp contributes 1 Ω to the input impedance",
          ac.ok && !ac.points.empty() && std::all_of(ac.points.begin(),ac.points.end(),
              [&](const auto& pt){ return std::abs(pt.inputImpedance - (loaded+1.05)) < 1.e-4; }),
          ac.points.empty() ? ac.error : "Zin=" + num(ac.points.front().inputImpedance.real(),8) +
          " ohm; expected=" + num(loaded+1.05,8) + " ohm");
    const auto saved=benchStateToJson(s);
    const auto parsed=parseBenchStateJson(saved);
    check("GDM 2 contact/state persistence and fixed instrument mode",
          parsed && benchStateToJson(*parsed)==saved &&
          !parseBenchStateJson(R"({"dmm2":{"installed":1,"fuse_open":false,"probe_r":"","probe_b":""}})") &&
          !parseBenchStateJson(R"({"dmm2":{"installed":false,"fuse_open":false,"probe_r":"H:1:1","probe_b":""}})") &&
          !parseBenchStateJson(R"({"dmm2":{"installed":true,"fuse_open":false,"probe_r":"H:01:2","probe_b":""}})") &&
          !parseBenchStateJson(R"({"dmm2":{"installed":true,"fuse_open":false,"probe_r":"DMM_HI","probe_b":""}})"));
    check("GDM 2 valid connections in deck are a resistor of one ohm in series",
          [&] {
              std::istringstream deck(exportBenchSpiceNetlist(s));
              std::string line, auxHi, auxCom, supplyOut, loadIn, loadOut;
              int shunts=0;
              while (std::getline(deck,line)) {
                  std::istringstream row(line);
                  std::string id, a, b;
                  double ohms=0.;
                  if (!(row>>id)) continue;
                  if (id=="r_dmm_aux_burden") {
                      if (!(row>>auxHi>>auxCom>>ohms) || ohms!=1.) return false;
                      ++shunts;
                  } else if (id=="r_psu_ch1_rs") row>>a>>supplyOut;
                  else if (id=="r_r1") row>>loadIn>>loadOut;
              }
              return shunts==1 && auxHi==supplyOut && auxCom==loadIn &&
                     auxHi!=auxCom && loadIn!=loadOut;
          }());
    auto reverse=s;
    std::swap(reverse.dmm2.probeR,reverse.dmm2.probeB);
    const auto backward=solveBench(reverse);
    check("GDM 2 reversed leads flip only its sign", backward.ok && backward.dmm2Connected &&
          approx(backward.dmm2RawA,-expected,1.e-8) && backward.dmmMain.formatted==full.dmmMain.formatted,
          "reversed I2=" + num(backward.dmm2RawA,10) + " A");
    for (const std::string com: {"","H:2:1","H:01:2"}) {
        auto broken=s;
        broken.dmm2.probeB=com;
        const auto unloaded=solveBench(broken);
        check("GDM 2 absent, same node, or noncanonical is invalid, not 0 measured",
              unloaded.ok && !unloaded.dmm2Connected && unloaded.dmm2Main.formatted=="----" &&
              !unloaded.dc.currents.contains("DMM_AUX_BURDEN") &&
              exportBenchSpiceNetlist(broken).find("r_dmm_aux_burden ")==std::string::npos &&
              benchOutputToJson(broken,unloaded).find("\"raw_a\": null")!=std::string::npos, com);
    }
    auto clash=s;
    clash.comps.back().id="dmm-aux-burden";
    check("GDM 2 rejects a component that would alias the SPICE shunt ID",
          dmm2ElementIdReserved(clash.comps.back().id) &&
          !solveBench(clash).dmm2Connected && !parseBenchStateJson(benchStateToJson(clash)));

    if (probeNgspice().available) {
        auto ng=s;
        ng.solverBackend="ngspice";
        const auto observed=solveBench(ng);
        check("GDM 2 ngspice, without fallback, measures the same physical shunt",
              observed.ok && observed.dmm2Connected && !observed.solverCheck.fallbackUsed &&
              approx(observed.dmm2RawA,expected,1.e-7) &&
              approx(observed.dmm2RawA,full.dmm2RawA,1.e-7),
              "backend=" + observed.solverCheck.active + "; I2=" + num(observed.dmm2RawA,10) +
              " A; " + observed.solverCheck.solverError);
    }

    auto trip=s;
    trip.psu.voltage=1.;
    trip.dmm2.probeB="H:4:3"; // across the 1 V supply: ~0.952 A through the 1 Ω shunt
    const auto provisional=solveBench(trip);
    check("GDM 2 overrange is not full-scale clipping and pure solve cannot trip its fuse",
          provisional.ok && provisional.dmm2Connected && provisional.dmm2Main.overload &&
          approx(provisional.dmm2RawA,1./1.05,1.e-7) && !trip.dmm2.fuseOpen);
    const auto tripped=advanceBench(trip);
    check("GDM 2 fuse latches and restamps without touching GDM 1",
          tripped.ok && trip.dmm2.fuseOpen && !trip.dmm.fuseOpen && !tripped.dmm2Connected &&
          tripped.dmm2Main.formatted=="----" && !tripped.dc.currents.contains("DMM_AUX_BURDEN") &&
          !canReplaceDmm2Fuse(trip) && !replaceDmm2Fuse(trip));
    const auto restored=parseBenchStateJson(benchStateToJson(trip));
    check("GDM 2 fuse latch persists in a project when both contacts are installed",
          restored && restored->dmm2.fuseOpen && !restored->dmm.fuseOpen);
    trip.dmm2.probeR.clear();
    check("GDM 2 safety: one connected lead still blocks virtual fuse replacement",
          !canReplaceDmm2Fuse(trip) && !replaceDmm2Fuse(trip));
    trip.dmm2.probeB.clear();
    check("GDM 2 repair requires both leads out and leaves GDM 1 unchanged",
          canReplaceDmm2Fuse(trip) && replaceDmm2Fuse(trip) &&
          !trip.dmm2.fuseOpen && !trip.dmm.fuseOpen &&
          trip.dmm2.probeR.empty() && trip.dmm2.probeB.empty());
}

#if defined(_MSC_VER)
#define LAB_TEST_NOINLINE __declspec(noinline)
#else
#define LAB_TEST_NOINLINE __attribute__((noinline))
#endif

LAB_TEST_NOINLINE static int runEngineTestsPart1(int argc, char** argv) {
    checkIndependentDmm2();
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
        const auto refuses = [&](const std::string& json, const std::string& reason) {
            const auto typed = parseBenchStateJson(json);
            return !typed && typed.error().find(reason) != std::string::npos &&
                !loadBenchStateFromJson(json, running, err) && err == typed.error() &&
                benchStateToJson(running) == saved;
        };
        check("JSON rejects omitted, empty, null and numeric leads without changing the live state",
            refuses(R"({"comps":[{"id":"LED1","kind":"LED","a":"H:4:32"}]})","LED1.b: falta") &&
            refuses(R"({"comps":[{"id":"CP1","kind":"CP","a":null,"b":"0"}]})","CP1.a: terminal nulo") &&
            refuses(R"({"wires":[{"id":"W1","a":"GND","b":0}]})","W1.b: el terminal debe ser texto") &&
            refuses(R"({"wires":[{"id":"W2","a":"","b":"0"}]})","W2.a: terminal vacio") &&
            refuses(R"({"comps":null})","comps:") && refuses(R"({"wires":false})","wires:"));
        int rejected=0, intact=0;
        for (const std::string kind : {"BJT_NPN","BJT_PNP","NMOS","PMOS","JFET","IGBT",
                                      "TRAFO","VCCS","VCVS","CCVS","CCCS"}) {
            const bool four=kind=="TRAFO" || kind=="VCCS" || kind=="VCVS" || kind=="CCVS" || kind=="CCCS";
            const std::string prefix="{\"preset_id\":12,\"comps\":[{\"id\":\"Q\",\"kind\":\""+
                kind+"\",\"a\":\"A\",\"b\":\"B\"";
            const std::string suffix="}]}";
            const std::string c=",\"c\":\"GND\"", d=four ? ",\"d\":\"0\"" : "";
            for (const std::string bad : {"","null","\"\"","0","\"H:0:63\""}) {
                if (refuses(prefix+(bad.empty() ? "" : ",\"c\":"+bad)+d+suffix,"Q.c:")) ++rejected;
                if (four && refuses(prefix+c+(bad.empty() ? "" : ",\"d\":"+bad)+suffix,"Q.d:")) ++rejected;
            }
            const auto good=parseBenchStateJson(prefix+c+d+suffix);
            if (good && good->comps.size()==1 && good->comps.front().c=="GND" &&
                good->comps.front().d==(four ? "0" : "")) ++intact;
        }
        check("JSON: 80 invalid emitter/source/control/secondary contacts roll back",
              rejected==80 && intact==11,std::to_string(rejected)+"/80 "+std::to_string(intact)+"/11");
        int optional=0;
        for (const std::string kind : {"POT","SCR","TRIAC","REGULATOR","SHUNT","OPAMP","NE555","GATE"}) {
            if (parseBenchStateJson("{\"preset_id\":12,\"comps\":[{\"id\":\"U\",\"kind\":\""+
                                   kind+"\",\"a\":\"A\",\"b\":\"B\"}]}")) ++optional;
        }
        check("JSON: optional gate, wiper, sense and model defaults retained", optional==8);
        for (const char* bad : {" ","H:x:1","H:0:01","H:0:2:3","H:20:0","H:19:63","RAIL:8:0"}) {
            auto invalid = running;
            invalid.comps.front().a = bad;
            check("JSON bad contact cannot alias a hole", refuses(benchStateToJson(invalid),
                  invalid.comps.front().id + ".a:"), bad);
        }
        const auto ok = parseBenchStateJson(
            R"({"preset_id":12,"comps":[{"id":"R1","a":"0","b":"GND","lifted":"b"}],"wires":[]})");
        check("JSON keeps named GND, explicit 0, lifted lead and preset-only saves",
              ok && ok->comps.size()==1 && ok->comps.front().a=="0" && ok->comps.front().b=="GND" &&
              ok->comps.front().pinBDisconnected && ok->wires.empty() &&
              parseBenchStateJson(R"({"preset_id":10})").has_value());
    }
    {
        // GEN 1 V, Rs=50, TOP=BOT=100. Choosing a potential reference
        // must never remove the bottom 100 ohms from the series current.
        for (int mode=0;mode<4;++mode) {
            const bool explicitZero=mode!=0, bridge=mode>=2;
            LabBenchState s;
            s.psu.on=false; s.genPower=s.gen.on=true; s.gen2.on=false;
            s.gen.wave="sine"; s.gen.offset=1.; s.gen.vpp=.1; s.gen.load50=false;
            s.scope.probe1=s.scope.probe2="off";
            s.dmm.probeR.clear(); s.dmm.probeB.clear();
            BenchComp top; top.id="TOP"; top.kind="R"; top.a="GEN_OUT";
            top.b=explicitZero ? "0" : "sense"; top.actual=top.nominal=100.;
            auto bot=top; bot.id="BOT"; bot.a=top.b; bot.b="GND";
            s.comps={top,bot}; s.wires={{"RET","GEN_GND","GND"}};
            if (bridge) s.wires.push_back({"J",mode==2 ? "0" : "GND",mode==2 ? "GND" : "0"});
            const auto dc=solveBench(s);
            const auto ac=solveBenchAC(s,100.,1000.,3,"GEN_OUT",false);
            const double z=bridge ? 150. : 250.;
            const double outV=(explicitZero ? 100. : 200.)/z;
            std::istringstream deck(exportBenchSpiceNetlist(s));
            std::string line,high,mid,mid2,low,ret;
            while (std::getline(deck,line)) {
                std::istringstream row(line);
                std::string id,aux;
                if (!(row >> id)) continue;
                if (id=="r_top") row >> high >> mid;
                if (id=="r_bot") row >> mid2 >> low;
                if (id=="v_gen_v") row >> aux >> ret;
            }
            const char* labels[]={
                "DC/AC/SPICE: generator return with no literal zero",
                "DC/AC/SPICE: GND distinct from midpoint 0",
                "DC/AC/SPICE: explicit 0 to GND bridge",
                "DC/AC/SPICE: explicit GND to 0 bridge"};
            check(labels[mode],
                  dc.ok && dc.dc.converged && dc.tr.ok && dc.dc.currents.contains("TOP") &&
                  approx(dc.dc.currents.at("TOP"),1./z,1e-10) &&
                  approx(dc.dc.V("GEN_OUT"),outV,1e-7) &&
                  ac.ok && !ac.points.empty() && std::all_of(ac.points.begin(),ac.points.end(),
                      [&](const auto& pt){return std::abs(pt.gain-outV)<1e-7 && std::abs(pt.inputImpedance-z)<1e-5;}) &&
                  !high.empty() && !mid.empty() && !low.empty() && high!=mid &&
                  mid==mid2 && low==ret && (mid=="0")==explicitZero &&
                  (mid==low)==bridge && (low=="0")==(!explicitZero || bridge),
                  "V="+num(dc.dc.V("GEN_OUT"))+" SPICE="+high+"/"+mid+"/"+low);
        }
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
    {
        // No grounded terminal. A zero-current branch controls only the order
        // of the three unknowns; all six permutations represent the same DUT.
        const char* nodes[]={"red","black","src"};
        int valid=0;
        double worst=0.;
        for (int a=0; a<3; ++a) for (int b=0; b<3; ++b) if (a!=b)
        for (bool rectifier : {false,true}) for (double rs : {10.,22.,47.,100.,1000.})
        for (double supply : {5.1,5.5,6.}) for (bool cc : {false,true}) {
            Element order; order.kind=Element::Kind::ISource; order.id="order";
            order.a=nodes[a]; order.b=nodes[b]; order.I=0.;
            Element d; d.kind=Element::Kind::Diode; d.id="D";
            d.a="red"; d.b="black";
            if (rectifier) { d.n=1.98; d.Is=1.41e-8; }
            auto src=V("V","src","black",supply);
            if (cc) src.ilimit=.00083;
            const auto s=solveDC({order,d,src,R("Rs","src","red",rs)});
            if (!s.ok || !s.converged || !s.currents.contains("V") ||
                !s.currents.contains("D") || !s.currents.contains("Rs")) continue;
            const double vd=s.V("red")-s.V("black");
            const double target=cc ? .00083 : (supply-vd)/rs;
            const double id=d.Is*std::expm1(vd/(d.n*kVt));
            const bool limited=std::find(s.limited.begin(),s.limited.end(),"V")!=s.limited.end();
            const double err=std::max({std::abs(target-id),std::abs(target-s.currents.at("V")),
                                       std::abs(target-s.currents.at("D")),std::abs(target-s.currents.at("Rs"))});
            worst=std::max(worst,err);
            if (cc==limited && vd>0. && vd<1. && err<1e-9 && s.residualNorm<1e-10) ++valid;
        }
        check("MNA floating diode: 360 node-order/CV/CC points obey Shockley and KCL",
              valid==360,std::to_string(valid)+"/360 worst nA="+num(worst*1e9));
        const auto conflict=solveDC({V("A","red","black",1.),V("B","black","red",-2.)});
        const auto nanLoad=solveDC({V("A","red","black",1.),
            R("bad","red","black",std::numeric_limits<double>::quiet_NaN())});
        check("MNA: floating contradictory sources and nonfinite stamp remain invalid",
              !conflict.ok && !conflict.converged && conflict.currents.empty() &&
              !nanLoad.ok && !nanLoad.converged && nanLoad.currents.empty());
    }
    {
        Element leak; leak.id="leak"; leak.kind=Element::Kind::ISource;
        leak.a="0"; leak.b="q"; leak.I=1e-12;
        auto loop=leak; loop.id="loop"; loop.a="q"; loop.I=.2;
        const auto sense=R("sense","q","0",1.e12);
        const auto base=solveDC({leak,sense});
        const auto tied=solveDC({leak,sense,R("W","q","q",.2*.053+.005),loop});
        check("MNA: contracted branches do not perturb picoampere bias",
              base.ok && tied.ok && approx(base.V("q"),.5,1e-12) && base.V("q")==tied.V("q"));
    }
    // Exercise the real saved guide, including both extension jumpers, the
    // display probes, the DMM auto-range restamp and the assessment path.
    // Before suppressing zero-incidence stamps the 1 kOhm and 5 kOhm loads
    // stopped at k=649 and k=863; tapping the same nets directly succeeded.
    for (const std::string id : {"lab10_bridge_rectifier", "lab10_bridge_rectifier_5k"}) {
        const auto guide=lab::electronics::makeTecLabBench(id);
        if (!guide) { check("P10 guide exists",false,id); continue; }
        auto saved=parseBenchStateJson(benchStateToJson(*guide));
        if (!saved) { check("P10 save can be read",false,saved.error()); continue; }
        const auto actual=advanceBench(*saved);
        const auto grade=lab::electronics::evaluateTecLab(id,*saved,actual);
        check("MNA: P10 complete jumper network after reopen",
              saved->wires.size()==4 && actual.ok && actual.dc.ok && actual.dc.converged &&
              actual.tr.ok && actual.tr.final.ok && actual.tr.final.converged && grade.passed,
              id+" "+actual.tr.error+" "+actual.solverCheck.solverError);
    }
    // Floating full-wave bridge: check KCL from the Shockley law and capacitor
    // charge at every sample, not merely the final Newton flag or mean voltage.
    // Independent two-node reference: matched junctions have Vd=(±Vac-Vout)/2.
    // Solve KCL with Iin=Iplus-Iminus, Iout=Iplus+Iminus, the two probe loads
    // and the ESR + dt/C companion. Last 180 points: 7.035162..7.035171 V at
    // 1 kOhm and 7.909827..7.909842 V at 5 kOhm over the three GDM loads.
    for (const double load : {1000., 5000.}) for (const double rin : {10.e6, 11.1e6, 10.1e6}) {
        auto sine = V("V","src","0",0);
        sine.source.type=SourceDesc::Type::Sine; sine.source.freq=60.; sine.source.vpp=20.;
        auto pn=[](const char* id, const char* a, const char* b) {
            Element d; d.id=id; d.kind=Element::Kind::Diode; d.a=a; d.b=b;
            d.Is=1.41e-8; d.n=1.98; return d;
        };
        auto cap=[](const char* id, const char* a, const char* b, double c) {
            Element e; e.id=id; e.kind=Element::Kind::Capacitor; e.a=a; e.b=b; e.C=c; return e;
        };
        const auto tr = solveTransient({sine,R("RS","src","ac",50.),
            pn("D1","ac","p"),pn("D2","0","p"),pn("D3","n","ac"),pn("D4","n","0"),
            R("ESR","p","cf",.15),cap("C","cf","n",.0015),R("RL","p","n",load),
            // The live bench still stamps the physical jumpers after net union.
            R("W1","ac","ac",.2*.053+.005),R("W2","0","0",.2*.053+.005),
            R("W3","p","p",.2*.053+.005),R("W4","n","n",.2*.053+.005),
            R("S1","ac","0",1e7),cap("C1","ac","0",1e-11),
            R("S2","p","n",1e7),cap("C2","p","n",1e-11),R("DMM","p","n",rin)},
            .975,3600,{"ac","p","n","cf"});
        bool valid=tr.ok && tr.final.ok && tr.final.converged && tr.steps==3600;
        double prevC=0., prevOut=0., mean=0.;
        auto current=[](double v) { return 1.41e-8 * std::expm1(v/(1.98*kVt)); };
        for (int i=0; valid && i<=tr.steps; ++i) {
            const double p=tr.traces.at("p").at(i), n=tr.traces.at("n").at(i);
            const double ac=tr.traces.at("ac").at(i), vc=tr.traces.at("cf").at(i)-n;
            const double io=(p-n)*(1./load+1.e-7+1./rin) + 1.e-11*(p-n-prevOut)/tr.dt
                           + .0015*(vc-prevC)/tr.dt;
            valid=approx(current(ac-p)+current(-p),io,1e-9) &&
                  approx(current(n-ac)+current(n),io,1e-9);
            prevC=vc; prevOut=p-n;
            if (i>tr.steps-180) mean+=prevOut/180.;
        }
        check("MNA: floating bridge, every sample satisfies both DC-rail KCLs",
              valid && approx(mean,load==1000. ? 7.03517 : 7.90983,2e-5), num(load)+" ohm, Rin="+num(rin/1.e6)+" Mohm "+tr.error);
    }
    {
        auto pulse = V("P","u","0",0);
        pulse.source.type = SourceDesc::Type::Pulse;
        pulse.source.freq = .8; pulse.source.phaseDeg = 180.;
        pulse.source.vpp = 124.; pulse.source.offset = -62.; pulse.source.duty = .8;
        Element d; d.id="D"; d.kind=Element::Kind::Diode; d.a="u"; d.b="0";
        // The synthetic pulse is 0, 0, -124, 0, 0. A final converged sample
        // must not hide the exhausted middle step, even if CV would switch to CC.
        for (bool cc : {false,true}) {
            if (cc) pulse.ilimit = .001;
            const auto tr = solveTransient({pulse,d,R("R","u","0",1000.)},1.,4,{"u"},{"R"});
            check(cc ? "MNA rejects a failed CV pass before CC" : "MNA rejects a failed middle step",
                  !tr.ok && !tr.final.ok && !tr.final.converged && tr.traces.empty() &&
                  tr.srcTraces.empty() && tr.elemTraces.empty() &&
                  tr.error.find("MNA k=2 pass=0 Newton") == 0, tr.error);
        }
        auto supply = V("P","u","0",6.);
        supply.ilimit=.02;
        const auto tr = solveTransient({supply,R("R","u","0",50.)},.01,4,{"u"},{"P"});
        check("MNA reports actual delivered current for CC traces", tr.ok &&
              approx(tr.srcTraces.at("P")[2],.02,1e-12) && approx(tr.elemTraces.at("P")[2],.02,1e-12));
        const auto dc = solveDC({V("P","u","0",-304.),d});
        check("MNA rejects DC exhaustion without publishing currents",
              !dc.ok && !dc.converged && dc.iterations==150 && dc.currents.empty());
        check("MNA rejects invalid grid, nonfinite source and singular matrix",
              !solveTransient({},1.,-2).ok && !solveTransient({},0.,5).ok &&
              !solveDC({V("P","v","0",std::numeric_limits<double>::infinity())}).ok &&
              !solveTransient({V("A","v","0",1.),V("B","v","0",2.)},.1,5).ok);
    }
    {
        LabBenchState s;
        s.psu.on=false; s.genPower=false;
        s.dmm.lowJack=true; s.dmm.mode="DCI"; s.dmm.hold=true;
        BenchComp d; d.id="D"; d.kind="D"; d.a="H:0:3"; d.b="H:0:4";
        s.comps.push_back(d); s.dmm.probeR=d.a; s.dmm.probeB=d.b;
        s.externalPinVoltages={{d.a,-124.},{d.b,0.}};
        s.externalPinResistances={{d.a,10.},{d.b,10.}};
        const auto snapshot=benchStateToJson(s);
        const auto before=solveBench(s);
        const auto after=advanceBench(s);
        check("MNA failed restamp rolls back fuse/HOLD and hides provisional readings",
              before.ok && before.shuntRms>.5 && !after.ok && !after.tr.ok &&
              after.tr.error.find("MNA k=0 pass=0 Newton")==0 && !after.solverCheck.crosscheckRan &&
              !after.solverCheck.within1Pct && !s.dmm.fuseOpen && s.dmm.hold &&
              benchStateToJson(s)==snapshot && after.compDiags.empty() &&
              benchOutputToJson(s,after).find("\"value\": null")!=std::string::npos, after.tr.error);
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
    return 0;
}

LAB_TEST_NOINLINE static void runEngineTestsPart2() {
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
        auto threshold=meter;
        threshold.comps[0].nominal=threshold.comps[0].actual=10.;
        const auto grounded=solveBench(threshold);
        threshold.wires.clear();
        const auto isolated=solveBench(threshold);
        check("GDM CONT: numerical leakage cannot flip the 10.0 count",
            grounded.ok && isolated.ok && grounded.dmmMain.value==10. && isolated.dmmMain.value==10. &&
            !grounded.dmmMain.continuityBeep && !isolated.dmmMain.continuityBeep &&
            measureDmm(9.94,DmmMode::CONT).continuityBeep &&
            !measureDmm(9.97,DmmMode::CONT).continuityBeep &&
            !measureDmm(10.,DmmMode::CONT).continuityBeep &&
            !measureDmm(10.03,DmmMode::CONT).continuityBeep);
        meter.dmm.mode="DIODE"; meter.comps[0].actual=1000.;
        const auto diode=solveBench(meter);
        check("GDM diode source 0.83 mA into test resistor",approx(diode.dmmMain.value,.83,.0001),num(diode.dmmMain.value));
        // Parse the delivered deck, including source orientation and the ballast.
        // Do not infer a correct exported current from a correct bench reading.
        const auto testDeck = [](const LabBenchState& s, bool limited, double* ballast=nullptr) {
            const auto before=benchStateToJson(s);
            std::istringstream deck(exportBenchSpiceNetlist(s));
            std::string line,sourceNode,returnNode,seriesNode,redNode;
            int supplies=0, resistors=0;
            while (std::getline(deck,line)) {
                std::istringstream row(line);
                std::string id,kind;
                double value=0.;
                if (!(row >> id)) continue;
                if (id=="i_dmm_itest" || id=="v_dmm_itest") {
                    if (!(row >> sourceNode >> returnNode >> kind >> value) || kind!="dc" ||
                        id!=(limited ? "i_dmm_itest" : "v_dmm_itest") ||
                        !approx(value,limited ? -.00083 : 6.,1e-12)) return false;
                    ++supplies;
                } else if (id=="r_dmm_itest_rs") {
                    if (!(row >> seriesNode >> redNode >> value) || !(value>0.) ||
                        !(6.-value*.00083>=5.1)) return false;
                    if (ballast) *ballast=value;
                    ++resistors;
                }
            }
            return supplies==1 && resistors==1 && sourceNode==seriesNode &&
                sourceNode!=returnNode && sourceNode!=redNode && redNode!=returnNode &&
                before==benchStateToJson(s);
        };
        check("GDM DIODE / CONT decks: CC, not a bare voltage source",diode.ok && cont.ok &&
            !diode.psuCC && diode.dc.currents.contains("DMM_ITEST") &&
            approx(diode.dc.currents.at("DMM_ITEST"),.00083,1e-12) && testDeck(meter,true) &&
            [&]{ auto s=meter; s.dmm.mode="CONT"; return testDeck(s,true); }());
        auto junction=meter;
        junction.comps[0].id="D1"; junction.comps[0].kind="D"; junction.comps[0].subtype="1N4004";
        const auto direct=solveBench(junction);
        check("GDM DIODE: forward PN reaches 830 uA",direct.ok && direct.dc.converged &&
            !direct.dmmMain.overload && direct.dc.currents.contains("D1") &&
            approx(direct.dc.currents.at("D1"),.00083,1e-8) && testDeck(junction,true));
        auto floating=junction;
        floating.wires.clear();
        const auto isolatedPn=solveBench(floating);
        check("GDM DIODE: isolated forward PN matches the grounded reference",
            isolatedPn.ok && isolatedPn.dc.ok && isolatedPn.dc.converged && isolatedPn.tr.ok &&
            isolatedPn.tr.final.converged && !isolatedPn.dmmMain.overload &&
            approx(isolatedPn.dmmRawV,direct.dmmRawV,1e-7) &&
            approx(isolatedPn.dmmRawV,.56218757,1e-7) && testDeck(floating,true));
        // Without a datum, the three physical nodes, including the black
        // lead, float together. A temporary ground alias would hide one.
        check("GDM floating PN retains both contacts without an implicit return",
              isolatedPn.dc.nodeV.contains(rawNetOfEndpoint(floating.dmm.probeR)) &&
              isolatedPn.dc.nodeV.contains(rawNetOfEndpoint(floating.dmm.probeB)));
        auto named=threshold;
        named.wires.clear();
        named.comps[0].a=named.dmm.probeR="0";
        named.comps[0].b=named.dmm.probeB="GND";
        named.comps[0].nominal=named.comps[0].actual=1000.;
        const auto separate=solveBench(named);
        check("GDM CONT: black lead named GND is not a bridge to literal 0",
              separate.ok && separate.tr.ok && separate.dc.ok && separate.dmmConnected &&
              approx(separate.dmmRawV,.830,1e-7) && separate.dmmMain.value==1000. &&
              separate.dc.nodeV.contains("GND") && approx(separate.dc.V("GND"),-.830,1e-7) &&
              testDeck(named,true));
        named.wires.push_back({"J","GND","0"});
        const auto shorted=solveBench(named);
        check("GDM CONT: explicit bridge reads a short, not a missing input or 1 kOhm",
              shorted.ok && shorted.dmmConnected && shorted.dmmMain.value==0. &&
              shorted.dmmMain.formatted=="0.0" && shorted.dmmMain.continuityBeep &&
              !shorted.dc.currents.contains("DMM_ITEST"));
        auto same=meter;
        same.dmm.probeR="H:2:1";
        same.dmm.probeB="H:3:1"; // two separate holes on the same clip
        const auto noStamp=[](const auto& q) {
            return q.ok && q.dc.ok && q.dc.converged && q.tr.ok &&
                   !q.dc.currents.contains("DMM_RIN") && !q.dc.currents.contains("DMM_CIN") &&
                   !q.dc.currents.contains("DMM_ITEST") && !q.dc.currents.contains("DMM_BURDEN");
        };
        const auto zero=[](const auto& q, bool beep) {
            return q.dmmConnected && !q.jackMismatch && q.dmmRawV==0. &&
                   q.dmmMain.value==0. && !q.dmmMain.overload && q.dmmMain.continuityBeep==beep &&
                   !q.dmmMain.formatted.empty() && q.dmmMain.formatted!="----";
        };
        for (const auto* mode : {"DCV","ACV","OHM","DIODE","CONT"}) {
            same.dmm.mode=mode;
            auto q=solveBench(same);
            check("GDM same strip: numeric zero without a fictitious stamp",
                  noStamp(q) && zero(q,same.dmm.mode=="CONT"),mode);
        }
        auto rail=same;
        rail.dmm.probeR="RAIL:0:3"; rail.dmm.probeB="RAIL:0:16";
        const auto linked=solveBench(rail);
        check("GDM same rail segment: continuity",noStamp(linked) && zero(linked,true));
        rail.dmm.probeB="RAIL:0:21";
        const auto splitRail=solveBench(rail);
        check("GDM separated rail segments: open circuit, not PASS",
              splitRail.ok && splitRail.dmmConnected && splitRail.dmmMain.overload &&
              !splitRail.dmmMain.continuityBeep);
        for (const auto* endpoint : {"H:8:1","H:12:1"}) {
            auto gap=same;
            gap.dmm.probeB=endpoint;
            const auto q=solveBench(gap);
            check("GDM across gap or second strip: open circuit, not PASS",
                  q.ok && q.dmmConnected && q.dmmMain.overload && !q.dmmMain.continuityBeep,endpoint);
        }
        const auto noInput=[&](const auto& s) {
            const auto q=solveBench(s);
            return noStamp(q) && !q.dmmConnected && !q.dmmMain.continuityBeep &&
                   q.dmmMain.formatted=="----" && !q.dmmMain.overload;
        };
        auto detached=same; detached.dmm.probeR.clear();
        check("GDM missing red probe is not zero",noInput(detached));
        detached=same; detached.dmm.probeB.clear();
        check("GDM missing black probe is not zero",noInput(detached));
        detached.dmm.probeR.clear();
        check("GDM both probes absent is not zero",noInput(detached));
        auto ghost=same; ghost.dmm.probeR="H:x:1";
        check("GDM malformed alias is not continuity",noInput(ghost));
        ghost.dmm.probeR=ghost.dmm.probeB="UNKNOWN";
        check("GDM two unresolved names are not continuity",noInput(ghost));
        auto current=same; current.dmm.lowJack=true;
        check("GDM CONT in mA jack cannot beep",noInput(current) && solveBench(current).jackMismatch);
        for (const auto* mode : {"DCI","ACI"}) {
            current.dmm.mode=mode;
            check("GDM current on the same node is not a series reading",noInput(current),mode);
        }
        std::swap(junction.comps[0].a,junction.comps[0].b);
        const auto checkOpen = [&](const LabBenchState& s, double leakage=0.) {
            const auto open=solveBench(s);
            // 1N4004's reverse saturation current drops Is*Rs across the
            // exported ballast. An open port carries only pS solver leakage.
            double ballast=0.;
            if (!testDeck(s,false,&ballast)) return false;
            return open.ok && open.dc.ok && open.dc.converged && open.tr.ok &&
                open.dmmConnected && open.dmmMain.overload && !open.dmmMain.continuityBeep &&
                approx(open.dmmRawV,6.-ballast*leakage,1e-7) && open.dc.currents.contains("DMM_ITEST") &&
                approx(open.dc.currents.at("DMM_ITEST"),leakage,2e-11);
        };
        check("GDM DIODE: reverse PN reaches compliance and OL, not solver failure",checkOpen(junction,1.41e-8));
        junction.comps.clear();
        check("GDM DIODE: open terminals ~6 V and OL",checkOpen(junction));
        junction.dmm.mode="CONT";
        check("GDM CONT: open terminals ~6 V and OL, no beep",checkOpen(junction));
        {
            struct RangeCase { double fs, r, amps; };
            const RangeCase cases[]={
                {500.,100.,830.e-6},{5.e3,1.e3,830.e-6},{5.e4,1.e4,83.e-6},
                {5.e5,1.e5,8.3e-6},{5.e6,1.e6,830.e-9},
                {5.e7,1.e7,560.e-9},{5.e7,5.e7,560.e-9}};
            auto ohms=meter;
            ohms.dmm.mode="OHM"; ohms.wires={{"ref","GEN_GND",ohms.dmm.probeB}};
            int good=0, decks=0;
            std::string measuredVoltages;
            for (const auto& t:cases) for (bool manual:{false,true}) {
                auto s=ohms;
                s.comps[0].nominal=s.comps[0].actual=t.r;
                s.dmm.manualFullScale=manual ? t.fs : 0.;
                const auto q=advanceBench(s);
                if (!manual) measuredVoltages += " " + num(t.r, 0) + "ohm=" + num(q.dmmRawV, 6) + "V";
                const bool high=t.fs==5.e7;
                const double expected=t.amps*t.r/(1.+(high ? t.r/1.e7 : 0.));
                if (q.ok && q.dc.converged && q.tr.ok && q.dmmConnected &&
                    !q.dmmMain.overload && q.dmmMain.fullScale==t.fs && s.comps.front().failure.empty() &&
                    approx(q.dmmMain.value,t.r,.00075*t.r) && approx(q.dmmRawV,expected,.0005*expected) &&
                    q.dc.currents.contains("DMM_ITEST") && approx(q.dc.currents.at("DMM_ITEST"),t.amps,1e-11)) ++good;
                std::istringstream deck(exportBenchSpiceNetlist(s));
                std::string line,name,n1,n2,kind;
                double x=0.;
                bool stimulus=false,parallel=false;
                while (std::getline(deck,line)) {
                    std::istringstream row(line);
                    if (!(row>>name>>n1>>n2)) continue;
                    if (name=="i_dmm_itest" && row>>kind>>x)
                        stimulus=kind=="dc" && approx(x,-t.amps,1e-12);
                    if (name=="r_dmm_itest_rp" && row>>x) parallel=x==1.e7;
                }
                if (stimulus && parallel==high) ++decks;
            }
            check("GDM OHM: six AUTO/manual ranges, DUT voltage and no false damage",good==14,
                  std::to_string(good)+"/14 AUTO:"+measuredVoltages);
            check("GDM OHM: SPICE exports resolved current and only the 50 MOhm shunt",decks==14,std::to_string(decks));
            auto over=ohms; over.dmm.manualFullScale=500.;
            over.comps[0].nominal=over.comps[0].actual=1.e6;
            const auto limited=advanceBench(over);
            auto empty=ohms; empty.comps.clear();
            const auto open=advanceBench(empty);
            check("GDM OHM: fixed range and AUTO open indicate OL with physical voltage ceilings",
                  limited.ok && limited.dmmMain.overload && approx(limited.dmmRawV,6.,1.e-4) &&
                  over.comps.front().failure.empty() && open.ok && open.dmmMain.overload &&
                  approx(open.dmmRawV,5.5,1.e-4),
                  "fixed="+num(limited.dmmRawV,6)+"V open="+num(open.dmmRawV,6)+"V");
            auto acState=ohms;
            acState.dmm.manualFullScale=5.e7;
            acState.comps[0].nominal=acState.comps[0].actual=1.e7;
            acState.genPower=acState.gen.on=true; acState.gen.offset=0.; acState.gen.vpp=.01;
            acState.wires.push_back({"HI","GEN_OUT",acState.dmm.probeR});
            const auto sweep=solveBenchAC(acState,100.,1000.,3,acState.dmm.probeR,false);
            check("GDM OHM: AC sees both 10 MOhm paths but not the CC ballast",
                  sweep.ok && !sweep.points.empty() &&
                  std::abs(sweep.points.front().inputImpedance-5000050.)<500.,
                  sweep.points.empty() ? "no samples" : num(sweep.points.front().inputImpedance.real(),1)+"ohm");
        }
        auto acMeter=meter;
        acMeter.genPower=true; acMeter.gen.on=true; acMeter.gen.vpp=.01; acMeter.gen.offset=0.;
        acMeter.wires.push_back({"drive","GEN_OUT","H:1:1"});
        const auto small=solveBenchAC(acMeter,100.,1000.,5,"H:1:1",false);
        check("GDM DIODE: CC incremental load is open, not a ballast shunt",
            small.ok && !small.points.empty() &&
            approx(small.points.front().magDb,20.*std::log10(1000./1050.),1e-5));
        auto bad=meter;
        BenchComp broken; broken.kind="D"; broken.id="Dfail"; broken.a="H:0:3"; broken.b="H:0:4";
        bad.comps.push_back(broken);
        bad.externalPinVoltages={{broken.a,-304.},{broken.b,0.}};
        bad.externalPinResistances={{broken.a,10.},{broken.b,10.}};
        const auto failed=solveBench(bad);
        const auto invalidDeck=exportBenchSpiceNetlist(bad);
        check("GDM DIODE: invalid solve must not become OL or an unrestricted voltage deck",
            !failed.ok && !failed.dmmConnected && invalidDeck.find("* ERROR:")!=std::string::npos &&
            invalidDeck.find("v_dmm_itest")==std::string::npos &&
            invalidDeck.find("i_dmm_itest")==std::string::npos);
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
}

LAB_TEST_NOINLINE static void runEngineTestsPart3() {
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

        // A new divider must also accept CH1 and the optional R3 without
        // stacking metal pins. Saved benches may retain their own layout.
        const auto divider = makePresetBench(0);
        bool distinct = divider.comps.size()==2 && divider.wires.size()==2;
        if (distinct) {
            const auto& r1=divider.comps[0];
            const auto& r2=divider.comps[1];
            std::set<std::string> contacts;
            const auto occupy = [&](const std::string& ep, const char* net) {
                return rawNetOfEndpoint(ep)==net && contacts.insert(ep).second;
            };
            distinct = occupy(r1.a,"S1L") && occupy(divider.wires[0].b,"S1L") &&
                occupy(r1.b,"S6L") && occupy(r2.a,"S6L") && occupy(divider.dmm.probeR,"S6L") &&
                occupy(divider.scope.tip1,"S6L") && occupy("H:3:6","S6L") &&
                occupy(r2.b,"S11L") && occupy(divider.wires[1].b,"S11L") &&
                occupy(divider.dmm.probeB,"S11L") && occupy(divider.scope.gnd1,"S11L") &&
                occupy("H:3:11","S11L") && contacts.size()==12;
        }
        check("Preset 0: twelve distinct sockets on the same three nets, including CH1 and R3", distinct);

        // Preset 4: separate sockets, same two five-hole strips and polarity.
        auto load = makePresetBench(4);
        const bool hasLoad = load.comps.size()==1 && load.wires.size()==2;
        check("Preset 4: one load and two supply leads", hasLoad);
        if (hasLoad) {
            auto& rl = load.comps.front();
            std::set<std::string> sockets;
            const auto pairOnStrips = [&](const std::string& plus, const std::string& minus) {
                return rawNetOfEndpoint(plus)=="S1L" && rawNetOfEndpoint(minus)=="S11L" &&
                       sockets.insert(plus).second && sockets.insert(minus).second;
            };
            check("Preset 4: eight distinct sockets with correct polarity",
                  load.wires[0].a=="PSU_POS" && load.wires[1].a=="PSU_NEG" &&
                  pairOnStrips(load.wires[0].b,load.wires[1].b) && pairOnStrips(rl.a,rl.b) &&
                  pairOnStrips(load.dmm.probeR,load.dmm.probeB) &&
                  pairOnStrips(load.scope.tip1,load.scope.gnd1) && sockets.size()==8);
            const auto cc = solveBench(load);
            check("Preset 4: current-limited supply, meter and CH1 agree across RL",
                  cc.ok && cc.psuCC && cc.dmmConnected && cc.ch1Connected &&
                  approx(cc.psuIout,.1,1e-5) && approx(cc.psuVout,1.,1e-3) &&
                  approx(cc.dmmRawV,cc.psuVout,1e-6) && approx(cc.ch1InputDc,cc.psuVout,1e-6));

            // Existing projects retain their explicit positions, even if shared.
            rl.a = load.dmm.probeR = load.scope.tip1 = "H:4:1";
            rl.b = load.dmm.probeB = load.scope.gnd1 = "H:4:11";
            const auto saved = parseBenchStateJson(benchStateToJson(load));
            check("Preset 4: saved contacts are not silently rearranged",
                  saved && saved->comps.size()==1 && saved->comps.front().a==rl.a &&
                  saved->comps.front().b==rl.b && saved->dmm.probeR==rl.a &&
                  saved->dmm.probeB==rl.b && saved->scope.tip1==rl.a && saved->scope.gnd1==rl.b);
        }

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
}

LAB_TEST_NOINLINE static void runEngineTestsPart4() {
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
        checkGdmFuseRepair(wrong);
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
    // =========================================================================
    // Power semiconductors in native MNA: SchottkyDiode, Igbt, Triac
    // =========================================================================
    {
        // 1. Schottky diode lower forward drop (~0.18-0.32 V at ~5 mA) vs standard silicon diode (~0.62-0.75 V)
        std::vector<Element> schEls = {
            V("V1", "vcc", "0", 5.0),
            R("R1", "vcc", "a", 1000.0),
            [](){ Element d; d.id = "Dsch"; d.kind = Element::Kind::SchottkyDiode; d.a = "a"; d.b = "0"; return d; }()
        };
        const auto sSch = solveDC(schEls);
        check("SchottkyDiode low Vf (~0.15-0.30 V) and KCL", sSch.ok && sSch.converged &&
              sSch.V("a") > 0.12 && sSch.V("a") < 0.35 &&
              std::fabs(sSch.currents.at("R1") - sSch.currents.at("Dsch")) < 1e-6,
              num(sSch.V("a"), 4));

        // 2. IGBT blocking (Vge=0V) vs conducting (Vge=12V, Vce_sat ~ 0.8-2.0V, high load current)
        auto runIgbt = [](double vge) {
            Element q; q.id = "Q1"; q.kind = Element::Kind::Igbt;
            q.a = "col"; q.b = "gate"; q.c = "0";
            q.vth = 4.0; q.kp = 1.0; q.vDrop = 1.2; q.lambda = 0.01;
            std::vector<Element> els = {
                V("VCC", "vcc", "0", 24.0),
                V("VG", "gate", "0", vge),
                R("RL", "vcc", "col", 10.0),
                q
            };
            return solveDC(els);
        };
        const auto igOff = runIgbt(0.0);
        const auto igOn = runIgbt(12.0);
        check("IGBT blocks when Vge < Vth (Ic ~ 0, Vc ~ 24V)",
              igOff.ok && igOff.converged && igOff.V("col") > 23.99 && std::fabs(igOff.currents.at("Q1")) < 1e-6,
              num(igOff.V("col"), 4));
        check("IGBT conducts in saturation when Vge=12V (Vce_sat ~ 0.8-2.0V, KCL exact)",
              igOn.ok && igOn.converged && igOn.V("col") > 0.6 && igOn.V("col") < 2.2 &&
              igOn.currents.at("Q1") > 2.0 &&
              std::fabs(igOn.currents.at("RL") - igOn.currents.at("Q1")) < 1e-5,
              num(igOn.V("col"), 4));

        // 3. TRIAC bidirectional Quadrants I (+12V) and III (-12V) latching + OFF without gate
        auto runTriac = [](double vBus, double vGate) {
            Element tr; tr.id = "T1"; tr.kind = Element::Kind::Triac;
            tr.a = "mt2"; tr.b = "0"; tr.c = "gate";
            tr.iGateTrig = 5e-4; tr.iHold = 5e-3;
            std::vector<Element> els = {
                V("VBUS", "vbus", "0", vBus),
                R("RL", "vbus", "mt2", 100.0),
                V("VG", "vgsrc", "0", vGate),
                R("RG", "vgsrc", "gate", 220.0),
                tr
            };
            return solveDC(els);
        };
        const auto trOff = runTriac(12.0, 0.0);
        const auto trQ1 = runTriac(12.0, 5.0);
        const auto trQ3 = runTriac(-12.0, -5.0);
        check("TRIAC blocks without gate trigger", trOff.ok && trOff.V("mt2") > 11.9 && !trOff.scrLatched.at("T1"));
        check("TRIAC Quadrant I (+12V, +5V gate) latches and conducts (~100mA)",
              trQ1.ok && trQ1.scrLatched.at("T1") && trQ1.currents.at("T1") > 0.08 && trQ1.V("mt2") < 2.0,
              num(trQ1.currents.at("T1"), 4));
        check("TRIAC Quadrant III (-12V, -5V gate) latches bidirectionally (~-100mA)",
              trQ3.ok && trQ3.scrLatched.at("T1") && trQ3.currents.at("T1") < -0.08 && trQ3.V("mt2") > -2.0,
              num(trQ3.currents.at("T1"), 4));
    }
    // Real-time opt-in transistor-level IC expansion on main bench (CMOS NOT + BJT OpAmp follower)
    {
        LabBenchState st;
        st.transistorLevelIcs = true;
        st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 5.0;
        st.wires.push_back({"W1", "PSU_POS", "H:4:1", 0});
        st.wires.push_back({"W2", "PSU_NEG", "H:4:2", 1});
        BenchComp g;
        g.id = "U_INV"; g.kind = "GATE"; g.subtype = "NOT";
        g.a = "H:4:1"; g.b = "H:4:1"; g.c = "H:4:3"; g.d = "H:4:1"; g.e = "H:4:2";
        st.comps.push_back(g);
        BenchComp rLoad;
        rLoad.id = "RL"; rLoad.kind = "R"; rLoad.a = "H:4:3"; rLoad.b = "H:4:2"; rLoad.nominal = 10000.0; rLoad.actual = 10000.0;
        st.comps.push_back(rLoad);
        auto outHi = solveBench(st);
        check("Transistor-level CMOS NOT on main bench (Vin=5V -> Vout < 0.2V)",
              outHi.ok && outHi.dc.ok && outHi.dc.V("S3L") < 0.2, num(outHi.dc.V("S3L"), 4));

        st.comps[0].a = "H:4:2"; st.comps[0].b = "H:4:2"; // Vin = 0V
        auto outLo = solveBench(st);
        check("Transistor-level CMOS NOT on main bench (Vin=0V -> Vout > 4.5V)",
              outLo.ok && outLo.dc.ok && outLo.dc.V("S3L") > 4.5, num(outLo.dc.V("S3L"), 4));
    }
    // =========================================================================
    // Floating / weakly-biased DC convergence for Regulator, IGBT, MOSFETs, JFET, Gate
    // =========================================================================
    {
        auto testFloating = [&](const char* label, const std::string& kind, const std::string& sub,
                                double nom, double p2) {
            LabBenchState st;
            st.psu.on = false;
            BenchComp c;
            c.id = "U_FLT"; c.kind = kind; c.subtype = sub;
            c.a = "H:0:10"; c.b = "H:0:11"; c.c = "H:0:12";
            c.nominal = nom; c.actual = nom; c.param2 = p2;
            st.comps.push_back(c);
            const auto out = advanceBench(st);
            bool noConvWarn = true;
            for (const auto& w : out.warnings) {
                if (w.find("Sin convergencia") != std::string::npos) noConvWarn = false;
            }
            check(label, out.ok && out.dc.ok && out.dc.converged && noConvWarn);
        };
        testFloating("Floating REGULATOR (LM7805) converges cleanly in DC", "REGULATOR", "LM7805", 5.0, 1.7);
        testFloating("Floating IGBT converges cleanly in DC", "IGBT", "IRG4BC20U", 1.0, 4.0);
        testFloating("Floating NMOS converges cleanly in DC", "NMOS", "2N7000", 0.1, 2.0);
        testFloating("Floating PMOS converges cleanly in DC", "PMOS", "IRF9540N", 0.1, 2.0);
        testFloating("Floating JFET converges cleanly in DC", "JFET", "2N5457", 1.5e-3, 2.5);
        testFloating("Floating TRIAC converges cleanly in DC", "TRIAC", "BT136", 5e-4, 5e-3);
        testFloating("Floating GATE converges cleanly in DC", "GATE", "NAND", 0.0, 0.0);

        // Weakly-biased LM7805 across dropout/Iq threshold (1.5V..6V via 1kOhm) must converge smoothly
        bool allWeakOk = true;
        for (double vSrc : {1.5, 2.0, 3.0, 5.0, 6.0, 9.0}) {
            Element reg; reg.id = "U7805"; reg.kind = Element::Kind::Regulator;
            reg.a = "vin"; reg.b = "0"; reg.c = "vout"; reg.vReg = 5.0; reg.vDrop = 1.7;
            std::vector<Element> els = {
                V("V1", "src", "0", vSrc),
                R("RS", "src", "vin", 1000.0),
                reg,
                R("RL", "vout", "0", 1000.0)
            };
            const auto sol = solveDC(els);
            if (!sol.ok || !sol.converged) allWeakOk = false;
        }
        check("LM7805 weakly biased (1.5..9V via 1k) converges smoothly without oscillation", allWeakOk);

        // Nominal 12V -> 5.0V regulation with load preserves accurate 5.0V output
        Element regNom; regNom.id = "U7805"; regNom.kind = Element::Kind::Regulator;
        regNom.a = "vin"; regNom.b = "0"; regNom.c = "vout"; regNom.vReg = 5.0; regNom.vDrop = 1.7;
        const auto sReg = solveDC({V("V1", "vin", "0", 12.0), regNom, R("RL", "vout", "0", 100.0)});
        check("LM7805 regulates 12V -> ~5.0V under 100 Ohm load",
              sReg.ok && sReg.converged && std::fabs(sReg.V("vout") - 5.0) < 0.02, num(sReg.V("vout"), 4));

        // Back-fed LM7805 (IN floating, GND=0, OUT=12V) must stay passive & converge cleanly
        {
            LabBenchState stBf;
            stBf.psu.on = true; stBf.psu.ch1On = true; stBf.psu.voltage = 12.0; stBf.psu.ilimit = 0.5;
            stBf.wires.push_back({"W1", "PSU_POS", "H:0:2", 0});
            stBf.wires.push_back({"W2", "PSU_NEG", "H:0:1", 1});
            BenchComp regBf;
            regBf.id = "U_BF"; regBf.kind = "REGULATOR"; regBf.subtype = "LM7805";
            regBf.a = "H:0:10"; regBf.b = "H:0:1"; regBf.c = "H:0:2";
            regBf.nominal = 5.0; regBf.actual = 5.0; regBf.param2 = 1.7;
            stBf.comps.push_back(regBf);
            const auto outBf = advanceBench(stBf);
            bool noConvWarn = true;
            for (const auto& w : outBf.warnings) {
                if (w.find("Sin convergencia") != std::string::npos) noConvWarn = false;
            }
            check("Back-fed LM7805 (IN floating, OUT=12V) stays passive and converges cleanly",
                  outBf.ok && outBf.dc.ok && outBf.dc.converged && noConvWarn &&
                  std::fabs(outBf.dc.V("S10L")) <= 12.1, num(outBf.dc.V("S10L"), 3));
        }

        // Single-supply +24V/0V transistor-level OpAmp (high reverse Vbc) converges cleanly
        {
            LabBenchState stOp;
            stOp.transistorLevelIcs = true;
            stOp.psu.on = true; stOp.psu.ch1On = true; stOp.psu.voltage = 24.0; stOp.psu.ilimit = 0.5;
            stOp.wires.push_back({"W1", "PSU_POS", "H:0:4", 0});
            stOp.wires.push_back({"W2", "PSU_NEG", "H:0:3", 1});
            stOp.wires.push_back({"W3", "H:0:3", "H:0:1", 2});
            BenchComp op;
            op.id = "U_OP24"; op.kind = "OPAMP"; op.subtype = "LM741";
            op.a = "H:0:1"; op.b = "H:0:2"; op.c = "H:0:2"; op.d = "H:0:4"; op.e = "H:0:3";
            BenchComp rl;
            rl.id = "RL"; rl.kind = "R"; rl.a = "H:0:2"; rl.b = "H:0:3"; rl.nominal = 10000.0; rl.actual = 10000.0;
            stOp.comps.push_back(op); stOp.comps.push_back(rl);
            const auto outOp = advanceBench(stOp);
            bool noConvWarn = true;
            for (const auto& w : outOp.warnings) {
                if (w.find("Sin convergencia") != std::string::npos) noConvWarn = false;
            }
            check("Single-supply +24V/0V transistor-level OpAmp converges cleanly",
                  outOp.ok && outOp.dc.ok && outOp.dc.converged && noConvWarn);

            // Open-loop polarity check: V+ (+1V) > V- (0V) must drive output POSITIVE (> +10V)
            LabBenchState stPol;
            stPol.transistorLevelIcs = true;
            stPol.psu.on = true; stPol.psu.ch1On = true; stPol.psu.voltage = 1.0;
            stPol.wires.push_back({"W1", "PSU_POS", "H:0:1", 0});
            stPol.wires.push_back({"W2", "PSU_NEG", "H:0:3", 1});
            BenchComp opPol;
            opPol.id = "U_POL"; opPol.kind = "OPAMP"; opPol.subtype = "LM741";
            opPol.a = "H:0:1"; opPol.b = "H:0:3"; opPol.c = "H:0:2";
            BenchComp rlPol;
            rlPol.id = "RL"; rlPol.kind = "R"; rlPol.a = "H:0:2"; rlPol.b = "H:0:3"; rlPol.nominal = 10000.0; rlPol.actual = 10000.0;
            stPol.comps.push_back(opPol); stPol.comps.push_back(rlPol);
            const auto outPol = advanceBench(stPol);
            check("Transistor-level OpAmp open-loop polarity (V+=+1V > V-=0V -> Vout > +10V)",
                  outPol.ok && outPol.dc.ok && outPol.dc.converged && outPol.dc.V("S2L") > 10.0, num(outPol.dc.V("S2L"), 3));
        }

        // Multi-device floating breadboard (all nonlinear kinds simultaneously, transistorLevelIcs=true)
        {
            LabBenchState stAll;
            stAll.psu.on = false;
            stAll.transistorLevelIcs = true;
            struct DevSpec { const char* id; const char* kind; const char* sub; double nom; double p2; };
            const DevSpec specs[] = {
                {"U1", "REGULATOR", "LM7805", 5.0, 1.7}, {"Q1", "IGBT", "IRG4BC20U", 1.0, 4.0},
                {"M1", "NMOS", "2N7000", 0.1, 2.0}, {"M2", "PMOS", "IRF9540N", 0.1, 2.0},
                {"J1", "JFET", "2N5457", 1.5e-3, 2.5}, {"T1", "TRIAC", "BT136", 5e-4, 5e-3},
                {"S1", "SCR", "2N5060", 5e-4, 5e-3}, {"Q2", "BJT_NPN", "2N2222", 200.0, 0.0},
                {"Q3", "BJT_PNP", "2N3906", 200.0, 0.0}, {"D1", "SCHOTTKY", "1N5819", 0.0, 0.0},
                {"U2", "OPAMP", "LM741", 0.0, 1e5}, {"U3", "GATE", "NOT", 0.0, 0.0},
                {"U4", "GATE", "NAND", 0.0, 0.0}, {"U5", "NE555", "NE555", 0.0, 0.0}
            };
            int col = 1;
            for (const auto& sp : specs) {
                BenchComp c;
                c.id = sp.id; c.kind = sp.kind; c.subtype = sp.sub;
                c.a = "H:0:" + std::to_string(col);
                c.b = "H:0:" + std::to_string(col + 1);
                c.c = "H:0:" + std::to_string(col + 2);
                c.nominal = sp.nom; c.actual = sp.nom; c.param2 = sp.p2;
                stAll.comps.push_back(c);
                col += 3;
            }
            const auto outAll = advanceBench(stAll);
            bool noConvWarn = true;
            for (const auto& w : outAll.warnings) {
                if (w.find("Sin convergencia") != std::string::npos) noConvWarn = false;
            }
            check("14 simultaneous floating nonlinear devices (transistorLevelIcs=true) converge cleanly",
                  outAll.ok && outAll.dc.ok && outAll.dc.converged && noConvWarn);
        }

        // BATTERY (Proyecto 1 portable source), SHUNT 4-wire Kelvin sense, XTAL BVD AC resonance, and Strip II/rail netVolts
        {
            // 1. Portable BATTERY 5 V (rInt=0.25 Ohm) into 100 Ohm load -> Vload = 5 * 100 / 100.25 = 4.98753 V
            LabBenchState stBat;
            stBat.psu.on = false;
            BenchComp bat; bat.id = "BATT1"; bat.kind = "BATTERY"; bat.a = "H:10:4"; bat.b = "H:10:8"; bat.nominal = 5.0; bat.param2 = 0.25;
            BenchComp rl;  rl.id = "RL"; rl.kind = "R"; rl.a = "H:11:4"; rl.b = "H:11:8"; rl.nominal = 100.0; rl.actual = 100.0;
            stBat.comps = {bat, rl};
            stBat.wires.push_back({"WG", "H:12:8", "RAIL:3:0", 1});
            const auto outBat = advanceBench(stBat);
            const double vLoad = outBat.netVolts.count("B2S4L") ? outBat.netVolts.at("B2S4L") - outBat.netVolts.at("B2S8L") : 0.0;
            check("BATTERY 5V + Strip II (B2S*) & RAIL* netVolts populated accurately",
                  outBat.ok && std::fabs(vLoad - 5.0 * 100.0 / 100.25) < 0.02 &&
                  outBat.netVolts.count("B2S4L") > 0 && outBat.netVolts.count("RAIL3_0") > 0,
                  num(vLoad, 4));

            // 2. SHUNT 4-wire Kelvin sense: 10 A through 0.1 Ohm shunt with 5 mOhm force leads -> V(c)-V(d) = 1.000 V (not 1.100 V)
            LabBenchState stSh;
            stSh.psu.on = true; stSh.psu.ch1On = true; stSh.psu.voltage = 10.0; stSh.psu.ilimit = 3.0;
            BenchComp rLim; rLim.id = "RLIM"; rLim.kind = "R"; rLim.a = "H:0:1"; rLim.b = "H:0:4"; rLim.nominal = 9.84; rLim.actual = 9.84; rLim.ratedPowerW = 25.0;
            BenchComp sh; sh.id = "SH1"; sh.kind = "SHUNT"; sh.a = "H:1:4"; sh.b = "H:1:8"; sh.c = "H:1:12"; sh.d = "H:1:16"; sh.nominal = 0.1; sh.actual = 0.1;
            stSh.comps = {rLim, sh};
            stSh.wires.push_back({"W1", "PSU_POS", "H:2:1", 0});
            stSh.wires.push_back({"W2", "PSU_NEG", "H:2:8", 1});
            stSh.dmm.mode = "DCV"; stSh.dmm.probeR = "H:2:12"; stSh.dmm.probeB = "H:2:16";
            const auto outSh = advanceBench(stSh);
            const double iForce = outSh.dc.currents.count("SH1") ? std::fabs(outSh.dc.currents.at("SH1")) : 0.0;
            const double vKelvin = outSh.dmmMain.value;
            const double vForce = std::fabs(outSh.netVolts.at("S4L") - outSh.netVolts.at("S8L"));
            check("SHUNT 4-wire Kelvin sense measures exact I*R_shunt without 10 mOhm force-lead error",
                  outSh.ok && iForce > 0.9 && std::fabs(vKelvin - iForce * 0.1) < 5e-4 && vForce > vKelvin + 0.005,
                  "Vk=" + num(vKelvin, 4) + " Vf=" + num(vForce, 4));

            // 3. XTAL Butterworth-Van Dyke AC resonance at 1 MHz: sharp series-resonance passband peak > -6 dB vs off-resonance < -30 dB
            LabBenchState stX;
            stX.psu.on = false; stX.gen.on = true; stX.gen.freq = 1e6; stX.gen.vpp = 2.0;
            BenchComp xt; xt.id = "Y1"; xt.kind = "XTAL"; xt.a = "H:0:1"; xt.b = "H:0:6"; xt.nominal = 1e6; xt.esr = 25.0; xt.param2 = 20000.0;
            BenchComp rx; rx.id = "RL"; rx.kind = "R"; rx.a = "H:1:6"; rx.b = "H:1:10"; rx.nominal = 100.0; rx.actual = 100.0;
            stX.comps = {xt, rx};
            stX.wires.push_back({"W1", "GEN_OUT", "H:2:1", 2});
            stX.wires.push_back({"W2", "GEN_GND", "H:2:10", 1});
            stX.scope.ch1On = true; stX.scope.tip1 = "H:3:6"; stX.scope.gnd1 = "H:3:10";
            const auto acOff = solveBenchAC(stX, 1e5, 2e5, 5, "H:3:6", false);
            const auto acRes = solveBenchAC(stX, 9.999e5, 1.0001e6, 1000000, "H:3:6", false);
            double maxOffDb = -200.0, maxResDb = -200.0;
            for (const auto& pt : acOff.points) maxOffDb = std::max(maxOffDb, pt.magDb);
            for (const auto& pt : acRes.points) maxResDb = std::max(maxResDb, pt.magDb);
            const std::string spiceX = exportBenchSpiceNetlist(stX);
            check("XTAL Butterworth-Van Dyke resonates at f0 in AC sweep and exports to SPICE",
                  acOff.ok && acRes.ok && maxResDb > -6.0 && maxOffDb < -30.0 &&
                  spiceX.find("y1_lm") != std::string::npos && spiceX.find("y1_cm") != std::string::npos,
                  "resDb=" + num(maxResDb, 2) + " offDb=" + num(maxOffDb, 2));
            // At series resonance the motional reactances cancel. The small
            // margin includes the AC grid and the pS solver conductance.
            const double idealPeakDb=20.*std::log10(100./(50.+25.+100.));
            check("XTAL: measured loss follows Rm, not a second hidden 25 ohm ESR",
                  approx(maxResDb,idealPeakDb,.025) && approx(maxOffDb,-63.48,.05) &&
                  spiceX.find("r_y1_rm ")!=std::string::npos &&
                  spiceX.find("c_y1_c0 ")!=std::string::npos &&
                  spiceX.find("r_y1_bleed ")!=std::string::npos &&
                  spiceX.find("y1_bleed1")==std::string::npos,num(maxResDb));
            auto startX=stX;
            startX.gen.wave="sine"; startX.gen.offset=1.; startX.gen.phaseDeg=0.;
            startX.gen.load50=false; startX.scope.sdiv=5e-6;
            const auto startup=solveBench(startX);
            const auto first=startup.tr.traces.find("S6L");
            const double dt=startup.tr.dt, w0=2.*M_PI*xt.nominal;
            const double lm=xt.param2*xt.esr/w0, cm=1./(w0*w0*lm);
            // With uncharged capacitors and zero inductor current, backward
            // Euler gives Zm = Rm + Lm/dt + dt/Cm for the first solve.
            const double y0=dt>0. ? 1.e-12+5.e-12/dt+1./(xt.esr+lm/dt+dt/cm) : 0.;
            check("XTAL: 1 V DC leakage and first uncharged transient sample",
                  startup.ok && startup.dc.ok && startup.dc.converged && startup.tr.ok &&
                  startup.dc.nodeV.contains("S6L") && approx(startup.dc.V("S6L"),1.e-10,1.e-12) &&
                  first!=startup.tr.traces.end() && !first->second.empty() && y0>0. &&
                  approx(first->second.front(),100.*y0/(1.+150.*y0),1.e-8));
            LabBenchState isolatedX;
            isolatedX.genPower=false; isolatedX.psu.on=false; isolatedX.comps={xt};
            const auto idle=solveBench(isolatedX);
            check("XTAL: floating, unexcited port is passive; no invented AC source",
                  idle.ok && idle.dc.ok && idle.dc.converged && idle.tr.ok && idle.tr.final.converged &&
                  idle.dc.nodeV.contains("Y1_XM2") && idle.dc.V("Y1_XM2")==0. &&
                  idle.tr.traces.contains("S6L") && !idle.tr.traces.at("S6L").empty() &&
                  std::all_of(idle.tr.traces.at("S6L").begin(),idle.tr.traces.at("S6L").end(),
                              [](double v){ return v==0.; }) &&
                  !solveBenchAC(isolatedX,1e5,2e5,5,"H:3:6",false).ok);
        }

        // Step 2/3/5 verification: live LM3914 bandgap, NE555 SPICE behavioral model, ngspice DC branch currents, JSON persistence
        {
            // 1. Live LM3914 bandgap regulator (a=SIG, b=V-, c=V+, d=REF_OUT, e=REF_ADJ; V+=12V, R1=1.21k, R2=8.2k => Vref_out ~= 9.72V, Vref_adj ~= 8.47V)
            LabBenchState stLm;
            stLm.psu.on = true; stLm.psu.ch1On = true; stLm.psu.voltage = 12.0; stLm.psu.ilimit = 0.5;
            stLm.wires.push_back({"W1", "PSU_POS", "H:0:1", 0});
            stLm.wires.push_back({"W2", "PSU_NEG", "H:0:2", 1});
            BenchComp u; u.id = "U1"; u.kind = "LM3914";
            u.a = "H:0:3"; u.b = "H:0:2"; u.c = "H:0:1"; u.d = "H:0:4"; u.e = "H:0:5";
            BenchComp r1; r1.id = "R1"; r1.kind = "R"; r1.a = "H:1:4"; r1.b = "H:1:5"; r1.nominal = 1210.0; r1.actual = 1210.0;
            BenchComp r2; r2.id = "R2"; r2.kind = "R"; r2.a = "H:2:5"; r2.b = "H:2:2"; r2.nominal = 8200.0; r2.actual = 8200.0;
            stLm.comps = {u, r1, r2};
            const auto outLm = advanceBench(stLm);
            const double vRefOut = outLm.netVolts.count("S4L") ? outLm.netVolts.at("S4L") : 0.0;
            const double vRefAdj = outLm.netVolts.count("S5L") ? outLm.netVolts.at("S5L") : 0.0;
            const double expectedRef = 1.25 * (1.0 + 8200.0 / 1210.0);
            check("LM3914 live bandgap REF_OUT & REF_ADJ regulate to 1.25*(1+R2/R1)",
                  outLm.ok && outLm.dc.ok && std::fabs(vRefOut - expectedRef) < 0.25 &&
                  std::fabs((vRefOut - vRefAdj) - 1.25) < 0.1,
                  "Vref=" + num(vRefOut, 3) + " Vadj=" + num(vRefAdj, 3));

            // 2. NE555 SPICE behavioral model emits full SR latch + DISCH + OUT and oscillates in ngspice
            LabBenchState st555;
            st555.psu.on = true; st555.psu.ch1On = true; st555.psu.voltage = 5.0; st555.psu.ilimit = 0.5;
            st555.wires.push_back({"W1", "PSU_POS", "H:0:1", 0});
            st555.wires.push_back({"W2", "PSU_NEG", "H:0:2", 1});
            BenchComp t5; t5.id = "U555"; t5.kind = "NE555";
            t5.a = "H:0:4"; t5.b = "H:0:3"; t5.c = "H:0:5"; t5.d = "H:0:1"; t5.e = "H:0:2";
            BenchComp ra; ra.id = "RA"; ra.kind = "R"; ra.a = "H:1:1"; ra.b = "H:1:3"; ra.nominal = 1000.0; ra.actual = 1000.0;
            BenchComp rb; rb.id = "RB"; rb.kind = "R"; rb.a = "H:2:3"; rb.b = "H:2:4"; rb.nominal = 1000.0; rb.actual = 1000.0;
            BenchComp ct; ct.id = "CT"; ct.kind = "C"; ct.a = "H:1:4"; ct.b = "H:1:2"; ct.nominal = 1e-6; ct.actual = 1e-6; ct.esr = 0.1;
            st555.comps = {t5, ra, rb, ct};
            const std::string sp555 = exportBenchSpiceNetlist(st555);
            check("NE555 SPICE netlist uses continuous behavioral comparators/SR-latch/DISCH/OUT",
                  sp555.find("b_555q_") != std::string::npos &&
                  sp555.find("b_555dis_") != std::string::npos &&
                  sp555.find("b_555out_") != std::string::npos);

            if (probeNgspice().available) {
                std::vector<Element> regEls;
                regEls.push_back(V("VIN", "in", "0", 12.0));
                Element reg; reg.id = "REG1"; reg.kind = Element::Kind::Regulator;
                reg.a = "in"; reg.b = "0"; reg.c = "out"; reg.vReg = 5.0; reg.vDrop = 1.7; reg.rout = 0.02;
                regEls.push_back(reg);
                regEls.push_back(R("RL", "out", "0", 100.0));
                std::string ngErr;
                const auto ngSol = solveDCNgspice(regEls, &ngErr);
                const double iReg = ngSol.currents.count("REG1") ? ngSol.currents.at("REG1") : 0.0;
                check("ngspice Regulator DC branch current is real (~50 mA, not 0.0)",
                      ngSol.ok && std::fabs(ngSol.V("out") - 5.0) < 0.05 && std::fabs(iReg - 0.05) < 0.005,
                      "Vout=" + num(ngSol.V("out"), 3) + " Ireg=" + num(iReg, 4));
            }

            // 3. Persistence round-trip for transistor_level_ics & external_pins
            LabBenchState stSer = makePresetBench(0);
            stSer.transistorLevelIcs = true;
            stSer.externalPinVoltages["ARD:D13"] = 5.0;
            stSer.externalPinResistances["ARD:D13"] = 25.0;
            const std::string js = benchStateToJson(stSer);
            const auto parsedSer = parseBenchStateJson(js);
            check("JSON persistence round-trips transistor_level_ics and external_pins",
                  parsedSer.has_value() && parsedSer->transistorLevelIcs &&
                  parsedSer->externalPinVoltages.count("ARD:D13") &&
                  approx(parsedSer->externalPinVoltages.at("ARD:D13"), 5.0, 1e-9) &&
                  approx(parsedSer->externalPinResistances.at("ARD:D13"), 25.0, 1e-9));
        }
    }
}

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
    if (int rc = runEngineTestsPart1(argc, argv); rc != 0) return rc;
    runEngineTestsPart2();
    runEngineTestsPart3();
    runEngineTestsPart4();
    std::printf("\nRESULTADO: %d ok, %d fallos\n", pass, fail);
    return fail ? 1 : 0;
}
