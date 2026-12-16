// universal_interoperability_v3_tests — Pruebas integrales Plan v3:
// Universal Project IR (sin pérdida + round-trip L8), Matriz L1–L9, SPICE, LTspice .asc,
// KiCad .kicad_sch L8 round-trip, Touchstone RF .s1p/.s2p, GeoGebra dinámico + JS,
// Fusion 360 .f3d (ZIP/Zstd), Proteus .pdsprj real, Simulink .slx paquete OPC completo,
// arquitectura Python 7z biomédica (solo lectura), binarios ELF64/VVP/JAR/OOXML y
// auditoría completa de los 1,758 archivos del corpus local Drive TEC.

#include "curriculum/tec_resource_index.h"
#include "engine.h"
#include "importers/f3d_importer.h"
#include "importers/ggb_importer.h"
#include "importers/ms14_importer.h"
#include "importers/pdsprj_importer.h"
#include "importers/slx_importer.h"
#include "importers/stl_inspector.h"
#include "importers/universal_format_importers.h"
#include "lab_circuit.h"
#include "spice_netlist.h"
#include "project/interoperability_matrix.h"
#include "project/universal_project_ir.h"
#include "schematics/kicad_exporter.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace lab;
using namespace lab::importers;
using namespace lab::project;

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
    return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= tol;
}

} // namespace

int main() {
    // ========================================================================
    // 1. SPICE Netlist Import + Solve + Export + Universal IR Round-Trip (L8/L9)
    // ========================================================================
    {
        const std::string net =
            "* RC + Voltage Divider Test\n"
            "V1 in 0 DC 10 AC 1\n"
            "R1 in mid 1k\n"
            "R2 mid 0 1k\n"
            "C1 mid 0 100nF\n"
            ".op\n"
            ".ac dec 20 10 100k\n"
            ".end\n";
        const auto c = importSpiceNetlistText(net, "divider_rc.cir");
        check(c.ok && c.elements.size() == 4 && c.directives.size() >= 2,
              "SPICE import parsed V1, R1, R2, C1 + directives");
        const auto dc = solveDC(c.elements);
        check(dc.ok && near(dc.nodeV.at("mid"), 5.0, 1e-4),
              "SPICE imported divider DC V(mid) == 5.000 V");
        const auto ac = solveAC(c.elements, "V1", "mid", 10.0, 100000.0, 20);
        // Rth = 500 Ohm, C = 100 nF => fc = 1/(2*pi*500*100e-9) = 3183.10 Hz
        check(ac.ok && near(ac.cutoffMinus3DbHz, 3183.1, 60.0),
              "SPICE imported RC AC fc == 3183 Hz (got " + std::to_string(ac.cutoffMinus3DbHz) + ")");
        const std::string reExp = exportElementsToSpiceNetlist(c.elements);
        const auto c2 = importSpiceNetlistText(reExp, "reexport.cir");
        const auto dc2 = solveDC(c2.elements);
        check(c2.ok && dc2.ok && near(dc2.nodeV.at("mid"), 5.0, 1e-4),
              "SPICE export -> re-import preserves exact DC solution");

        std::span<const std::uint8_t> spBytes(reinterpret_cast<const std::uint8_t*>(net.data()), net.size());
        auto up = inspectBytesToUniversalProject(spBytes, "divider_rc.cir");
        check(up.ok && up.detectedFormat == "spice_netlist" && !up.compatibility.levels[8],
              "UniversalProject inspection cannot certify SPICE vendor parity");
        auto rt = verifyUniversalProjectRoundTrip(up, "R2", 3000.0);
        check(rt.ok && rt.losslessStructure && rt.editPreserved && rt.editsApplied == 1,
              "UniversalProject SPICE L8 edit + JSON round-trip lossless");
    }

    {
        // A literal label is not a wire. Exercise both export paths, including
        // collisions with case folding, punctuation and the codec's namespace.
        const std::vector<std::string> labels = {
            "0", "GND", "gnd", "COM", "vss", "Earth", "00", "A:B", "a_b",
            "Vin", "vin", "tec_n_474e44", "reg_int_1", "punto de prueba", "S1L", "s1l", "B2S12R", "b2s12r"};
        check(spiceSanitizeNode("S1L") == "s1l" && spiceSanitizeNode("B2S12R") == "b2s12r" &&
              spiceSanitizeNode("s1l") != "s1l" && spiceSanitizeNode("b2s12r") != "b2s12r",
              "SPICE preserves bench probe labels without merging user-named rails");
        std::vector<Element> bank;
        for (const auto& label : labels) {
            Element r;
            r.kind = Element::Kind::Resistor;
            r.id = "R" + std::to_string(bank.size() + 1);
            r.a = "in"; r.b = label; r.R = 1000.;
            bank.push_back(r);
        }
        for (const auto& deck : {buildSpiceNetlist(bank, 0., 0, true), exportElementsToSpiceNetlist(bank)}) {
            const auto back = importSpiceNetlistText(deck);
            bool exact = back.ok && back.nets.size() == labels.size() + 1 && back.elements.size() == labels.size();
            for (std::size_t i = 0; exact && i < labels.size(); ++i)
                exact = back.elements[i].a == "in" && back.elements[i].b == labels[i];
            check(exact && back.warnings.empty(), "SPICE transport preserves distinct rail labels and punctuation");
        }
        const std::string foreign = "* foreign\nR1 x GND 1k\nV1 x 0 5\nQ1 c b e qn\nE1 z 0 x y 10\n.end\n";
        const auto p = inspectBytesToUniversalProject(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(foreign.data()), foreign.size()), "rails.cir");
        check(p.ok && p.metadata.contains("spice_ground_aliases") && !p.warnings.empty() &&
              p.elements.size() == 4 && p.elements[0].pins[1] == "0" &&
              p.elements[2].pins == std::vector<std::string>{"c","b","e"} &&
              p.elements[3].pins == std::vector<std::string>{"z","0","x","y"},
              "SPICE IR reports external GND convention and retains ordered three/four-terminal pins");
        const auto badMap = importSpiceNetlistText(
            "* conflict\n* TEC-NODE-1 tec_n_41 A\nR1 A tec_n_41 1k\n.end\n");
        check(badMap.ok && !badMap.warnings.empty() && badMap.elements.front().a != badMap.elements.front().b,
              "SPICE map cannot silently join distinct nodes");
        const auto formal = importSpiceNetlistText(
            "* formal\n.subckt load in VSS\nR1 in VSS 1k\n.ends\nX1 sig local load\n.end\n");
        check(formal.ok && formal.elements.front().b == "local" && formal.warnings.empty(),
              "SPICE formal VSS is not an implicit wire to node 0");
    }

    {
        const std::string net =
            "* CMOS explicit Level 1 models\n"
            "VDD vdd 0 DC 5\n"
            "VIN in 0 DC 5\n"
            "MP1 out in vdd vdd L1P W=2u L=1u\n"
            "MN1 out in 0 0 L1N W=1u L=1u\n"
            ".model L1P PMOS (LEVEL=1 VTO=-1.2 KP=0.04 LAMBDA=0.02)\n"
            ".model L1N NMOS (VTO = 1.1 KP = 0.06 LAMBDA = 0.01)\n"
            ".end\n";
        const auto a=importSpiceNetlistText(net);
        check(a.ok && a.elements.size()==4 && a.unsupportedLines.empty(),
              "SPICE explicit Level-1 complementary MOSFETs parse");
        if (a.elements.size()==4) {
            const auto& p=a.elements[2];
            const auto& n=a.elements[3];
            check(p.kind==Element::Kind::Pmos && n.kind==Element::Kind::Nmos &&
                  p.a=="out" && p.b=="in" && p.c=="vdd" && n.c=="0",
                  "SPICE MOS preserves topology, terminal order and channel polarity");
            check(near(p.vth,1.2,0) && near(p.kp,0.08,1e-15) && near(p.lambda,0.02,0) &&
                  near(n.vth,1.1,0) && near(n.kp,0.06,1e-16) && near(n.lambda,0.01,0),
                  "SPICE MOS preserves explicit VTO/KP/LAMBDA and W/L scale");
            const auto exportNet=exportElementsToSpiceNetlist(a.elements);
            const auto b=importSpiceNetlistText(exportNet);
            check(b.ok && b.elements.size()==4 && b.unsupportedLines.empty() &&
                  exportNet.find("Unsupported")==std::string::npos &&
                  near(b.elements[2].kp,p.kp,0) && near(b.elements[3].vth,n.vth,0),
                  "SPICE CMOS export and reimport retains model parameters without unsupported comments");
            const auto sa=solveDC(a.elements);
            const auto sb=solveDC(b.elements);
            const auto va=sa.nodeV.find("out");
            const auto vb=sb.nodeV.find("out");
            check(sa.ok && sb.ok && va!=sa.nodeV.end() && vb!=sb.nodeV.end() &&
                  near(va->second,vb->second,1e-10) && va->second<0.01,
                  "SPICE explicitly modeled CMOS inverter DC survives round-trip");
        }
        const auto rejected=importSpiceNetlistText(
            "* no generic substitute\n"
            "R1 in 0 1000\n"
            "MX in gate 0 vbody LEVELONE\n"
            "MY in gate 0 0 ADVANCED\n"
            "MZ in gate 0 0 LEVELONE W=2u\n"
            ".model LEVELONE NMOS (LEVEL=1 VTO=1 KP=0.05)\n"
            ".model ADVANCED NMOS (LEVEL=8 VTO=1 KP=0.05)\n");
        check(rejected.ok && rejected.elements.size()==1 && rejected.unsupportedLines.size()==3,
              "SPICE unsupported MOS body, model level and incomplete dimensions reported");
        const auto preview=importSpiceNetlistText("* legacy preview\nM1 x gate 0 UNDECLARED\n");
        check(preview.ok && preview.metadata.contains("spice_mos_generic_without_model"),
              "SPICE legacy imported fallback is declared generic");
    }

    // ========================================================================
    // 2. LTspice .asc Schematic Import (wires, flags, T-junctions, symbols) -> MNA
    // ========================================================================
    {
        const std::string asc =
            "Version 4\n"
            "SHEET 1 880 680\n"
            "WIRE 16 16 144 16\n"
            "WIRE 144 16 144 32\n"
            "WIRE 144 112 144 144\n"
            "WIRE 144 224 144 256\n"
            "WIRE 16 96 16 256\n"
            "WIRE 16 256 144 256\n"
            "FLAG 144 256 0\n"
            "FLAG 144 128 mid\n"
            "SYMBOL voltage 16 0 R0\n"
            "SYMATTR InstName V1\n"
            "SYMATTR Value 12\n"
            "SYMBOL res 128 16 R0\n"
            "SYMATTR InstName R1\n"
            "SYMATTR Value 2k\n"
            "SYMBOL res 128 128 R0\n"
            "SYMATTR InstName R2\n"
            "SYMATTR Value 6k\n"
            "TEXT 0 300 Left 2 !.op\n";
        const auto c = importLtspiceAscText(asc, "divider_lt.asc");
        check(c.ok && c.elements.size() == 3 && !c.directives.empty(),
              "LTspice .asc parsed 3 symbols + directive");
        const auto dc = solveDC(c.elements);
        // 12 * 6k / (2k + 6k) = 9.000 V
        check(dc.ok && dc.nodeV.contains("mid") && near(dc.nodeV.at("mid"), 9.0, 1e-4),
              "LTspice .asc solved MNA V(mid) == 9.000 V");
        std::span<const std::uint8_t> ascBytes(reinterpret_cast<const std::uint8_t*>(asc.data()), asc.size());
        auto up = inspectBytesToUniversalProject(ascBytes, "divider_lt.asc");
        auto rt = verifyUniversalProjectRoundTrip(up, "R1", 6000.0);
        check(up.ok && up.detectedFormat == "ltspice_asc" && rt.ok && rt.editPreserved,
              "LTspice .asc UniversalProject L8 round-trip lossless");
    }

    // ========================================================================
    // 3. KiCad .kicad_sch L8 Round-Trip (kicad_exporter -> importKicadSch -> MNA)
    // ========================================================================
    {
        LabBenchState bench = makePresetBench(0); // Divisor 10V R1=1M R2=1M
        bench.dmm.probeR.clear();
        bench.dmm.probeB.clear();
        bench.scope.probe1 = "off";
        bench.scope.probe2 = "off";
        const std::string kicadSch = schematics::exportBenchKiCadSchematic(bench, "Preset 0 Roundtrip");
        check(kicadSch.find("(kicad_sch") != std::string::npos, "KiCad exporter generated .kicad_sch");

        const auto imp = importKicadSchText(kicadSch, "preset0_roundtrip.kicad_sch");
        check(imp.ok && imp.elements.size() >= 2,
              "KiCad .kicad_sch S-expression imported components (count=" + std::to_string(imp.elements.size()) + ")");
        // Verificar que R1 y R2 con 1 MOhm se recuperaron con topología conectada
        int r1MCount = 0;
        for (const auto& el : imp.elements) {
            if (el.kind == Element::Kind::Resistor && near(el.R, 1e6, 1.0)) ++r1MCount;
        }
        check(r1MCount == 2, "KiCad .kicad_sch round-trip preserved exact R1=1M and R2=1M values");
        std::span<const std::uint8_t> kiBytes(reinterpret_cast<const std::uint8_t*>(kicadSch.data()), kicadSch.size());
        auto up = inspectBytesToUniversalProject(kiBytes, "preset0_roundtrip.kicad_sch");
        auto rt = verifyUniversalProjectRoundTrip(up);
        check(up.ok && up.detectedFormat == "kicad_sch" && rt.ok && rt.losslessStructure,
              "KiCad .kicad_sch UniversalProject L8 lossless round-trip");
    }

    // ========================================================================
    // 4. Touchstone RF (.s1p / .s2p) Import, RF Metrics & Lossless Export Round-Trip
    // ========================================================================
    {
        // Z_L = 100 Ohm on Z_0 = 50 Ohm -> Gamma = (100-50)/(100+50) = 1/3, VSWR = 2.0, RL = 9.5424 dB
        const std::string s2p =
            "! 2-port RF attenuator/mismatch test\n"
            "# MHZ S MA R 50\n"
            "100.0  0.33333333 0.0   0.5 0.0   0.5 0.0   0.33333333 0.0\n"
            "300.0  0.50000000 90.0  0.70710678 -45.0  0.70710678 -45.0  0.5 90.0\n";
        const auto ts = importTouchstoneText(s2p, 2);
        check(ts.ok && ts.nPorts == 2 && ts.points.size() == 2, "Touchstone .s2p parsed 2 frequency points");
        check(near(ts.points[0].vswr, 2.0, 1e-4) && near(ts.points[0].returnLossDb, 9.542425, 1e-3) &&
                  near(ts.points[0].insertionLossDb, 6.0206, 1e-3) && near(ts.points[0].zIn.real(), 100.0, 1e-2),
              "Touchstone .s2p RF metrics exact: VSWR=2.0, RL=9.54 dB, IL=6.02 dB, Zin=100 Ohm");
        const std::string expTs = exportTouchstoneText(ts);
        const auto ts2 = importTouchstoneText(expTs, 2);
        check(ts2.ok && ts2.points.size() == 2 && near(ts2.points[0].vswr, ts.points[0].vswr, 1e-5) &&
                  near(ts2.points[1].zIn.imag(), ts.points[1].zIn.imag(), 1e-4),
              "Touchstone export -> re-import round-trip exact (<1e-5)");

        // 4B. Touchstone 5-port (>4 ports) + frequency interpolation
        {
            std::ostringstream s5;
            s5 << "[Version] 2.0\n# GHZ S RI R 50\n[Number of Ports] 5\n[Network Data]\n";
            for (double f : {1.0, 2.0}) {
                s5 << f;
                for (int r = 0; r < 5; ++r) {
                    for (int c = 0; c < 5; ++c) {
                        double re = (r == 0 && c == 0) ? (f == 1.0 ? 0.2 : 0.4) : ((r == 1 && c == 0) ? 0.8 : 0.0);
                        s5 << " " << re << " 0.0";
                    }
                    s5 << "\n";
                }
            }
            const auto ts5 = importTouchstoneText(s5.str());
            check(ts5.ok && ts5.nPorts == 5 && ts5.points.size() == 2 && ts5.points[0].sMatrix.size() == 25,
                  "Touchstone 5-port [Number of Ports] parsed 25 S-parameters per frequency");
            bool iok = false;
            const auto mid = interpolateTouchstone(ts5, 1.5e9, &iok);
            check(iok && near(mid.s11Mag, 0.3, 1e-9) && near(mid.insertionLossDb, -20.0 * std::log10(0.8), 1e-4),
                  "Touchstone 5-port linear interpolation exact at 1.5 GHz");
        }

        // 4C. SPICE .subckt/.ends + .param hierarchical expansion + .model D/BJT/JFET
        {
            const std::string subNet =
                "* Hierarchical subckt + param test\n"
                ".param RBASE=1k\n"
                ".subckt VDIV in out gnd PARAMS: K=2\n"
                "Ra in out {RBASE}\n"
                "Rb out gnd {RBASE*K}\n"
                ".ends\n"
                "V1 vin 0 DC 12\n"
                "X1 vin vmid 0 VDIV K=3\n"
                ".end\n";
            const auto sc = importSpiceNetlistText(subNet, "hier.cir");
            const auto dc = solveDC(sc.elements);
            // Ra = 1k, Rb = 3k -> V(vmid) = 12 * 3 / (1 + 3) = 9.0 V
            check(sc.ok && sc.elements.size() == 3 && sc.unsupportedLines.empty() &&
                  dc.ok && dc.nodeV.contains("vmid") && near(dc.nodeV.at("vmid"), 9.0, 1e-6),
                  "SPICE .subckt/.param hierarchical expansion solves V(vmid) == 9.000 V");
        }

        // 4D. LTspice .raw (ASCII + binary) & .asy symbol parser
        {
            const std::string rawAscii =
                "Title: Divider\nPlotname: Transient Analysis\nFlags: real\n"
                "No. Variables: 2\nNo. Points: 2\nVariables:\n"
                "\t0\ttime\ttime\n\t1\tV(out)\tvoltage\nValues:\n"
                "0\t0.0\n\t0.0\n1\t1.0e-3\n\t5.0\n";
            std::span<const std::uint8_t> rb(reinterpret_cast<const std::uint8_t*>(rawAscii.data()), rawAscii.size());
            const auto r1 = importLtspiceRawBytes(rb);
            check(r1.ok && !r1.isBinary && r1.varNames.size() == 2 && r1.realTraces[1].size() == 2 &&
                  near(r1.realTraces[1][1], 5.0, 1e-9),
                  "LTspice ASCII .raw parsed time + V(out)=5.0 V");

            std::string rawBinHdr =
                "Title: BinTest\nPlotname: Transient\nFlags: real\n"
                "No. Variables: 2\nNo. Points: 2\nVariables:\n"
                "\t0\ttime\ttime\n\t1\tV(n1)\tvoltage\nBinary:\n";
            std::vector<std::uint8_t> binBytes(rawBinHdr.begin(), rawBinHdr.end());
            auto pushD = [&](double v) {
                const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
                binBytes.insert(binBytes.end(), p, p + 8);
            };
            auto pushF = [&](float v) {
                const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
                binBytes.insert(binBytes.end(), p, p + 4);
            };
            pushD(0.0); pushF(1.25f);
            pushD(0.002); pushF(3.75f);
            const auto r2 = importLtspiceRawBytes(binBytes);
            check(r2.ok && r2.isBinary && r2.realTraces[0].size() == 2 &&
                  near(r2.realTraces[0][1], 0.002, 1e-12) && near(r2.realTraces[1][1], 3.75, 1e-6),
                  "LTspice binary .raw decoded float64 time + float32 trace");

            const std::string asy =
                "Version 4\nSymbolType CELL\nSYMATTR Prefix X\nSYMATTR Value OPA2134\n"
                "PIN -32 16 NONE 0\nPINATTR PinName IN+\nPINATTR SpiceOrder 1\n"
                "PIN 32 0 NONE 0\nPINATTR PinName OUT\nPINATTR SpiceOrder 2\n";
            const auto sym = importLtspiceAsyText(asy);
            check(sym.ok && sym.symbolType == "CELL" && sym.pins.size() == 2 &&
                  sym.pins[0].name == "IN+" && sym.pins[1].spiceOrder == 2,
                  "LTspice .asy decoded symbol type, attributes and pins");
        }

        // 4E. Native C++23 EDA/PCB/HDL/Mesh inspectors (Gerber, Excellon, VHDL, EAGLE, Qucs, OBJ, PLY)
        {
            const auto gbr = inspectGerberRs274xText(
                "%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,0.250000*%\nD10*\nX0Y0D02*\nX10000000Y0D01*\nX10000000Y5000000D03*\nM02*\n");
            check(gbr.ok && gbr.metadata.at("units") == "mm" && gbr.metadata.at("aperture_count") == "1" &&
                  gbr.metadata.at("draw_count") == "1" && gbr.metadata.at("flash_count") == "1",
                  "Gerber RS-274X native inspector decoded apertures, draws and flashes");

            const auto drl = inspectExcellonDrillText("M48\nMETRIC\nT1C0.80\n%\nT1\nX10.0Y5.0\nX20.0Y5.0\nM30\n");
            check(drl.ok && drl.metadata.at("tool_count") == "1" && drl.metadata.at("hole_count") == "2",
                  "Excellon .drl native inspector decoded tool + 2 drill hits");

            const auto vhd = inspectVhdlText(
                "entity full_adder is\nport (a, b : in std_logic; s : out std_logic);\nend entity;\n"
                "architecture rtl of full_adder is\nsignal t : std_logic;\nbegin\nend architecture;\n");
            check(vhd.ok && vhd.metadata.at("entity_count") == "1" && vhd.metadata.at("architecture_count") == "1",
                  "VHDL native inspector decoded entity and architecture");

            const auto eag = inspectEagleXmlText(
                "<?xml version=\"1.0\"?><eagle version=\"9.6\"><drawing><board>"
                "<layers><layer number=\"1\" name=\"Top\"/></layers>"
                "<elements><element name=\"R1\" package=\"0805\"/></elements>"
                "<signals><signal name=\"GND\"/></signals></board></drawing></eagle>");
            check(eag.ok && eag.metadata.at("eagle_kind") == "board" && eag.metadata.at("element_count") == "1",
                  "EAGLE XML native inspector decoded board, element and signal");

            const auto qucs = inspectQucsSchematicText(
                "<Qucs Schematic 0.0.19>\n<Components>\n<R R1 1 100 100>\n</Components>\n<Wires>\n<0 0 100 0>\n</Wires>\n");
            check(qucs.ok && qucs.metadata.at("component_count") == "1" && qucs.metadata.at("wire_count") == "1",
                  "Qucs schematic native inspector decoded component and wire");

            // Unit cube OBJ (volume = 1.0, surface area = 6.0)
            const std::string cubeObj =
                "o unit_cube\n"
                "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n"
                "v 0 0 1\nv 1 0 1\nv 1 1 1\nv 0 1 1\n"
                "f 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\n"
                "f 1 2 6\nf 1 6 5\nf 3 4 8\nf 3 8 7\n"
                "f 2 3 7\nf 2 7 6\nf 4 1 5\nf 4 5 8\n";
            const auto obj = inspectObjOrPlyMeshText(cubeObj, ".obj");
            check(obj.ok && obj.metadata.at("vertex_count") == "8" && obj.metadata.at("triangle_count") == "12" &&
                  near(std::stod(obj.metadata.at("volume")), 1.0, 1e-6) &&
                  near(std::stod(obj.metadata.at("surface_area")), 6.0, 1e-6),
                  "Wavefront .obj native inspector verified unit cube volume=1.0 and area=6.0");

            const std::string triPly =
                "ply\nformat ascii 1.0\nelement vertex 3\nelement face 1\nend_header\n"
                "0 0 0\n2 0 0\n0 3 0\n3 0 1 2\n";
            const auto ply = inspectObjOrPlyMeshText(triPly, ".ply");
            check(ply.ok && ply.metadata.at("triangle_count") == "1" &&
                  near(std::stod(ply.metadata.at("surface_area")), 3.0, 1e-6),
                  "ASCII .ply native inspector verified triangle area=3.0");

            check(!inspectGerberRs274xText("random garbage").ok, "Invalid Gerber rejected cleanly");
            check(!inspectVhdlText("not vhdl").ok, "Invalid VHDL rejected cleanly");
        }
    }

    // ========================================================================
    // 5. Master Interoperability Matrix & Negative / Corrupt Cases
    // ========================================================================
    {
        const auto rows = buildMasterInteroperabilityMatrix();
        check(rows.size() >= 18, "Master L1-L9 matrix covers all observed & recommended ecosystems");
        const std::string mJson = masterInteroperabilityMatrixToJson();
        check(mJson.find("tec.interoperability-matrix/3.0") != std::string::npos &&
                  mJson.find("fusion360_f3d") != std::string::npos &&
                  mJson.find("proteus_pdsprj") != std::string::npos,
              "Master matrix JSON valid and complete");

        bool contiguous = true, simulinkNotParity = false;
        for (const auto& row : rows) {
            int prefix = 0;
            for (bool gate : row.levels) { if (!gate) break; ++prefix; }
            contiguous = contiguous && row.achievedLevel == prefix;
            if (row.id == "simulink_slx") simulinkNotParity = !row.levels[8];
        }
        check(contiguous, "Later evidence cannot jump a missing compatibility gate");
        check(simulinkNotParity, "Cotejo SciPy and partial SLX corpus are not vendor parity");

        UniversalProject proof;
        proof.ok = true;
        proof.projectName = "Proyecto TEC";
        proof.rootSizeBytes = 9007199254740993ull;
        EmbeddedEntry entry;
        entry.path = "original.bin";
        entry.sha256 = std::string(64, 'a');
        entry.detectedFormat = "opaque_binary";
        entry.sizeBytes = 9007199254740995ull;
        entry.opaque = true;
        proof.entries.push_back(entry);
        proof.dependencies.push_back({"original.bin", "pending.lib", "library", false, "missing"});
        proof.nets = {"0", "n1"};
        proof.elements.push_back({"R1", "circuit", "R", 1.2345678901234567, true, "ohm", {"n1", "0"}, {}});
        proof.unsupportedElements.push_back({"U1", "opaque", "data-only", {{"note", "keep"}}});
        proof.simulationSummaryJson = "{\"ready\":true}";
        const auto exact = universalProjectFromJson(universalProjectToJson(proof));
        check(exact && *exact == proof, "Neutral JSON preserves every modeled field and exact numeric widths");
        auto precise = verifyUniversalProjectRoundTrip(proof, "R1", 1.2345678901234565);
        check(precise.ok && precise.editsApplied == 1 && precise.editPreserved &&
            roundTripReportToJson(precise).find("\"originalFormatRewritten\":false") != std::string::npos,
            "Round-trip reports neutral JSON only, with exact numeric reimport");
        proof.elements.push_back({"logic", "digital", "LOGICSTATE", 0.0, false, "", {}, {}});
        const auto refused = verifyUniversalProjectRoundTrip(proof, "logic", 2.0);
        check(!refused.ok && !refused.editPreserved && refused.editsApplied == 0,
            "Non-numeric digital projection cannot be edited as a scalar");

        // Negativas estrictas
        const std::vector<std::uint8_t> junk = {'B','A','D','F','I','L','E'};
        check(!inspectF3dBytes(junk, "corrupt.f3d").ok, "Corrupt .f3d rejected cleanly");
        check(!importSpiceNetlistText("* empty\n.end\n").ok, "Empty SPICE rejected cleanly");
        check(!importLtspiceAscText("NOT AN ASC FILE").ok, "Invalid LTspice .asc rejected cleanly");
        check(!importKicadSchText("(not_kicad 1)").ok, "Invalid .kicad_sch rejected cleanly");
        check(!importTouchstoneText("! empty only\n").ok, "Empty Touchstone rejected cleanly");
        check(!universalProjectFromJson("{broken").has_value(), "Corrupt UniversalProject JSON rejected");
        check(!universalProjectFromJson("{\"schema\":\"wrong/1\"}").has_value(), "Unknown schema rejected");
    }

    // ========================================================================
    // 6. Validación REAL sobre los 1,758 archivos y contenedores de Recursos Drive TEC
    // ========================================================================
    const auto driveRoot = lab::curriculum::TecResourceIndex::discoverDriveRoot();
    if (driveRoot) {
        const fs::path sub = *driveRoot / fs::path(u8"Tec San Carlos (copia parcial)");
        const fs::path root = fs::is_directory(sub) ? sub : *driveRoot;

        // 6a. 2/2 Fusion 360 .f3d (ZIP/Zstd método 93)
        const std::vector<fs::path> f3ds = {
            root / fs::path(u8"02 Electrónica Analógica/Procesamiento Electrónico de Potencia/Material/Modelos 3D/laptop-case.f3d"),
            root / fs::path(u8"02 Electrónica Analógica/Procesamiento Electrónico de Potencia/Material/Modelos 3D/tapa de teclado.f3d")
        };
        for (const auto& fp : f3ds) {
            if (!fs::is_regular_file(fp)) continue;
            const auto d = inspectF3dFile(fp);
            check(d.ok && d.entries.size() == 30 && d.brepFiles.size() == 2 &&
                      d.materialFiles.size() == 1 && d.meshStreamFiles.size() == 3 &&
                      d.configFiles.size() == 2,
                  "Fusion .f3d container decoded (30 entries, 2 B-Rep, 1 protein, 3 OGS, 2 config): " + fp.filename().string());
            if (d.zstdMembersDecoded) {
                check(d.docType == "FusionDocType" && d.formatVersion == "3-2-0-0" &&
                          d.hasPreviewPng && d.previewWidth > 0 && d.previewHeight > 0,
                      "Fusion .f3d Zstd Manifest.dat + small.png decoded: " + fp.filename().string());
            }
            const auto up = inspectPathToUniversalProject(fp);
            const auto rt = verifyUniversalProjectRoundTrip(up);
            check(up.ok && rt.ok && rt.entriesBefore == 30 && rt.entriesAfter == 30,
                  "Fusion .f3d UniversalProject round-trip preserves all 30 entries: " + fp.filename().string());
        }

        // 6b. GeoGebra dinámico + JS preservado sobre P2.17.ggb y P40.ggb
        const fs::path p217 = root / fs::path(u8"04 Señales y Comunicaciones/Teoría Electromagnética I/Simulaciones/P2.17.ggb");
        if (fs::is_regular_file(p217)) {
            const auto doc = parseGgbFile(p217);
            check(doc.ok && !doc.javascriptSource.empty() && !doc.jsCallbacks.empty() && doc.archiveEntries.size() == 5,
                  "P2.17.ggb preserved geogebra_javascript.js + 5 ZIP entries");
            const auto ev1 = evaluateGgbDocument(doc, {{"a", 2.0}});
            bool foundScaledVec = false;
            bool foundDeriv = false;
            for (const auto& pt : ev1.points) {
                if (near(pt.x, 0.0, 1e-6) && near(pt.y, -4.0, 1e-6) && near(pt.z, 10.0, 1e-6)) foundScaledVec = true;
            }
            for (const auto& c : ev1.curves) {
                if (c.label.find('\'') != std::string::npos && c.xs.size() >= 20) foundDeriv = true;
            }
            check(ev1.ok && foundScaledVec && foundDeriv,
                  "P2.17.ggb dynamic slider a=2.0 recomputed 3D vector (0,-4,10) + Derivative(g)");
        }

        // 6c. 9/9 Simulink .slx paquete OPC completo (.rels/.json/.png)
        const fs::path slxDir = root / fs::path(u8"05 Control/Control Automático/Simulaciones/Espacio de Estados");
        if (fs::is_directory(slxDir)) {
            std::size_t totalSlxEntries = 0;
            int slxRelsOk = 0;
            int verifiedGraphs = 0;
            for (const auto& ent : fs::directory_iterator(slxDir)) {
                if (ent.path().extension() != ".slx") continue;
                const auto m = parseSlxFile(ent.path());
                totalSlxEntries += m.packageEntries.size();
                if (m.ok && !m.relationships.empty() && !m.jsonMetadataFiles.empty() && m.hasThumbnailPng) ++slxRelsOk;
                const auto name = ent.path().filename();
                if (name != "ej_12_1.slx" && name != "ej_12_5.slx") continue;
                const auto ir = inspectPathToUniversalProject(ent.path());
                const auto replay = universalProjectFromJson(universalProjectToJson(ir));
                std::map<std::string, std::string> inputs, links;
                std::set<std::string> outputs;
                bool consistent = ir.ok && replay && *replay == ir;
                for (const auto& d : ir.dependencies) {
                    if (d.kind == "slx_signal")
                        consistent &= d.resolved && links.emplace(d.target, d.source).second;
                }
                for (const auto& e : ir.elements) for (const auto& pin : e.pins) {
                    const auto sep = pin.find('=');
                    if (sep == std::string::npos) { consistent = false; continue; }
                    const auto port = e.id + "#" + pin.substr(0, sep);
                    const auto net = pin.substr(sep + 1);
                    if (pin.starts_with("in:")) consistent &= inputs.emplace(port, net).second;
                    else consistent &= pin.starts_with("out:") && port == net && outputs.insert(net).second;
                }
                consistent &= inputs == links && ir.nets.size() == outputs.size() &&
                    std::set<std::string>(ir.nets.begin(), ir.nets.end()) == outputs;
                for (const auto& [sink, net] : inputs) consistent &= outputs.contains(net);
                // Independent witnesses from system_root.xml and systems 26, 32.
                if (name == "ej_12_1.slx") {
                    consistent &= outputs.size() == 8 && inputs.size() == 10 &&
                        inputs["4#in:1"] == "3#out:1" && inputs["5#in:1"] == "3#out:1" &&
                        inputs["6#in:1"] == "3#out:1" && inputs["13#in:1"] == "4#out:1";
                } else {
                    consistent &= outputs.size() == 42 && inputs.size() == 66 &&
                        inputs["29#in:2"] == "26/23#out:1" && inputs["29#in:3"] == "32/37#out:1" &&
                        inputs["26/19#in:1"] == "11#out:1" && inputs["32/43#in:1"] == "10#out:1";
                }
                if (consistent) ++verifiedGraphs;
            }
            check(verifiedGraphs == 2, "SLX: directed ports, branches and scoped subsystem edges survive IR replay");
            check(slxRelsOk == 9 && totalSlxEntries >= 180,
                  "9/9 .slx preserve full OPC package (.rels/.json/.png, totalEntries=" + std::to_string(totalSlxEntries) + ")");
        }

        // 6d. Proyecto biomédico 7z (10 módulos Python, MAX30102 + ADS1115 + GPIO + MQTT + Airtable + UI)
        const fs::path arch7z = root / fs::path(u8"09 Aportes de la Comunidad/BPMYPRESIONSTEVENYFABRICIO.7z");
        if (fs::is_regular_file(arch7z)) {
            const auto a7 = inspect7zArchiveReadOnly(arch7z);
            check(a7.ok && a7.entries.size() == 17 && a7.codeModules.size() == 10 &&
                      a7.biomedicalArch.detected && a7.biomedicalArch.hasMax30102 &&
                      a7.biomedicalArch.hasAds1115 && a7.biomedicalArch.hasRpiGpio &&
                      a7.biomedicalArch.hasMqtt && a7.biomedicalArch.hasAirtable &&
                      a7.biomedicalArch.uiFrameworks.size() >= 2,
                  "BPMYPRESIONSTEVENYFABRICIO.7z full biomedical Python architecture analyzed read-only (10 .py, MAX30102+ADS1115+GPIO+MQTT+Airtable+GTK/Pygame)");
        }

        // 6e. Binarios especiales: Emulator_RISC_V (ELF64 x86-64) y suma_tb.exe (Icarus VVP script) + rars1_6.jar
        const fs::path elfPath = root / fs::path(u8"03 Sistemas Digitales/Diseño de Sistemas Digitales/Proyectos/P3/Entregable/Final Version_III Proyect_RZR/Emulator_RISC_V");
        if (fs::is_regular_file(elfPath)) {
            const auto up = inspectPathToUniversalProject(elfPath);
            check(up.ok && up.detectedFormat == "elf_binary" && up.metadata.at("elf_class") == "ELF64" &&
                      up.metadata.at("e_machine") == "x86-64",
                  "Emulator_RISC_V decoded by magic bytes as ELF64 x86-64 (zero execution)");
        }
        const fs::path vvpExe = root / fs::path(u8"06 Electivas/Verificación Funcional de Circuitos Integrados/Videos/S1/suma_tb.exe");
        if (fs::is_regular_file(vvpExe)) {
            const auto up = inspectPathToUniversalProject(vvpExe);
            check(up.ok && up.detectedFormat == "iverilog_vvp",
                  "suma_tb.exe accurately identified as Icarus Verilog VVP script (not Win32 PE)");
        }
        const fs::path rarsJar = root / fs::path(u8"03 Sistemas Digitales/Diseño de Sistemas Digitales/Proyectos/RARS/rars1_6.jar");
        if (fs::is_regular_file(rarsJar)) {
            const auto up = inspectPathToUniversalProject(rarsJar);
            check(up.ok && up.detectedFormat == "java_jar" && up.entries.size() >= 750,
                  "rars1_6.jar inspected read-only (" + std::to_string(up.entries.size()) + " internal members)");
        }

        // 6f. Auditoría completa en solo lectura de los 1,758 archivos + contenedores anidados
        const auto audit = auditCorpusReadOnly(root);
        std::cout << "[INFO] V3 Corpus Audit: files=" << audit.totalFiles
                  << " accessErrors=" << audit.accessErrors
                  << " unclassified=" << audit.unclassifiedFiles
                  << " extCategories=" << audit.byExtension.size()
                  << " containers=" << audit.containerArchivesInspected
                  << " embedded=" << audit.embeddedEntriesInspected << "\n";
        check(audit.ok && audit.totalFiles == 1758 && audit.accessErrors == 0 &&
                  audit.unclassifiedFiles == 0 && audit.byExtension.size() == 39 &&
                  audit.containerArchivesInspected >= 22 && audit.embeddedEntriesInspected >= 1000,
              "Full 1,758-file Drive corpus audited read-only: 0 access errors, 0 unclassified, 39 categories, >=1000 embedded members");
    } else {
        std::cout << "[INFO] Drive TEC no presente; pruebas de corpus externo omitidas (CI sintetico completo).\n";
    }

    // -------------------------------------------------------------------------
    // 8. Extended C++23 EDA / Instrumentation / FEM / CAD / HDF5 / MLX / Hierarchical KiCad
    // -------------------------------------------------------------------------
    {
        // 8a. Altium .PrjPCB & OLE2 .SchDoc
        const std::string prj = "[Design]\nVersion=1.0\n[Document1]\nDocumentPath=Main.SchDoc\n[Document2]\nDocumentPath=Board.PcbDoc\n";
        const auto rPrj = inspectAltiumPrjOrSchBytes(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(prj.data()), prj.size()), ".prjpcb");
        check(rPrj.ok && rPrj.format == "altium_prjpcb" && rPrj.entities.size() == 2, "Altium .PrjPCB parser ok");

        std::vector<std::uint8_t> schOle = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
        static constexpr char kSchPay[] = "|RECORD=1|LIBREFERENCE=LM741|DESIGNATOR=U1|\0|RECORD=27|X1=10|Y1=20|\0";
        schOle.insert(schOle.end(), kSchPay, kSchPay + sizeof(kSchPay) - 1);
        const auto rSch = inspectAltiumPrjOrSchBytes(schOle, ".schdoc");
        check(rSch.ok && rSch.format == "altium_schdoc" && rSch.metadata.at("component_count") == "1" &&
                  rSch.metadata.at("wire_count") == "1",
              "Altium OLE2 .SchDoc record extractor ok");

        // 8b. OrCAD .opj & GNU Radio .grc
        const auto rOpj = inspectOrcadOpjText("(ExpressProject \"Amp\"\n (Design Resources\n  \"amp.dsn\"\n  \"analog.olb\"))\n");
        check(rOpj.ok && rOpj.metadata.at("dsn_references") == "1", "OrCAD .opj parser ok");
        const auto rGrc = inspectGnuRadioGrcText("blocks:\n- name: sig_src\n  id: analog_sig_source_x\n- name: sink\n  id: qtgui_sink_x\nconnections:\n- [sig_src, '0', sink, '0']\n");
        check(rGrc.ok && rGrc.metadata.at("block_count") == "2" && rGrc.metadata.at("connection_count") == "1", "GNU Radio .grc parser ok");

        // 8c. NI TDMS binary lead-in & Scope WFM
        std::vector<std::uint8_t> tdms = {'T','D','S','m', 0x0E,0,0,0, 0x69,0x12,0,0, 40,0,0,0,0,0,0,0, 24,0,0,0,0,0,0,0};
        // 1 object path "/'Group'/'CH1'"
        auto pushU32 = [&](std::vector<std::uint8_t>& v, std::uint32_t x) {
            v.push_back(x & 0xFF); v.push_back((x >> 8) & 0xFF); v.push_back((x >> 16) & 0xFF); v.push_back((x >> 24) & 0xFF);
        };
        pushU32(tdms, 1u);
        const std::string chPath = "/'Group'/'CH1'";
        pushU32(tdms, static_cast<std::uint32_t>(chPath.size()));
        tdms.insert(tdms.end(), chPath.begin(), chPath.end());
        pushU32(tdms, 0xFFFFFFFFu); pushU32(tdms, 0u);
        const auto rTdms = inspectNiTdmsBytes(tdms);
        check(rTdms.ok && rTdms.metadata.at("tdms_version") == "4713" && !rTdms.entities.empty() && rTdms.entities[0] == chPath,
              "NI TDMS binary lead-in & channel path parser ok");

        const std::string wfmTek = ":WFM#003_TEST_BINARY_PAYLOAD_BYTES";
        const auto rWfm = inspectScopeWfmBytes(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(wfmTek.data()), wfmTek.size()));
        check(rWfm.ok && rWfm.metadata.at("vendor_family") == "Tektronix_WFM003", "Scope Tektronix WFM parser ok");

        // 8d. Gmsh .msh, IGES, FBX ASCII, LEF/DEF, HDF5/MAT v7.3
        const std::string msh = "$MeshFormat\n2.2 0 8\n$EndMeshFormat\n$Nodes\n4\n1 0 0 0\n2 1 0 0\n3 0 1 0\n4 0 0 1\n$EndNodes\n$Elements\n1\n1 4 2 1 1 1 2 3 4\n$EndElements\n";
        const auto rMsh = inspectGmshMshText(msh);
        check(rMsh.ok && rMsh.metadata.at("node_count") == "4" && rMsh.metadata.at("tetrahedra_count") == "1", "Gmsh .msh tetrahedral parser ok");

        auto pad80 = [](std::string s, char sec, int num) {
            s.resize(72, ' ');
            char tail[10]; std::snprintf(tail, sizeof(tail), "%c%7d\n", sec, num);
            return s + tail;
        };
        const std::string iges = pad80("START", 'S', 1) + pad80("1H,,1H;", 'G', 1) +
                                 pad80("110 1", 'D', 1) + pad80("110 0", 'D', 2) +
                                 pad80("110,0,0,0,1,0,0;", 'P', 1) + pad80("S1G1D2P1", 'T', 1);
        check(inspectIgesText(iges).ok, "IGES 80-col S/G/D/P/T parser ok");
        check(inspectFbxAsciiText("FBXHeaderExtension: {\n}\nObjects: {\n Geometry: 1, \"Geometry::Box\", \"Mesh\" {}\n}\n").ok,
              "FBX ASCII geometry parser ok");
        const auto rLef = inspectLefDefText("LAYER metal1\nEND metal1\nMACRO INV_X1\nEND INV_X1\n", ".lef");
        check(rLef.ok && rLef.metadata.at("macro_count") == "1", "VLSI LEF parser ok");

        std::vector<std::uint8_t> mat73(540, ' ');
        const std::string mhdr = "MATLAB 7.3 MAT-file, Platform: PCWIN64";
        std::copy(mhdr.begin(), mhdr.end(), mat73.begin());
        const std::uint8_t hdfSig[8] = {0x89, 'H', 'D', 'F', '\r', '\n', 0x1A, '\n'};
        std::copy(std::begin(hdfSig), std::end(hdfSig), mat73.begin() + 512);
        mat73[520] = 2; mat73[521] = 8; mat73[522] = 8;
        const auto rHdf = inspectHdf5OrMat73Bytes(mat73);
        check(rHdf.ok && rHdf.format == "matlab_mat_v73_hdf5" && rHdf.metadata.at("superblock_version") == "2",
              "HDF5 / MAT v7.3 binary superblock reader ok");
        check(!inspectHdf5OrMat73Bytes(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>("JUNK"), 4)).ok,
              "Neg HDF5 rejects invalid bytes");

        // 8e. Stored ZIP helper for .3mf and .mlx Live Script extraction
        auto makeZip = [](const std::string& fname, const std::string& body) {
            std::vector<std::uint8_t> z;
            auto p16 = [&](std::uint16_t v) { z.push_back(v & 0xFF); z.push_back((v >> 8) & 0xFF); };
            auto p32 = [&](std::uint32_t v) { for (int k = 0; k < 4; ++k) z.push_back((v >> (8 * k)) & 0xFF); };
            std::uint32_t crc = 0xFFFFFFFFu;
            for (unsigned char c : body) {
                crc ^= c;
                for (int b = 0; b < 8; ++b) crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
            }
            crc ^= 0xFFFFFFFFu;
            p32(0x04034B50u); p16(20); p16(0); p16(0); p16(0); p16(0);
            p32(crc); p32(static_cast<std::uint32_t>(body.size())); p32(static_cast<std::uint32_t>(body.size()));
            p16(static_cast<std::uint16_t>(fname.size())); p16(0);
            z.insert(z.end(), fname.begin(), fname.end());
            z.insert(z.end(), body.begin(), body.end());
            const std::uint32_t cdOff = static_cast<std::uint32_t>(z.size());
            p32(0x02014B50u); p16(20); p16(20); p16(0); p16(0); p16(0); p16(0);
            p32(crc); p32(static_cast<std::uint32_t>(body.size())); p32(static_cast<std::uint32_t>(body.size()));
            p16(static_cast<std::uint16_t>(fname.size())); p16(0); p16(0); p16(0); p16(0); p32(0); p32(0);
            z.insert(z.end(), fname.begin(), fname.end());
            const std::uint32_t cdSz = static_cast<std::uint32_t>(z.size()) - cdOff;
            p32(0x06054B50u); p16(0); p16(0); p16(1); p16(1); p32(cdSz); p32(cdOff); p16(0);
            return z;
        };
        // Use a fresh in-memory OPC part, not the user's files, for malformed graph cases.
        auto slxProbe = [&](const std::string& source, const std::string& sink, const std::string& extra = {}) {
            const std::string diagram =
                R"(<System><Block SID="1" Name="A" BlockType="Constant"/><Block SID="2" Name="B" BlockType="Gain"/>)"
                R"(<Block SID="3" Name="C" BlockType="Constant"/><Line><P Name="Src">)" +
                source + R"(</P><P Name="Dst">)" + sink + "</P></Line>" + extra + "</System>";
            const auto package = makeZip("simulink/systems/system_root.xml", diagram);
            return inspectBytesToUniversalProject(package, "ports.slx");
        };
        const auto valid = slxProbe("1#out:1", "2#in:1");
        check(valid.ok && valid.nets == std::vector<std::string>{"1#out:1"} &&
              valid.compatibility.levels[4], "SLX: valid port-1 connection is active and simulable");
        for (const auto* malformed : {"1#out", "1#in:1", "1#out:0", "1#out:-1", "1#out:1x", "1#out:999999999999"}) {
            const auto bad = slxProbe(malformed, "2#in:1");
            check(!bad.ok && bad.nets.empty() && !bad.compatibility.levels[4],
                  std::string("SLX: no guessed port 1 for ") + malformed);
        }
        const auto badDst = slxProbe("1#out:1", "2#out:1");
        check(!badDst.ok && badDst.nets.empty() && !badDst.compatibility.levels[4],
              "SLX: output cannot be used as a destination");
        const auto missing = slxProbe("4#out:1", "2#in:1");
        check(missing.ok && missing.nets.empty() && !missing.compatibility.levels[4] &&
              missing.dependencies.size() == 1 && !missing.dependencies.front().resolved &&
              missing.metadata.at("simulation_status") == "invalid_connectivity",
              "SLX: absent source stays unresolved and is not treated as zero");
        const auto duplicate = slxProbe("1#out:1", "2#in:1",
            R"(<Block SID="1" Name="A2" BlockType="Constant"/>)");
        check(duplicate.ok && duplicate.nets.empty() && !duplicate.compatibility.levels[4] &&
              duplicate.metadata.at("simulation_status") == "invalid_connectivity",
              "SLX: duplicate block ID cannot select the last definition");
        const auto conflict = slxProbe("1#out:1", "2#in:1",
            R"(<Line><P Name="Src">3#out:1</P><P Name="Dst">2#in:1</P></Line>)");
        const auto conflictReplay = universalProjectFromJson(universalProjectToJson(conflict));
        bool inactive = conflict.ok && conflict.nets.empty() && !conflict.compatibility.levels[4] &&
            conflict.dependencies.size() == 2 && conflict.metadata.at("simulation_status") == "invalid_connectivity" &&
            conflictReplay && *conflictReplay == conflict;
        for (const auto& d : conflict.dependencies) inactive &= d.kind == "slx_signal" && !d.resolved;
        for (const auto& e : conflict.elements) inactive &= e.pins.empty();
        check(inactive, "SLX: competing drivers stay unresolved across JSON and cannot silently simulate");
        const auto otherPort = slxProbe("1#out:2", "2#in:1");
        check(otherPort.ok && otherPort.nets == std::vector<std::string>{"1#out:2"} &&
              !otherPort.compatibility.levels[4] && otherPort.metadata.at("simulation_status") == "unsupported_source_port",
              "SLX: a second output is preserved but never simulated as output 1");
        const auto zip3mf = makeZip("3D/3dmodel.model",
            "<model><resources><object><mesh><vertices><vertex x=\"0\" y=\"0\" z=\"0\"/><vertex x=\"1\" y=\"0\" z=\"0\"/><vertex x=\"0\" y=\"1\" z=\"0\"/></vertices><triangles><triangle v1=\"0\" v2=\"1\" v3=\"2\"/></triangles></mesh></object></resources></model>");
        const auto r3mf = inspect3mfBytes(zip3mf);
        check(r3mf.ok && r3mf.metadata.at("vertex_count") == "3" && r3mf.metadata.at("triangle_count") == "1",
              "3MF OPC ZIP XML mesh parser ok");

        const auto zipMlx = makeZip("matlab/document.xml",
            "<w:document><w:body><w:p><w:pPr><w:pStyle w:val=\"code\"/></w:pPr><w:r><w:t>x = 3 + 4; y = x * 2;</w:t></w:r></w:p></w:body></w:document>");
        std::string mlxCode;
        const auto rMlx = extractMlxCodeBytes(zipMlx, &mlxCode);
        check(rMlx.ok && mlxCode.find("x = 3 + 4;") != std::string::npos, "MATLAB .mlx OPC XML code extractor ok");

        // 8f. KiCad hierarchical multi-sheet import (parent.kicad_sch -> child.kicad_sch)
        const auto hDir = std::filesystem::temp_directory_path() / "tec_kicad_hier_test";
        std::filesystem::create_directories(hDir);
        const auto benchP = lab::makePresetBench(0);
        const std::string childSch = lab::schematics::exportBenchKiCadSchematic(benchP, "ChildSheet");
        { std::ofstream cf(hDir / "child_stage.kicad_sch"); cf << childSch; }
        std::string parentSch = lab::schematics::exportBenchKiCadSchematic(benchP, "ParentSheet");
        const auto insertPos = parentSch.rfind(')');
        parentSch.insert(insertPos,
            "\n  (sheet (at 50 50) (size 20 20) (uuid \"11111111-1111-4111-8111-111111111111\")\n"
            "    (property \"Sheetname\" \"SubStage\" (at 50 49 0))\n"
            "    (property \"Sheetfile\" \"child_stage.kicad_sch\" (at 50 71 0))\n  )\n");
        { std::ofstream pf(hDir / "parent_top.kicad_sch"); pf << parentSch; }
        const auto hImp = importKicadSchFile(hDir / "parent_top.kicad_sch");
        check(hImp.ok && hImp.metadata.contains("hierarchical_sheets") &&
                  hImp.elements.size() > benchP.comps.size() + 2,
              "KiCad hierarchical multi-sheet import flattens child_stage.kicad_sch (" +
                  std::to_string(hImp.elements.size()) + " elements)");

        // 8g. Adversarial SPICE / LTspice .raw / EDA / Mesh checks
        {
            // (a) SPICE constant {expr} without .param AND unary precedence: 10 + 1 / -2 * 4 == 8.0 (not 9.875)
            const std::string spExpr = "* unary precedence\nV1 in 0 5\nR1 in 0 {10 + 1 / -2 * 4}\n.end\n";
            const auto rExpr = importSpiceNetlistText(spExpr, "unary.cir");
            double r1Val = -999.0;
            for (const auto& e : rExpr.elements) if (e.id == "R1") r1Val = e.R;
            check(rExpr.ok && rExpr.unsupportedLines.empty() && std::abs(r1Val - 8.0) < 1e-9,
                  "SPICE constant {10 + 1/-2*4} evaluates to 8.0 without .param (got " + std::to_string(r1Val) + ")");

            // (b) Branching recursive .subckt cycle terminates immediately without hang/OOM
            const std::string spRec =
                "* recursive subckt\n.subckt A a b\nX1 a b A\nX2 a b A\n.ends\nXtop 1 0 A\n.end\n";
            const auto rRec = importSpiceNetlistText(spRec, "recursive.cir");
            bool hasCycleWarn = false;
            for (const auto& w : rRec.warnings) {
                if (w.find("Recursion") != std::string::npos || w.find("Ciclo") != std::string::npos ||
                    w.find("ciclica") != std::string::npos || w.find("limite") != std::string::npos) {
                    hasCycleWarn = true;
                }
            }
            check(hasCycleWarn && rRec.elements.empty(),
                  "SPICE branching recursive .subckt terminates cleanly with cycle warning");

            // (c) SPICE export supports Zener & SchottkyDiode natively (no * Unsupported comment)
            std::vector<lab::Element> semiEls;
            lab::Element zd; zd.kind = lab::Element::Kind::Zener; zd.id = "DZ1"; zd.a = "n1"; zd.b = "0"; zd.Vz = 5.1;
            lab::Element sd; sd.kind = lab::Element::Kind::SchottkyDiode; sd.id = "DS1"; sd.a = "n2"; sd.b = "0";
            semiEls.push_back(zd); semiEls.push_back(sd);
            const std::string semiSp = exportElementsToSpiceNetlist(semiEls, "SemiExport");
            check(semiSp.find("Unsupported") == std::string::npos &&
                  (semiSp.find("D_Z_DZ1") != std::string::npos || semiSp.find("TEC_DZ_") != std::string::npos) &&
                  (semiSp.find("D_SCH_DS1") != std::string::npos || semiSp.find("TEC_DSCH_") != std::string::npos),
                  "exportElementsToSpiceNetlist emits native models for Zener & SchottkyDiode");

            // (d) LTspice .raw crafted huge header (nVars=10000, nPoints=1000000) rejected without OOM
            const std::string rawHuge =
                "Title: huge\nFlags: real\nNo. Variables: 10000\nNo. Points: 1000000\n"
                "Variables:\n\t0\ttime\ttime\nBinary:\n01234567";
            const auto rHuge = importLtspiceRawBytes(
                std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(rawHuge.data()), rawHuge.size()));
            check(!rHuge.ok && !rHuge.error.empty(),
                  "LTspice .raw rejects oversized header without OOM");

            // (e) LTspice ASCII .raw truncated mid-point rejected cleanly
            const std::string rawTrunc =
                "Title: trunc\nFlags: real\nNo. Variables: 2\nNo. Points: 2\n"
                "Variables:\n\t0\ttime\ttime\n\t1\tV(out)\tvoltage\nValues:\n0\t0.0\n\t1.0\n1\t0.001\n";
            const auto rTrunc = importLtspiceRawBytes(
                std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(rawTrunc.data()), rawTrunc.size()));
            check(!rTrunc.ok, "LTspice ASCII .raw rejects truncated mid-point values");

            // (f) KiCad 10 Gerber .gm1 Edge.Cuts extension accepted
            const auto gm1Path = hDir / "board-Edge_Cuts.gm1";
            { std::ofstream gf(gm1Path); gf << "%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,0.1000*%\nD10*\nX0Y0D02*\nX10000000Y0D01*\nM02*\n"; }
            const auto rGm1 = inspectEdaOrMeshFile(gm1Path);
            check(rGm1.ok && rGm1.format == "gerber_rs274x",
                  "inspectEdaOrMeshFile accepts KiCad 10 Gerber .gm1 extension");

            // (g) Open OBJ mesh reports is_watertight=false and does not certify signed volume
            const std::string openObj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
            const auto rOpenObj = inspectObjOrPlyMeshText(openObj, "open_tri.obj");
            check(rOpenObj.ok && rOpenObj.metadata.at("is_watertight") == "false" &&
                  !rOpenObj.metadata.contains("volume") && rOpenObj.metadata.at("boundary_edges") == "3",
                  "OBJ inspector marks open triangle mesh non-watertight and omits volume");
        }

        // =====================================================================
        // 6. Native C++23 HDF5 / MAT v7.3 Binary Dataset Reader + EAGLE/Qucs Circuit Converters
        // =====================================================================
        {
            // Build a genuine binary HDF5 Superblock v2 + OHDR v2 with:
            //   - Root group at offset 512+48 linking dataset "voltage" (compact float64 [1.25, 2.50, 5.00])
            //     and dataset "samples" (contiguous int32 [10, 20, 30, 40])
            //   - MATLAB v7.3 512-byte userblock header ("MATLAB 7.3 MAT-file...")
            auto pushU16 = [](std::vector<std::uint8_t>& b, std::uint16_t v) {
                b.push_back(static_cast<std::uint8_t>(v & 0xFFu));
                b.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
            };
            auto pushU32 = [](std::vector<std::uint8_t>& b, std::uint32_t v) {
                for (int k = 0; k < 4; ++k) b.push_back(static_cast<std::uint8_t>((v >> (8 * k)) & 0xFFu));
            };
            auto pushU64 = [](std::vector<std::uint8_t>& b, std::uint64_t v) {
                for (int k = 0; k < 8; ++k) b.push_back(static_cast<std::uint8_t>((v >> (8 * k)) & 0xFFu));
            };
            auto appendMsg = [&](std::vector<std::uint8_t>& dst, std::uint8_t type, const std::vector<std::uint8_t>& pay) {
                dst.push_back(type);
                pushU16(dst, static_cast<std::uint16_t>(pay.size()));
                dst.push_back(0u); // flags
                dst.insert(dst.end(), pay.begin(), pay.end());
            };

            std::vector<std::uint8_t> h5(512, 0x20u); // 512-byte MAT v7.3 userblock
            const std::string matHdr = "MATLAB 7.3 MAT-file, Platform: TEC-C++23";
            std::copy(matHdr.begin(), matHdr.end(), h5.begin());

            const std::size_t sbOff = 512;
            const std::uint64_t rootAddr = sbOff + 48;
            // Superblock v2 (48 bytes)
            const std::uint8_t sig[8] = {0x89, 0x48, 0x44, 0x46, 0x0D, 0x0A, 0x1A, 0x0A};
            h5.insert(h5.end(), sig, sig + 8);
            h5.push_back(2u); // version 2
            h5.push_back(8u); // sizeof(offset)
            h5.push_back(8u); // sizeof(length)
            h5.push_back(0u); // consistency flags
            pushU64(h5, 0ull); // base addr
            pushU64(h5, ~0ull); // superblock ext addr
            const std::size_t eofFieldOff = h5.size();
            pushU64(h5, 0ull); // eof addr (patched below)
            pushU64(h5, rootAddr);
            pushU32(h5, 0u); // checksum

            // Build dataset 1 OHDR (compact float64[3] = {1.25, 2.5, 5.0})
            std::vector<std::uint8_t> ds1Pay;
            {
                // Dataspace v2 (type 0x0001): ver=2, rank=1, flags=0, type=1, dim0=3
                std::vector<std::uint8_t> sp = {2u, 1u, 0u, 1u};
                pushU64(sp, 3ull);
                appendMsg(ds1Pay, 0x01u, sp);
                // Datatype (type 0x0003): class=1 (float) | ver=1<<4, flags=0 (LE), size=8
                std::vector<std::uint8_t> dt = {0x11u, 0x00u, 0x00u, 0x00u};
                pushU32(dt, 8u);
                appendMsg(ds1Pay, 0x03u, dt);
                // Data layout v3 compact (type 0x0008): ver=3, class=0, size=24, 3 doubles
                std::vector<std::uint8_t> dl = {3u, 0u};
                pushU16(dl, 24u);
                const double vals[3] = {1.25, 2.5, 5.0};
                const auto* raw = reinterpret_cast<const std::uint8_t*>(vals);
                dl.insert(dl.end(), raw, raw + 24);
                appendMsg(ds1Pay, 0x08u, dl);
            }
            auto wrapOhdr = [&](const std::vector<std::uint8_t>& chunkPay) {
                std::vector<std::uint8_t> out = {'O', 'H', 'D', 'R', 2u, 0x01u}; // 2-byte chunk0 size
                pushU16(out, static_cast<std::uint16_t>(chunkPay.size()));
                out.insert(out.end(), chunkPay.begin(), chunkPay.end());
                pushU32(out, 0u); // checksum
                return out;
            };
            const auto ds1Ohdr = wrapOhdr(ds1Pay);

            // Compute offsets: rootOhdr first, then ds1Ohdr, then ds2Ohdr, then contiguous payload
            // First compute rootOhdr size with two Link messages ("voltage", "samples")
            auto makeLink = [&](const std::string& lname, std::uint64_t addr) {
                std::vector<std::uint8_t> lk = {1u, 0x00u}; // ver=1, flags=0 -> 1-byte name len, hard link
                lk.push_back(static_cast<std::uint8_t>(lname.size()));
                lk.insert(lk.end(), lname.begin(), lname.end());
                pushU64(lk, addr);
                return lk;
            };
            std::vector<std::uint8_t> rootDummy;
            appendMsg(rootDummy, 0x06u, makeLink("voltage", 0));
            appendMsg(rootDummy, 0x06u, makeLink("samples", 0));
            const std::uint64_t ds1Addr = rootAddr + wrapOhdr(rootDummy).size();
            const std::uint64_t ds2Addr = ds1Addr + ds1Ohdr.size();

            // Build dataset 2 OHDR (contiguous int32[4] = {10, 20, 30, 40})
            std::vector<std::uint8_t> ds2PayDummy;
            {
                std::vector<std::uint8_t> sp = {2u, 1u, 0u, 1u}; pushU64(sp, 4ull);
                appendMsg(ds2PayDummy, 0x01u, sp);
                std::vector<std::uint8_t> dt = {0x10u, 0x08u, 0x00u, 0x00u}; pushU32(dt, 4u); // signed LE int32
                appendMsg(ds2PayDummy, 0x03u, dt);
                std::vector<std::uint8_t> dl = {3u, 1u}; pushU64(dl, 0ull); pushU64(dl, 16ull);
                appendMsg(ds2PayDummy, 0x08u, dl);
            }
            const std::uint64_t ds2DataAddr = ds2Addr + wrapOhdr(ds2PayDummy).size();
            std::vector<std::uint8_t> ds2Pay;
            {
                std::vector<std::uint8_t> sp = {2u, 1u, 0u, 1u}; pushU64(sp, 4ull);
                appendMsg(ds2Pay, 0x01u, sp);
                std::vector<std::uint8_t> dt = {0x10u, 0x08u, 0x00u, 0x00u}; pushU32(dt, 4u);
                appendMsg(ds2Pay, 0x03u, dt);
                std::vector<std::uint8_t> dl = {3u, 1u}; pushU64(dl, ds2DataAddr); pushU64(dl, 16ull);
                appendMsg(ds2Pay, 0x08u, dl);
            }
            const auto ds2Ohdr = wrapOhdr(ds2Pay);

            std::vector<std::uint8_t> rootPay;
            appendMsg(rootPay, 0x06u, makeLink("voltage", ds1Addr));
            appendMsg(rootPay, 0x06u, makeLink("samples", ds2Addr));
            const auto rootOhdr = wrapOhdr(rootPay);

            h5.insert(h5.end(), rootOhdr.begin(), rootOhdr.end());
            h5.insert(h5.end(), ds1Ohdr.begin(), ds1Ohdr.end());
            h5.insert(h5.end(), ds2Ohdr.begin(), ds2Ohdr.end());
            const std::int32_t sVals[4] = {10, 20, 30, 40};
            const auto* sRaw = reinterpret_cast<const std::uint8_t*>(sVals);
            h5.insert(h5.end(), sRaw, sRaw + 16);
            const std::uint64_t eofVal = h5.size();
            for (int k = 0; k < 8; ++k) h5[eofFieldOff + k] = static_cast<std::uint8_t>((eofVal >> (8 * k)) & 0xFFu);

            const auto hr = readHdf5DatasetsBytes(h5);
            check(hr.ok && hr.isMatV73 && hr.superblockVersion == 2 &&
                  hr.datasets.size() == 2 &&
                  hr.datasets[0].name == "voltage" && hr.datasets[0].values.size() == 3 &&
                  near(hr.datasets[0].values[0], 1.25, 1e-12) && near(hr.datasets[0].values[2], 5.0, 1e-12) &&
                  hr.datasets[1].name == "samples" && hr.datasets[1].values.size() == 4 &&
                  near(hr.datasets[1].values[3], 40.0, 1e-12),
                  "Native HDF5/MAT v7.3 reader extracted compact float64 and contiguous int32 datasets exactly");
            const auto h5Json = hdf5ReadResultToJson(hr);
            check(h5Json.find("tec.hdf5-reader/1.0") != std::string::npos && h5Json.find("\"voltage\"") != std::string::npos,
                  "HDF5 JSON serialization valid");
            const std::vector<std::uint8_t> badH5 = {'N', 'O', 'T', '_', 'H', 'D', 'F', '5'};
            check(!readHdf5DatasetsBytes(badH5).ok, "Neg HDF5 reader rejects non-HDF5 bytes");

            // Regression: crafted HDF5 Link message with nameLen = 2^64-10 (wraparound DoS) must NOT crash
            {
                std::vector<std::uint8_t> evil;
                evil.insert(evil.end(), sig, sig + 8);
                evil.push_back(2u); evil.push_back(8u); evil.push_back(8u); evil.push_back(0u);
                pushU64(evil, 0ull); pushU64(evil, ~0ull); pushU64(evil, 512ull); pushU64(evil, 48ull); pushU32(evil, 0u);
                std::vector<std::uint8_t> lk = {1u, 0x03u};
                pushU64(lk, (~0ull) - 9ull);
                for (int k = 0; k < 8; ++k) lk.push_back('A');
                std::vector<std::uint8_t> pay;
                appendMsg(pay, 0x06u, lk);
                const auto eo = wrapOhdr(pay);
                evil.insert(evil.end(), eo.begin(), eo.end());
                const auto er = readHdf5DatasetsBytes(evil);
                check(er.ok && er.datasets.empty(),
                      "HDF5 OHDR v2 safely rejects 64-bit nameLen wraparound without crashing");
            }

            // Regression: spec-compliant MATLAB v7.3 file with baseAddr=512 and relative root/link/contiguous offsets
            {
                std::vector<std::uint8_t> m73(512, 0x20u);
                const std::string hdr73 = "MATLAB 7.3 MAT-file, Platform: SPEC-BASE512";
                std::copy(hdr73.begin(), hdr73.end(), m73.begin());
                const std::uint64_t relRoot = 48ull;
                std::vector<std::uint8_t> rDummy;
                appendMsg(rDummy, 0x06u, makeLink("real_var", 0));
                appendMsg(rDummy, 0x06u, makeLink("real_contig", 0));
                const std::uint64_t relDs1 = relRoot + wrapOhdr(rDummy).size();
                const std::uint64_t relDs2 = relDs1 + ds1Ohdr.size();
                const std::uint64_t relDs2Data = relDs2 + wrapOhdr(ds2PayDummy).size();
                std::vector<std::uint8_t> ds2RelPay;
                {
                    std::vector<std::uint8_t> sp = {2u, 1u, 0u, 1u}; pushU64(sp, 4ull);
                    appendMsg(ds2RelPay, 0x01u, sp);
                    std::vector<std::uint8_t> dt = {0x10u, 0x08u, 0x00u, 0x00u}; pushU32(dt, 4u);
                    appendMsg(ds2RelPay, 0x03u, dt);
                    std::vector<std::uint8_t> dl = {3u, 1u}; pushU64(dl, relDs2Data); pushU64(dl, 16ull);
                    appendMsg(ds2RelPay, 0x08u, dl);
                }
                const auto ds2RelOhdr = wrapOhdr(ds2RelPay);
                std::vector<std::uint8_t> rRealPay;
                appendMsg(rRealPay, 0x06u, makeLink("real_var", relDs1));
                appendMsg(rRealPay, 0x06u, makeLink("real_contig", relDs2));
                const auto rRealOhdr = wrapOhdr(rRealPay);
                m73.insert(m73.end(), sig, sig + 8);
                m73.push_back(2u); m73.push_back(8u); m73.push_back(8u); m73.push_back(0u);
                pushU64(m73, 512ull); // baseAddr = 512 (spec-compliant MAT v7.3)
                pushU64(m73, ~0ull);
                pushU64(m73, relDs2Data + 16ull);
                pushU64(m73, relRoot);
                pushU32(m73, 0u);
                m73.insert(m73.end(), rRealOhdr.begin(), rRealOhdr.end());
                m73.insert(m73.end(), ds1Ohdr.begin(), ds1Ohdr.end());
                m73.insert(m73.end(), ds2RelOhdr.begin(), ds2RelOhdr.end());
                const std::int32_t cVals[4] = {101, 202, 303, 404};
                const auto* cRaw = reinterpret_cast<const std::uint8_t*>(cVals);
                m73.insert(m73.end(), cRaw, cRaw + 16);
                const auto mhr = readHdf5DatasetsBytes(m73);
                check(mhr.ok && mhr.isMatV73 && mhr.datasets.size() == 2 &&
                      mhr.datasets[0].name == "real_var" && near(mhr.datasets[0].values[0], 1.25, 1e-12) &&
                      mhr.datasets[1].name == "real_contig" && mhr.datasets[1].values.size() == 4 &&
                      near(mhr.datasets[1].values[3], 404.0, 1e-12),
                      "MATLAB v7.3 baseAddr=512 relative root, links, and contiguous dataset decoded accurately");
            }

            // EAGLE XML schematic -> simulable MNA circuit solved in lab::solveDC (10V -> 1k/1k divider = 5.0 V)
            const std::string eagleDiv =
                "<?xml version=\"1.0\"?><eagle version=\"9.6\"><drawing><schematic><parts>"
                "<part name=\"V1\" device=\"VOLTAGE\" value=\"10V\"/>"
                "<part name=\"R1\" device=\"R-EU\" value=\"1k\"/>"
                "<part name=\"R2\" device=\"R-EU\" value=\"1k\"/>"
                "</parts><sheets><sheet><nets>"
                "<net name=\"VCC\"><segment><pinref part=\"V1\" pin=\"1\"/><pinref part=\"R1\" pin=\"1\"/></segment></net>"
                "<net name=\"OUT\"><segment><pinref part=\"R1\" pin=\"2\"/><pinref part=\"R2\" pin=\"1\"/></segment></net>"
                "<net name=\"GND\"><segment><pinref part=\"V1\" pin=\"2\"/><pinref part=\"R2\" pin=\"2\"/></segment></net>"
                "</nets></sheet></sheets></schematic></drawing></eagle>";
            const auto eagImp = importEagleSchToCircuit(eagleDiv, "divider.sch");
            const auto eagDc = lab::solveDC(eagImp.elements);
            check(eagImp.ok && eagImp.elements.size() == 3 && eagDc.ok &&
                  eagDc.nodeV.contains("OUT") && near(eagDc.nodeV.at("OUT"), 5.0, 1e-4),
                  "EAGLE XML schematic imported to simulable MNA circuit: V(OUT)=5.000 V exact");
            check(!importEagleSchToCircuit("not eagle", "bad.sch").ok, "Neg EAGLE converter rejects garbage");

            // Qucs schematic -> simulable MNA circuit solved in lab::solveDC (10V -> 1k/1k divider = 5.0 V)
            const std::string qucsDiv =
                "<Qucs Schematic 0.0.19>\n<Components>\n"
                "<Vdc V1 1 0 0 0 0 0 1 \"U=10 V\" 1>\n"
                "<GND * 1 0 30 0 0 0 0>\n"
                "<R R1 1 100 0 0 0 0 0 \"R=1 kOhm\" 1>\n"
                "<R R2 1 200 0 0 0 0 0 \"R=1 kOhm\" 1>\n"
                "</Components>\n<Wires>\n"
                "<0 -30 70 0 \"\" 0 0 0 \"\">\n"
                "<130 0 170 0 \"\" 0 0 0 \"\">\n"
                "<0 30 230 0 \"\" 0 0 0 \"\">\n"
                "</Wires>\n";
            const auto qucsImp = importQucsSchToCircuit(qucsDiv, "divider.sch");
            const auto qucsDc = lab::solveDC(qucsImp.elements);
            bool qucsHas5V = false;
            for (const auto& [nm, vv] : qucsDc.nodeV) {
                if (near(vv, 5.0, 1e-4)) qucsHas5V = true;
            }
            check(qucsImp.ok && qucsImp.elements.size() == 3 && qucsDc.ok && qucsHas5V,
                  "Qucs schematic imported to simulable MNA circuit: divider midpoint = 5.000 V exact");
            check(!importQucsSchToCircuit("invalid", "bad.sch").ok, "Neg Qucs converter rejects garbage");
        }

        // ====================================================================
        // Fase 3C: STL non-manifold loop repair + Fusion 360 OGS/ASM/Timeline
        // ====================================================================
        {
            // Synthetic two cubes sharing an edge along X=[0,1], Y=1, Z=1 (degree-4 non-manifold edge)
            auto addBox = [](std::ostringstream& os, double x0, double y0, double z0, double x1, double y1, double z1) {
                auto tri = [&](std::array<double,3> a, std::array<double,3> b, std::array<double,3> c) {
                    os << "facet normal 0 0 0\nouter loop\n"
                       << "vertex " << a[0] << " " << a[1] << " " << a[2] << "\n"
                       << "vertex " << b[0] << " " << b[1] << " " << b[2] << "\n"
                       << "vertex " << c[0] << " " << c[1] << " " << c[2] << "\n"
                       << "endloop\nendfacet\n";
                };
                std::array<double,3> v000{x0,y0,z0}, v100{x1,y0,z0}, v110{x1,y1,z0}, v010{x0,y1,z0};
                std::array<double,3> v001{x0,y0,z1}, v101{x1,y0,z1}, v111{x1,y1,z1}, v011{x0,y1,z1};
                // Outward CCW faces
                tri(v000, v010, v110); tri(v000, v110, v100); // -Z
                tri(v001, v111, v011); tri(v001, v101, v111); // +Z
                tri(v000, v100, v101); tri(v000, v101, v001); // -Y
                tri(v010, v111, v110); tri(v010, v011, v111); // +Y
                tri(v000, v001, v011); tri(v000, v011, v010); // -X
                tri(v100, v110, v111); tri(v100, v111, v101); // +X
            };
            std::ostringstream stlTxt;
            stlTxt << "solid twin_cubes\n";
            addBox(stlTxt, 0, 0, 0, 1, 1, 1);
            addBox(stlTxt, 0, 1, 1, 1, 2, 2);
            stlTxt << "endsolid twin_cubes\n";
            const std::string s = stlTxt.str();
            std::span<const std::uint8_t> rawStl(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
            std::vector<std::uint8_t> repairedBin;
            StlRepairOptions ropts;
            ropts.separateLoops = true;
            ropts.epsilonMm = 1e-4;
            const auto rep = repairNonManifoldStl(rawStl, repairedBin, ropts, "twin_cubes.stl");
            check(rep.ok && rep.before.nonManifoldEdgeCount == 1 && rep.before.nonManifoldLoopCount == 1 &&
                  rep.after.nonManifoldEdgeCount == 0 && rep.after.boundaryEdgeCount == 0 &&
                  rep.after.inconsistentEdgeCount == 0 && rep.after.degenerateFaceCount == 0 &&
                  rep.after.isClosedManifold && rep.splitVertices >= 2,
                  "repairNonManifoldStl resolves degree-4 pinch edge to closed watertight manifold");

            // Check real laptop-case.stl from local corpus (read-only) if present
            if (auto root = lab::curriculum::TecResourceIndex::discoverDriveRoot()) {
                std::error_code ec;
                for (auto it = fs::recursive_directory_iterator(*root, fs::directory_options::skip_permission_denied, ec);
                     !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                    if (ec) { ec.clear(); continue; }
                    if (!it->is_regular_file(ec)) continue;
                    const auto u8fn = it->path().filename().u8string();
                    std::string fn(reinterpret_cast<const char*>(u8fn.data()), u8fn.size());
                    for (char& c : fn) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (fn == "laptop-case.stl") {
                        std::ifstream f(it->path(), std::ios::binary | std::ios::ate);
                        if (f && f.tellg() > 0 && f.tellg() < (64LL << 20)) {
                            std::vector<std::uint8_t> buf(static_cast<std::size_t>(f.tellg()));
                            f.seekg(0);
                            f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
                            std::vector<std::uint8_t> outRep;
                            const auto lrep = repairNonManifoldStl(buf, outRep, ropts, "laptop-case.stl");
                            check(lrep.ok && lrep.before.nonManifoldEdgeCount == 34 &&
                                  lrep.after.nonManifoldEdgeCount == 0 && lrep.after.boundaryEdgeCount == 0 &&
                                  lrep.after.inconsistentEdgeCount == 0 && lrep.after.degenerateFaceCount == 0 &&
                                  lrep.after.isClosedManifold,
                                  "Real corpus laptop-case.stl 34 non-manifold edges repaired to 0/0/0/0 closed manifold");
                        }
                        break;
                    }
                }
            }
        }

        // ====================================================================
        // Oleada 4: KiCad hierarchical multi-instance pin binding, Gerber+Drill,
        // 6-layer manual PCB, GeoGebra user functions, extended MS14 writer
        // ====================================================================
        {
            // 9a. KiCad hierarchical multi-instance subsheet with isolated local nets + sheet pin binding
            const auto mhDir = fs::temp_directory_path() / "lab_kicad_multi_inst_test";
            fs::create_directories(mhDir);
            const std::string childDivSch =
                "(kicad_sch (version 20231120) (generator \"test\")\n"
                "  (lib_symbols\n"
                "    (symbol \"Device:R\" (symbol \"R_1_1\"\n"
                "      (pin passive line (at 0 2.54 270) (length 1.27) (name \"1\") (number \"1\"))\n"
                "      (pin passive line (at 0 -2.54 90) (length 1.27) (name \"2\") (number \"2\"))\n"
                "    ))\n"
                "  )\n"
                "  (symbol (lib_id \"Device:R\") (at 20 20 0) (property \"Reference\" \"R1\" (at 20 20 0)) (property \"Value\" \"1k\" (at 20 20 0)))\n"
                "  (symbol (lib_id \"Device:R\") (at 20 30 0) (property \"Reference\" \"R2\" (at 20 30 0)) (property \"Value\" \"1k\" (at 20 30 0)))\n"
                "  (wire (pts (xy 10 17.46) (xy 20 17.46)))\n"
                "  (wire (pts (xy 20 22.54) (xy 20 27.46)))\n"
                "  (wire (pts (xy 20 25) (xy 30 25)))\n"
                "  (wire (pts (xy 20 32.54) (xy 20 38)))\n"
                "  (hierarchical_label \"SIG_IN\" (at 10 17.46 0))\n"
                "  (label \"MID\" (at 20 25 0))\n"
                "  (hierarchical_label \"SIG_OUT\" (at 30 25 0))\n"
                "  (label \"GND\" (at 20 38 0))\n"
                ")\n";
            { std::ofstream f(mhDir / "div_sub.kicad_sch"); f << childDivSch; }
            const std::string topMultiSch =
                "(kicad_sch (version 20231120) (generator \"test\")\n"
                "  (lib_symbols\n"
                "    (symbol \"Simulation_SPICE:VDC\" (symbol \"VDC_1_1\"\n"
                "      (pin passive line (at 0 2.54 270) (length 1.27) (name \"+\") (number \"1\"))\n"
                "      (pin passive line (at 0 -2.54 90) (length 1.27) (name \"-\") (number \"2\"))\n"
                "    ))\n"
                "  )\n"
                "  (symbol (lib_id \"Simulation_SPICE:VDC\") (at 10 20 0) (property \"Reference\" \"V1\" (at 10 20 0)) (property \"Value\" \"10\" (at 10 20 0)))\n"
                "  (wire (pts (xy 10 17.46) (xy 40 17.46)))\n"
                "  (wire (pts (xy 40 17.46) (xy 50 17.46)))\n"
                "  (wire (pts (xy 70 17.46) (xy 90 17.46)))\n"
                "  (wire (pts (xy 110 17.46) (xy 125 17.46)))\n"
                "  (wire (pts (xy 10 22.54) (xy 10 30)))\n"
                "  (label \"VIN\" (at 40 17.46 0))\n"
                "  (label \"STAGE1_OUT\" (at 80 17.46 0))\n"
                "  (label \"STAGE2_OUT\" (at 125 17.46 0))\n"
                "  (label \"GND\" (at 10 30 0))\n"
                "  (sheet (at 50 10) (size 20 15)\n"
                "    (property \"Sheetname\" \"StageA\" (at 50 9 0))\n"
                "    (property \"Sheetfile\" \"div_sub.kicad_sch\" (at 50 26 0))\n"
                "    (pin \"SIG_IN\" input (at 50 17.46 180))\n"
                "    (pin \"SIG_OUT\" output (at 70 17.46 0))\n"
                "  )\n"
                "  (sheet (at 90 10) (size 20 15)\n"
                "    (property \"Sheetname\" \"StageB\" (at 90 9 0))\n"
                "    (property \"Sheetfile\" \"div_sub.kicad_sch\" (at 90 26 0))\n"
                "    (pin \"SIG_IN\" input (at 90 17.46 180))\n"
                "    (pin \"SIG_OUT\" output (at 110 17.46 0))\n"
                "  )\n"
                ")\n";
            { std::ofstream f(mhDir / "top_multi.kicad_sch"); f << topMultiSch; }
            const auto mhImp = importKicadSchFile(mhDir / "top_multi.kicad_sch");
            bool hasStageAR1 = false, hasStageBR1 = false, isolatedIds = true;
            std::set<std::string> seenIds;
            for (const auto& el : mhImp.elements) {
                if (!seenIds.insert(el.id).second) isolatedIds = false;
                if (el.id == "StageA_R1") hasStageAR1 = true;
                if (el.id == "StageB_R1") hasStageBR1 = true;
            }
            check(mhImp.ok && hasStageAR1 && hasStageBR1 && isolatedIds &&
                  mhImp.metadata.at("hierarchical_sheets") == "2",
                  "KiCad hierarchical multi-instance subsheet imports StageA & StageB with isolated IDs/nets");

            // 9b. Gerber RS-274X + Excellon NC-Drill export
            const auto benchG = lab::makePresetBench(0);
            const auto gDir = fs::temp_directory_path() / "lab_gerber_drill_test";
            std::error_code gec;
            fs::remove_all(gDir, gec);
            const auto gRes = lab::schematics::exportPcbGerberAndDrill(benchG, nullptr, {}, gDir);
            check(gRes.ok && gRes.filesWritten.size() == 5 && gRes.drillHits > 0 &&
                  fs::is_regular_file(gDir / "F_Cu.gbr") &&
                  fs::is_regular_file(gDir / "B_Cu.gbr") &&
                  fs::is_regular_file(gDir / "Edge_Cuts.gbr") &&
                  fs::is_regular_file(gDir / "F_SilkS.gbr") &&
                  fs::is_regular_file(gDir / "board.drl"),
                  "exportPcbGerberAndDrill writes valid RS-274X Gerbers + Excellon .drl (" +
                      std::to_string(gRes.drillHits) + " drill hits)");
            const auto fcuCheck = inspectEdaOrMeshFile(gDir / "F_Cu.gbr");
            check(fcuCheck.ok && fcuCheck.format == "gerber_rs274x",
                  "Exported F_Cu.gbr passes gerber_rs274x structural inspection");

            // 9c. Manual PCB layout preserved on 6-layer stackup (no silent reset)
            lab::LabBenchState twoR;
            twoR.comps.push_back(lab::BenchComp{"R1", "R", "N_A", "N_B", 1000.0});
            twoR.comps.push_back(lab::BenchComp{"R2", "R", "N_A", "N_B", 2200.0});
            const auto pcbParts = lab::schematics::describeBenchPcb(twoR);
            lab::schematics::PcbLayout man6;
            man6.width = 60.0; man6.height = 40.0;
            man6.placements = {{"R1", 12.0, 14.0, 0}, {"R2", 12.0, 26.0, 0}};
            man6.tracks = {{"R1.1", "R2.1", "F.Cu", 0.3, {}}, {"R1.2", "R2.2", "B.Cu", 0.3, {}}};
            const auto rev6 = lab::schematics::inspectPcbLayout(pcbParts, man6);
            std::string pcb6Text;
            if (rev6.ready()) {
                pcb6Text = lab::schematics::exportManualKiCadPcb(twoR, man6, {}, "Manual6L", 6);
            }
            check(rev6.ready() &&
                  pcb6Text.find("In1.Cu") != std::string::npos &&
                  pcb6Text.find("In4.Cu") != std::string::npos &&
                  pcb6Text.find("(at 12 14") != std::string::npos,
                  "exportManualKiCadPcb preserves manual placements on 6-layer stackup");

            // 9d. GeoGebra user-defined function call f(a) and nested g(x+1)
            GgbDocument ggbDoc;
            ggbDoc.ok = true;
            GgbElement slA; slA.type = "numeric"; slA.label = "a"; slA.hasValue = true; slA.value = 3.0; slA.isSlider = true;
            ggbDoc.elements.push_back(slA);
            ggbDoc.expressions.push_back({"f", "f(x) = x^2 + 1"});
            ggbDoc.expressions.push_back({"g", "g(x) = f(x + 1) + 2"});
            ggbDoc.expressions.push_back({"val", "val = f(a) + g(2)"});
            const auto ggbEv = evaluateGgbDocument(ggbDoc, {}, -2.0, 2.0, 5);
            // f(3) = 10, g(2) = f(3) + 2 = 12 => val = 22
            check(ggbEv.ok && ggbEv.scalars.contains("val") && near(ggbEv.scalars.at("val"), 22.0, 1e-9),
                  "GeoGebra evaluator resolves user-defined function calls f(a) + g(2) == 22");

            // 9e. Extended MS14 writer round-trip for additional semiconductor/IC kinds
            lab::LabBenchState msExt;
            auto addC = [&](const std::string& id, const std::string& kind, double nom, int col, int pins = 3) {
                lab::BenchComp c;
                c.id = id; c.kind = kind; c.nominal = nom;
                c.a = "H:0:" + std::to_string(col);
                c.b = "H:2:" + std::to_string(col);
                if (pins >= 3) c.c = "H:4:" + std::to_string(col);
                msExt.comps.push_back(c);
            };
            addC("Q1", "BJT_PNP", 150.0, 4);
            addC("M1", "NMOS", 1.5, 8);
            addC("IG1", "IGBT", 5.0, 12);
            addC("TR1", "TRIAC", 1.0, 16);
            addC("U1", "NE555", 0.0, 20);
            addC("VR1", "REGULATOR", 5.0, 24);
            addC("BT1", "BATTERY", 9.0, 28, 2);
            const auto msBytes = exportMs14Bytes(msExt, "ExtendedKinds");
            const auto msRt = importMs14Bytes(msBytes);
            check(!msBytes.empty() && msRt.ok && msRt.components.size() >= 7,
                  "exportMs14Bytes writes & round-trips extended component kinds (" +
                      std::to_string(msRt.components.size()) + " comps)");
        }
    }

    std::cout << "[SUMMARY] universal_interoperability_v3_tests: " << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
