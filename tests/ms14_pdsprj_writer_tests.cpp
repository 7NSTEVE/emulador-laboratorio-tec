// ms14_pdsprj_writer_tests — Verification of PKWARE DCL packing, native .ms14
// writer/roundtrip (INFERRED), Proteus .pdsprj opt-in inferred label merging, and
// native .pdsprj binary writer/roundtrip (CDB7_SINGLE_ROOT + ISIS SCHEMATIC FILE).
#include "importers/ms14_importer.h"
#include "importers/pdsprj_importer.h"
#include "importers/pkware_blast.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {
int gPass = 0, gFail = 0;

void check(bool cond, const char* name, const std::string& detail = {}) {
    if (cond) {
        ++gPass;
        std::printf("[PASS] %s%s%s\n", name, detail.empty() ? "" : " | ", detail.c_str());
    } else {
        ++gFail;
        std::printf("[FAIL] %s%s%s\n", name, detail.empty() ? "" : " | ", detail.c_str());
    }
}
} // namespace

int main() {
    using namespace lab::importers;

    // 1. PKWARE DCL literal pack -> pkwareBlast exact byte roundtrip
    {
        const std::string sample = "<MSMElectronicsWorkbench><Project>Test 1234567890!@#$</Project></MSMElectronicsWorkbench>";
        std::span<const std::uint8_t> raw(reinterpret_cast<const std::uint8_t*>(sample.data()), sample.size());
        const auto dcl = pkwarePackLiterals(raw);
        const auto dec = pkwareBlast(dcl, 1u << 20);
        check(dec.has_value() && dec->size() == sample.size() &&
                  std::string(dec->begin(), dec->end()) == sample,
              "PKWARE DCL literal pack -> pkwareBlast exact roundtrip");

        const auto container = ms14PackXml(raw);
        const auto decXml = ms14Xml(container);
        check(decXml.has_value() && std::string(decXml->begin(), decXml->end()) == sample,
              "ms14PackXml -> ms14Xml container header & chunk roundtrip");
    }

    // 2. Native .ms14 export -> importMs14Bytes roundtrip on EL-2110 Lab 2 (divider) and Lab 8 (RC)
    {
        const auto st = lab::makePresetBench(1); // Lab 2 voltage divider (PSU + R1 + R2)
        const auto ms14 = exportMs14Bytes(st, "Voltage Divider");
        const auto rep = importMs14Bytes(ms14);
        check(rep.ok, "exportMs14Bytes(preset 1) decodes cleanly", rep.error);
        check(rep.unsupported.empty(), "exportMs14Bytes(preset 1) zero unsupported components",
              "mapped=" + std::to_string(rep.mapped.size()) + " unsup=" + std::to_string(rep.unsupported.size()));
        check(rep.mapped.size() >= 3, "exportMs14Bytes(preset 1) preserves PSU + resistors + GND");
        check(rep.spice.find("R") != std::string::npos && rep.spice.find("DC") != std::string::npos,
              "exportMs14Bytes(preset 1) produces valid SPICE netlist");
    }
    {
        auto st = lab::makePresetBench(1); // Start from divider and convert second resistor to 100nF capacitor
        if (st.comps.size() >= 2) {
            st.comps[1].kind = "C";
            st.comps[1].tag = "C1";
            st.comps[1].nominal = st.comps[1].actual = 1e-7;
        }
        const auto ms14 = exportMs14Bytes(st, "RC Low Pass");
        const auto rep = importMs14Bytes(ms14);
        check(rep.ok && rep.unsupported.empty(), "exportMs14Bytes(RC circuit) roundtrips cleanly",
              "mapped=" + std::to_string(rep.mapped.size()));
        bool hasC = false;
        for (const auto& [id, c] : rep.components) {
            if (c.family == "CAPACITOR" && c.valueSI && std::abs(*c.valueSI - 1e-7) < 1e-12) hasC = true;
        }
        check(hasC, "exportMs14Bytes(RC circuit) preserves exact 100nF capacitor SI value");
    }

    // 3. Native .pdsprj binary writer -> importPdsprjBytes roundtrip (including 3-way fanout junction!)
    {
        std::vector<PdsExportDevice> devs;
        devs.push_back({"S_A", "LOGICSTATE", {{"Q0", "START"}}});
        devs.push_back({"S_B", "LOGICSTATE", {{"Q0", "B_IN"}}});
        devs.push_back({"U1", "74LS08", {{"A", "START"}, {"B", "B_IN"}, {"Y", "N_AND"}}});
        devs.push_back({"U2", "74LS86", {{"A", "START"}, {"B", "N_AND"}, {"Y", "OUT_Y"}}});
        devs.push_back({"P_A", "LOGICPROBE", {{"D0", "START"}}});
        devs.push_back({"P_Y", "LOGICPROBE", {{"D0", "OUT_Y"}}});

        const auto pdsBytes = exportPdsprjDigitalBytes(devs, "Digital Logic Test");
        const auto rep = importPdsprjBytes(pdsBytes, "roundtrip_test.pdsprj", false);
        check(rep.ok && rep.binaryDecoded, "exportPdsprjDigitalBytes decodes CDB7 + ISIS DSN cleanly", rep.error);
        check(rep.release == "813" && rep.fileVer == "830" &&
                  rep.scripts == std::vector<std::string>{"PWRRAILS.DAT"} &&
                  rep.powerRails == std::vector<std::string>{"VCC=+5V", "GND=0V"} &&
                  !rep.teachingReference && rep.twinProvenance == "decoded_cdb_dsn_netlist",
              "Writer preserves 813/830 metadata, script, both rails and native provenance");
        check(rep.badEndpointCount == 0, "exportPdsprjDigitalBytes achieves exact 0 bad endpoints (degree-2 wires)",
              "wires=" + std::to_string(rep.wires.size()) + " junctions=" + std::to_string(rep.junctionCount));
        check(rep.junctionCount >= 1, "exportPdsprjDigitalBytes emits valid 0x01 junction for 3-pin net START");
        check(rep.decodedDigitalSimulated && rep.mappedDigitalInstances == devs.size(),
              "exportPdsprjDigitalBytes compiles and simulates all instances",
              "mapped=" + std::to_string(rep.mappedDigitalInstances));
        const auto itY = rep.decodedProbeFinalStates.find("OUT_Y");
        check(itY != rep.decodedProbeFinalStates.end() && itY->second == "1",
              "exportPdsprjDigitalBytes simulated logic output OUT_Y == 1 (START=1 XOR (1 AND 0))",
              itY == rep.decodedProbeFinalStates.end() ? "missing" : itY->second);
    }

    // 4. Synthetic UP-only pilot: real links for all controls, explicit
    // stimuli and X instead of secretly tying an open reset or ignoring it.
    {
        const std::vector<PdsExportDevice> fixture{
            {"UP_SRC", "LOGICSTATE", {{"Q0", "U_INPUT"}}},
            {"MR_SRC", "LOGICSTATE", {{"Q0", "R_INPUT"}}},
            {"LOAD_SRC", "LOGICSTATE", {{"Q0", "L_INPUT"}}},
            {"DOWN_SRC", "LOGICSTATE", {{"Q0", "D_INPUT"}}},
            {"U1", "74LS193", {{"UP", "U_INPUT"}, {"MR", "R_INPUT"}, {"LOAD", "L_INPUT"}, {"DOWN", "D_INPUT"},
                               {"Q0", "Q_A"}, {"Q1", "Q_B"}, {"Q2", "Q_C"}, {"Q3", "Q_D"}}},
            {"P0", "LOGICPROBE", {{"D0", "Q_A"}}},
            {"P1", "LOGICPROBE", {{"D0", "Q_B"}}},
            {"P2", "LOGICPROBE", {{"D0", "Q_C"}}},
            {"P3", "LOGICPROBE", {{"D0", "Q_D"}}},
        };
        const auto importFixture = [](const auto& fixture) {
            return importPdsprjBytes(exportPdsprjDigitalBytes(fixture, "Synthetic UP-only"), "counter_fixture.pdsprj", false);
        };
        const auto hasNote = [](const auto& report, const std::string& note) {
            for (const auto& [id, inst] : report.instances) {
                if (inst.model == "74LS193" && inst.mappingNote == note) return true;
            }
            return false;
        };
        const auto observed = [](const auto& report) {
            std::string states;
            for (const auto name : {"Q_A", "Q_B", "Q_C", "Q_D"}) {
                const auto it = report.decodedProbeFinalStates.find(name);
                states += it == report.decodedProbeFinalStates.end() ? "?" : it->second;
            }
            return states;
        };
        const auto pin = [](const auto& report, const std::string& ref, const std::string& name) -> const PdsPin* {
            for (const auto& [id, inst] : report.instances)
                if (inst.ref == ref)
                    for (const auto& candidate : inst.pins)
                        if (candidate.name == name) return &candidate;
            return nullptr;
        };
        const auto disconnected = [](const PdsPin* p) {
            return p && p->wireOffset == 0 && p->netName.empty();
        };
        const auto rep = importFixture(fixture);
        check(rep.ok && rep.binaryDecoded && rep.decodedDigitalSimulated &&
                  hasNote(rep, "seq:COUNTER4_74LS193_UP_ONLY_PILOT") &&
                  observed(rep) == "0001" && rep.unassignedPinCount == 0,
              "74LS193 controlled UP-only preview: eight rising edges after MR pulse give 8", observed(rep));
        const PdsPin tiedLow{"UP", "", 1, "GND"};
        const PdsPin namedButUnwired{"UP", "", 0, "GND"};
        check(!disconnected(&tiedLow) && !disconnected(&namedButUnwired),
              "74LS193 open-control oracle rejects a ground tie and a synthetic ground assignment");

        for (const auto& [pinIndex, name] : std::vector<std::pair<std::size_t, std::string>>{
                 {0,"UP"}, {1,"MR"}, {2,"LOAD"}, {3,"DOWN"}}) {
            auto opened = fixture;
            opened[4].pinNets[pinIndex].second.clear();
            const auto missing = importFixture(opened);
            check(missing.ok && missing.binaryDecoded && missing.unassignedPinCount == 2 &&
                      disconnected(pin(missing, "U1", name)) &&
                      disconnected(pin(missing, name + "_SRC", "Q0")) &&
                      missing.unsupportedDigitalInstances == 1 && observed(missing) == "xxxx" &&
                      hasNote(missing, "counter_74LS193_unresolved:open:" + name),
                  "74LS193 open control preserves disconnection and X", name + ": " + observed(missing));
        }

        auto shared = fixture;
        shared[4].pinNets[3].second = shared[4].pinNets[2].second;
        const auto ambiguous = importFixture(shared);
        const auto* load = pin(ambiguous, "U1", "LOAD");
        const auto* down = pin(ambiguous, "U1", "DOWN");
        const auto* loadSource = pin(ambiguous, "LOAD_SRC", "Q0");
        // LOAD appears before DOWN in the pilot: its other control peer
        // invalidates the source before the duplicate role can be visited.
        check(ambiguous.ok && ambiguous.binaryDecoded && ambiguous.unassignedPinCount == 1 &&
                  ambiguous.unsupportedDigitalInstances == 1 &&
                  load && down && loadSource && load->wireOffset && down->wireOffset && loadSource->wireOffset &&
                  load->netName == "L_INPUT" && down->netName == load->netName &&
                  loadSource->netName == load->netName && disconnected(pin(ambiguous, "DOWN_SRC", "Q0")) &&
                  hasNote(ambiguous, "counter_74LS193_unresolved:unverified_source:LOAD") &&
                  observed(ambiguous) == "xxxx",
              "74LS193 shared LOAD/DOWN cannot get conflicting pilot roles");
    }

    // 5. Real corpus .pdsprj strict vs opt-in inferred label resolution
    {
        const std::filesystem::path corpusPds =
            std::filesystem::u8path("Recursos Drive TEC/Tec San Carlos (copia parcial)/03 Sistemas Digitales/Diseño Lógico/Exámenes/P2/CONTADOR GRAY.pdsprj");
        std::error_code ec;
        if (std::filesystem::is_regular_file(corpusPds, ec)) {
            const auto strictRep = importPdsprj(corpusPds, false);
            const auto inferRep = importPdsprj(corpusPds, true);
            check(strictRep.ok && strictRep.binaryDecoded && !strictRep.labelMergesInferred,
                  "Corpus CONTADOR GRAY.pdsprj strict mode preserves unmerged explicit nets",
                  "explicit=" + std::to_string(strictRep.explicitNets.size()) +
                  " cand=" + std::to_string(strictRep.candidateNets.size()));
            check(inferRep.ok && inferRep.binaryDecoded && inferRep.labelMergesInferred &&
                      inferRep.twinProvenance == "inferred_label_merge" &&
                      inferRep.inferredMergedNetCount > 0,
                  "Corpus CONTADOR GRAY.pdsprj opt-in label merge marks INFERRED and reduces net islands",
                  "mergedDelta=" + std::to_string(inferRep.inferredMergedNetCount));
            bool hasInferredWarn = false;
            for (const auto& w : inferRep.warnings) {
                if (w.find("INFERRED") != std::string::npos) hasInferredWarn = true;
            }
            check(hasInferredWarn, "Corpus CONTADOR GRAY.pdsprj opt-in label merge emits explicit INFERRED warning");
        }
    }

    std::printf("MS14_PDSPRJ_WRITER_TESTS: pass=%d fail=%d\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
