#include "curriculum/sha256.h"
#include "curriculum/software_compat.h"
#include "curriculum/tec_curriculum_catalog.h"
#include "curriculum/tec_resource_index.h"
#include "digital/digital_engine.h"
#include "ngspice_backend.h"
#include <algorithm>
#include <array>
#include <set>

#include <cmath>
#include <chrono>
#include <complex>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <numbers>
#include <string>

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++gPass;
    } else {
        ++gFail;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

} // namespace

int main() {
    using namespace lab::curriculum;

    // 1. SHA-256 FIPS 180-4 test vectors
    check(Sha256::hashString("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "SHA-256 empty string");
    check(Sha256::hashString("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 'abc'");
    check(Sha256::hashString("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
          "SHA-256 multi-block NIST vector");
    auto badHash = sha256File(std::filesystem::path("C:/nonexistent_path_tec_test_999999.bin"));
    check(!badHash.has_value(), "sha256File missing file returns error");

    // 2. Normalización Unicode NFD -> NFC y saneamiento de carnés
    const std::string nfdArea2 = "02 Electro\xCC\x81nica Analo\xCC\x81gica";
    check(TecResourceIndex::normalizeSpanishNfc(nfdArea2) == "02 Electr\xC3\xB3nica Anal\xC3\xB3gica",
          "NFD -> NFC Electronica Analogica");
    const std::string nfdArea4 = "04 Sen\xCC\x83""ales y Comunicaciones";
    check(TecResourceIndex::normalizeSpanishNfc(nfdArea4) == "04 Se\xC3\xB1""ales y Comunicaciones",
          "NFD -> NFC Senales y Comunicaciones");
    check(TecResourceIndex::sanitizeDisplayName("Examen_2021045678_Juan.pdf") == "Examen_[ID]_Juan.pdf",
          "Sanitize 10-digit student ID");

    // 3. Catálogo de 9 áreas y matriz de compatibilidad 08 Software
    const auto& areas = tecAreasCatalog();
    check(areas.size() == 9, "9 areas oficiales TEC San Carlos");
    check(findTecArea("01").has_value() && findTecArea("07").has_value() && findTecArea("09").has_value(),
          "Lookup de areas 01, 07, 09");
    check(!findTecArea("99").has_value(), "Area inexistente devuelve nullopt");

    const auto& compat = softwareCompatMatrix();
    check(compat.size() >= 10, "Matriz 08 Software con 10+ entradas");
    const std::string compatJson = softwareCompatToJson();
    check(compatJson.find("\"multisim14\"") != std::string::npos &&
          compatJson.find("\"simulink\"") != std::string::npos,
          "softwareCompatToJson contiene herramientas clave");

    // 4. Catálogo curricular unificado (14 EL-2110 preservados + expansión multi-área)
    const auto& cat = tecCurriculumCatalog();
    check(cat.size() >= 38, "Catalogo curricular unificado >= 38 experimentos");
    int legacyWrapped = 0;
    int area07Curated = 0;
    for (const auto& ex : cat) {
        if (!ex.legacyTecLabId.empty()) ++legacyWrapped;
        else if (ex.rubricTargets.empty()) {
            lab::LabBenchOutput solved;
            solved.ok = solved.dc.ok = true;
            const auto ungraded = evaluateCurriculumExperiment(ex.id, lab::LabBenchState{}, solved);
            check(!ungraded.passed && ungraded.totalCount == 0 && !ungraded.summary.empty(),
                  "A successful solver run without a rubric is not course credit: " + ex.id);
        }
        if (ex.areaCode == "07") {
            check(ex.sourceOrigin == SourceOrigin::CuratedBuiltin,
                  "Area 07 etiquetada explicitamente curated_builtin: " + ex.id);
            ++area07Curated;
        }
    }
    check(legacyWrapped >= 24 && legacyWrapped == lab::electronics::tecLabsCatalog().size(),
          "Envuelve cada montaje EL-2110, incluidos los diez casos nuevos de las guias 2 y 7 a 10");
    check(area07Curated == 3, "Area 07 incluye 3 plantillas curated_builtin");
    check(!makeCurriculumBench("exp_inexistente_xyz").has_value(),
          "makeCurriculumBench con id desconocido devuelve error");

    // 5. Ejecutar y evaluar TODOS los montajes EL-2110 envueltos + practicas base nuevas
    for (const auto& legacy : lab::electronics::tecLabsCatalog()) {
        auto bench = makeCurriculumBench(legacy.id);
        check(bench.has_value(), "makeCurriculumBench legacy OK: " + legacy.id);
        if (!bench) continue;
        auto out = lab::solveBench(*bench);
        check(out.ok, "solveBench legacy OK: " + legacy.id);
        auto ev = evaluateCurriculumExperiment(legacy.id, *bench, out);
        if (legacy.id == "lab7_divider_400" || legacy.id == "lab7_divider_800") {
            check(!ev.passed && ev.passedCount + 1 == ev.totalCount,
                  "evaluateCurriculumExperiment P7A refleja brecha Hantek/Agilent (9.41 vs 10 Vpp): " + legacy.id);
        } else {
            check(ev.passed, "evaluateCurriculumExperiment legacy PASS: " + legacy.id + " -> " + ev.summary);
        }
    }

    const std::vector<std::string> baseExperiments = {
        "cc_thevenin_maxpower", "analog_zener_regulator", "analog_bjt_ce_amp",
        "analog_cia_lpf_1st", "analog_cia_chebyshev_hp", "analog_cia_notch_krc",
        "analog_taller_stage_cond",
        "servicio_ley_ohm_potencia", "servicio_divisor_resistivo", "servicio_rc_filtro_basico"
    };
    for (const auto& eid : baseExperiments) {
        auto bench = makeCurriculumBench(eid);
        check(bench.has_value(), "makeCurriculumBench OK: " + eid);
        if (!bench) continue;
        auto out = lab::solveBench(*bench);
        check(out.ok, "solveBench OK: " + eid);
        auto ev = evaluateCurriculumExperiment(eid, *bench, out);
        if (!ev.passed) {
            for (const auto& cr : ev.checks) {
                std::cerr << "  [DETAIL] " << eid << " " << cr.metricId
                          << " expected=" << cr.expected << " measured=" << cr.measured
                          << " ok=" << cr.passed << " dc.conv=" << out.dc.converged
                          << " psuV=" << out.psuVout << " psu2V=" << out.psuCh2Vout << "\n";
                for (const auto& [nk, nv] : out.dc.nodeV)
                    std::cerr << "    node " << nk << " = " << nv << "\n";
            }
        }
        check(ev.passed, "evaluateCurriculumExperiment PASS: " + eid + " -> " + ev.summary);

        auto failed = out;
        failed.ok = false;  // stale numerical readings must not survive a solver failure
        auto invalid = evaluateCurriculumExperiment(eid, *bench, failed);
        check(!invalid.passed && invalid.passedCount == 0 && !invalid.checks.empty() &&
              !std::isfinite(invalid.checks.front().measured) &&
              lab::electronics::tecLabEvaluationToJson(invalid).find("\"measured\":null") != std::string::npos,
              "No approval or zero substitution after solver failure: " + eid);

        failed.ok = true;
        failed.dc.ok = false;
        check(!evaluateCurriculumExperiment(eid, *bench, failed).passed,
              "A failed operating point cannot be graded: " + eid);
        if (eid == "analog_cia_notch_krc") {
            auto absent = out;
            absent.ch2Connected = false;
            absent.ch2Acq.stats.vpp = 0.0;
            auto evMissing = evaluateCurriculumExperiment(eid, *bench, absent);
            check(!evMissing.passed && !evMissing.checks.empty() &&
                  !std::isfinite(evMissing.checks.front().measured),
                  "Disconnected CH2 is not a notch with zero output");
            auto silent = out;
            silent.ch1Acq.stats.vpp = silent.ch2Acq.stats.vpp = 0.0;
            std::fill(silent.ch1Acq.samples.begin(), silent.ch1Acq.samples.end(), 0.0);
            std::fill(silent.ch2Acq.samples.begin(), silent.ch2Acq.samples.end(), 0.0);
            check(!evaluateCurriculumExperiment(eid, *bench, silent).passed,
                  "A 0/0 transfer ratio cannot qualify");
            auto aliased = out;
            aliased.ch1Acq.aliased = true;
            check(!evaluateCurriculumExperiment(eid, *bench, aliased).passed,
                  "Aliased excitation cannot qualify a frequency response");
        } else if (eid == "servicio_divisor_resistivo") {
            auto invalidDmm = out;
            invalidDmm.dmmMain.overload = true;
            check(!evaluateCurriculumExperiment(eid, *bench, invalidDmm).passed,
                  "DMM overload cannot pass with a previous value");
            auto wrongMode = *bench;
            wrongMode.dmm.mode = "OHM";
            check(!evaluateCurriculumExperiment(eid, wrongMode, out).passed,
                  "A resistance reading is not a DC voltage");
        } else if (eid == "cc_thevenin_maxpower") {
            auto missingLoad = out;
            for (auto& item : missingLoad.compDiags) {
                if (item.id == "RL") item.id = "disconnected";
                else if (item.id == "R2") item.thermal.powerW = .009;
            }
            check(!evaluateCurriculumExperiment(eid, *bench, missingLoad).passed,
                  "Do not replace a missing load with the Thevenin divider");
        }
    }

    if (auto bench = makeCurriculumBench("electiva_vlsi_cmos_nand3")) {
        const auto id = bench->tecLabId;
        const auto before = lab::benchStateToJson(*bench);
        const auto ev = evaluateCurriculumExperiment(id, *bench, lab::solveBench(*bench));
        check(ev.passed && ev.passedCount == 8 && ev.totalCount == 8,
              "EL-5807 Tarea 1 3(a): NAND3 evaluates all eight switched MOSFET rows");
        if (!ev.passed) std::cerr << "[NAND3] " << ev.summary << '\n';
        check(lab::benchStateToJson(*bench) == before,
              "NAND3 switching leaves the active bench unchanged");
        std::set<std::string> holes;
        const auto occupy = [&](const std::string& ep) {
            return !ep.starts_with("H:") || holes.insert(ep).second;
        };
        bool fits = true;
        for (const auto& c : bench->comps) {
            for (const auto& pin : {c.a,c.b,c.c}) fits = occupy(pin) && fits;
        }
        for (const auto& w : bench->wires) fits = occupy(w.a) && occupy(w.b) && fits;
        fits = occupy(bench->dmm.probeR) && occupy(bench->dmm.probeB) && fits;
        check(fits, "NAND3 jumper, package and multimeter holes are distinct");
        auto bypass = *bench;
        auto shortMN3 = bypass.wires.front();
        shortMN3.id = "fixture_shunt_MN3";
        shortMN3.a = "H:0:22";
        shortMN3.b = "H:0:24";
        bypass.wires.push_back(shortMN3);
        check(!evaluateCurriculumExperiment(id, bypass, lab::solveBench(bypass)).passed,
              "NAND3 rejects bypassing its third NMOS despite a connected gate selector");
        auto absent = *bench;
        std::erase_if(absent.wires, [](const auto& w) { return w.id == "W16"; });
        check(!evaluateCurriculumExperiment(id, absent, lab::solveBench(absent)).passed,
              "NAND3 rejects a missing selector for C");
        const auto sticks = nand3StickDiagramToJson(*bench);
        check(sticks.find("\"schematicPartitionMatches\":true") != std::string::npos &&
              sticks.find("\"lvsPerformed\":false") != std::string::npos &&
              sticks.find("\"poly\":[{\"net\":\"A\",\"line\":[1,1,1,7]}") != std::string::npos &&
              sticks.find("\"diffusionContacts\":[[0,2],[2,2],[4,2],[6,2],[0,6],[6,6]]") != std::string::npos,
              "NAND3 §4 exports diffusion, poly, metal contacts and schematic partition without claiming LVS");
        const auto catalogJson = tecCurriculumToJson("06");
        check(catalogJson.find("\"stickDiagram\":" + sticks) != std::string::npos &&
              tecCurriculumToJson("01").find("\"stickDiagram\"") == std::string::npos,
              "NAND3 diagram is reachable through the existing curricular catalog export");
        auto open = *bench;
        std::erase_if(open.wires, [](const auto& w) { return w.id == "W12"; });
        check(nand3StickDiagramToJson(open).find("\"schematicPartitionMatches\":false") != std::string::npos,
              "NAND3 §4 net comparison rejects an open internal diffusion connection");
        auto inputShort = *bench;
        auto faultyWire = inputShort.wires.front();
        faultyWire.id = "fixture_join_A_B";
        faultyWire.a = "H:1:2"; faultyWire.b = "H:1:6";
        inputShort.wires.push_back(faultyWire);
        check(nand3StickDiagramToJson(inputShort).find("\"schematicPartitionMatches\":false") != std::string::npos,
              "NAND3 §4 net comparison rejects a short between different gate roles");
    } else {
        check(false, "EL-5807 NAND3 is exposed as an independent curriculum bench");
    }

    if (auto bench = makeCurriculumBench("electiva_vlsi_cmos_or3")) {
        const auto id = bench->tecLabId;
        const auto before = lab::benchStateToJson(*bench);
        const auto ev = evaluateCurriculumExperiment(id, *bench, lab::solveBench(*bench));
        check(ev.passed && ev.passedCount == 8 && ev.totalCount == 8,
              "EL-5807 Tarea 1 3(b): OR3 evaluates eight rows through NOR3 and inverter");
        if (!ev.passed) std::cerr << "[OR3] " << ev.summary << '\n';
        check(lab::benchStateToJson(*bench) == before,
              "OR3 switching leaves the active bench unchanged");
        std::set<std::string> holes;
        const auto occupy = [&](const std::string& ep) {
            return !ep.starts_with("H:") || holes.insert(ep).second;
        };
        bool fits = true;
        for (const auto& c : bench->comps)
            for (const auto& pin : {c.a,c.b,c.c}) fits = occupy(pin) && fits;
        for (const auto& w : bench->wires) fits = occupy(w.a) && occupy(w.b) && fits;
        fits = occupy(bench->dmm.probeR) && occupy(bench->dmm.probeB) && fits;
        check(fits, "OR3 package, wire and multimeter sockets are distinct");
        auto tied = *bench;
        auto stage = std::find_if(tied.wires.begin(), tied.wires.end(),
                                  [](const auto& w) { return w.id == "W20_NOR_to_inverter"; });
        if (stage != tied.wires.end()) stage->a = "H:0:33";  // Tie inverter input to VDD.
        check(stage != tied.wires.end() &&
              !evaluateCurriculumExperiment(id, tied, lab::solveBench(tied)).passed,
              "OR3 rejects replacing the interstage connection by a stuck inverter input");
        const auto sticks = or3StickDiagramToJson(*bench);
        check(sticks.find("\"schematicPartitionMatches\":true") != std::string::npos &&
              sticks.find("\"polyContacts\":[[11,4]]") != std::string::npos &&
              sticks.find("\"lvsPerformed\":false") != std::string::npos &&
              tecCurriculumToJson("06").find("\"stickDiagram\":" + sticks) != std::string::npos,
              "OR3 §4 exports the contact from NOR to inverter poly without claiming LVS");
        check(or3StickDiagramToJson(tied).find("\"schematicPartitionMatches\":false") != std::string::npos,
              "OR3 §4 stick partition rejects a tied interstage input");
    } else {
        check(false, "EL-5807 OR3 is exposed as an independent curriculum bench");
    }

    if (auto bench = makeCurriculumBench("electiva_vlsi_cmos_aoi21")) {
        const auto id = bench->tecLabId;
        const auto before = lab::benchStateToJson(*bench);
        const auto ev = evaluateCurriculumExperiment(id, *bench, lab::solveBench(*bench));
        check(ev.passed && ev.passedCount == 8 && ev.totalCount == 8,
              "EL-5807 Tarea 1 3(d): AOI21 evaluates all eight switched MOSFET rows");
        if (!ev.passed) std::cerr << "[AOI21] " << ev.summary << '\n';
        check(lab::benchStateToJson(*bench) == before,
              "AOI21 switching leaves the active bench unchanged");
        std::set<std::string> holes;
        const auto occupy = [&](const std::string& ep) {
            return !ep.starts_with("H:") || holes.insert(ep).second;
        };
        bool fits = true;
        for (const auto& c : bench->comps)
            for (const auto& pin : {c.a,c.b,c.c}) fits = occupy(pin) && fits;
        for (const auto& w : bench->wires) fits = occupy(w.a) && occupy(w.b) && fits;
        fits = occupy(bench->dmm.probeR) && occupy(bench->dmm.probeB) && fits;
        check(fits, "AOI21 package, wire and multimeter sockets are distinct");
        auto fixedC = *bench;
        for (auto& c : fixedC.comps) {
            if (c.id == "MP3") c.b = "H:4:28";
            if (c.id == "MN3") c.b = "H:3:28";
        }
        auto shortC = fixedC.wires.front();
        shortC.id = "fixture_C_tied_low";
        shortC.a = "H:0:24"; shortC.b = "H:0:28";
        fixedC.wires.push_back(shortC);
        check(!evaluateCurriculumExperiment(id, fixedC, lab::solveBench(fixedC)).passed,
              "AOI21 rejects a hard-tied C transistor gate pair although the selector still moves");
        const auto sticks = aoi21StickDiagramToJson(*bench);
        check(sticks.find("\"schematicPartitionMatches\":true") != std::string::npos &&
              sticks.find("{\"net\":\"P1\",\"lines\":[[0,3,4,3]") != std::string::npos &&
              sticks.find("\"lvsPerformed\":false") != std::string::npos &&
              tecCurriculumToJson("06").find("\"stickDiagram\":" + sticks) != std::string::npos,
              "AOI21 §4 exports the duplicated diffusion net joined by metal without claiming LVS");
        auto shorted = *bench;
        auto shortInternal = shorted.wires.front();
        shortInternal.id = "fixture_P1_Y";
        shortInternal.a = "H:1:1"; shortInternal.b = "H:1:17";
        shorted.wires.push_back(shortInternal);
        check(aoi21StickDiagramToJson(fixedC).find("\"schematicPartitionMatches\":false") != std::string::npos &&
              aoi21StickDiagramToJson(shorted).find("\"schematicPartitionMatches\":false") != std::string::npos,
              "AOI21 §4 rejects both a tied gate pair and a short between P1 and Y");
    } else {
        check(false, "EL-5807 AOI21 is exposed as an independent curriculum bench");
    }

    if (auto bench = makeCurriculumBench("electiva_vlsi_cmos_mux4")) {
        const auto id = bench->tecLabId;
        const auto before = lab::benchStateToJson(*bench);
        const auto ev = evaluateCurriculumExperiment(id, *bench, lab::solveBench(*bench));
        check(ev.passed && ev.passedCount == 64 && ev.totalCount == 64,
              "EL-5807 Tarea 1 3(c): MUX4 solves 64 data-selector vectors with sixteen MOSFETs");
        if (!ev.passed) std::cerr << "[MUX4] " << ev.summary << '\n';
        check(lab::benchStateToJson(*bench) == before,
              "MUX4 switching leaves the active bench unchanged");
        std::set<std::string> holes;
        const auto occupy = [&](const std::string& ep) {
            return !ep.starts_with("H:") || holes.insert(ep).second;
        };
        bool fits = true;
        for (const auto& c : bench->comps)
            for (const auto& pin : {c.a,c.b,c.c}) fits = occupy(pin) && fits;
        for (const auto& w : bench->wires) fits = occupy(w.a) && occupy(w.b) && fits;
        fits = occupy(bench->dmm.probeR) && occupy(bench->dmm.probeB) && fits;
        for (int i = 0; i < 6; ++i)
            fits = occupy("H:" + std::to_string(2 + i % 2) + ":" + std::to_string(55 + i / 2)) && fits;
        check(fits && bench->comps.size() == 17 && bench->wires.size() == 57 && holes.size() == 170,
              "MUX4 has 170 distinct reserved holes including all six unused throws");
        auto swapped = *bench;
        const auto d0 = std::find_if(swapped.wires.begin(), swapped.wires.end(),
                                    [](const auto& w) { return w.id == "MX_D0_2"; });
        const auto d1 = std::find_if(swapped.wires.begin(), swapped.wires.end(),
                                    [](const auto& w) { return w.id == "MX_D1_2"; });
        if (d0 != swapped.wires.end() && d1 != swapped.wires.end()) std::swap(d0->b, d1->b);
        const auto broken = evaluateCurriculumExperiment(id, swapped, lab::solveBench(swapped));
        check(d0 != swapped.wires.end() && d1 != swapped.wires.end() && !broken.passed &&
              broken.totalCount == 64 && broken.passedCount == 48,
              "MUX4 detects 16 wrong vectors after interchanging only D0 and D1");
        auto incomplete = *bench;
        std::erase_if(incomplete.wires, [](const auto& w) { return w.id == "SEL5"; });
        check(!evaluateCurriculumExperiment(id, incomplete, lab::solveBench(incomplete)).passed,
              "MUX4 rejects the absence of the independent S1 input");
    } else {
        check(false, "EL-5807 MUX4 is exposed as an independent curriculum bench");
    }

    {
        const auto byCourse = tecCurriculumCourseToJson("EL-5807", "06");
        const auto all06 = tecCurriculumToJson("06");
        check(byCourse.starts_with("{\"ok\":true,\"courseQuery\":\"EL-5807\",\"count\":7,\"practices\":[") &&
              byCourse.find("\"area\":\"06\",\"courseCode\":\"EL-5807\",\"title\":") != std::string::npos,
              "EL-5807 course export retains legacy envelope, records and area filter");
        bool identical = true;
        for (const auto* id : {"electiva_vlsi_cmos_nand3", "electiva_vlsi_cmos_or3", "electiva_vlsi_cmos_aoi21"}) {
            const auto bench = makeCurriculumBench(id);
            if (!bench) { identical = false; continue; }
            const auto stick = std::string(id) == "electiva_vlsi_cmos_nand3" ? nand3StickDiagramToJson(*bench) :
                std::string(id) == "electiva_vlsi_cmos_or3" ? or3StickDiagramToJson(*bench) : aoi21StickDiagramToJson(*bench);
            identical = identical && byCourse.find("\"stickDiagram\":" + stick) != std::string::npos &&
                        all06.find("\"stickDiagram\":" + stick) != std::string::npos;
        }
        check(identical, "EL-5807 course and area export preserve the same three canonical stick diagrams");
        check(tecCurriculumCourseToJson("EL-5807", "01") ==
                  "{\"ok\":true,\"courseQuery\":\"EL-5807\",\"count\":0,\"practices\":[]}" &&
              tecCurriculumCourseToJson("EL-5807\"") ==
                  "{\"ok\":true,\"courseQuery\":\"EL-5807\\\"\",\"count\":0,\"practices\":[]}",
              "Filtered course count matches emitted rows and user query is JSON escaped");
    }

    if (auto bench = makeCurriculumBench("electiva_vlsi_cmos_inverter")) {
        const auto id = bench->tecLabId;
        bench->psu.ch2Voltage = 2.50;  // no forced adjustment of the active bank
        const auto before = lab::benchStateToJson(*bench);
        const auto live = lab::solveBench(*bench);
        const auto ev = evaluateCurriculumExperiment(id, *bench, live);
        check(ev.passed && ev.passedCount == 8 && ev.totalCount == 8 && ev.vtc && ev.vtc->acquired &&
              ev.vtc->samples.size() == 41 && ev.vtc->backend == "mna" && ev.vtc->margins,
              "VTC active GPE CH2/GDM DCV: 41 points and eight rubric criteria");
        if (!ev.passed) std::cerr << "[VTC] " << ev.summary << '\n';
        check(lab::benchStateToJson(*bench) == before && bench->psu.ch2Voltage == 2.50,
              "VTC leaves the active bench and dial byte-for-byte unchanged");
        std::set<std::string> holes;
        const auto occupy = [&](const std::string& ep) { return !ep.starts_with("H:") || holes.insert(ep).second; };
        bool fits = true;
        for (const auto& c : bench->comps) fits = fits && occupy(c.a) && occupy(c.b) && occupy(c.c);
        for (const auto& w : bench->wires) fits = fits && occupy(w.a) && occupy(w.b);
        fits = fits && occupy(bench->dmm.probeR) && occupy(bench->dmm.probeB);
        check(fits && holes.size() == 20, "VTC physically distinct GDM, component and jumper sockets");
        const auto approx = [](double v, double ref, double tol) {
            return std::isfinite(v) && std::abs(v-ref) < tol;
        };
        if (ev.vtc && ev.vtc->samples.size() == 41 && ev.vtc->margins) {
            const auto& v = *ev.vtc;
            const auto& m = *v.margins;
            check(approx(m.vLowInV, 2.357555, .05) && approx(m.vHighInV, 3.064409, .05) &&
                  approx(m.vHighOutV, 4.650625, .05) && approx(m.vLowOutV, .282456, .05) &&
                  approx(m.lowMarginV, 2.075099, .05) && approx(m.highMarginV, 1.586216, .05),
                  "VTC matches the independent 50 milliohm, 100 kΩ / 10 MΩ DC load-line oracle");
            bool linked = true;
            for (std::size_t i = 0; i < v.samples.size(); ++i) {
                const auto& x = v.samples[i];
                linked = linked && approx(x.vinV, i*.125, 1.e-5) && x.gdmInputOhms == 1.e7;
            }
            check(linked && approx(v.samples[20].voutV, live.dmmMain.value, 1.e-6) &&
                  approx(v.samples[20].voutV, 4.4631, .0003) &&
                  v.samples.front().gdmRangeV == 5.0 && v.samples.back().gdmRangeV == .5,
                  "VTC uses the actual stepped excitation and AUTO range quantization");
            const auto json = lab::electronics::tecLabEvaluationToJson(ev);
            check(json.find("\"vtc\":{\"acquired\":true,\"requestedSamples\":41") != std::string::npos &&
                  json.find("\"output\":\"GDM DCV\"") != std::string::npos &&
                  json.find("\"margins\":{\"vilV\":") != std::string::npos,
                  "VTC is exposed to existing direct evaluation clients");
            std::cout << "[VTC] solver=" << v.backend << " points=" << v.samples.size()
                      << " elapsed_ms=" << v.elapsedMs << " nml_V=" << m.lowMarginV << " nmh_V=" << m.highMarginV << '\n';
        }

        // Setup mutations must fail even if an otherwise good live reading is supplied.
        const auto rejected = [&](const lab::LabBenchState& changed, const lab::LabBenchOutput& supplied) {
            const auto fail = evaluateCurriculumExperiment(id, changed, supplied);
            return !fail.passed && fail.passedCount == 0 && fail.vtc && !fail.vtc->acquired &&
                   fail.vtc->samples.empty() && !fail.vtc->margins && !fail.vtc->reason.empty() &&
                   std::all_of(fail.checks.begin(), fail.checks.end(), [](const auto& c) { return !std::isfinite(c.measured); });
        };
        for (const auto* wire : {"W4", "W5", "W6", "W7"}) {
            auto bad = *bench;
            std::erase_if(bad.wires, [&](const auto& w) { return w.id == wire; });
            check(rejected(bad, live), std::string("VTC rejects open return/drain/gate despite stale reading: ") + wire);
        }
        auto bad = *bench;
        bad.wires[4].a = bad.dmm.probeR; // duplicate a hole but leave electrical topology unchanged
        check(rejected(bad, live), "VTC rejects physically shared socket, not just wrong voltages");
        bad = *bench;
        bad.wires.push_back({"short", "H:2:1", "H:2:3"});
        check(rejected(bad, live), "VTC rejects shorted VOUT and VDD");
        bad = *bench; bad.comps[1].lifted = "c";
        check(rejected(bad, live), "VTC rejects NMOS source lifted");
        bad = *bench; bad.dmm.hold = true;
        check(rejected(bad, live), "VTC rejects held GDM readings");
        bad = *bench; bad.dmm.rel = true;
        check(rejected(bad, live), "VTC rejects relative readings");
        bad = *bench; bad.psu.mode = 1;
        check(rejected(bad, live), "VTC rejects tracking mode, not a second independent source");
        bad = *bench; bad.dmm.manualFullScale = .5; bad.psu.ch2Voltage = 5.0;
        const auto lowRangeLive = lab::solveBench(bad);
        check(lowRangeLive.dmmConnected && !lowRangeLive.dmmMain.overload && rejected(bad, lowRangeLive),
              "VTC sweep stops on GDM overload even when the currently connected point reads zero");
        bad = *bench; bad.dmm.manualFullScale = 50.;
        const auto highRange = evaluateCurriculumExperiment(id, bad, lab::solveBench(bad));
        check(highRange.passed && highRange.vtc && highRange.vtc->samples.size() == 41 &&
              std::all_of(highRange.vtc->samples.begin(), highRange.vtc->samples.end(), [](const auto& s) {
                  return s.gdmRangeV == 50.0 && s.gdmInputOhms == 11.1e6;
              }), "VTC keeps the 50 V GDM load and resolution rather than substituting AUTO");
        bad = *bench; bad.comps.back().nominal = bad.comps.back().actual = 33.;
        const auto wrongLoad = evaluateCurriculumExperiment(id, bad, lab::solveBench(bad));
        check(!wrongLoad.passed && wrongLoad.vtc && wrongLoad.vtc->acquired && wrongLoad.vtc->margins &&
              wrongLoad.vtc->samples.front().voutV > 4.75 && wrongLoad.vtc->margins->lowMarginV < 1.85,
              "VTC detects a 33 ohm load that passed the old single output test");
    } else {
        check(false, "VTC inverter practice is registered");
    }

    if (auto bench = makeCurriculumBench("ca_power_factor_correction")) {
        using Read = lab::electronics::TecAcLoadPower;
        const auto id = bench->tecLabId;
        std::set<std::string> holes;
        const auto occupy = [&](const std::string& ep) {
            return !ep.starts_with("H:") || holes.insert(ep).second;
        };
        bool fits = true;
        for (const auto& c : bench->comps) fits = occupy(c.a) && occupy(c.b) && fits;
        for (const auto& w : bench->wires) fits = occupy(w.a) && occupy(w.b) && fits;
        fits = occupy(bench->scope.tip1) && occupy(bench->scope.gnd1) &&
               occupy(bench->scope.tip2) && occupy(bench->scope.gnd2) && fits;
        check(fits && holes.size() == 14 && bench->comps.size() == 4 &&
              lab::rawNetOfEndpoint(bench->comps[1].b) == lab::rawNetOfEndpoint(bench->comps[2].a),
              "PF: fourteen physical sockets, with R and L joined by the underlying clip");
        const auto beforeState = lab::benchStateToJson(*bench);
        const auto live = lab::solveBench(*bench);
        const auto checked = evaluateCurriculumExperiment(id, *bench, live);
        const auto across = checked.powerFactor;
        // Independent phasor calculation. Both probes load the circuit;
        // CH1's shunt current is not included in the reported load power.
        const auto oracle = [](double c, double shunt = 20.0) {
            using Z = std::complex<double>;
            constexpr double w = 2.0*std::numbers::pi*60.0;
            const Z probe(1.0/10e6, w*10e-12);
            const Z cap = c == 0.0 ? Z{} : 1.0/Z(.2, -1.0/(w*c));
            const Z yLoad = 1.0/Z(100.0, w*.1) + cap + probe;
            const Z zInput = 1.0/(probe + 1.0/(shunt + 1.0/yLoad));
            const Z vCh1 = (5.0/std::sqrt(2.0))*zInput/(50.0+zInput);
            const Z vLoad = vCh1/(1.0 + shunt*yLoad);
            const Z current = vLoad*yLoad;
            const Z complexPower = vLoad*std::conj(current);
            return Read{std::abs(vLoad), std::abs(current), complexPower.real(), complexPower.imag(),
                        std::abs(complexPower), complexPower.real()/std::abs(complexPower)};
        };
        const auto matches = [](const Read& r, const Read& expected) {
            return r.cycles == 2 && r.sampleRateHz > 10e3 &&
                   std::abs(r.pW-expected.pW) < .00075 &&
                   std::abs(r.qVar-expected.qVar) < .00075 &&
                   std::abs(r.sVA-expected.sVA) < .00075 &&
                   std::abs(r.vRms-expected.vRms) < .01 &&
                   std::abs(r.iRms-expected.iRms) < .0005 &&
                   std::abs(r.pf-expected.pf) < .012 &&
                   std::abs(r.pf - r.pW/r.sVA) < 1.e-12;
        };
        check(checked.passed && checked.passedCount == 10 && checked.totalCount == 10 &&
              across && across->before && across->after && across->shuntOhms == 20.0 &&
              across->backend == "mna" && across->frequencyHz == 60.0 && across->reason.empty(),
              "PF: both steady GDS runs and all ten EL-2114 rubric criteria");
        if (!checked.passed) std::cerr << "[PF] " << checked.summary << '\n';
        check(lab::benchStateToJson(*bench) == beforeState,
              "PF: start from actual compensator and do not change bank when measuring baseline");
        if (across && across->before && across->after) {
            const auto& b = *across->before;
            const auto& a = *across->after;
            check(matches(b, oracle(0.0)) && matches(a, oracle(8.8e-6)),
                  "PF: P, signed Q, S, FP and RMS agree with independent 50 Ω / 10× loaded phasor oracle");
            check(b.qVar > .014 && std::abs(a.qVar) < .001 && a.pf - b.pf > .05,
                  "PF: capacitor reduces reactive load and raises the actual power factor");
            const auto json = lab::electronics::tecLabEvaluationToJson(checked);
            check(json.find("\"powerFactor\":{\"voltage\":\"GDS CH2 ADC\"") != std::string::npos &&
                  json.find("\"before\":{\"vRms\":") != std::string::npos &&
                  json.find("\"after\":{\"vRms\":") != std::string::npos &&
                  json.find("\"metricId\":\"pf:gain\"") != std::string::npos,
                  "PF: structured truthful metering report exposed to direct evaluation clients");
            std::cout << "[PF] solver=" << across->backend << " elapsed_ms=" << across->elapsedMs
                      << " before_W_var_VA_FP=" << b.pW << ',' << b.qVar << ',' << b.sVA << ',' << b.pf
                      << " after_W_var_VA_FP=" << a.pW << ',' << a.qVar << ',' << a.sVA << ',' << a.pf << '\n';
        }
        const auto eval = [&](const lab::LabBenchState& state) {
            return evaluateCurriculumExperiment(id, state, lab::solveBench(state));
        };
        const auto noReading = [&](const lab::LabBenchState& state, const lab::LabBenchOutput& out) {
            const auto r = evaluateCurriculumExperiment(id, state, out);
            const auto rpt = r.powerFactor;
            return !r.passed && r.passedCount == 0 && rpt && !rpt->before && !rpt->after &&
                   !rpt->reason.empty() && std::all_of(r.checks.begin(), r.checks.end(), [](const auto& check) {
                       return !std::isfinite(check.measured);
                   });
        };
        auto changed = *bench;
        changed.comps.pop_back(); // remove C only, preserving actual probes and terminals
        const auto uncompensated = lab::solveBench(changed);
        auto fail = evaluateCurriculumExperiment(id, changed, uncompensated);
        check(uncompensated.ok && std::abs(uncompensated.ch2Acq.stats.vpp - 6.2) < .35 &&
              !fail.passed && fail.passedCount == 4 && fail.powerFactor && fail.powerFactor->before &&
              !fail.powerFactor->after && !fail.powerFactor->reason.empty(),
              "PF: original Vpp-only false positive is not a corrected circuit");
        for (const double c : {4.4e-6, 17.6e-6}) {
            changed = *bench;
            changed.comps.back().actual = c; // do not read a sticker instead of the circuit
            fail = eval(changed);
            check(!fail.passed && fail.powerFactor && fail.powerFactor->after &&
                  matches(*fail.powerFactor->after, oracle(c)),
                  c < 8.8e-6 ? "PF: reject insufficient capacitance" : "PF: reject overcompensation with negative Q");
        }
        changed = *bench; changed.comps[0].actual = 22.0;
        const auto shunt = eval(changed);
        check(shunt.powerFactor && shunt.powerFactor->shuntOhms == 22.0 &&
              shunt.powerFactor->after && matches(*shunt.powerFactor->after, oracle(8.8e-6, 22.0)),
              "PF: current uses the actual shunt resistance, not its nominal value");
        changed = *bench;
        std::swap(changed.comps[1].kind, changed.comps[2].kind);
        std::swap(changed.comps[1].actual, changed.comps[2].actual);
        std::swap(changed.comps[1].nominal, changed.comps[2].nominal);
        for (auto& w : changed.wires) std::swap(w.a, w.b);
        check(eval(changed).passed, "PF: equivalent RL series order and replugged cable directions are accepted");
        changed = *bench; changed.scope.tip2 = changed.comps[3].a;
        check(noReading(changed, live), "PF: reject shared physical hole even on the same load net");
        changed = *bench; changed.scope.gnd2 = "H:4:12";
        check(noReading(changed, live), "PF: reject grounding the series RL midpoint");
        changed = *bench; changed.comps.back().b = "H:2:12";
        check(noReading(changed, live), "PF: reject capacitor across one component rather than the entire load");
        changed = *bench; changed.scope.screenAttn2 = 1;
        check(noReading(changed, live), "PF: reject mismatched screen/probe attenuation");
        changed = *bench; changed.scope.run = false;
        check(noReading(changed, live), "PF: stopped oscilloscope does not acquire new measurements");
        changed = *bench; changed.scope.sdiv = .001;
        check(noReading(changed, lab::solveBench(changed)), "PF: less than two whole periods is insufficient");
        auto invalid = live; invalid.ch2Acq.clipped = true;
        check(noReading(*bench, invalid), "PF: reject clipped acquisition despite plausible Vpp");
        invalid = live; invalid.ch1Acq.aliased = true;
        check(noReading(*bench, invalid), "PF: reject aliased acquisition");
        invalid = live; invalid.ch2Acq.dt *= 1.01;
        check(noReading(*bench, invalid), "PF: reject mismatched sampling clocks");
        invalid = live; invalid.solverCheck.fallbackUsed = true;
        check(noReading(*bench, invalid), "PF: do not grade a silent fallback");
        invalid = live; invalid.dc.ok = false;
        check(noReading(*bench, invalid), "PF: invalid DC operating point cannot be replaced by a baseline");
        invalid = live; invalid.tr.final.converged = false;
        check(noReading(*bench, invalid), "PF: require a valid transient operating point even with ADC samples");
        invalid = live; invalid.ch1Acq.samples = invalid.ch2Acq.samples;
        check(noReading(*bench, invalid), "PF: zero ADC differential cannot qualify via pre-ADC voltage");
        if (lab::probeNgspice().available) {
            changed = *bench; changed.solverBackend = "ngspice";
            const auto spice = eval(changed);
            check(spice.passed && spice.powerFactor && spice.powerFactor->backend.starts_with("ngspice") &&
                  spice.powerFactor->before && spice.powerFactor->after &&
                  matches(*spice.powerFactor->before, oracle(0.0)) && matches(*spice.powerFactor->after, oracle(8.8e-6)),
                  "PF: loaded ngspice shots use the same ADC and pass independent phasor targets");
            if (spice.powerFactor) std::cout << "[PF] solver=" << spice.powerFactor->backend
                                            << " elapsed_ms=" << spice.powerFactor->elapsedMs << '\n';
        } else {
            std::cout << "[PF] ngspice cross-check not executed: backend unavailable\n";
        }
    } else {
        check(false, "PF: EL-2114 compensation practice is registered");
    }

    if (auto bench=makeCurriculumBench("analog_cia_chebyshev_hp")) {
        using Z=std::complex<double>;
        const auto id=bench->tecLabId;
        const auto original=lab::benchStateToJson(*bench);
        const auto live=lab::solveBench(*bench);
        const auto hit=evaluateCurriculumExperiment(id,*bench,live);
        // Independent nodal elimination. Eliminate -IN first, then the
        // midpoint between capacitors, retaining Rout, Rin, finite open-loop
        // gain, probe burden, capacitor ESR and source Rs.
        const auto ref=[](double hz) {
            const double w=hz*2.*std::numbers::pi;
            const Z y=1./Z(.2,-1./(w*1e-8)), probe=Z(1.e-7,w*1e-11);
            constexpr double g=1e-4, gf=1./8422., gin=1./2e6, go=1./75., ag=1e5*go;
            const double bo=gf/(gf+g+gin), bp=gin/(gf+g+gin);
            const Z u=(y+g+gin*(1.-bp))/y, v=-gin*bo/y;
            const Z k=(g*u+gf*bp+ag*(1.-bp))/(g+gf+probe+go-g*v-gf*bo+ag*bo);
            const Z p=y/((2.*y+g)*(u+v*k)-y-g*k);
            const Z h=k*p;
            const Z vin=1./(1.+50.*(probe+y*(1.-(u+v*k)*p)));
            return std::pair{h,vin};
        };
        const auto compare=[&](const auto& r) {
            double worst=0.;
            for(const auto& pt:r.ac) {
                const auto expected=ref(pt.frequencyHz).first;
                const auto measured=std::polar(pt.gain,pt.phaseDeg*std::numbers::pi/180.);
                worst=std::max(worst,std::abs(measured/expected-1.));
            }
            return worst;
        };
        check(hit.passed && hit.passedCount==8 && hit.totalCount==8 && hit.filterResponse &&
              hit.filterResponse->ac.size()>=240 && hit.filterResponse->scopeBackend=="mna" &&
              hit.filterResponse->acBackend=="mna_ac",
              "Chebyshev: powered active stage, both ADC points and all eight rubric criteria");
        if (!hit.passed) std::cerr << "[Chebyshev] " << hit.summary << '\n';
        std::set<std::string> holes;
        const auto once=[&](const auto& p) {return !p.starts_with("H:") || holes.insert(p).second;};
        bool fits=true;
        for(const auto& c:bench->comps) for(auto p:{&c.a,&c.b,&c.c,&c.d,&c.e}) fits=once(*p)&&fits;
        for(const auto& w:bench->wires) fits=once(w.a)&&once(w.b)&&fits;
        fits=once(bench->scope.tip1)&&once(bench->scope.gnd1)&&once(bench->scope.tip2)&&once(bench->scope.gnd2)&&fits;
        check(fits && holes.size()==37 && live.psuCh1Connected && live.psuCh2Connected &&
              std::abs(live.psuVout-12.)<.01 && std::abs(live.psuCh2Vout-12.)<.01,
              "Chebyshev: 37 unique contacts and both real GPE rails");
        check(lab::benchStateToJson(*bench)==original, "Chebyshev: stopband copy never adjusts the active bank");
        if(const auto& r=hit.filterResponse; r && r->scopeStopband && r->scopePassband && !r->ac.empty()) {
            check(compare(*r)<.006, "Chebyshev: full AC magnitude and phase compared to loaded independent KCL");
            check(std::abs(r->scopeStopband->gain-std::abs(ref(250.).first))<.003 &&
                  std::abs(r->scopePassband->gain-std::abs(ref(1e4).first))<.035 &&
                  std::abs(r->scopeStopband->phaseDeg-std::arg(ref(250.).first)*180./std::numbers::pi)<3.5 &&
                  std::abs(r->scopePassband->phaseDeg-std::arg(ref(1e4).first)*180./std::numbers::pi)<2.,
                  "Chebyshev: loaded ADC measurements independently match both test bands");
            check(std::abs(2.*std::abs(ref(1e4).second)-live.ch1Acq.stats.vpp)<.15,
                  "Chebyshev: excitation is measured after the 50 ohm generator resistance");
            const auto json=lab::electronics::tecLabEvaluationToJson(hit);
            check(json.find("\"filterResponse\":{\"reference\":\"CH2 / CH1\"")!=std::string::npos &&
                  json.find("\"scopeStopband\":{\"frequencyHz\":250")!=std::string::npos &&
                  json.find("\"ac\":[{\"frequencyHz\":")!=std::string::npos,
                  "Chebyshev: recorded ADC samples and normalized sweep exposed through evaluation clients");
            std::cout << "[Chebyshev] solver=" << r->acBackend << " points=" << r->ac.size()
                      << " max_rel_pct=" << compare(*r)*100. << " elapsed_ms=" << r->elapsedMs << '\n';
        }
        auto changed=*bench;
        const auto rf=std::find_if(changed.comps.begin(),changed.comps.end(),[](const auto& c){return c.id=="Rf";});
        if(rf==changed.comps.end()) check(false,"Chebyshev: correct feedback resistor registered");
        else {
            rf->actual=6000.;
            const auto shot=lab::solveBench(changed);
            const auto wrong=evaluateCurriculumExperiment(id,changed,shot);
            check(shot.ok && std::abs(shot.ch2Acq.stats.vpp-3.8)<1.33 &&
                  !wrong.passed && wrong.filterResponse && wrong.filterResponse->ac.size()>=240 &&
                  std::any_of(wrong.checks.begin(),wrong.checks.end(),[](const auto& c){
                      return c.metricId=="filter_ac:ripple" && !c.passed;
                  }), "Chebyshev: wrong Rf still qualifies for old 10k Vpp but not the actual ripple");
        }
        const auto reject=[&](const auto& state,const auto& out) {
            const auto r=evaluateCurriculumExperiment(id,state,out);
            return !r.passed && r.passedCount==0 && r.filterResponse &&
                   !r.filterResponse->scopePassband && r.filterResponse->ac.empty();
        };
        changed=*bench; changed.psu.ch2On=false;
        check(reject(changed,live),"Chebyshev: reject an absent negative-rail supply even with stale scope data");
        changed=*bench; changed.scope.tip2="H:4:32";
        check(reject(changed,live),"Chebyshev: reject probe in the output pin's occupied hole, not the net");
        changed=*bench; changed.scope.gnd2="H:3:20";
        check(reject(changed,live),"Chebyshev: reject ground on a feedback contact");
        changed=*bench; changed.scope.tip2="H:1:20";
        check(reject(changed,live),"Chebyshev: feedback node does not stand in for the real output");
        auto invalid=live; invalid.ch2Acq.clipped=true;
        check(reject(*bench,invalid),"Chebyshev: clipped ADC is not a valid magnitude/phase measurement");
        invalid=live; invalid.ch1Acq.aliased=true;
        check(reject(*bench,invalid),"Chebyshev: reject aliased ADC");
        invalid=live; invalid.dc.ok=false;
        check(reject(*bench,invalid),"Chebyshev: bad operating-point flag cannot be replaced by a filter sweep");
        invalid=live; invalid.tr.final.converged=false;
        check(reject(*bench,invalid),"Chebyshev: reject unconverged transient even if top-level acquisition claims success");
        invalid=live; invalid.solverCheck.fallbackUsed=true;
        check(reject(*bench,invalid),"Chebyshev: skip the stopband and AC sweeps after a fallback");
        if(lab::probeNgspice().available) {
            changed=*bench; changed.solverBackend="ngspice";
            const auto ng=evaluateCurriculumExperiment(id,changed,lab::solveBench(changed));
            check(ng.passed && ng.filterResponse && ng.filterResponse->scopeBackend.starts_with("ngspice") &&
                  ng.filterResponse->acBackend=="ngspice" && ng.filterResponse->ac.size()>=240 &&
                  compare(*ng.filterResponse)<.006, "Chebyshev: ngspice loaded ADC and AC, without fallback");
            if(const auto& r=ng.filterResponse; r)
                std::cout << "[Chebyshev] solver=" << r->acBackend << " points=" << r->ac.size()
                          << " elapsed_ms=" << r->elapsedMs << '\n';
        }
    } else {
        check(false,"Chebyshev: EL-3216 practice is registered");
    }

    if (auto bench=makeCurriculumBench("analog_cia_notch_krc")) {
        const auto id=bench->tecLabId;
        const auto input=lab::benchStateToJson(*bench);
        const auto live=lab::solveBench(*bench);
        const auto hit=evaluateCurriculumExperiment(id,*bench,live);
        const auto checkValue=[](const auto& r,const std::string& key) {
            const auto row=std::find_if(r.checks.begin(),r.checks.end(),[&](const auto& c){return c.metricId==key;});
            return row==r.checks.end() ? std::numeric_limits<double>::quiet_NaN() : row->measured;
        };
        const auto agrees=[](const lab::electronics::TecFilterResponse& r) {
            // Anchors from independent KCL on the two loaded amplifiers:
            // A=100000, Rin=2 MΩ, Rout=75 Ω, ESR=.2 Ω, 50 Ω source,
            // both GDS probes 10 MΩ // 10 pF. Keep the post-shunt transfer
            // ratio CH2/CH1, not CH2 divided by the Hantek setpoint.
            using P=lab::electronics::TecFilterPoint;
            const std::array<P,5> target{{
                {100.,1.492352165,174.2320302}, {316.227766,1.415130973,160.6401650},
                {1000.,.000108314,133.9820270}, {3162.277660,1.415078884,-160.6391296},
                {10000.,1.492319997,-174.2316768}
            }};
            for(const auto& x:target) {
                const auto p=std::min_element(r.ac.begin(),r.ac.end(),[&](const auto& a,const auto& b){
                    return std::abs(a.frequencyHz-x.frequencyHz)<std::abs(b.frequencyHz-x.frequencyHz);
                });
                if(p==r.ac.end() || std::abs(p->frequencyHz-x.frequencyHz)>.03) return false;
                const auto a=std::polar(p->gain,p->phaseDeg*std::numbers::pi/180.);
                const auto b=std::polar(x.gain,x.phaseDeg*std::numbers::pi/180.);
                if(std::abs(a-b)>std::max(.000015,.0015*x.gain)) return false;
            }
            return true;
        };
        const auto full=[&](const auto& v,const std::string& expectedBackend) {
            const auto& r=v.filterResponse;
            return v.passed && v.passedCount==10 && v.totalCount==10 && r &&
                   r->scopeStopband && r->scopePassband && r->scopeUpperPassband &&
                   r->acBackend==expectedBackend && r->ac.size()>=240 && r->reason.empty() && agrees(*r);
        };
        check(full(hit,"mna_ac"),"Notch: active KRC, standalone ADC bands and AC anchors give ten pass criteria, MNA");
        if(!hit.passed) std::cerr << "[Notch] " << hit.summary << '\n';
        const auto& r=hit.filterResponse;
        if(r && r->scopeStopband && r->scopePassband && r->scopeUpperPassband) {
            check(r->scopeBackend=="mna" && r->scopeStopband->gain>.02 && r->scopeStopband->gain<.07 &&
                  !std::isfinite(r->scopeStopband->phaseDeg) && checkValue(hit,"filter_ac:notch_residual")<.0015 &&
                  r->scopePassband->phaseDeg>150. && r->scopeUpperPassband->phaseDeg< -150.,
                  "Notch: never claim AC phase/depth from the finite-resolution near-null ADC");
            const auto json=lab::electronics::tecLabEvaluationToJson(hit);
            check(json.find("\"scopeUpperPassband\":{\"frequencyHz\":4000")!=std::string::npos &&
                  json.find("\"scopeStopband\":{\"frequencyHz\":1000")!=std::string::npos &&
                  json.find("\"phaseDeg\":null")!=std::string::npos,
                  "Notch: bridge report distinguishes two flanks, the ADC null and modeled AC sweep");
            std::cout << "[Notch] solver=" << r->scopeBackend << " ac=" << r->acBackend
                      << " points=" << r->ac.size() << " ADC_floor=" << r->scopeStopband->gain
                      << " f0=" << checkValue(hit,"filter_ac:notch_f0")
                      << " f_lo=" << checkValue(hit,"filter_ac:notch_lo")
                      << " f_hi=" << checkValue(hit,"filter_ac:notch_hi")
                      << " Q=" << checkValue(hit,"filter_ac:notch_q") << " elapsed_ms=" << r->elapsedMs << '\n';
        }
        std::set<std::string> leaves;
        const auto once=[&](const auto& s){return !s.starts_with("H:") || leaves.insert(s).second;};
        bool fits=true;
        for(const auto& c:bench->comps) for(auto p:{&c.a,&c.b,&c.c,&c.d,&c.e}) fits=once(*p)&&fits;
        for(const auto& w:bench->wires) fits=once(w.a)&&once(w.b)&&fits;
        fits=once(bench->scope.tip1)&&once(bench->scope.gnd1)&&once(bench->scope.tip2)&&once(bench->scope.gnd2)&&fits;
        check(fits && leaves.size()==60 && live.psuCh1Connected && live.psuCh2Connected &&
              lab::benchStateToJson(*bench)==input,
              "Notch: 60 unique contacts, physical supplies, no mutation of the student's bench");
        auto changed=*bench;
        for(auto& c:changed.comps) {
            if(c.id=="Rf1") c.actual=2500.;
            if(c.id=="Rf2") c.actual=120000.;
        }
        const auto distorted=lab::solveBench(changed);
        const auto rejectWidth=evaluateCurriculumExperiment(id,changed,distorted);
        const double legacy=distorted.ch2Acq.stats.vpp/distorted.ch1Acq.stats.vpp;
        const auto& wrong=rejectWidth.filterResponse;
        check(distorted.ok && std::abs(legacy-.05)<=.15 && !rejectWidth.passed &&
              wrong && wrong->ac.size()>=240 && wrong->scopeStopband && wrong->scopeStopband->gain<.075 &&
              std::abs(wrong->ac.front().gain-1.49235)<.025 &&
              std::abs(checkValue(rejectWidth,"filter_ac:notch_q")-.68174)<.015 &&
              std::abs(checkValue(rejectWidth,"filter_ac:notch_lo")-506.74)<4. &&
              std::abs(checkValue(rejectWidth,"filter_ac:notch_hi")-1973.58)<7.,
              "Notch: a deeper center and same plateau still fail actual width/Q when gain is misdistributed");
        const auto reject=[&](const auto& state,const auto& out){
            const auto v=evaluateCurriculumExperiment(id,state,out);
            return !v.passed && v.passedCount==0 && v.filterResponse && v.filterResponse->ac.empty();
        };
        changed=*bench; changed.psu.on=false;
        check(reject(changed,live),"Notch: no grade for an unpowered active topology, even with stale ADC");
        changed=*bench; changed.scope.tip2="H:4:42";
        check(reject(changed,live),"Notch: no sharing the physical U2 output socket with the GDS");
        changed=*bench; changed.comps[4].b="H:0:27";
        check(reject(changed,live),"Notch: reject the passive capacitor return instead of U1 feedback");
        changed=*bench; changed.comps.resize(6); changed.comps[4].b="H:3:22";
        changed.wires.resize(2); changed.scope.tip2="H:1:11"; changed.scope.gnd2="H:2:22"; changed.psu.on=false;
        const auto passive=lab::solveBench(changed);
        check(passive.ok && std::abs(passive.ch2Acq.stats.vpp/passive.ch1Acq.stats.vpp-.05)<=.15 &&
              reject(changed,passive),"Notch: the passive Twin-T still passes the old amplitude gate but is not active KRC");
        auto invalid=live; invalid.dc.ok=false;
        check(reject(*bench,invalid),"Notch: no alternate capture on a failed DC operating point");
        invalid=live; invalid.solverCheck.fallbackUsed=true;
        check(reject(*bench,invalid),"Notch: no substitute sweep after fallback");
        invalid=live; invalid.ch2Acq.clipped=true;
        check(reject(*bench,invalid),"Notch: an ADC clip does not grade as a zero");
        if(lab::probeNgspice().available) {
            changed=*bench; changed.solverBackend="ngspice";
            const auto v=evaluateCurriculumExperiment(id,changed,lab::solveBench(changed));
            check(full(v,"ngspice") && v.filterResponse->scopeBackend.starts_with("ngspice") &&
                  v.filterResponse->scopeStopband->gain<.004, "Notch: ngspice and loaded ADC without fallback");
            if(const auto& a=v.filterResponse;a && a->scopeStopband)
                std::cout << "[Notch] solver=" << a->scopeBackend << " ac=" << a->acBackend
                          << " points=" << a->ac.size() << " ADC_floor=" << a->scopeStopband->gain
                          << " elapsed_ms=" << a->elapsedMs << '\n';
        }
    } else {
        check(false,"Notch EL-3216 is registered");
    }

    // 6. Prueba de escaneo fallback std::filesystem en carpeta temporal sintetica (sin _catalogo-claude)
    {
        namespace fs = std::filesystem;
        const fs::path temp = fs::canonical(fs::temp_directory_path());
        const fs::path tmpRoot = temp / ("tec_resource_index_fallback_test_" +
                                        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::error_code ec;
        if (!fs::create_directory(tmpRoot, ec) || fs::canonical(tmpRoot).parent_path() != temp) {
            std::cerr << "[FAIL] No se pudo crear un directorio de prueba propio\n";
            return 1;
        }
        fs::create_directories(tmpRoot / "01 Circuitos" / "EL-2110", ec);
        fs::create_directories(tmpRoot / "07 Cursos de Servicio", ec);
        {
            std::ofstream f(tmpRoot / "01 Circuitos" / "EL-2110" / "ejemplo.ms14", std::ios::binary);
            f << "synthetic_ms14_payload";
        }
        TecResourceIndex fbIdx;
        check(fbIdx.load(tmpRoot), "Fallback filesystem load OK");
        check(!fbIdx.summary().loadedFromCatalogCsv, "Fallback detecta ausencia de CSV");
        check(fbIdx.summary().totalFiles == 1, "Fallback cuenta 1 archivo sintetico");
        check(fbIdx.summary().areas.at("07").fileCount == 0, "Fallback Area 07 vacia (0 archivos)");
        auto prov = fbIdx.computeProvenance("01 Circuitos/EL-2110/ejemplo.ms14");
        check(prov.has_value() && prov->sha256 == Sha256::hashString("synthetic_ms14_payload"),
              "Fallback computeProvenance SHA-256 exacto");
        check(!sha256File(tmpRoot) && !fbIdx.computeProvenance("01 Circuitos"),
              "Un directorio no devuelve el SHA de un archivo vacio");
        check(!fbIdx.resolveOnDisk("../no-leer") && !fbIdx.resolveOnDisk("01 Circuitos/../01 Circuitos/EL-2110/ejemplo.ms14") &&
              !fbIdx.resolveOnDisk("C:/externo") && !fbIdx.resolveOnDisk("\\\\servidor\\archivo"),
              "El indice solo resuelve rutas relativas dentro de su copia");
        check(fbIdx.query({}, {}, {}, {}, false, 0).empty(), "Cero resultados pedidos, cero devueltos");

        // Inventario anterior al alta y baja de material en 07, ruta de disco NFD y
        // exportación Google Docs. Todos los datos son sintéticos y locales al test.
        const auto catDir = tmpRoot / "_catalogo-claude";
        const auto service = tmpRoot / "07 Cursos de Servicio";
        const auto nfd = service / fs::path(u8"Gui\u0301a_Ana_2021045678.m");
        const auto doc = tmpRoot / "08 Software" / "GUIA.docx";
        fs::create_directory(catDir);
        fs::create_directory(doc.parent_path());
        const auto write = [](const fs::path& p, const std::string& bytes) {
            std::ofstream f(p, std::ios::binary);
            f << bytes;
            check(f.good(), "Escritura de fixture sintetico");
        };
        write(nfd, "abc");
        write(doc, "docx");
        const std::string payload = "synthetic_ms14_payload";
        const std::string inv =
            "\xef\xbb\xbflinea,ruta_nfc,area_codigo,curso,seccion,tipo,es_carpeta,en_cola,tamano_bytes,estado_copia,sha256_local\r\n"
            "1,01 Circuitos/EL-2110/ejemplo.ms14,01,EL-2110,,circuito,0,1," + std::to_string(payload.size()) +
            ",verificada," + Sha256::hashString(payload) + "\r\n" +
            "2,07 Cursos de Servicio/Guía_Ana_2021045678.m,07,\"Grupo, Pérez\",Taller Rosa,codigo,0,1,3,verificada," +
            Sha256::hashString("abc") + "\r\n" +
            "3,08 Software/GUIA,08,,,documento_google_nativo,0,0,1024,verificada," +
            Sha256::hashString("docx") + "\r\n";
        const std::string queue = "puntaje,linea\r\n41,1\r\n77,2\r\n";
        const std::string summary = R"({"registros_validos":3,"carpetas":0,"archivos":3,"cola_total":2,"otra":[{"archivos":115},"cita \"",true,null,1.2e-3]})";
        write(catDir / "inventario.csv", inv);
        write(catDir / "cola_validacion.csv", queue);
        write(catDir / "resumen.json", summary);
        check(fbIdx.rescan() && fbIdx.summary().loadedFromCatalogCsv &&
              fbIdx.summary().catalogSummaryStatus == "consistent" &&
              fbIdx.summary().validationQueueStatus == "consistent" &&
              fbIdx.summary().localFileCount == 3 && fbIdx.summary().verifiedLocalCopies == 3,
              "Cotejo de inventario, cola por columna y resumen; sin contar carpetas auxiliares");
        auto found = fbIdx.query("07", "Grupo, Pérez", ".m");
        check(found.size() == 1 && found[0].queueScore == 77 && found[0].existsOnDisk &&
              !found[0].resolvedDiskPath.empty(), "La ruta que recibe Importar ya viene resuelta");
        check(fbIdx.query("07", "Pérez", ".m").empty() && fbIdx.query("07", {}, ".m", "Pérez").size() == 1,
              "El curso exige identidad exacta; el texto libre sigue aceptando coincidencias parciales");
        const auto alias = TecResourceIndex::publicResourceName("07 Cursos de Servicio/Guía_Ana_2021045678.m");
        const auto info = fbIdx.computeProvenance(alias);
        check(info && info->areaCode == "07" && info->curso == "Grupo, Pérez" &&
              info->seccion == "Taller Rosa" && info->bytes == 3 && info->catalogHashMatch.value_or(false) &&
              info->timestampUtc.ends_with("Z") && info->rutaNfc == "07 Cursos de Servicio/Guía_Ana_2021045678.m",
              "Alias público → ruta NFD real → procedencia privada NFC, bytes y SHA exactos");
        const auto report = fbIdx.queryToJson("07", {}, {}, {}, false, true) + fbIdx.summaryToJson(true);
        check(report.contains(alias) && !report.contains("Guía_Ana") && !report.contains("2021045678") &&
              !report.contains("Pérez") && !report.contains("Rosa") && !report.contains("tec_resource_index_fallback_test_"),
              "La consulta pública y su resumen no filtran nombre, carné, curso, sección o ruta privada");
        const auto exported = fbIdx.query("08", {}, ".docx");
        check(exported.size() == 1 && exported[0].sizeBytes == 4 && exported[0].existsOnDisk &&
              fbIdx.summary().areas.at("08").localFileCount == 1, "Exportación nativa vinculada por SHA sin duplicarla");
        write(nfd, "xyz");
        const auto changed = fbIdx.computeProvenance(alias);
        check(changed && changed->sha256 == Sha256::hashString("xyz") &&
              changed->catalogHashMatch.has_value() && !*changed->catalogHashMatch,
              "Una modificación de igual tamaño no hereda la identidad de la copia anterior");
        fs::remove(nfd);
        check(fbIdx.rescan() && fbIdx.summary().areas.at("07").localFileCount == 0 &&
              fbIdx.summary().missingCopies == 1 && !fbIdx.resolveOnDisk(alias),
              "Una copia borrada ya no figura local aunque siga marcada verificada en CSV");
        write(service / "otra.m", "alta");
        check(fbIdx.rescan() && fbIdx.rescan() && fbIdx.summary().areas.at("07").localFileCount == 1 &&
              fbIdx.summary().localFileCount == 3 && fbIdx.summary().verifiedLocalCopies == 2 &&
              fbIdx.summary().catalogSummaryStatus == "consistent", "Alta sin CSV idempotente, sin inventar cotejo SHA");
        check(sha256File(catDir / "inventario.csv").value_or("") == Sha256::hashString(inv) &&
              sha256File(catDir / "cola_validacion.csv").value_or("") == Sha256::hashString(queue) &&
              sha256File(catDir / "resumen.json").value_or("") == Sha256::hashString(summary),
              "El lector nunca modifica los tres archivos del catálogo");
        write(catDir / "resumen.json", R"({"archivos":99,"registros_validos":3,"carpetas":0,"cola_total":2})");
        write(catDir / "cola_validacion.csv", "linea,puntaje\n1,41\n99,77\n");
        check(fbIdx.rescan() && fbIdx.summary().catalogSummaryStatus == "mismatch" &&
              fbIdx.summary().validationQueueStatus == "mismatch" && fbIdx.summary().localFileCount == 3,
              "Detecta total desactualizado y cola de igual tamaño con líneas distintas");
        for (const std::string& bad : {summary + "x", std::string(R"({"copia":{"archivos":3}})"),
                                       summary.substr(0, summary.size() - 1) + ",\"archivos\":3}"}) {
            write(catDir / "resumen.json", bad);
            check(fbIdx.rescan() && fbIdx.summary().catalogSummaryStatus == "invalid",
                  "Resumen corrupto, anidado o duplicado no se confunde con conteos válidos");
        }
        write(catDir / "inventario.csv", "linea,otra_columna\n2,abc\n");
        check(fbIdx.rescan() && !fbIdx.summary().loadedFromCatalogCsv && fbIdx.summary().localFileCount == 3,
              "Cabecera incorrecta usa el escaneo local, sin filas residuales ni metadatos auxiliares");

        // Dos cursos cuyo nombre es prefijo del otro, dos formatos y área conflictiva.
        const auto signals = tmpRoot / fs::path(u8"04 Señales y Comunicaciones");
        const auto courseI = signals / fs::path(u8"Comunicaciones Ele\u0301ctricas I");
        const auto courseII = signals / fs::path(u8"Comunicaciones Eléctricas II");
        const auto sameCourseOtherArea = tmpRoot / fs::path(u8"05 Control/Comunicaciones Eléctricas I");
        for (const auto& folder : {courseI, courseII, sameCourseOtherArea}) {
            fs::create_directories(folder);
            write(folder / "uno.ms14", "sintetico");
        }
        write(courseI / "dos.ggb", "sintetico");
        const auto cc = tmpRoot / fs::path(u8"01 Circuitos/Circuitos Eléctricos en Corriente Continua");
        const auto ca = tmpRoot / fs::path(u8"01 Circuitos/Circuitos Eléctricos en Corriente Alterna");
        const auto pep = tmpRoot / fs::path(u8"02 Electrónica Analógica/Procesamiento Electrónico de Potencia");
        const auto old = tmpRoot / "01 Circuitos" / "EL-4201";
        for (const auto& folder : {cc, ca, pep, old}) {
            fs::create_directories(folder);
            write(folder / "muestra_2026012345.ms14", "sintetico");
        }
        check(fbIdx.rescan(), "Escaneo de cursos para filtros exactos");
        const auto one = fbIdx.query("04", " CE-I ", " MS14 ");
        check(one.size() == 1 && one.front().curso == "Comunicaciones Eléctricas I" &&
              fbIdx.query("04", "COMUNICACIONES ELÉCTRICAS I", ".MS14").size() == 1 &&
              fbIdx.query("04", "Comunicaciones Ele\xCC\x81" "ctricas I", ".ms14").size() == 1 &&
              fbIdx.query("04", "CE-II", ".ms14").size() == 1,
              "CE-I y CE-II son identidades distintas, aun con tildes NFD y variantes de mayúsculas");
        check(fbIdx.query("05", "CE-I").empty() &&
              fbIdx.query("04", "Comunicaciones").empty() &&
              fbIdx.query("04", "curso inexistente").empty() &&
              fbIdx.query("04", {}, ".ms14", "COMUNICACIONES ELÉCTRICAS I").size() == 2,
              "No reasigna un código a otra área ni mezcla cursos salvo en búsqueda libre");
        const auto selectedAlias = TecResourceIndex::publicResourceName("Comunicaciones Eléctricas I");
        const auto json = fbIdx.queryToJson("04", selectedAlias, {}, {}, false, true, 1);
        check(fbIdx.query("04", selectedAlias).size() == 2 &&
              json.contains("\"count\":1") && json.contains(selectedAlias) &&
              !json.contains("Comunicaciones Eléctricas I"),
              "Alias público de curso reutilizable sin publicar el nombre, con límite real");
        check(fbIdx.query("01", "EL2113", ".ms14").size() == 1 &&
              fbIdx.query("01", "EL-2113 Corriente Continua", ".ms14").size() == 1 &&
              fbIdx.query(" ALL ", "ALL", ".ms14").size() == 8,
              "Código y título curricular EL-2113 resuelven su carpeta real; ALL ignora filtros");
        const auto alternating = fbIdx.query("01", "EL-2114", ".ms14");
        const auto power = fbIdx.query({}, "EL4201", ".ms14");
        check(alternating.size() == 1 && alternating.front().curso == "Circuitos Eléctricos en Corriente Alterna" &&
              fbIdx.query("01", "EL-2114 Corriente Alterna", ".ms14").size() == 1 &&
              fbIdx.query("01", "EL-4201 Corriente Alterna", ".ms14").empty() &&
              fbIdx.query("02", "EL-2114", ".ms14").empty(),
              "EL-2114 corresponde a CA y no se reasigna por la etiqueta histórica");
        check(power.size() == 1 && power.front().areaCode == "02" &&
              power.front().curso == "Procesamiento Electrónico de Potencia" &&
              fbIdx.query("02", "PEP", ".ms14").size() == 1 &&
              fbIdx.query("01", "EL-4201", ".ms14").empty(),
              "EL-4201 corresponde a Potencia incluso ante una carpeta legado con el mismo código");
        const auto publicPower = fbIdx.queryToJson({}, "EL-4201", {}, {}, false, true);
        check(publicPower.contains("\"count\":1") && publicPower.contains("\"name\":\"recurso-") &&
              !publicPower.contains("muestra_2026012345") && !publicPower.contains("Procesamiento Electrónico de Potencia"),
              "La consulta pública de Potencia no expone nombre ni ruta");
        check(sha256File(courseI / "uno.ms14").value_or("") == Sha256::hashString("sintetico"),
              "La consulta por curso no modifica las fuentes");
        check(!fbIdx.load(tmpRoot / "ausente") && !fbIdx.computeProvenance("01 Circuitos/EL-2110/ejemplo.ms14"),
              "La recarga fallida invalida las rutas de la biblioteca previa");
        if (fs::canonical(tmpRoot).parent_path() == temp) fs::remove_all(tmpRoot, ec);
        check(!ec && !fs::exists(tmpRoot), "La prueba recoge sus propios archivos");
    }

    // 6b. Wired 3D benches for Diseño Lógico P2 (L298N+4 Servos) and Gray Counter 3D
    {
        auto bL298n = makeCurriculumBench("digital_arduino_i2c_servos");
        check(bL298n.has_value() && bL298n->comps.size() >= 6 && bL298n->wires.size() >= 6,
              "makeCurriculumBench('digital_arduino_i2c_servos') devuelve circuito cableado real (no vacio)");
        if (bL298n) {
            const auto out = lab::solveBench(*bL298n);
            check(out.ok, "digital_arduino_i2c_servos resuelve en MNA sin errores");
        }
        auto bGray = makeCurriculumBench("digital_gray_counter");
        check(bGray.has_value() && bGray->comps.size() >= 7 && bGray->wires.size() >= 4,
              "makeCurriculumBench('digital_gray_counter') devuelve contador Gray 3D con 3 LEDs y CI");
        if (bGray) {
            std::set<std::string> used;
            bool unique = true;
            auto insert = [&](const std::string& pin) {
                if (pin.starts_with("H:") && !used.insert(pin).second) unique = false;
            };
            for (const auto& c : bGray->comps)
                for (const auto* p : {&c.a, &c.b, &c.c, &c.d, &c.e}) insert(*p);
            for (const auto& w : bGray->wires) { insert(w.a); insert(w.b); }
            check(unique, "Gray: la fuente no comparte orificio con la patilla de masa del CI");

            using lab::digital::Logic;
            auto counter = lab::digital::DigitalCircuit::grayCounter(3);
            counter.drive("reset", Logic::One, 0);
            counter.drive("clk", Logic::Zero, 0);
            counter.drive("reset", Logic::Zero, 5);
            counter.run(6);
            constexpr unsigned sequence[] = {0, 1, 3, 2, 6, 7, 5, 4, 0};
            constexpr const char* pins[] = {"H:4:10", "H:4:16", "H:4:22"};
            for (unsigned step = 0; step <= 8; ++step) {
                if (step) {
                    counter.drive("clk", Logic::One, step*10);
                    counter.drive("clk", Logic::Zero, step*10 + 5);
                    counter.run(step*10 + 6);
                }
                const auto q = counter.bus("q", 3);
                for (unsigned bit = 0; bit < 3; ++bit) {
                    bGray->externalPinVoltages[pins[bit]] = q & (1u << bit) ? 5. : 0.;
                    bGray->externalPinResistances[pins[bit]] = 50.;
                }
                const auto out = lab::solveBench(*bGray);
                bool ok = out.ok && out.dc.ok && q == sequence[step];
                for (unsigned bit = 0; bit < 3; ++bit) {
                    const auto led = "LED_Q" + std::to_string(bit);
                    bool observed = false;
                    for (const auto& d : out.compDiags) if (d.id == led)
                        observed = (sequence[step] & (1u << bit)) ?
                            (d.currentA > .005 && d.currentA < .012) : std::abs(d.currentA) < 1e-6;
                    ok &= observed && out.dc.currents.contains(led);
                }
                const auto driver = out.externalPinMeasuredI.find(pins[0]);
                check(ok && driver != out.externalPinMeasuredI.end() && std::abs(driver->second) < 1e-5,
                      "Gray: 3 LED y Q0 sin contención, paso " + std::to_string(step));
            }
        }
    }

    // 7. Negativo: carpeta Drive inexistente
    {
        TecResourceIndex missing;
        check(!missing.load(std::filesystem::path("C:/nonexistent_tec_drive_dir_999999")),
              "load() devuelve false en ruta inexistente");
        check(!missing.summary().available, "summary().available == false en ruta inexistente");
        check(!missing.computeProvenance("01 Circuitos/nada.ms14").has_value(),
              "computeProvenance() falla limpio si no existe");
    }

    // 8. Prueba real solo lectura contra Recursos Drive TEC local (si esta presente en el equipo)
    if (auto driveRoot = TecResourceIndex::discoverDriveRoot()) {
        TecResourceIndex idx;
        check(idx.load(*driveRoot), "Carga real Recursos Drive TEC OK");
        const auto& s = idx.summary();
        check(s.available && s.loadedFromCatalogCsv, "Cargado desde _catalogo-claude/inventario.csv");
        check(s.catalogSummaryStatus == "consistent" && s.validationQueueStatus == "consistent",
              "Resumen y cola reales concuerdan con el inventario");
        check(s.localFileCount + s.missingCopies == s.totalFiles && s.areas.at("08").localFileCount == 7,
              "Copias locales y ausentes se contabilizan por separado, incluida la exportación Google Docs");
        int checkedSources = 0, matchedSources = 0;
        for (const auto& entry : idx.entries()) {
            if (!entry.inTechnicalQueue || entry.isFolder) continue;
            ++checkedSources;
            const auto source = idx.computeProvenance(entry.rutaNfc);
            if (entry.existsOnDisk && entry.queueScore > 0 && source && !entry.resolvedDiskPath.empty() &&
                source->bytes == entry.sizeBytes && source->catalogHashMatch.value_or(false))
                ++matchedSources;
        }
        std::cout << "[INFO] SHA-256 y rutas de la cola: " << matchedSources << "/" << checkedSources << "\n";
        check(checkedSources == 136 && checkedSources == matchedSources,
              "Todos los archivos técnicos en cola resuelven y coinciden en bytes/huella sin ejecutarlos");
        check(s.totalEntries >= 2130, "Total registros inventario >= 2130");
        check(s.totalFiles >= 1764, "Total archivos inventario >= 1764");
        check(s.technicalQueueCount == 136, "Cola tecnica = 136");
        check(s.areas.at("07").fileCount == 0, "Area 07 Cursos de Servicio reporta 0 archivos locales");
        check(idx.query("02", "", ".ms14").size() == 16, "16 .ms14 en Area 02");
        check(idx.query("03", "", ".ms14").size() == 23, "23 .ms14 en Area 03");
        check(idx.query("05", "", ".slx").size() == 9, "9 .slx en Area 05");
        check(idx.query("03", "", ".pdsprj").size() == 2, "2 .pdsprj en Area 03");
        check(idx.query("04", "", ".ggb").size() == 4, "4 .ggb en Area 04");
        check(idx.query("06", "", ".v").size() == 5, "5 .v en Area 06");
        check(idx.query("06", "", ".vcd").size() == 2, "2 .vcd en Area 06");
        check(idx.query("01", "EL-2113").size() == 29 && idx.query("01", "EL-2114").size() == 21 &&
              idx.query("01", "EL-4201").empty() && idx.query("02", "EL-4201").size() == 35 &&
              idx.query({}, "EL4201").size() == 35 &&
              idx.query("04", "CE-I").size() == 75 && idx.query("04", "CE-II").size() == 49 &&
              idx.query("05", "Control Automático").size() == 43 && idx.query("05", "EL-5409").size() == 13,
              "Cursos del inventario: CC=29, CA=21, Potencia=35, CE-I=75, CE-II=49, control=43 y laboratorio=13");

        // Verificar SHA-256 real sobre 06 Electivas/CATALOGO.pdf contra el hash del catalogo CSV
        auto provPdf = idx.computeProvenance("06 Electivas/CATALOGO.pdf");
        check(provPdf.has_value(), "Resolucion en disco de 06 Electivas/CATALOGO.pdf");
        if (provPdf) {
            check(provPdf->sha256 == "25149e1f50f34d78cd61439a9954c17b14e9621b4db8adbe9ecbb3bc8876e414",
                  "SHA-256 nativo coincide byte a byte con inventario.csv para CATALOGO.pdf");
        }

        // Verificar resolucion con tildes NFC/NFD en Area 02
        auto provMs14 = idx.computeProvenance(
            "02 Electr\xC3\xB3nica Anal\xC3\xB3gica/Circuitos Integrados Anal\xC3\xB3gicos/Simulaciones/Pasabajas_PrimerOrden.ms14");
        check(provMs14.has_value() && provMs14->bytes == 106503 && provMs14->sha256.size() == 64,
              "Resolucion NFC/NFD y SHA-256 de Pasabajas_PrimerOrden.ms14 (106503 B)");

        const std::string sumJson = idx.summaryToJson();
        check(sumJson.find("\"softwareCompat\"") != std::string::npos &&
              sumJson.find("\"technicalQueueCount\":136") != std::string::npos,
              "summaryToJson valido");
    } else {
        std::cout << "[INFO] Recursos Drive TEC no presente en este host; pruebas sobre Drive local omitidas.\n";
    }

    std::cout << "tec_curriculum_tests: " << gPass << " passed, " << gFail << " failed\n";
    return gFail == 0 ? 0 : 1;
}
