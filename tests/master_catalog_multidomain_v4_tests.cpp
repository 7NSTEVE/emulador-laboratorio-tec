// master_catalog_multidomain_v4_tests — Pruebas fisicas, electricas, de catalogo versionado
// Plan 809, sintetizador parametrico E3-E192, materiales/IPC-2221, 14 averias + reparacion,
// expansion IC a transistores, EM 2D (SOR + Biot-Savart/Helmholtz), motor CC acoplado + rotor
// bloqueado, convertidores Buck/Boost, trifasica Y/Delta, VLSI CMOS + DRC, ECG educativo,
// Fisica II/III y timing digital (metastabilidad, contencion de bus y glitches).

#include "catalog/master_catalog_db.h"
#include "importers/universal_format_importers.h"
#include "lab_circuit.h"
#include "ngspice_backend.h"
#include "physics/multidomain_engines.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace lab::catalog;
using namespace lab::physics;

namespace {
int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

bool near(double a, double b, double tol) {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tol;
}
} // namespace

int main() {
    // ========================================================================
    // 1. Base de Datos Versionada (tec.catalog-db/4.0) y Trazabilidad Plan 809
    // ========================================================================
    MasterCatalogDb db;
    const bool loadedCatalog = db.load();
    check(loadedCatalog, "MasterCatalogDb carga data/catalog/*.json (error=" + db.lastError() + ")");
    check(db.entries().size() >= 49, "Catalogo maestro v4 contiene fichas por familia (" + std::to_string(db.entries().size()) + ")");
    check(db.materials().size() >= 47, "Base de materiales fisicos v4 contiene >=47 materiales (" + std::to_string(db.materials().size()) + ")");
    check(db.laboratories().size() >= 19, "Plan v4 cubre 19 laboratorios (18 + Fisica II/III)");
    check(db.courses().size() >= 32, "Plan 809 traza >=32 cursos o agrupadores");
    check(db.fileSha256().size() == 4, "Huellas SHA-256 calculadas para los 4 archivos JSON");

    const auto result = db.searchToJson("");
    check(std::ranges::all_of(db.entries(), [](const auto& row) {
              return row.layers.size() == 13 && row.totalLayersCount == 13 &&
                     row.verifiedLayersCount == std::ranges::count_if(row.layers, [](const auto& layer) {
                         return layer.second;
                     }) && !row.referenceParityVerified && !row.limitationSummaries.empty();
          }) && result.find("\"layers\":{") != std::string::npos &&
                 result.find("\"referenceParityVerified\":false") != std::string::npos &&
                 result.find("\"declaredLayers\":") != std::string::npos,
          "Las 13 banderas de cada familia y el alcance comercial son consultables por separado");
    auto previous = db;
    check(!previous.load(db.catalogDir() / "nonexistent-catalog-fixture") && !previous.loaded() &&
              previous.entries().empty() && previous.fileSha256().empty() && !previous.lastError().empty() &&
              previous.plan809ToJson().find("\"ok\":false") != std::string::npos &&
              previous.summaryToJson().find("\"faultModeCount\":0") != std::string::npos,
          "Una recarga fallida no publica el Plan 809 ni contadores de una carga anterior");
    const auto pwrHits = db.search("", "lab_power_electronics", "EL4201");
    check(!pwrHits.empty(), "Filtro combinado lab_power_electronics + EL4201 devuelve componentes");
    check(db.search("", "lab_analog_electronics", "EL2110").empty() &&
          db.searchToJson("", "lab_analog_electronics", "el2110").find("\"matchCount\":0,") != std::string::npos,
          "EL2110 y electronica analogica comparten fichas pero no un enlace del Plan 809");
    const auto byCourse = db.search("", "", "el2110");
    const auto byLab = db.search("", "lab_analog_electronics");
    check(!byCourse.empty() && !byLab.empty() &&
          db.search("", "ALL", "EL2110").size() == byCourse.size() &&
          db.search("", "lab_analog_electronics", "ALL").size() == byLab.size(),
          "Filtros individuales y comodines ALL conservan la consulta sin exigir una pareja");
    bool matchesPlan = true;
    for (const auto& course : db.courses()) {
        for (const auto& lab : db.laboratories()) {
            const bool linked = std::ranges::find(course.labs, lab.id) != course.labs.end();
            const bool reciprocal = std::ranges::find(lab.courses, course.code) != lab.courses.end();
            const bool hasHits = !db.search("", lab.id, course.code).empty();
            if (linked != reciprocal || hasHits != linked) matchesPlan = false;
        }
    }
    check(matchesPlan, "Cada pareja curso-laboratorio con resultados corresponde a un enlace reciproco y viceversa");
    check(!db.search("el4201").empty() && !db.search("LAB_power_elec").empty(),
          "Consulta parcial por curso o identificador de laboratorio");
    const auto vlsiHits = db.search("CMOS", "lab_microelectronics_vlsi");
    check(!vlsiHits.empty(), "Busqueda VLSI CMOS devuelve celda estandar documentada");
    const auto sumJson = db.summaryToJson();
    check(sumJson.find("tec.catalog-summary/4.0") != std::string::npos &&
              sumJson.find("\"faultModeCount\":14") != std::string::npos,
          "Resumen JSON v4 valido con 14 modos de falla");

    // ========================================================================
    // 2. Sintetizador Parametrico IEC 60063 (E3..E192) y Estrés Térmico Real
    // ========================================================================
    check(eSeriesBaseValues("E3").size() == 3 && eSeriesBaseValues("E6").size() == 6 &&
              eSeriesBaseValues("E12").size() == 12 && eSeriesBaseValues("E24").size() == 24 &&
              eSeriesBaseValues("E48").size() == 48 && eSeriesBaseValues("E96").size() == 96 &&
              eSeriesBaseValues("E192").size() == 192,
          "Todas las series comerciales E3, E6, E12, E24, E48, E96 y E192 generadas exactamente");
    check(near(eSeriesBaseValues("E192").at(185),9.20,1e-12) &&
          !synthesizePassive({"R",1000.,"E14"}).ok && !synthesizePassive({"R",1000.,"E24",1.,0.}).ok,
          "E192 n.186 es 920, sin fallback silencioso para series ni potencias invalidas");
    check(synthesizePassive({"R",1000.,"E96"}).eia96Code=="01B" &&
          synthesizePassive({"R",976.,"E96"}).eia96Code=="96A" &&
          synthesizePassive({"R",.1,"E96"}).eia96Code=="01Z" &&
          synthesizePassive({"R",1000.,"E24"}).eia96Code.empty(),
          "EIA-96 indice y multiplicadores correctos en tres decadas");
    {
        const auto mark = [](double value, const char* series, double tolerance) {
            return synthesizePassive({"R", value, series, tolerance});
        };
        check(mark(1000.,"E24",.01).colorCode=="Cafe-Negro-Negro-Cafe-Gris(0.01%)" &&
              mark(1000.,"E24",.02).colorCode.ends_with("-Amarillo(0.02%)") &&
              mark(1000.,"E24",.05).colorCode.ends_with("-Naranja(0.05%)"),
              "IEC 60062 tabla 1: gris, amarillo y naranja sin redondear la tolerancia");
        check(mark(6800.,"E6",20.).colorCode=="Azul-Gris-Rojo" &&
              mark(1000.,"E96",20.).colorCode=="Cafe-Negro-Rojo" &&
              mark(750000.,"E24",5.).colorCode=="Violeta-Verde-Amarillo-Dorado(5%)" &&
              mark(249000.,"E96",1.).colorCode=="Rojo-Amarillo-Blanco-Naranja-Cafe(1%)",
              "IEC 60062 figuras 1-3: tres bandas al 20%, cuatro al 5%, cinco al 1%");
        const auto unusual=mark(1000.,"E24",.03);
        const auto exactThree=mark(249.,"E96",20.);
        check(unusual.ok && unusual.colorCode.empty() && unusual.smdCode=="1001" &&
              exactThree.ok && exactThree.colorCode.empty() && exactThree.smdCode=="2490",
              "Sin banda inventada para tolerancias sin codigo o tres cifras no reducibles al 20%");
        const auto tiny=mark(.0102,"E96",1.);
        const auto huge=mark(1e12,"E24",5.);
        check(mark(.1,"E96",1.).colorCode=="Cafe-Negro-Negro-Rosa-Cafe(1%)" &&
              mark(.01,"E96",1.).colorCode=="Cafe-Negro-Rosa-Cafe(1%)" &&
              tiny.ok && tiny.colorCode.empty() && tiny.smdCode.empty() &&
              huge.ok && huge.colorCode.empty() && huge.smdCode.empty(),
              "Rosa multiplica por 0.001; sin negro ni marcaje SMD falso fuera de escala");
    }

    {
        // Decode each accepted mark independently of the synthesis/rounding path.
        // A blank means the value is not representable in the selected format.
        const auto decode = [](const std::string& code) {
            const auto dot = code.find('R');
            if (dot == std::string::npos)
                return std::stod(code.substr(0, code.size() - 1)) * std::pow(10., code.back() - '0');
            return std::stod(code.substr(0, dot) + "." + code.substr(dot + 1));
        };
        bool exact = true;
        int cases = 0;
        for (const char* series : {"E3", "E6", "E12", "E24", "E48", "E96", "E192"}) {
            for (const auto base : eSeriesBaseValues(series)) {
                for (int d = -3; d <= 12; ++d) {
                    const double value = base * std::pow(10., d);
                    for (const bool cap : {false, true}) {
                        const auto part = synthesizePassive({cap ? "C" : "R", cap ? value * 1e-12 : value, series, 1.});
                        const auto& code = part.smdCode;
                        exact &= part.ok && (code.empty() ||
                            ((code.size() == 3 || (!cap && code.size() == 4)) &&
                             near(decode(code), value, 1e-12 * value)));
                        ++cases;
                    }
                }
            }
        }
        check(exact && cases == 381 * 16 * 2, "R/C: no se redondea ningun marcado de las siete series en 16 decadas");
        check(synthesizePassive({"R", 4.7, "E24", 1.}).smdCode == "4R70" &&
              synthesizePassive({"R", 0.01, "E24", 1.}).smdCode == "R010" &&
              synthesizePassive({"C", 0.47e-12, "E24"}).smdCode == "R47" &&
              synthesizePassive({"C", 2.4e-12, "E24"}).smdCode == "2R4" &&
              synthesizePassive({"C", 1.21e-9, "E96"}).smdCode.empty() &&
              synthesizePassive({"C", 1e-18, "E24"}).smdCode.empty(),
              "Marcados decimales: R47 no es cero, y el valor de 1210 pF no se marca 122");
        check(!synthesizePassive({"R", 1000., "E24", 1., .25, 1e200}).ok,
              "Un desbordamiento termico no puede declararse correcto");

        // Ejemplo exacto pedido: 1 kOhm 1/4 W vs 1 kOhm 10 W bajo 20 V (P = 0.40 W)
        PassiveSynthRequest rQuarter{"R", 1000.0, "E24", 1.0, 0.25, 20.0, 25.0, "Axial_0207"};
        const auto sQuarter = synthesizePassive(rQuarter);
        check(sQuarter.ok && near(sQuarter.snappedValue, 1000.0, 1e-6) &&
                  near(sQuarter.dissipatedPowerW, 0.40, 1e-6) &&
                  sQuarter.overheated && sQuarter.failedOpen &&
                  sQuarter.smdCode == "1001" && sQuarter.colorCode.find("Cafe-Negro-Negro-Cafe") != std::string::npos,
              "Resistencia 1 kOhm 0.25 W @ 20 V (0.40 W = 160%) se sobrecalienta y falla abierta");

        PassiveSynthRequest rTenW{"R", 1000.0, "E24", 1.0, 10.0, 20.0, 25.0, "Axial_Ceramic_10W"};
        const auto sTenW = synthesizePassive(rTenW);
        check(sTenW.ok && near(sTenW.dissipatedPowerW, 0.40, 1e-6) &&
                  !sTenW.overheated && !sTenW.failedOpen && sTenW.steadyTempC < 40.0,
              "Resistencia 1 kOhm 10 W @ 20 V (0.40 W = 4%) opera fria y segura (" + std::to_string(sTenW.steadyTempC) + " C)");

        PassiveSynthRequest rSnap{"R", 4650.0, "E12", 5.0, 0.5, 0.0};
        const auto sSnap = synthesizePassive(rSnap);
        check(sSnap.ok && near(sSnap.snappedValue, 4700.0, 1e-6) && sSnap.smdCode == "472",
              "Snap E12 de 4650 Ohm -> 4700 Ohm (SMD 472)");

        PassiveSynthRequest cSynth{"C", 100e-9, "E12", 10.0, 0.25, 0.0};
        const auto sc = synthesizePassive(cSynth);
        check(sc.ok && near(sc.snappedValue, 100e-9, 1e-12) && sc.smdCode == "104",
              "Capacitor parametrico 100 nF -> SMD 104 con ESR/ESL");
        check(near(sQuarter.steadyTempC,97.,1e-6) && near(sTenW.steadyTempC,33.8,1e-6),
              "Temperaturas 1k a 20 V: 97 y 33.8 grados para 0.25 / 10 W");
        for (double rating : {.25,5.,10.}) {
            auto st=lab::makePresetBench(12);
            st.psu.on=true; st.psu.voltage=20.; st.psu.ilimit=1.;
            lab::BenchComp load;
            load.id="RP"; load.kind="R"; load.a="H:4:6"; load.b="H:4:18";
            load.nominal=load.actual=1000.; load.ratedPowerW=rating;
            st.comps={load};
            st.wires={{"W1","PSU_POS","H:1:6",0},{"W2","PSU_NEG","H:1:18",1}};
            const auto solved=lab::solveBench(st);
            const auto& d=solved.compDiags.at(0);
            const auto expected=synthesizePassive({"R",1000.,"E24",1.,rating,d.voltageV});
            const auto advanced=lab::advanceBench(st);
            check(solved.dc.ok && near(d.voltageV,20.,.01) &&
                  near(d.thermal.tempC,expected.steadyTempC,.001) &&
                  advanced.compDiags.at(0).openBranch==expected.failedOpen && expected.failedOpen==(rating==.25),
                  "Potencia y apertura de banco concuerdan con la tension real y perfil de "+std::to_string(rating)+" W");
            st.comps[0].failure.clear();
            st.comps[0].pinADisconnected=true;
            const auto lifted=lab::advanceBench(st);
            check(lifted.compDiags.at(0).openBranch && lifted.compDiags.at(0).thermal.powerW==0. &&
                  st.comps[0].failure.empty(),"Patilla desconectada no disipa ni quema la resistencia");
        }
    }

    // ========================================================================
    // 3. Fisica de Materiales, Pistas PCB IPC-2221 y Microstrip Z0
    // ========================================================================
    {
        TracePhysicsRequest tr;
        tr.conductorMaterialId = "mat_copper";
        tr.substrateMaterialId = "mat_fr4";
        tr.lengthM = 0.1;
        tr.widthMm = 3.0; // ~50 Ohm microstrip sobre FR-4 1.6 mm
        tr.thicknessUm = 35.0;
        tr.substrateHeightMm = 1.6;
        tr.tempC = 25.0;
        tr.freqHz = 1e6;
        const auto res = computeTraceAndWirePhysics(db, tr);
        // R_dc(25C) = 1.68e-8*(1+0.00393*5)*0.1 / (3e-3 * 35e-6) = 0.01631 Ohm
        check(res.ok && near(res.dcResistanceOhms, 0.01631, 0.0005) &&
                  res.microstripZ0Ohms > 46.0 && res.microstripZ0Ohms < 54.0 &&
                  res.ipc2221AmpacityA > 3.0 && near(res.skinDepthM, 66e-6, 4e-6),
              "Pista Cu 3mm en FR-4 1.6mm: Rdc=" + std::to_string(res.dcResistanceOhms) +
                  " Ohm, Z0=" + std::to_string(res.microstripZ0Ohms) + " Ohm, Imax=" + std::to_string(res.ipc2221AmpacityA) + " A");

        TracePhysicsRequest trHot = tr;
        trHot.tempC = 100.0;
        const auto resHot = computeTraceAndWirePhysics(db, trHot);
        check(resHot.ok && resHot.dcResistanceOhms > res.dcResistanceOhms * 1.25,
              "Resistencia del cobre aumenta fisicamente con la temperatura (25 C -> 100 C)");
        tr.currentArms=2.; tr.freqHz=1e9;
        const auto rf=computeTraceAndWirePhysics(db,tr);
        check(rf.ok && near(rf.dcLossW,4.*res.dcResistanceOhms,1e-9) && rf.acLossW>rf.dcLossW &&
              near(rf.thermalResistanceKW,.1/(401.*.003*35.e-6),1.e-5),
              "Pista: perdidas I^2R y resistencia termica axial L/(k A), no Rth a ambiente");
        tr.freqHz=-1.;
        check(!computeTraceAndWirePhysics(db,tr).ok,"Rechaza frecuencia negativa en lugar de convertir a 1 Hz");
        tr.freqHz=1.e6; tr.conductorMaterialId="mat_fr4";
        check(!computeTraceAndWirePhysics(db,tr).ok,"No se acepta sustrato FR4 como metal de pista");

        RoundWireRequest wire;
        wire.freqHz = 0.;
        wire.currentArms = 2.;
        const auto dc = computeRoundWire(db, wire);
        check(dc.ok && near(dc.dcResistanceOhms, .021390424351550735, 1e-14) &&
              dc.acResistanceOhms == dc.dcResistanceOhms && dc.internalReactanceOhms == 0. &&
              near(dc.internalInductanceH, 4.99997e-8, 1e-19) &&
              near(dc.voltageDropRmsV, 2. * dc.dcResistanceOhms, 1e-15) &&
              near(dc.thermalResistanceKW, 1. / (401. * 3.141592653589793 * 0.0005 * 0.0005), 1e-9) &&
              roundWireToJson(dc).find("\"skinDepthM\":null") != std::string::npos,
              "Cable Cu 1 m x 1 mm: Rdc=rho*L/A, L interna=mu*L/(8*pi), sin profundidad pelicular en DC");
        // Constants from direct complex I0/I1 at 45 decimal digits (mpmath),
        // independent of the continued fraction and asymptotic branches.
        for (const auto ref : {std::array<double,3>{60., .021390429888318265, 1.8849440384677498e-5},
                               std::array<double,3>{1.e4, .02154334440431419, .0031303496322539538},
                               std::array<double,3>{1.e6, .08758099107576052, .08167677552765197},
                               std::array<double,3>{1.e9, 2.5976443820998822, 2.5922801945925587}}) {
            wire.freqHz = ref[0];
            const auto ac = computeRoundWire(db, wire);
            check(ac.ok && near(ac.acResistanceOhms, ref[1], 1.e-11 * ref[1]) &&
                  near(ac.internalReactanceOhms, ref[2], 1.e-11 * ref[2]) &&
                  near(ac.acLossW, 4. * ref[1], 1e-10) &&
                  near(ac.voltageDropRmsV, 2. * std::hypot(ref[1],ref[2]), 1e-10),
                  "Impedancia interna de cable cilindrico vs Bessel I0/I1 a " + std::to_string(ref[0]) + " Hz");
        }
        wire.tempC = 100.;
        const auto warm = computeRoundWire(db, wire);
        check(warm.ok && near(warm.dcResistanceOhms / dc.dcResistanceOhms, 1. + .00393 * 80., 1e-12),
              "Cable cilindrico: coeficiente termico del cobre desde 20 grados");
        wire.conductorMaterialId = "mat_fr4";
        check(!computeRoundWire(db, wire).ok, "No se usa FR4 como conductor cilindrico");
        wire.conductorMaterialId = "mat_copper";
        wire.diameterMm = 0.;
        check(!computeRoundWire(db, wire).ok, "Cable sin diametro no genera una impedancia ficticia");
    }

    // ========================================================================
    // 4. 14 Averias Fisicas Reales + Herramientas Funcionales de Reparacion (MNA)
    // ========================================================================
    {
        const std::vector<std::string> allFaults = {
            "fault_resistor_burned", "fault_capacitor_damaged", "fault_transistor_failed",
            "fault_fuse_blown", "fault_cold_solder", "fault_broken_trace", "fault_solder_bridge",
            "fault_battery_degraded", "fault_transformer_damaged", "fault_motor_stalled",
            "fault_mosfet_overheat", "fault_emi_noise", "fault_esd_damage", "fault_reverse_polarity"
        };
        int faultsVerified = 0;
        for (const auto& fid : allFaults) {
            const auto fr = simulateFaultAndRepair(fid);
            const auto noRepair = simulateFaultAndRepair(fid,{});
            const auto wrong = simulateFaultAndRepair(fid,{"not_a_repair"});
            check(!noRepair.ok && !wrong.ok && noRepair.faultDetectedElectrically && wrong.faultDetectedElectrically &&
                  !noRepair.repairRestoredNominal && !wrong.repairRestoredNominal &&
                  near(noRepair.repairedVoutV,fr.faultedVoutV,1e-8) && near(wrong.repairedCurrentA,fr.faultedCurrentA,1e-8),
                  fid+": no se repara sin la secuencia correcta");
            const auto manual=simulateFaultAndRepair(fid,fr.requiredActions);
            check(manual.ok && !manual.measurement.empty() && manual.requiredActions==manual.appliedActions &&
                  near(manual.nominalCurrentA,manual.repairedCurrentA,1.e-6) &&
                  near(manual.nominalVoutV,manual.repairedVoutV,1.e-6),fid+": receta restaura V e I");
            if (fr.ok && fr.faultDetectedElectrically && fr.repairRestoredNominal && !fr.repairTool.empty()) {
                ++faultsVerified;
            }
        }
        check(faultsVerified == 14, "14/14 averias detectadas y restauradas en su banco DC/AC o motor acoplado");
        const auto noise=simulateFaultAndRepair("fault_emi_noise");
        const auto jam=simulateFaultAndRepair("fault_motor_stalled");
        const auto tr=simulateFaultAndRepair("fault_transformer_damaged");
        check(noise.nominalVoutV<.001 && noise.faultedVoutV>.14 &&
              !noise.temperatureModeled && jam.temperatureModeled && jam.peakTempC>=130. &&
              jam.faultedCurrentA>jam.nominalCurrentA && tr.faultedVoutV<tr.nominalVoutV,
              "Magnitudes independientes: ruido RMS, rotor inmovil y perdida de acoplamiento");
    }

    // ========================================================================
    // 5. Expansion Interna de ICs a Nivel Transistor (CMOS_INV, TTL_7400, LM741, TL081, NE555, LM3914)
    // ========================================================================
    {
        const auto eInv = expandIcToTransistors("CMOS_INV");
        check(eInv.ok && eInv.transistorCount == 2 && eInv.dcSolved && eInv.sampleOutputV < 0.05,
              "Expansion CMOS_INV a PMOS+NMOS: Vin=5V -> Vout=" + std::to_string(eInv.sampleOutputV) + " V");
        const auto e7400 = expandIcToTransistors("TTL_7400");
        for (int bits=0;bits<4;++bits) {
            auto nand=e7400.elements;
            for (auto& el:nand) {
                if (el.id=="VA") el.source.value=(bits&1)?5.:0.;
                if (el.id=="VB") el.source.value=(bits&2)?5.:0.;
            }
            const auto sol=lab::solveDC(nand);
            check(sol.ok && sol.converged && (bits==3 ? sol.V("out")<.8 : sol.V("out")>2.),
                  "TTL_7400 NAND A/B="+std::to_string(bits)+", Vout="+std::to_string(sol.V("out")));
        }
        check(e7400.ok && e7400.transistorCount == 4 && e7400.dcSolved &&
                  e7400.spiceNetlist.find("Unsupported") == std::string::npos,
              "Expansion TTL_7400 completa (4 BJTs totem-pole) resuelta en MNA y exportada a SPICE");
        const auto e741 = expandIcToTransistors("LM741");
        check(e741.ok && e741.transistorCount == 20 && e741.dcSolved &&
                  std::abs(e741.sampleOutputV - 1.0) < 0.15 &&
                  e741.spiceNetlist.find("Unsupported") == std::string::npos,
              "Expansion LM741 completa (20 BJTs uA741 seguidor Vin=1V -> Vout=" +
                  std::to_string(e741.sampleOutputV) + " V) y SPICE limpio");
        if (lab::probeNgspice().available) {
            std::string ngErr;
            const auto ng741 = lab::solveDCNgspice(e741.elements, &ngErr);
            check(ng741.ok && std::abs(ng741.V("out") - e741.sampleOutputV) < 0.05,
                  "Expansion LM741 20 BJTs cotejada MNA vs ngspice-47: MNA=" +
                      std::to_string(e741.sampleOutputV) + " V vs SPICE=" + std::to_string(ng741.V("out")) + " V");
        }
        const auto e081 = expandIcToTransistors("TL081");
        check(e081.ok && e081.transistorCount == 16 && e081.dcSolved &&
                  std::abs(e081.sampleOutputV - 1.0) < 0.15 &&
                  e081.spiceNetlist.find("NJF") != std::string::npos &&
                  e081.spiceNetlist.find("\n.nodeset V(U1_e8)=-11.8\n") != std::string::npos &&
                  e081.spiceNetlist.find(".nodeset V(out)") == std::string::npos,
              "Expansion TL081 completa (2 JFET + 14 BJTs seguidor Vin=1V -> Vout=" +
                  std::to_string(e081.sampleOutputV) + " V) y SPICE limpio");
        const auto e555 = expandIcToTransistors("NE555");
        check(e555.ok && e555.transistorCount == 23 && e555.resistorCount >= 15 && e555.dcSolved &&
                  e555.spiceNetlist.find("Unsupported") == std::string::npos,
              "Expansion NE555 completa (23 BJTs + escalera 5k-5k-5k) resuelta en MNA y SPICE");
        const auto e3914 = expandIcToTransistors("LM3914");
        check(e3914.ok && e3914.transistorCount == 24 && e3914.resistorCount >= 40 && e3914.dcSolved,
              "Expansion LM3914 completa (24 BJTs bandgap + 10 comparadores) resuelta en MNA");
        // The exported deck itself, not the separate MNA-to-ngspice adapter.
        for (const auto* ic : {&eInv, &e7400, &e741, &e081, &e555, &e3914}) {
            std::istringstream deck(ic->spiceNetlist);
            std::set<std::string> names;
            std::size_t index = 0;
            bool valid = ic->spiceComplete && ic->dcConverged && ic->spiceNetlist.ends_with(".end\n");
            for (std::string line; std::getline(deck, line);) {
                if (line.empty() || line[0] == '*' || line[0] == '.') continue;
                if (index >= ic->elements.size()) { valid = false; break; }
                const auto& el = ic->elements[index++];
                using K = lab::Element::Kind;
                char prefix = '?';
                switch (el.kind) {
                    case K::Resistor: prefix='R'; break;
                    case K::Capacitor: prefix='C'; break;
                    case K::VSource: prefix='V'; break;
                    case K::Diode: prefix='D'; break;
                    case K::Nmos: case K::Pmos: prefix='M'; break;
                    case K::BjtNpn: case K::BjtPnp: prefix='Q'; break;
                    case K::JfetN: prefix='J'; break;
                    default: valid = false; break;
                }
                std::istringstream fields(line);
                std::string name, a, b, model;
                fields >> name >> a >> b;
                for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                valid &= !name.empty() && name.front() == prefix && names.insert(name).second &&
                         a == el.a && b == el.b;
                if (prefix == 'D') {
                    fields >> model;
                    valid &= !model.empty() && ic->spiceNetlist.find(".model " + model + " D (") != std::string::npos;
                }
            }
            check(valid && index == ic->elements.size(), ic->icId + ": SPICE con clases, nodos, IDs y diodos definidos");
        }
        lab::Element ra, rb;
        ra.kind=lab::Element::Kind::Resistor; ra.id="U1_R1"; ra.a="a"; ra.b="0"; ra.R=100.;
        rb=ra; rb.id="r_u1_r1";
        const auto collision=lab::importers::exportElementsToSpiceNetlist({ra,rb});
        check(collision.find("\nR_U1_R1 a 0 100\n")!=std::string::npos &&
              collision.find("\nr_u1_r1_2 a 0 100\n")!=std::string::npos,
              "SPICE no colisiona al prefijar etiquetas de distinto uso de mayusculas");
    }

    // ========================================================================
    // 5b. Semiconductores Activos/RF Nativos en MNA + Cotejo ngspice-47
    // ========================================================================
    {
        // JFET 2N5457 (Vto=-2.0 V, beta=1 mA/V^2 => Idss=4 mA @ Vgs=0, Vds>2V)
        std::vector<lab::Element> jfetCkt;
        {
            lab::Element vdd; vdd.id = "VDD"; vdd.kind = lab::Element::Kind::VSource; vdd.a = "vdd"; vdd.b = "0"; vdd.source.value = 12.0;
            lab::Element rd; rd.id = "RD"; rd.kind = lab::Element::Kind::Resistor; rd.a = "vdd"; rd.b = "d"; rd.R = 1000.0;
            lab::Element vg; vg.id = "VG"; vg.kind = lab::Element::Kind::VSource; vg.a = "g"; vg.b = "0"; vg.source.value = -0.5;
            lab::Element j1; j1.id = "J1"; j1.kind = lab::Element::Kind::JfetN; j1.a = "d"; j1.b = "g"; j1.c = "0";
            j1.vth = -2.0; j1.kp = 1.0e-3; j1.lambda = 0.01;
            jfetCkt = {vdd, rd, vg, j1};
        }
        const auto jSol = lab::solveDC(jfetCkt);
        // Expected: Vov=1.5 V, Id = 1e-3 * 2.25 * (1 + 0.01 * Vd) ~ 2.47 mA, Vd ~ 9.53 V
        check(jSol.ok && jSol.converged && std::abs(jSol.V("d") - 9.53) < 0.15,
              "JFET 2N5457 nativo en saturacion: Vd=" + std::to_string(jSol.V("d")) + " V");
        if (lab::probeNgspice().available) {
            std::string ngErr;
            const lab::Solution ngSol = lab::solveDCNgspice(jfetCkt, &ngErr);
            check(ngSol.ok && std::abs(ngSol.V("d") - jSol.V("d")) < 0.05,
                  "JFET 2N5457 cotejo MNA vs ngspice-47: MNA=" + std::to_string(jSol.V("d")) +
                      " V vs SPICE=" + std::to_string(ngSol.V("d")) + " V");
        }
        // JFET pinch-off (Vgs = -3.0 V < Vp = -2.0 V => Id ~ 0, Vd ~ 12 V)
        jfetCkt[2].source.value = -3.0;
        const auto jOff = lab::solveDC(jfetCkt);
        check(jOff.ok && std::abs(jOff.V("d") - 12.0) < 0.02,
              "JFET 2N5457 corte (Vgs=-3V < Vp=-2V): Vd=" + std::to_string(jOff.V("d")) + " V");

        // Varactor BB833: corrimiento de frecuencia de resonancia LC con tension inversa 1 V vs 9 V
        auto runVaractorTank = [](double vRev) {
            std::vector<lab::Element> els;
            lab::Element vin; vin.id = "VIN"; vin.kind = lab::Element::Kind::VSource; vin.a = "src"; vin.b = "0"; vin.source.value = 0.0;
            lab::Element rser; rser.id = "RS"; rser.kind = lab::Element::Kind::Resistor; rser.a = "src"; rser.b = "tank"; rser.R = 10000.0;
            lab::Element vbias; vbias.id = "VB"; vbias.kind = lab::Element::Kind::VSource; vbias.a = "bias"; vbias.b = "0"; vbias.source.value = vRev;
            lab::Element l1; l1.id = "L1"; l1.kind = lab::Element::Kind::Inductor; l1.a = "tank"; l1.b = "0"; l1.L = 10e-6;
            lab::Element dv; dv.id = "DVAR"; dv.kind = lab::Element::Kind::Varactor; dv.a = "tank"; dv.b = "bias";
            dv.cjo = 45e-12; dv.vj = 0.75; dv.mj = 0.5;
            els = {vin, rser, vbias, l1, dv};
            return lab::solveAC(els, "VIN", "tank", 5e6, 30e6, 60);
        };
        const auto var1 = runVaractorTank(1.0);
        const auto var9 = runVaractorTank(9.0);
        // Cj(1V) = 45p / sqrt(1 + 1/0.75) = 29.46 pF => f0 ~ 9.27 MHz
        // Cj(9V) = 45p / sqrt(1 + 9/0.75) = 12.48 pF => f0 ~ 14.25 MHz
        check(var1.ok && var9.ok && var9.resonanceHz > var1.resonanceHz * 1.4 &&
                  std::abs(var1.resonanceHz - 9.27e6) / 9.27e6 < 0.03 &&
                  std::abs(var9.resonanceHz - 14.25e6) / 14.25e6 < 0.03,
              "Varactor BB833 sintonizacion AC: f0(1V)=" + std::to_string(var1.resonanceHz * 1e-6) +
                  " MHz -> f0(9V)=" + std::to_string(var9.resonanceHz * 1e-6) + " MHz");

        // Fotodiodo BPW34: fotocorriente lineal con potencia optica (R=0.62 A/W * 5 mW = 3.1 mA)
        std::vector<lab::Element> pdCkt;
        {
            lab::Element vr; vr.id = "VR"; vr.kind = lab::Element::Kind::VSource; vr.a = "k"; vr.b = "0"; vr.source.value = 5.0;
            lab::Element rl; rl.id = "RL"; rl.kind = lab::Element::Kind::Resistor; rl.a = "a"; rl.b = "0"; rl.R = 1000.0;
            lab::Element pd; pd.id = "PD1"; pd.kind = lab::Element::Kind::Photodiode; pd.a = "a"; pd.b = "k";
            pd.responsivityAW = 0.62; pd.opticalPowerW = 5e-3; pd.rSeries = 5.0; pd.rShunt = 1e8;
            pdCkt = {vr, rl, pd};
        }
        const auto pdSol = lab::solveDC(pdCkt);
        check(pdSol.ok && std::abs(pdSol.V("a") - 3.10) < 0.02,
              "Fotodiodo BPW34 (5 mW, 0.62 A/W, RL=1k): Vout=" + std::to_string(pdSol.V("a")) + " V");

        // Diodo Tunel Esaki: resistencia diferencial negativa (I_pico > I_medio > I_valle)
        auto evalTd = [](double vBias) {
            lab::Element vs; vs.id = "V1"; vs.kind = lab::Element::Kind::VSource; vs.a = "a"; vs.b = "0"; vs.source.value = vBias;
            lab::Element td; td.id = "TD1"; td.kind = lab::Element::Kind::TunnelDiode; td.a = "a"; td.b = "0";
            td.tunnelIp = 4.7e-3; td.tunnelVp = 0.065; td.tunnelIv = 0.6e-3; td.tunnelVv = 0.35;
            const auto s = lab::solveDC({vs, td});
            return s.currents.contains("TD1") ? s.currents.at("TD1") : 0.0;
        };
        const double iPeak = evalTd(0.065);
        const double iMid = evalTd(0.18);
        const double iValley = evalTd(0.35);
        check(iPeak > 4.5e-3 && iMid < iPeak * 0.7 && iValley < iMid,
              "Diodo Tunel Esaki NDR verificado: Ip=" + std::to_string(iPeak * 1e3) +
                  " mA > Imid=" + std::to_string(iMid * 1e3) + " mA > Iv=" + std::to_string(iValley * 1e3) + " mA");

        // Interruptor Analogico CD4066 (ON vs OFF) y Regulador Lineal LM7805 (regulacion vs dropout)
        auto evalSw = [](double vCtrl) {
            lab::Element vs; vs.id = "V1"; vs.kind = lab::Element::Kind::VSource; vs.a = "in"; vs.b = "0"; vs.source.value = 4.0;
            lab::Element vc; vc.id = "VC"; vc.kind = lab::Element::Kind::VSource; vc.a = "ctrl"; vc.b = "0"; vc.source.value = vCtrl;
            lab::Element sw; sw.id = "SW1"; sw.kind = lab::Element::Kind::AnalogSwitch; sw.a = "in"; sw.b = "out"; sw.c = "ctrl"; sw.rOn = 100.0; sw.rOff = 1e9;
            lab::Element rl; rl.id = "RL"; rl.kind = lab::Element::Kind::Resistor; rl.a = "out"; rl.b = "0"; rl.R = 1000.0;
            return lab::solveDC({vs, vc, sw, rl}).V("out");
        };
        const double swOnV = evalSw(5.0);
        const double swOffV = evalSw(0.0);
        check(std::abs(swOnV - 4.0 * 1000.0 / 1100.0) < 0.02 && swOffV < 1e-4,
              "Interruptor analogico CD4066: ON=" + std::to_string(swOnV) + " V, OFF=" + std::to_string(swOffV) + " V");

        auto evalReg = [](double vIn) {
            lab::Element vs; vs.id = "V1"; vs.kind = lab::Element::Kind::VSource; vs.a = "in"; vs.b = "0"; vs.source.value = vIn;
            lab::Element reg; reg.id = "U7805"; reg.kind = lab::Element::Kind::Regulator; reg.a = "in"; reg.b = "0"; reg.c = "out"; reg.vReg = 5.0; reg.vDrop = 2.0; reg.rout = 0.02;
            lab::Element rl; rl.id = "RL"; rl.kind = lab::Element::Kind::Resistor; rl.a = "out"; rl.b = "0"; rl.R = 100.0;
            return lab::solveDC({vs, reg, rl}).V("out");
        };
        const double regNomV = evalReg(9.0);
        const double regDropV = evalReg(5.5);
        check(std::abs(regNomV - 5.0) < 0.05 && std::abs(regDropV - 3.5) < 0.1,
              "Regulador LM7805: Vin=9V -> Vout=" + std::to_string(regNomV) + " V, dropout Vin=5.5V -> " + std::to_string(regDropV) + " V");
    }

    // ========================================================================
    // 6. Solver Electromagnetico 2D (Laplace/Poisson SOR + Biot-Savart / Helmholtz)
    // ========================================================================
    {
        const auto emPlate = solveElectrostatic2D("parallel_plate", 65, 10.0, 4.4);
        check(emPlate.ok && emPlate.relErrorPct < 0.5 && near(emPlate.maxEFieldVm, 10.0, 0.1),
              "EM 2D placas paralelas SOR vs analitico: err=" + std::to_string(emPlate.relErrorPct) + "%");
        // Poisson on 0 <= y <= 1 m: phi(y) = V*y + rho*y*(1-y)/(2*eps).
        // Check both source signs and a grounded pair, where W is nonzero
        // but 2W/V^2 cannot be used to determine the differential capacitance.
        constexpr double eps = 2.0 * 8.8541878128e-12;
        for (const double source : {8.0, -8.0}) {
            const double bias = source > 0.0 ? 2.0 : 0.0;
            const auto poisson = solveElectrostatic2D("parallel_plate", 65, bias, 2.0, eps * source);
            bool profile = poisson.ok && poisson.midlinePotentialV.size() == 65;
            for (int i = 0; i <= 64 && profile; ++i) {
                const double y = i / 64.0;
                profile = near(poisson.midlinePotentialV[i], bias*y + 0.5*source*y*(1.0-y), 1e-6);
            }
            const double exactEnergy = 0.5 * eps * (bias*bias + source*source / 12.0);
            check(profile && near(poisson.maxEFieldVm, bias + 4.0, 1e-5) &&
                      near(poisson.storedEnergyJm, exactEnergy, 3e-4 * exactEnergy) &&
                      near(poisson.capacitanceNumericalFm, eps, 1e-6 * eps),
                  "Poisson placas: perfil, campo de superficie, energia y C diferencial, rho/eps=" +
                      std::to_string(source) + " V/m^2");
        }
        check(!solveElectrostatic2D("coax", 65, 1.0, 2.0, eps).ok &&
                  !solveElectrostatic2D("parallel_plate", 65, 1.0, 0.0, eps).ok,
              "Poisson uniforme no omite carga en geometria o dielectrico incompatibles");
        const auto emCoax = solveElectrostatic2D("coax", 65, 10.0, 2.25);
        check(emCoax.ok && emCoax.relErrorPct < 4.0,
              "EM 2D coaxial SOR vs 2*pi*eps/ln(b/a): err=" + std::to_string(emCoax.relErrorPct) + "%");
        const auto zero = solveElectrostatic2D("parallel_plate", 65, 0., 4.4);
        const auto tiny = solveElectrostatic2D("parallel_plate", 65, -1e-12, 4.4);
        check(zero.ok && zero.maxEFieldVm == 0. && zero.storedEnergyJm == 0. &&
              tiny.ok && near(tiny.maxEFieldVm, 1.e-12, 1.e-18) &&
              near(zero.capacitanceNumericalFm, emPlate.capacitanceNumericalFm, 1e-18) &&
              near(tiny.capacitanceNumericalFm, emPlate.capacitanceNumericalFm, 1e-18) &&
              !solveElectrostatic2D("parallel_plate", 65, 10., 0.).ok,
              "Placas Laplace: capacitancia diferencial sin sesgo y con excitacion negativa de 1 pV");
        const double coaxSurface = 10. / (.25 * std::log(.85 / .25));
        check(near(emCoax.maxEFieldVm, coaxSurface, .01 * coaxSurface),
              "Coaxial: el campo maximo corresponde a la cara interna, no al contorno de Gauss");
        const auto emWire = solveMagnetostatic2D("wire", 5.0, 0.05, 1);
        check(emWire.ok && emWire.relErrorPct < 0.1,
              "EM Biot-Savart alambre recto vs mu0*I/(2*pi*r): err=" + std::to_string(emWire.relErrorPct) + "%");
        const auto micro = solveMagnetostatic2D("wire", -2., 5.e-5, 1);
        const auto off = solveMagnetostatic2D("loop", 0., .1, 1);
        check(micro.ok && near(micro.bCenterT, -.008, 8e-6) && off.ok && off.bCenterT == 0. &&
              !solveMagnetostatic2D("loop", 2., 0., 1).ok &&
              !solveMagnetostatic2D("loop", 2., .1, 0).ok,
              "Biot-Savart respeta signo, cero y 50 micrometros; no sustituye radio o espiras invalidos");
        const auto emLoop = solveMagnetostatic2D("loop", 2.0, 0.1, 50);
        check(emLoop.ok && emLoop.relErrorPct < 0.01,
              "EM Biot-Savart espira circular vs mu0*N*I/(2R): err=" + std::to_string(emLoop.relErrorPct) + "%");
        const auto emHelm = solveMagnetostatic2D("helmholtz", 2.0, 0.1, 100);
        check(emHelm.ok && emHelm.relErrorPct < 0.01 && emHelm.uniformityPct < 0.3,
              "EM Bobinas Helmholtz vs (4/5)^(3/2)*mu0*N*I/R: err=" + std::to_string(emHelm.relErrorPct) +
                  "%, uniformidad=" + std::to_string(emHelm.uniformityPct) + "%");
    }

    // ========================================================================
    // 7. Motor CC Acoplado (Electrico + Mecanico + Termico + Rotor Bloqueado)
    // ========================================================================
    {
        DcMotorParams mp;
        mp.vaV = 12.0; mp.loadTorqueNm = 0.05; mp.lockedRotorFault = false; mp.durationS = 2.0;
        const auto mNorm = simulateDcMotorCoupled(mp);
        check(mNorm.ok && mNorm.steadyOmegaRadS > 80.0 && !mNorm.thermalTrip &&
                  mNorm.energyBalanceResidualW < 0.05 && mNorm.efficiencyPct > 30.0,
              "Motor CC nominal: omega=" + std::to_string(mNorm.steadyOmegaRadS) +
                  " rad/s, resEnergia=" + std::to_string(mNorm.energyBalanceResidualW) + " W");

        mp.lockedRotorFault = true; mp.durationS = 10.0;
        const auto mStall = simulateDcMotorCoupled(mp);
        check(mStall.ok && mStall.steadyOmegaRadS == 0.0 && mStall.steadyBackEmfV == 0.0 &&
                  mStall.peakCurrentA > 5.0 && mStall.thermalTrip && mStall.finalTempC >= 130.0,
              "Motor CC rotor bloqueado: I_peak=" + std::to_string(mStall.peakCurrentA) +
                  " A, T_final=" + std::to_string(mStall.finalTempC) + " C -> thermalTrip=true");

        // Same nominal and locked-rotor durations as the lab/CLI.
        mp.loadTorqueNm = 0.01; mp.durationS = 2.0; mp.lockedRotorFault = false;
        const auto nominal = simulateDcMotorCoupled(mp);
        check(nominal.ok && !nominal.thermalTrip && near(nominal.steadyOmegaRadS, 114.9, 0.05) &&
                  near(nominal.steadyBackEmfV, mp.keVsRad * nominal.steadyOmegaRadS, 1e-9),
              "Motor 12 V / 0.01 Nm a 2 s: omega y fuerza contraelectromotriz");
        mp.lockedRotorFault = true; mp.durationS = 8.0;
        const auto blocked = simulateDcMotorCoupled(mp);
        check(blocked.ok && blocked.thermalTrip && near(blocked.finalTempC, 134.9, 0.05) &&
                  blocked.steadyOmegaRadS == 0.0 && blocked.mechanicalPowerW == 0.0,
              "Motor bloqueado a 8 s: temperatura de devanado sin potencia de eje");
        check(nominal.thermalTripTimeS < 0 && nominal.peakTempC > nominal.finalTempC &&
                  dcMotorToJson(nominal).find("\"thermalTripTimeS\":null") != std::string::npos &&
                  near(blocked.thermalTripTimeS, 7.549329076, 5e-6) &&
                  near(blocked.peakTempC, blocked.finalTempC, 1e-9),
              "Umbral de 130 C interpolado vs DOP853, sin fingir desconexion termica");
        auto coeff = mp;
        coeff.ktNmA *= 1.5;
        check(simulateDcMotorCoupled(coeff).ok, "Eje bloqueado: no hay conversion de potencia mecanica");
        coeff.lockedRotorFault = false;
        check(!simulateDcMotorCoupled(coeff).ok, "El eje libre no puede crear energia mediante Kt distinto de Ke");
        coeff.ktNmA = coeff.keVsRad * (1.0 + 1e-11);
        coeff.durationS = 0.01;
        coeff.tMaxC = coeff.tAmbC;
        const auto hotStart = simulateDcMotorCoupled(coeff);
        check(hotStart.ok && hotStart.thermalTrip && hotStart.thermalTripTimeS == 0.0,
              "Redondeo de constantes SI permitido y umbral termico inicial en t=0");

        // At 0.1 ms temperature has barely changed; compare against the RL step.
        mp.durationS = 0.0001;
        const auto pulse = simulateDcMotorCoupled(mp);
        const double expectedI = mp.vaV / mp.raOhms * (1.0 - std::exp(-mp.durationS * mp.raOhms / mp.laH));
        check(pulse.ok && near(pulse.steadyCurrentA, expectedI, 1e-6),
              "Motor no prolonga un pulso mas corto que dtS");
        const double tau = mp.laH / mp.raOhms;
        const double inputJ = mp.vaV * mp.vaV / mp.raOhms *
            (mp.durationS - tau * (1. - std::exp(-mp.durationS / tau)));
        check(near(pulse.electricalEnergyJ, inputJ, inputJ * 1e-5) &&
              near(pulse.magneticEnergyJ, .5 * mp.laH * expectedI * expectedI, inputJ * 1e-5) &&
              pulse.kineticEnergyJ == 0. && pulse.shaftWorkJ == 0. &&
              pulse.energyBalanceResidualW < 1e-4 && pulse.thermalBalanceResidualW < 1e-6,
              "Pulso RL: trabajo de la fuente almacenado en L y disipado en cobre, no un deficit de potencia");
        check(nominal.kineticEnergyJ > 10. && nominal.shaftWorkJ > 0. && nominal.viscousLossJ > 0. &&
              nominal.energyBalanceResidualW < 1e-4 && nominal.thermalBalanceResidualW < 1e-7 &&
              blocked.heatStoredJ > 400. && blocked.heatReleasedJ > 0. &&
              near(blocked.copperLossJ, blocked.heatStoredJ + blocked.heatReleasedJ, 1e-6),
              "Motor: conservacion de trabajo, calor y energia almacenada con rotor libre y bloqueado");
        mp.durationS = 200001 * mp.dtS;
        check(!simulateDcMotorCoupled(mp).ok, "Motor no trunca silenciosamente una simulacion larga");
        mp.durationS = 1.0; mp.cThJK = 0.0;
        check(!simulateDcMotorCoupled(mp).ok, "Motor rechaza capacidad termica nula");
    }

    // ========================================================================
    // 8. Convertidores Buck/Boost/Buck-Boost y Red Trifasica Y/Delta
    // ========================================================================
    {
        PowerConverterParams bp{"buck", 24.0, 0.5, 50000.0, 220e-6, 100e-6, 10.0};
        const auto buck = simulatePowerConverter(bp);
        check(buck.ok && buck.ccmMode && buck.voutAvgV > 11.0 && buck.voutAvgV < 12.1 && buck.efficiencyPct > 85.0,
              "Convertidor Buck 24V D=0.5: Vout=" + std::to_string(buck.voutAvgV) + " V, eta=" + std::to_string(buck.efficiencyPct) + "%");

        PowerConverterParams bst{"boost", 12.0, 0.5, 50000.0, 220e-6, 100e-6, 20.0};
        const auto boost = simulatePowerConverter(bst);
        check(boost.ok && boost.voutAvgV > 21.0 && boost.voutAvgV < 24.2 && boost.efficiencyPct > 80.0,
              "Convertidor Boost 12V D=0.5: Vout=" + std::to_string(boost.voutAvgV) + " V, eta=" + std::to_string(boost.efficiencyPct) + "%");

        PowerConverterParams step{"buck", 12.0, 0.5};
        const auto half = simulatePowerConverter(step);
        step.duty = 0.501;
        const auto edge = simulatePowerConverter(step);
        check(half.ok && half.ccmMode && near(half.voutAvgV, 5.715, 0.005) && edge.ok &&
                  near(edge.voutAvgV - half.voutAvgV, 0.0123, 0.0005) && edge.voutAvgV < edge.voutIdealV,
              "Buck 12V CCM: D=0.501 no se redondea al siguiente 1/40 del periodo");
        check(near(half.switchConductionLossW, 0.0083355871, 1e-5) &&
                  near(half.inductorCopperLossW, 0.0266606657, 2e-5) &&
                  near(half.diodeLossW, 0.1285547399, 1e-5) &&
                  near(half.capacitorEsrLossW, 0.0001982267, 7e-7) &&
                  half.powerBalanceResidualW < 1e-9,
              "Perdidas por elemento en CCM contra exponencial de matriz y cuadratura independientes");
        step.duty = 0.5; step.rLoadOhms = 150.0;
        const auto light = simulatePowerConverter(step);
        check(light.ok && !light.ccmMode && light.pOutW < light.pInW && light.pInW < 0.5 &&
                  near(light.iInductorAvgA, light.voutAvgV / step.rLoadOhms, 1e-6),
              "Buck DCM: carga ligera, corriente media consistente y balance de potencia pasivo");
        check(light.capacitorEsrLossW > 0 && light.powerBalanceResidualW < 1e-9 &&
                  near(light.pInW, light.pOutW + light.inductorCopperLossW + light.switchConductionLossW +
                       light.capacitorEsrLossW + light.diodeLossW + light.storedEnergyRateW, 1e-9),
              "DCM: el capacitor sigue disipando en ESR mientras el diodo esta apagado");
        step.rdsOnOhms = step.rLOhms = step.esrCOhms = step.vfDiodeV = 0.0;
        step.rLoadOhms = 220.0; // K=0.1 < D(1-D)^2, so even the boost is discontinuous.
        const double K = 2.0 * step.lH * step.fSwHz / step.rLoadOhms;
        for (const std::string topology : {"buck", "boost", "buck_boost"}) {
            step.topology = topology;
            const double gain = topology == "buck" ? 2.0 / (1.0 + std::sqrt(1.0 + 4.0 * K / (step.duty * step.duty))) :
                                topology == "boost" ? 0.5 * (1.0 + std::sqrt(1.0 + 4.0 * step.duty * step.duty / K)) :
                                step.duty / std::sqrt(K);
            const auto ideal = simulatePowerConverter(step);
            check(ideal.ok && !ideal.ccmMode && near(ideal.voutAvgV, step.vinV * gain, 0.01) &&
                      near(ideal.pInW, ideal.pOutW, 1e-5) && ideal.powerBalanceResidualW < 1e-9 &&
                      ideal.switchConductionLossW == 0 && ideal.inductorCopperLossW == 0 &&
                      ideal.capacitorEsrLossW == 0 && ideal.diodeLossW == 0,
                  topology + " DCM: ganancia analitica de bajo rizado y balance en circuito sin perdidas");
        }
        const auto invert = simulatePowerConverter({"buck_boost", 12.0, 0.5});
        check(invert.ok && invert.ccmMode && near(invert.voutIdealV, 12.0, 1e-9) &&
                  near(invert.voutAvgV, 11.05, 0.03) && invert.pInW > invert.pOutW,
              "Buck-boost inversor CCM: magnitud de salida, caida no ideal y perdidas");
        step.fSwHz = 0.0;
        check(!simulatePowerConverter(step).ok, "No reemplazar frecuencia PWM invalida por 1 kHz");

        const auto yBal = analyzeThreePhaseNetwork(208.0, 10.0, 0.0, 10.0, 0.0, 10.0, 0.0, false);
        check(yBal.ok && yBal.neutralCurrentA < 1e-9 && yBal.unbalancePct < 1e-6 &&
                  near(yBal.activePowerW, 208.0 * 208.0 / 10.0, 1e-3),
              "Red trifasica Y equilibrada: In=0 A, P=" + std::to_string(yBal.activePowerW) + " W exacto");

        const auto yUnbal = analyzeThreePhaseNetwork(208.0, 10.0, 0.0, 20.0, 0.0, 30.0, 0.0, false);
        check(yUnbal.ok && yUnbal.neutralCurrentA > 2.0 && yUnbal.unbalancePct > 20.0,
              "Red trifasica Y desequilibrada: In=" + std::to_string(yUnbal.neutralCurrentA) + " A, desbalance=" + std::to_string(yUnbal.unbalancePct) + "%");

        const double line120 = 120.0 * std::sqrt(3.0);
        const auto solid = analyzeThreePhaseNetwork(line120, 10, 0, 20, 0, 30, 0);
        check(solid.ok && !solid.floatingNeutral && !solid.deltaLoad && solid.neutralShiftRmsV == 0 &&
                  near(solid.vPhaseRmsV, 120, 1e-10) && near(solid.vBranchARmsV, 120, 1e-10) &&
                  near(solid.vBranchBRmsV, 120, 1e-10) && near(solid.vBranchCRmsV, 120, 1e-10) &&
                  near(solid.neutralCurrentA, std::sqrt(52.0), 1e-10) && near(solid.activePowerW, 2640, 1e-9),
              "Regresion trifasica: Y de cuatro hilos conserva neutro ideal y 120 V por rama");
        const auto isolated = analyzeThreePhaseNetwork(line120, 10, 0, 20, 0, 30, 0, false, true);
        check(isolated.ok && isolated.floatingNeutral && !isolated.deltaLoad &&
                  isolated.neutralCurrentA == 0 && isolated.kclResidualA < 1e-12 &&
                  near(isolated.neutralShiftRealV, 420.0 / 11.0, 1e-10) &&
                  near(isolated.neutralShiftImagV, -60.0 * std::sqrt(3.0) / 11.0, 1e-10) &&
                  near(isolated.neutralShiftRmsV, 39.3332866414, 1e-9) &&
                  near(isolated.vBranchARmsV, 82.361830203, 1e-8) &&
                  near(isolated.vBranchBRmsV, 136.254501783, 1e-8) &&
                  near(isolated.vBranchCRmsV, 149.975204562, 1e-8) &&
                  near(isolated.activePowerW, 25920.0 / 11.0, 1e-9) &&
                  threePhaseToJson(isolated).find("\"vPhaseRmsV\":null") != std::string::npos,
              "Y de tres hilos: el neutro flotante desplaza las tensiones de las cargas sin corriente de neutro");
        const auto isolatedBal = analyzeThreePhaseNetwork(208, 10, 0, 10, 0, 10, 0, false, true);
        check(isolatedBal.ok && isolatedBal.neutralShiftRmsV < 1e-12 &&
                  near(isolatedBal.activePowerW, yBal.activePowerW, 1e-9) &&
                  near(isolatedBal.iLineA, yBal.iLineA, 1e-12),
              "Y equilibrada: retirar el neutro no altera las corrientes ni la potencia");
        const auto lowZ = analyzeThreePhaseNetwork(208, 1e-12, 0, 100, 12, 150, -20, false, true);
        check(lowZ.ok && lowZ.kclResidualA < 1e-12 && lowZ.vBranchARmsV > 0 &&
                  near(lowZ.vBranchARmsV / 1e-12, lowZ.iLineA, 1e-10) &&
                  near(lowZ.vBranchBRmsV, 208, 1e-9) && near(lowZ.vBranchCRmsV, 208, 1e-9),
              "Y flotante con una rama de impedancia muy baja: sin cancelacion catastrofica de corriente");
        const auto singular = analyzeThreePhaseNetwork(208, 0, 10, 0, 10, 0, -5, false, true);
        check(!singular.ok && !singular.error.empty(), "Y flotante rechaza admitancia total nula");
        const auto incompatible = analyzeThreePhaseNetwork(208, 10, 0, 20, 0, 30, 0, true, true);
        check(!incompatible.ok && !incompatible.error.empty(), "Triangulo no admite neutro flotante");

        const auto delta = analyzeThreePhaseNetwork(208, 8, 6, 8, 6, 8, 6, true);
        check(delta.ok && delta.deltaLoad && delta.neutralCurrentA == 0.0 && near(delta.vPhaseRmsV, 208, 1e-10) &&
                  near(delta.iLineA, std::sqrt(3.0) * 20.8, 1e-9) && near(delta.powerFactor, 0.8, 1e-9) &&
                  near(delta.activePowerW, 3.0 * 20.8 * 20.8 * 8.0, 1e-7) &&
                  near(delta.reactivePowerVar, 3.0 * 20.8 * 20.8 * 6.0, 1e-7),
              "Triangulo inductivo: Vfase=Vlinea, Ilinea=raiz(3)*Ifase, P/Q y factor de potencia");
        const auto capacitive = analyzeThreePhaseNetwork(208, 0, -10, 0, -10, 0, -10, true);
        check(capacitive.ok && capacitive.powerFactorDefined && capacitive.powerFactor == 0.0 &&
                  capacitive.activePowerW == 0.0 && capacitive.reactivePowerVar < 0,
              "Triangulo capacitivo puro sin resistencia ficticia");
        for (bool isDelta : {false, true}) {
            const auto cancelled = analyzeThreePhaseNetwork(208, 0, 10, 0, 10, 0, -5, isDelta);
            const auto payload = threePhaseToJson(cancelled);
            check(cancelled.ok && cancelled.activePowerW == 0.0 && cancelled.iLineA > 1.0 &&
                      !cancelled.powerFactorDefined && std::isnan(cancelled.powerFactor) &&
                      payload.find("\"powerFactorDefined\":false") != std::string::npos &&
                      payload.find("\"powerFactor\":null") != std::string::npos,
                  "Reactancias compensadas: corrientes no nulas y FP neto no definido");
            const auto almost = analyzeThreePhaseNetwork(208, 0, 10, 0, 10, 0, -5.0000001, isDelta);
            check(almost.ok && almost.powerFactorDefined && almost.powerFactor == 0.0 &&
                      almost.reactivePowerVar > 1e-6 && almost.reactivePowerVar < 1e-3,
                  "Casi compensado pero resoluble: el FP neto cero es valido");
            const auto tiny = analyzeThreePhaseNetwork(1e-12, 8, 6, 8, 6, 8, 6, isDelta);
            check(tiny.ok && tiny.powerFactorDefined && near(tiny.powerFactor, 0.8, 1e-12),
                  "Carga equilibrada pequena: sin umbral absoluto espurio de VA");
        }
        const auto floatingCancelled = analyzeThreePhaseNetwork(208, 0, 10, 0, 10, 0, -20, false, true);
        check(floatingCancelled.ok && !floatingCancelled.powerFactorDefined && floatingCancelled.iLineC > 1.0 &&
                  floatingCancelled.kclResidualA < 1e-9,
              "Estrella aislada compensada no singular: FP neto no definido, KCL valida");
        const auto shorted = analyzeThreePhaseNetwork(208, 0, 0, 10, 0, 10, 0, false);
        check(!shorted.ok && !shorted.error.empty() && threePhaseToJson(shorted).find(shorted.error) != std::string::npos,
              "Trifasico rechaza impedancia nula y devuelve diagnostico JSON");
    }

    // ========================================================================
    // 9. Microelectronica / VLSI CMOS VTC, Noise Margins, Elmore RC y DRC
    // ========================================================================
    {
        VlsiCmosParams vp;
        const auto cmos = simulateVlsiCmosInverter(vp);
        // P_dyn = 0.5 * 20e-15 * 1.8^2 * 500e6 = 16.2 uW
        check(cmos.ok && cmos.vmV > 0.75 && cmos.vmV < 1.05 && cmos.nmlV > 0.5 && cmos.nmhV > 0.5 &&
                  near(cmos.dynamicPowerW, 16.2e-6, 1e-9) && cmos.elmoreDelayPs > 10.0 && cmos.drcPassed,
              "VLSI CMOS 130nm: VM=" + std::to_string(cmos.vmV) + " V, NML=" + std::to_string(cmos.nmlV) +
                  " V, NMH=" + std::to_string(cmos.nmhV) + " V, Elmore=" + std::to_string(cmos.elmoreDelayPs) + " ps");

        // Independent root solve with finite differences on the transfer curve.
        check(near(cmos.vmV, .884345202929, 1e-8) && near(cmos.vilV, .75964807670, 1e-7) &&
              near(cmos.vihV, 1.00826332672, 1e-7) && near(cmos.volV, .11621781702, 1e-7) &&
              near(cmos.vohV, 1.68410582904, 1e-7) && near(cmos.nmlV, .64343025968, 1e-7) &&
              near(cmos.nmhV, .67584250232, 1e-7) && near(cmos.elmoreDelayPs, 19.2, 1e-10),
              "CMOS: pendiente -1 en ambos umbrales y margenes con niveles de salida de peor caso");
        auto symmetric = vp;
        symmetric.wpUm = symmetric.wnUm;
        symmetric.vtpV = symmetric.vtnV;
        symmetric.kpUaV2 = symmetric.knUaV2;
        const auto sym = simulateVlsiCmosInverter(symmetric);
        check(sym.ok && near(sym.vmV, .9, 1e-12) && near(sym.vilV + sym.vihV, vp.vddV, 1e-12) &&
              near(sym.nmlV, sym.nmhV, 1e-12), "Inversor CMOS simetrico: VM=VDD/2 y margenes iguales");
        VlsiCmosParams vpBad = vp;
        vpBad.metalWidthNm = 100.0; // < 140 nm min rule
        const auto cmosBad = simulateVlsiCmosInverter(vpBad);
        check(cmosBad.ok && !cmosBad.drcPassed && !cmosBad.drcViolations.empty(),
              "VLSI DRC detecta violacion de ancho minimo metalico (100 nm < 140 nm)");
        vpBad.metalSpacingNm = 100.0;
        check(simulateVlsiCmosInverter(vpBad).drcViolations.size() == 2,
              "CMOS: informa ambas infracciones, ancho y espaciado");
        vpBad = vp;
        vpBad.vddV = .31;
        check(!simulateVlsiCmosInverter(vpBad).ok, "No simular inversor funcional con ambos canales cortados");
        vpBad = vp;
        vpBad.activityAlpha = 1.1;
        check(!simulateVlsiCmosInverter(vpBad).ok, "Actividad CMOS fuera de [0,1] rechazada");
        vpBad = vp;
        vpBad.wireSegments = 0;
        check(!simulateVlsiCmosInverter(vpBad).ok, "No convertir interconexion de cero segmentos en uno");
    }

    // ========================================================================
    // 10. Biomedica Educativa ECG (AD8232) y Banco de Fisica General II y III
    // ========================================================================
    {
        check(!simulateEcgAd8232(39., .08, 250.).ok && !simulateEcgAd8232(75., -.08, 250.).ok &&
              !simulateEcgAd8232(75., .08, 0.).ok && !simulateEcgAd8232(75., 1e200, 250.).ok,
              "ECG educativo: el motor y la CLI no corrigen silenciosamente entradas invalidas");
        const auto ecg = simulateEcgAd8232(75.0, 0.08, 250.0);
        check(ecg.ok && ecg.educationalOnly && !ecg.clinicallyValidated &&
                  ecg.bpmError < 1.5 && ecg.snrImprovementDb > 6.0,
              "ECG educativo AD8232 + Notch 60 Hz: BPM=" + std::to_string(ecg.measuredBpm) +
                  " (err=" + std::to_string(ecg.bpmError) + "), SNR+" + std::to_string(ecg.snrImprovementDb) + " dB");

        const auto shm = simulatePhysicsExperiment("shm", 1.0, 16.0, 0.4);
        check(shm.ok && near(shm.primaryMetric, 4.0, 1e-6) && shm.conservationVerified,
              "Fisica SHM amortiguado: omega0=4.0 rad/s y disipacion monotonica verificada");
        const auto vent = simulatePhysicsExperiment("venturi", 2.0, 2.0, 1000.0);
        check(vent.ok && near(vent.primaryMetric, 8.0, 1e-6) && near(vent.secondaryMetric, 30000.0, 1e-3) && vent.conservationVerified,
              "Fisica Venturi/Bernoulli: v2=8.0 m/s, DeltaP=30000 Pa");
        const auto carn = simulatePhysicsExperiment("carnot", 600.0, 300.0, 1000.0);
        check(carn.ok && near(carn.primaryMetric, 50.0, 1e-6) && near(carn.secondaryMetric, 500.0, 1e-6) && carn.conservationVerified,
              "Fisica Carnot: eta=50%, W=500 J, DeltaS=0");
        const auto opt = simulatePhysicsExperiment("optics", 30.0, 1.5, 0.1);
        check(opt.ok && near(opt.primaryMetric, 19.47122, 1e-3) && opt.conservationVerified,
              "Fisica Optica Snell + lente delgada exacta");

        const auto defaultShm = simulatePhysicsExperiment("shm");
        const auto lossless = simulatePhysicsExperiment("shm", 1.0, 16.0, 0.0);
        check(defaultShm.ok && near(defaultShm.secondaryMetric, 0.05, 1e-10) &&
                  lossless.ok && lossless.conservationVerified && near(lossless.tertiaryMetric, 8.0, 1e-6),
              "SHM: amortiguamiento por defecto se distingue de c=0 explicito");
        const auto normal = simulatePhysicsExperiment("optics", 0.0, 1.5, 0.1);
        check(normal.ok && near(normal.primaryMetric, 0.0, 1e-10) &&
                  near(normal.secondaryMetric, 1.0/6.0, 1e-9) && near(normal.tertiaryMetric, -2.0/3.0, 1e-9),
              "Incidencia normal y lente delgada: posicion e inversion de imagen");
        check(!simulatePhysicsExperiment("carnot", 200, 300, 1000).ok &&
                  !simulatePhysicsExperiment("venturi", 2, 0.5, 1000).ok &&
                  !simulatePhysicsExperiment("shm", -1, 16, 0.4).ok &&
                  !simulatePhysicsExperiment("optics", 70, 0.75, 0.1).ok,
              "Datos invalidos o reflexion total no se sustituyen por un caso de exito");

        // EM-I tutoria 8, problema 4. The reference solution rounds to 0.17/0.33 m;
        // use its exact fractions and the long-wire field, not the implementation.
        const auto wires = simulatePhysicsExperiment("wire_null", 2.0, 4.0, 0.5);
        check(wires.ok && wires.conservationVerified && wires.wireNull &&
              near(wires.primaryMetric, 1.0 / 6.0, 1e-14) && near(wires.secondaryMetric, 1.0 / 3.0, 1e-14) &&
              near(wires.tertiaryMetric, 0.0, 1e-18), "EM-I 8.4: cero interior a 1/6 y 1/3 m");
        check(wires.wireNull && near(wires.wireNull->by1T, 2.4e-6, 1e-18) &&
              near(wires.wireNull->by2T, -2.4e-6, 1e-18) &&
              near(wires.wireNull->biotSavartBy1T, 2.4e-6, 2.4e-9) &&
              near(wires.wireNull->biotSavartBy2T, -2.4e-6, 2.4e-9),
              "EM-I 8.4: campos de signo opuesto, cotejo Biot-Savart en teslas");
        const auto reverse = simulatePhysicsExperiment("wire_null", -2.0, -4.0, 0.5);
        check(reverse.ok && reverse.wireNull && near(reverse.primaryMetric, 1.0 / 6.0, 1e-14) &&
              near(reverse.secondaryMetric, 1.0 / 3.0, 1e-14) && near(reverse.wireNull->by1T, -2.4e-6, 1e-18) &&
              near(reverse.wireNull->by2T, 2.4e-6, 1e-18), "Invertir I1 e I2 invierte By pero no desplaza el cero");
        const auto swapped = simulatePhysicsExperiment("wire_null", 4.0, 2.0, 0.5);
        const auto equal = simulatePhysicsExperiment("wire_null", 3.0, 3.0, 0.8);
        check(swapped.ok && near(swapped.primaryMetric, 1.0 / 3.0, 1e-14) &&
              equal.ok && near(equal.primaryMetric, 0.4, 1e-14) && equal.wireNull &&
              near(equal.wireNull->by1T, 1.5e-6, 1e-18), "Intercambio de hilos y simetria en el punto medio");
        const auto opposite = simulatePhysicsExperiment("wire_null", 2.0, -4.0, 0.5);
        check(!opposite.ok && !opposite.conservationVerified && !opposite.wireNull &&
              opposite.error.find("no hay cero interior") != std::string::npos &&
              physicsBenchToJson(opposite).find("\"primaryMetric\":null") != std::string::npos,
              "Sentidos opuestos: sin cero interior ni distancia cero falsa");
        check(!simulatePhysicsExperiment("wire_null").ok &&
              !simulatePhysicsExperiment("wire_null", 0.0, 4.0, 0.5).ok &&
              !simulatePhysicsExperiment("wire_null", 2.0, 0.0, 0.5).ok &&
              !simulatePhysicsExperiment("wire_null", 2.0, 4.0, 0.0).ok &&
              !simulatePhysicsExperiment("wire_null", 2.0, 4.0, -0.5).ok &&
              !simulatePhysicsExperiment("wire_null", 2.0, 4.0, std::numeric_limits<double>::infinity()).ok &&
              !simulatePhysicsExperiment("wire_null", 1e-300, 1e300, 0.5).ok,
              "No inferir corrientes, huecos, entradas no finitas ni distancias infinitesimales");
        const auto wireJson = physicsBenchToJson(wires);
        check(wireJson.find("\"wireNull\":{") != std::string::npos &&
              wireJson.find("\"netByT\":") != std::string::npos && wireJson.find("EM-I") != std::string::npos &&
              physicsBenchToJson(shm).find("wireNull") == std::string::npos,
              "Resultado SI en el experimento de hilos, sin alterar otras respuestas");
    }

    // ========================================================================
    // 11. Timing Digital: Retardos, Setup/Hold Metastabilidad, Bus Contention y Glitches
    // ========================================================================
    {
        using lab::digital::Logic;
        const auto okT = analyzeDigitalTiming("74LS", 25.0, 10.0, {Logic::One, Logic::Z}, true);
        check(okT.ok && !okT.metastableOutput && okT.flipFlopQ == Logic::One &&
                  !okT.busContention && okT.resolvedBus == Logic::One &&
                  okT.staticHazardGlitch && near(okT.glitchWidthNs, 9.0, 1e-6),
              "Timing 74LS limpio: sin metastabilidad, tri-estado Z resuelto y glitch estatico 9 ns detectado");

        const auto badT = analyzeDigitalTiming("74LS", 10.0, 2.0, {Logic::Zero, Logic::One}, true);
        check(badT.ok && badT.setupViolation && badT.holdViolation && badT.metastableOutput &&
                  badT.flipFlopQ == Logic::X && badT.busContention && badT.resolvedBus == Logic::X,
              "Timing 74LS negativo: violacion setup/hold -> Q=X metastable y contencion de bus 0+1 -> X");
    }

    // ========================================================================
    // 12. Casos Negativos y Frontera (Validacion Estricta)
    // ========================================================================
    {
        check(!synthesizePassive({"X", 1000.0}).ok, "Sintetizador rechaza tipo pasivo invalido");
        check(!synthesizePassive({"R", -50.0}).ok, "Sintetizador rechaza resistencia negativa");
        check(!simulateFaultAndRepair("fault_inexistente").ok, "Motor de fallas rechaza ID desconocido");
        check(!expandIcToTransistors("IC_DESCONOCIDO").ok, "Expansion IC rechaza ID desconocido");
        check(!solveElectrostatic2D("invalido").ok, "EM 2D rechaza modo desconocido");
        check(!simulatePowerConverter({"buck", 24.0, 0.99}).ok, "Convertidor rechaza ciclo de trabajo fuera de rango");
        check(!simulatePhysicsExperiment("desconocido").ok, "Banco fisica rechaza experimento desconocido");
    }

    std::cout << "[SUMMARY] master_catalog_multidomain_v4_tests: " << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
