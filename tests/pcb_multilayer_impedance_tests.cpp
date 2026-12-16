// pcb_multilayer_impedance_tests — Verification of 2/4/6/8-layer FR-4 stackups,
// IPC-2141 / Hammerstad-Jensen microstrip & stripline impedance + inverse solvers,
// multilayer A* router, differential-pair serpentine length matching, TL431 TO-92
// footprint option, and KiCad 10 `kicad-cli pcb drc` (0 violations on 6- and 8-layer boards).
#include "lab_circuit.h"
#include "schematics/kicad_exporter.h"
#include "schematics/pcb_impedance.h"
#include "schematics/pcb_router.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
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

void checkExportedCoupledPair(const std::string& board, double target, double h, double wantWidth, double wantGap) {
    struct Trace { double x1, y1, x2, y2, w; };
    std::array<std::vector<Trace>, 2> pair;
    std::istringstream input(board);
    for (std::string line; std::getline(input, line); ) {
        Trace t{};
        int net = 0;
        if (std::sscanf(line.c_str(), " (segment (start %lf %lf) (end %lf %lf) (width %lf) (layer \"F.Cu\") (net %d)",
                        &t.x1, &t.y1, &t.x2, &t.y2, &t.w, &net) == 6 && (net == 1 || net == 2)) {
            pair[net - 1].push_back(t);
        }
    }
    if (pair[0].empty() || pair[1].empty()) {
        check(false, "Exported board has two measurable copper legs");
        return;
    }
    const auto separation = [](double a1, double a2, double b1, double b2) {
        return std::max(0.0, std::max(std::min(a1, a2), std::min(b1, b2)) -
                             std::min(std::max(a1, a2), std::max(b1, b2)));
    };
    double minGap = std::numeric_limits<double>::infinity(), trunkGap = 0.0, trunkSpan = 0.0;
    for (const auto& p : pair[0]) for (const auto& n : pair[1]) {
        const double w = .5 * (p.w + n.w);
        minGap = std::min(minGap, std::hypot(separation(p.x1,p.x2,n.x1,n.x2),
                                           separation(p.y1,p.y2,n.y1,n.y2)) - w);
        if (p.y1 != p.y2 || n.y1 != n.y2) continue;
        const double span = std::min(std::max(p.x1,p.x2),std::max(n.x1,n.x2)) -
                            std::max(std::min(p.x1,p.x2),std::min(n.x1,n.x2));
        if (span > trunkSpan) {
            trunkSpan = span;
            trunkGap = std::fabs(p.y1 - n.y1) - w;
        }
    }
    bool widthsOk = true;
    std::array<double, 2> lengths{};
    for (std::size_t i = 0; i < pair.size(); ++i) for (const auto& t : pair[i]) {
        widthsOk &= t.w >= .20 && t.w <= .40 && std::fabs(t.w - wantWidth) < .00011;
        widthsOk &= t.x1 == t.x2 || t.y1 == t.y2;
        lengths[i] += std::hypot(t.x2 - t.x1, t.y2 - t.y1);
    }
    const auto model = lab::schematics::calcDiffMicrostripImpedance(pair[0][0].w, trunkGap, h, .035, 4.4);
    check(widthsOk && minGap >= .20 - .00011 && std::fabs(trunkGap - wantGap) < .001 &&
              trunkSpan >= 25.0 && std::fabs(lengths[0] - lengths[1]) <= .05,
          "Exported pair preserves width, clearance, coupled span and skew",
          "gap=" + std::to_string(trunkGap) + " min_gap=" + std::to_string(minGap));
    check(model.ok && std::fabs(model.zDiffOhms - target) < .03 &&
              board.find("Zdiff modelo del tramo acoplado") != std::string::npos &&
              board.find("sin cotejo EM") != std::string::npos,
          "Recalculate nominal Zdiff from written PCB traces (not EM parity)",
          "target=" + std::to_string(target) + " model=" + std::to_string(model.zDiffOhms));
}

std::filesystem::path findKiCadCli() {
    std::vector<std::filesystem::path> cands;
    if (const char* up = std::getenv("USERPROFILE")) {
        cands.push_back(std::filesystem::path(up) / "AppData/Local/Programs/KiCad/10.0/bin/kicad-cli.exe");
        cands.push_back(std::filesystem::path(up) / "AppData/Local/Programs/KiCad/9.0/bin/kicad-cli.exe");
    }
    cands.push_back("C:/Program Files/KiCad/10.0/bin/kicad-cli.exe");
    cands.push_back("D:/DevTools/KiCad/10.0/bin/kicad-cli.exe");
    std::error_code ec;
    for (const auto& c : cands) {
        if (std::filesystem::is_regular_file(c, ec)) return c;
    }
    return {};
}
} // namespace

int main() {
    using namespace lab::schematics;

    // 1. Standard 2/4/6/8-layer FR-4 stackups sum to exact 1.600 mm
    for (int nL : {2, 4, 6, 8}) {
        const auto s = standardFr4Stackup(nL, 4.4, 0.02);
        check(s.copperLayers == nL && static_cast<int>(s.copperLayerNames.size()) == nL &&
                  std::abs(s.totalThicknessMm - 1.6) < 1e-6,
              "Standard FR-4 stackup sums to exact 1.600 mm",
              "layers=" + std::to_string(nL) + " thick=" + std::to_string(s.totalThicknessMm));
    }

    // 2. Microstrip & Stripline single-ended + differential impedance & inverse solvers
    {
        // Reference 50 Ohm microstrip on h=0.20mm FR4 er=4.4 t=0.035mm -> w ~ 0.365 mm
        const double w50 = solveMicrostripWidthMm(50.0, 0.20, 0.035, 4.4);
        const auto m50 = calcMicrostripImpedance(w50, 0.20, 0.035, 4.4);
        check(m50.ok && std::abs(m50.z0Ohms - 50.0) < 0.01 && w50 > 0.30 && w50 < 0.45,
              "50 Ohm microstrip inverse solver converges accurately",
              "w=" + std::to_string(w50) + "mm Z0=" + std::to_string(m50.z0Ohms) + " erEff=" + std::to_string(m50.erEff));

        // 75 Ohm microstrip must be narrower than 50 Ohm
        const double w75 = solveMicrostripWidthMm(75.0, 0.20, 0.035, 4.4);
        const auto m75 = calcMicrostripImpedance(w75, 0.20, 0.035, 4.4);
        check(m75.ok && std::abs(m75.z0Ohms - 75.0) < 0.01 && w75 < w50,
              "75 Ohm microstrip is narrower than 50 Ohm and hits exact Z0",
              "w=" + std::to_string(w75) + "mm Z0=" + std::to_string(m75.z0Ohms));

        // 50 Ohm stripline b=0.635mm FR4 er=4.4 t=0.035mm
        const double ws50 = solveStriplineWidthMm(50.0, 0.635, 0.035, 4.4);
        const auto s50 = calcStriplineImpedance(ws50, 0.635, 0.035, 4.4);
        check(s50.ok && std::abs(s50.z0Ohms - 50.0) < 0.01 && ws50 > 0.15 && ws50 < 0.40,
              "50 Ohm symmetric stripline inverse solver converges accurately",
              "w=" + std::to_string(ws50) + "mm Z0=" + std::to_string(s50.z0Ohms));

        // 90 Ohm USB differential microstrip on h=0.15mm, s=0.18mm
        const double wd90 = solveDiffMicrostripWidthMm(90.0, 0.18, 0.15, 0.035, 4.4);
        const auto dm90 = calcDiffMicrostripImpedance(wd90, 0.18, 0.15, 0.035, 4.4);
        check(dm90.ok && std::abs(dm90.zDiffOhms - 90.0) < 0.02 && dm90.zOddOhms < dm90.z0Ohms && dm90.zEvenOhms > dm90.z0Ohms,
              "90 Ohm USB differential microstrip solver hits Zdiff=90 Ohm (Zodd < Z0 < Zeven)",
              "w=" + std::to_string(wd90) + "mm Zdiff=" + std::to_string(dm90.zDiffOhms));

        // 100 Ohm LVDS differential stripline on b=0.435mm, s=0.18mm
        const double wds100 = solveDiffStriplineWidthMm(100.0, 0.18, 0.435, 0.035, 4.4);
        const auto ds100 = calcDiffStriplineImpedance(wds100, 0.18, 0.435, 0.035, 4.4);
        check(ds100.ok && std::abs(ds100.zDiffOhms - 100.0) < 0.02,
              "100 Ohm differential stripline solver hits Zdiff=100 Ohm",
              "w=" + std::to_string(wds100) + "mm Zdiff=" + std::to_string(ds100.zDiffOhms));
    }

    // 3. Multilayer A* router (6-layer and 8-layer with obstacle forcing inner-layer via transition)
    for (int nL : {6, 8}) {
        const auto st = standardFr4Stackup(nL);
        std::vector<RouterObstacle> obs = {{20.0, 5.0, 24.0, 35.0, 0, ""}}; // Blocks F.Cu completely across center
        std::vector<RouterNetRequest> reqs = {
            {"NET_A", 5.0, 12.0, 40.0, 12.0, 0, 0, 0.25},
            {"NET_B", 5.0, 20.0, 40.0, 20.0, 0, 0, 0.25},
        };
        const auto rr = routeMultilayerAStar(45.0, 40.0, 1.0, st.copperLayerNames, obs, reqs, 4.0);
        bool usedInnerLayer = false;
        for (const auto& seg : rr.segments) {
            if (seg.layer != "F.Cu") usedInnerLayer = true;
        }
        check(rr.ok && rr.routedNets == 2 && !rr.vias.empty() && usedInnerLayer,
              "Multilayer A* router routes around F.Cu keepout via inner copper layer",
              "layers=" + std::to_string(nL) + " segs=" + std::to_string(rr.segments.size()) +
              " vias=" + std::to_string(rr.vias.size()));
    }

    // 4. Differential-pair serpentine trombone length-matching
    {
        DiffPairRequest dpr;
        dpr.netPos = "USB_DP"; dpr.netNeg = "USB_DM"; dpr.layer = "F.Cu";
        dpr.traceWidthMm = 0.21; dpr.spacingMm = 0.18;
        dpr.startPx = 5.0; dpr.startPy = 10.0;
        dpr.startNx = 5.0; dpr.startNy = 14.0;
        dpr.endPx = 40.0; dpr.endPy = 10.0;
        dpr.endNx = 43.0; dpr.endNy = 14.0; // +3.0 mm longitudinal skew before serpentine matching!
        dpr.maxSkewMm = 0.05;
        const auto dr = routeDifferentialPair(dpr);
        check(dr.ok && dr.meanderBumps >= 1 && dr.skewMm <= 0.05,
              "Differential-pair serpentine trombone matches length within 0.05 mm",
              "lenP=" + std::to_string(dr.lengthPosMm) + " lenN=" + std::to_string(dr.lengthNegMm) +
              " skew=" + std::to_string(dr.skewMm) + " bumps=" + std::to_string(dr.meanderBumps));
    }

    // 5. TL431 TO-92 footprint option for REGULATOR
    {
        const auto opts = supportedKiCadFootprintsForKind("REGULATOR");
        const bool hasTo92 = std::find(opts.begin(), opts.end(), "Package_TO_SOT_THT:TO-92_Inline") != opts.end();
        check(hasTo92, "REGULATOR supports Package_TO_SOT_THT:TO-92_Inline (TL431)");
    }

    // 6. Export 6-layer & 8-layer .kicad_pcb (both bench and controlled-impedance diff-pair) and verify via kicad-cli DRC
    {
        checkExportedCoupledPair(exportControlledImpedanceKiCadPcb(6, 90.0, .20), 90.0, .15, .2412, .20);
        checkExportedCoupledPair(exportControlledImpedanceKiCadPcb(8, 90.0, .20), 90.0, .12, .2044, .20);
        checkExportedCoupledPair(exportControlledImpedanceKiCadPcb(8, 100.0, .20), 100.0, .12, .20, .509);
        bool rejected = false;
        try {
            (void)exportControlledImpedanceKiCadPcb(8, 130.0, .20);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "Infeasible 8-layer target is rejected instead of relabeling a clamped width");
    }
    {
        const auto outDir = std::filesystem::u8path("evidencias/interop/kicad_multilayer");
        std::error_code ec;
        std::filesystem::create_directories(outDir, ec);
        const auto bench = lab::makePresetBench(1);

        struct BoardCase { std::string name; std::string content; std::string reqLayer; };
        std::vector<BoardCase> boards = {
            {"bench_6layer.kicad_pcb", exportBenchKiCadPcb(bench, "Bench 6L", {}, 6), "\"In4.Cu\""},
            {"bench_8layer.kicad_pcb", exportBenchKiCadPcb(bench, "Bench 8L", {}, 8), "\"In6.Cu\""},
            {"diffpair_6layer.kicad_pcb", exportControlledImpedanceKiCadPcb(6, 90.0, 0.20, "USB 90 Ohm 6L"), "\"In4.Cu\""},
            {"diffpair_8layer.kicad_pcb", exportControlledImpedanceKiCadPcb(8, 100.0, 0.20, "LVDS 100 Ohm 8L"), "\"In6.Cu\""},
        };

        const auto kicadCli = findKiCadCli();
        for (const auto& bc : boards) {
            check(bc.content.find(bc.reqLayer) != std::string::npos &&
                      bc.content.find("(stackup") != std::string::npos,
                  ("Board S-expr declares " + bc.name + " inner layers & stackup").c_str());

            const auto pcbPath = outDir / bc.name;
            std::ofstream of(pcbPath, std::ios::binary | std::ios::trunc);
            of << bc.content;
            of.close();

            if (!kicadCli.empty()) {
                const auto drcJson = outDir / (bc.name + ".drc.json");
                const std::string cmd = "\"\"" + kicadCli.string() + "\" pcb drc --format json --severity-all "
                                        "--exit-code-violations --output \"" + drcJson.string() +
                                        "\" \"" + pcbPath.string() + "\" >nul 2>&1\"";
                const int rc = std::system(cmd.c_str());
                check(rc == 0, ("kicad-cli pcb drc 0 violations on " + bc.name).c_str(),
                      "exit_code=" + std::to_string(rc));
            }
        }

        // Also publish canonical 6-layer verification artifact at evidencias/pcb/board_6l.kicad_pcb
        const auto planPcbDir = std::filesystem::u8path("evidencias/pcb");
        std::filesystem::create_directories(planPcbDir, ec);
        const auto board6lPath = planPcbDir / "board_6l.kicad_pcb";
        {
            std::ofstream of(board6lPath, std::ios::binary | std::ios::trunc);
            of << boards[2].content; // 6-layer FR-4 controlled-impedance differential-pair board
        }
        if (!kicadCli.empty()) {
            const auto drc6 = planPcbDir / "board_6l.drc.json";
            const std::string cmd = "\"\"" + kicadCli.string() + "\" pcb drc --format json --severity-all "
                                    "--exit-code-violations --output \"" + drc6.string() +
                                    "\" \"" + board6lPath.string() + "\" >nul 2>&1\"";
            const int rc = std::system(cmd.c_str());
            check(rc == 0, "kicad-cli pcb drc 0 violations on evidencias/pcb/board_6l.kicad_pcb",
                  "exit_code=" + std::to_string(rc));
        }
    }

    std::printf("PCB_MULTILAYER_IMPEDANCE_TESTS: pass=%d fail=%d\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
