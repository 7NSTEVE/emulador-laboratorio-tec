// lab_cli — CLI del laboratorio completo (presets, circuitos JSON, modos DMM/Scope/Gen)
// usando el motor C++ (labengine). Usado por Blender, scripts de pruebas y el servidor MCP.
#include "lab_circuit.h"
#include "control/control_engine.h"
#include "control/modbus_tcp.h"
#include "control/opcua_tcp.h"
#include "control/plc_runtime.h"
#include "control/scada_bus.h"
#include "curriculum/software_compat.h"
#include "curriculum/tec_curriculum_catalog.h"
#include "curriculum/tec_resource_index.h"
#include "digital/fpga_toolchain.h"
#include "digital/vcd_parser.h"
#include "digital/verilog_runner.h"
#include "digital/vhdl_fpga.h"
#include "dsp/em_engine.h"
#include "dsp/signals_engine.h"
#include "electronics/ads1115_bpm.h"
#include "importers/cad_brep_step.h"
#include "importers/f3d_importer.h"
#include "importers/ggb_importer.h"
#include "importers/matlab_subset.h"
#include "importers/ms14_importer.h"
#include "importers/ms14_writer.h"
#include "importers/pdsprj_importer.h"
#include "importers/pdsprj_writer.h"
#include "importers/slx_importer.h"
#include "importers/stl_inspector.h"
#include "importers/universal_format_importers.h"
#include "instruments/gdm8341/GdmScpi.h"
#include "instruments/hdg3000b/HdgScpi.h"
#include "mcu/arduino_uno.h"
#include "mcu/arm_cortex_m.h"
#include "mcu/multi_arch_cpus.h"
#include "mcu/riscv_cpu.h"
#include "project/interoperability_matrix.h"
#include "project/universal_project_ir.h"
#include "catalog/master_catalog_db.h"
#include "physics/em_fem_adaptive.h"
#include "physics/galvanometer.h"
#include "physics/multidomain_engines.h"
#include "physics/quantum_tcad.h"
#include "schematics/kicad_exporter.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string_view>
#include <utility>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
template<typename T>
bool readNumber(const std::string& text, T& value) {
    const auto end = text.data() + text.size();
    const char* start = text.data();
    if (!text.empty() && text.front() == '+') {
        ++start;
        if (start == end || *start == '-') return false;
    }
    const auto [next, err] = std::from_chars(start, end, value);
    return err == std::errc{} && next == end && std::isfinite(value);
}

std::vector<std::string> splitSpec(const std::string& text, char delimiter = ':') {
    std::vector<std::string> fields;
    std::istringstream input(text);
    for (std::string field; std::getline(input, field, delimiter); ) fields.push_back(field);
    if (text.ends_with(delimiter)) fields.emplace_back();
    return fields;
}

bool isValidUtf8(const std::string& s) {
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    std::size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = p[i];
        if (c < 0x80) { ++i; continue; }
        std::size_t extra = 0;
        if ((c & 0xE0) == 0xC0 && c >= 0xC2) extra = 1;
        else if ((c & 0xF0) == 0xE0) extra = 2;
        else if ((c & 0xF8) == 0xF0 && c <= 0xF4) extra = 3;
        else return false;
        if (i + extra >= n) return false;
        for (std::size_t k = 1; k <= extra; ++k) {
            if ((p[i + k] & 0xC0) != 0x80) return false;
        }
        i += extra + 1;
    }
    return true;
}

std::filesystem::path cliUtf8Path(const std::string& s) {
    std::error_code ec;
    if (isValidUtf8(s)) {
        try {
            std::filesystem::path pUtf8(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
            if (std::filesystem::exists(pUtf8, ec)) return pUtf8;
            std::filesystem::path pNative(s);
            if (std::filesystem::exists(pNative, ec)) return pNative;
            return pUtf8;
        } catch (...) {
        }
    }
    return std::filesystem::path(s);
}
int emitJsonOut(const std::string& json, const std::string& outFile, bool ok = true) {
    if (!outFile.empty() && outFile != "-") {
        std::ofstream ofs(cliUtf8Path(outFile), std::ios::binary | std::ios::trunc);
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", outFile.c_str()); return 1; }
        ofs << json << "\n";
    } else {
        std::fwrite(json.data(), 1, json.size(), stdout);
        std::fputc('\n', stdout);
    }
    return ok ? 0 : 1;
}

bool hasAsciiExtension(const std::filesystem::path& path, std::u8string_view expected) {
    auto ext = path.extension().u8string();
    for (auto& c : ext) {
        if (c >= u8'A' && c <= u8'Z') c = static_cast<char8_t>(c + (u8'a' - u8'A'));
    }
    return ext == expected;
}

int emitProteusNeutralJson(std::string json, const std::string& output, bool ok,
                           const lab::project::UniversalProject* projection = nullptr) {
    // All callers pass a JSON object from a built-in serializer. A successful
    // report is not an independently verified hierarchy or a native export.
    json.pop_back();
    json += ",\"exportScope\":\"neutral-json-only\",\"projectIntegralReady\":false,"
            "\"nativeProteusExported\":false,\"requiresOriginal\":true";
    if (projection) {
        const auto binary = projection->metadata.find("binary_decoded");
        const bool hasRoot = binary != projection->metadata.end() && binary->second == "true";
        const auto unresolved = std::count_if(projection->dependencies.begin(), projection->dependencies.end(),
                                              [](const auto& dep) { return !dep.resolved; });
        const auto opaque = std::count_if(projection->entries.begin(), projection->entries.end(),
                                          [](const auto& member) { return member.opaque; });
        json += std::string(",\"analysisScope\":\"") + (hasRoot ? "root-only" : "container-only") + "\""
              + ",\"unresolvedDeclaredDependencies\":" + std::to_string(unresolved)
              + ",\"opaqueOrUnverifiedMembers\":" + std::to_string(opaque)
              + ",\"sourceSha256\":\"" + projection->rootSha256 + "\"";
    }
    json += '}';
    if (output == "-") return emitJsonOut(json, "-", ok);
    const auto destination = cliUtf8Path(output);
    if (!hasAsciiExtension(destination, u8".json")
#ifdef _WIN32
        || destination.filename().native().find(L':') != std::wstring::npos
#endif
    ) {
        std::fputs("Proteus: el informe neutral requiere un archivo .json nuevo (o -); no se exporta .pdsprj\n", stderr);
        return 2;
    }
    // Exclusive creation guards the original and any existing destination,
    // without a check-then-truncate gap.
    std::ofstream out(destination, std::ios::binary | std::ios::noreplace);
    if (!out) {
        std::fputs("Proteus: no se pudo crear el informe .json; el destino debe ser nuevo y escribible\n", stderr);
        return 1;
    }
    out << json << '\n';
    out.close();
    if (!out) {
        std::fputs("Proteus: no se pudo terminar de escribir el informe .json\n", stderr);
        return 1;
    }
    return ok ? 0 : 1;
}
} // namespace

using namespace lab;

static int labCliMain(int argc, char** argv) {
    int preset = 0;
    std::string stateIn, stateOut, outJson = "lab_result.json", kicadOut, kicadPcbOut;
    int kicadPcbLayers = 2;
    std::map<std::string,std::string> kicadFootprints;
    bool cmdKicadFootprintsList = false;
    bool explicitOut = false;
    std::string dmmJack, samplesOut, solverArg, exportSpice, exportCsv, isolateGndArg;
    std::string probe1, dmmMode, genWave, dmmProbes, psuModeStr;
    double genFreq = -1, genVpp = -1, vdiv1 = -1, sdiv = -1;
    double psuV = -1, psuI = -1, psuCh2V = -1, psuCh2I = -1, trigLvl = 1e9;
    int screenAttn = -1, stopRun = -1, trigSlope = -1, mathModeArg = -1;
    // Subcomandos Suite TEC (Fase 6)
    bool cmdTecAreas = false, cmdTecPractices = false, cmdTecSoftware = false, cmdTecResources = false;
    bool cmdAcSweep = false, cmdEmSmith = false, cmdPvSweep = false;
    std::string areaFilter, importPath, controlPlant, controlMode = "step", dspMode;
    std::string resourceCourse, resourceExt, resourceQuery;
    int resourceLimit = 200;
    std::string verilogSrc, verilogSynthSrc, verilogTop, vcdPath, riscvArg, stlPath, stlRepairIn, stlRepairOut, ms14ExportOut, ggbPath, slxPath, matlabArg;
    bool verilogRequireBitstreamRoundTrip = false;
    bool pdsprjInferLabels = false;
    std::vector<std::string> riscvBps;
    std::string riscvEcallAbi;
    std::string avrHexPath, avrL298nArg, avrUartRx;
    double avrArefV = -1.0;
    int avrLcdAddr = -1;
    std::string v3InspectPath, v3RoundTripPath, v3EditArg, v3TouchstonePath, v3GgbEvalPath;
    std::string matInspectPath, edaInspectPath, tsExportPath, spiceRoundtripOut, dspChebSpec, emQwaveSpec;
    std::string emSmithSpec, emPlaneWaveSpec;
    double tsInterpHz = -1.0;
    bool cmdV3Matrix = false, cmdV3AuditDrive = false;
    bool cmdV4Summary = false, cmdV4Plan809 = false, explicitRepair = false;
    std::string v4Lab, v4Course, v4Status, v4Trace, v4Wire, v4ThreePhase, v4Timing, v4Ecg, repairActions, cadMaterial;
    std::map<std::string, double> v4Params;
    std::map<std::string, std::pair<double, double>> galvanometers;
    int plcScans = 0, armMax = 10, cadFins = 10;
    const auto invalidSpec = [](const char* option) {
        std::fprintf(stderr, "Parametros invalidos: %s\n", option);
        return 2;
    };
    std::string v4SearchQuery, v4SynthSpec, v4Em2dMode, v4MotorSpec, v4ConvSpec, v4VlsiSpec, v4FaultId, v4ExpandIc, v4PhysicsExp;
    std::string v4Em3dMode, v4PlcSpec, v4VlsiTcadMode, v4GdsiiCell, v4RfIcMode, v4CadMode, cadStepOut, cadStlOut, armMcuArg, memHierMode;
    std::string v4SensorMode, v4DisplayMode, v4VinstMode, v4AdvDeviceMode, v4GdsiiSvgOut, v4GdsiiOut, v4RobotSpec;
    std::string v4McTolMode, v4PassiveScaleKind, v4SubsystemSpec, v4FemStlPath;
    std::string v4McuArch, v4VhdlFpgaMode, v4Payload;
    std::string v4FpgaSynthSpec, v4FpgaFamily = "ice40", v4ScadaSpec, v4FemAdaptiveMode, v4QuantumTcadSpec;
    std::string pdsprjExportOut, kicadDrcPath, hdgScpiCmd, gdmScpiCmd;
    std::string v3Hdf5Path, v3EagleCircuitPath, v3QucsCircuitPath;
    std::string v3F3dMeshIn, v3F3dMeshOut;
    std::string v3F3dStepIn, v3F3dStepOut;
    std::string v3KicadSchPath;
    int v4McTrials = 2000;
    bool cmdTransistorLevel = false;
    bool cmdPlcModbusLoopback = false;
    bool cmdPlcOpcUaLoopback = false;
    double ads1115Bpm = -1.0, pvIrrad = 1000.0, pvTemp = 25.0, avrMs = 120.0;
    std::map<std::string, double> avrPins;

    const auto printHelp = []() {
        std::fputs(
            "lab_cli - Interfaz de linea de comandos del Laboratorio de Electronica\n"
            "Uso: lab_cli [opciones]\n\n"
            "Banco y simulacion:\n"
            "  -h, --help                 Muestra esta ayuda sin ejecutar simulacion ni escribir archivos\n"
            "  --preset <N>               Carga el banco predefinido N (por defecto 0)\n"
            "  --state-in <archivo.json>  Carga un estado completo de banco desde JSON\n"
            "  --state-out <archivo.json> Guarda el estado resultante del banco en JSON\n"
            "  --out <archivo.json|->     Archivo JSON de salida ('-' imprime en stdout)\n"
            "  --solver <mna|ngspice|both> Selecciona el motor electrico\n"
            "  --ac-sweep                 Ejecuta barrido AC (Bode/resonancia) del banco activo\n"
            "  --export-spice <ruta.cir>  Exporta netlist SPICE del banco\n"
            "  --export-csv <ruta.csv>    Exporta formas de onda del osciloscopio a CSV\n"
            "  --samples-out <ruta.csv>   Exporta muestras sincronas completas a CSV\n"
            "  --kicad-out <ruta.kicad_sch> Exporta esquematico KiCad\n"
            "  --kicad-pcb-out <ruta.kicad_pcb> [--kicad-pcb-layers 2|4|6|8] Exporta PCB KiCad\n"
            "  --kicad-pcb-diffpair-out <ruta.kicad_pcb> Exporta PCB multicapa de impedancia controlada\n\n"
            "Instrumentos:\n"
            "  --probe <off|x1|x10> --vdiv1 <V> --sdiv <s> --trig <V> --trig-slope <0|1>\n"
            "  --math <0|1|2|3> --isolate-gnd <on|off> --run | --stop\n"
            "  --dmm-mode <DCV|ACV|OHM|DCI|ACI|CONT|DIODE> --dmm-jack <V|mA> --dmm-probes <on|off>\n"
            "  --wave <sine|square|triangle|ramp|pulse|noise|dc> --freq <Hz> --vpp <V>\n"
            "  --psu-v <V> --psu-i <A> --psu-ch2-v <V> --psu-ch2-i <A> --psu-mode <indep|series|parallel>\n\n"
            "Dominios, interoperabilidad y catalogo:\n"
            "  --import-file <ruta> | --v3-inspect <ruta> | --v3-roundtrip <ruta> | --v3-matrix\n"
            "  Los informes Proteus son JSON neutral; --out requiere un archivo .json nuevo o -\n"
            "  --control-plant <spec> --control-mode <step|bode|nyquist|rlocus|c2d> | --slx <ruta.slx> | --matlab <ruta.m>\n"
            "  --dsp-mode <spec> | --em-smith | --em-smith-spec <spec> | --em-plane-wave <spec>\n"
            "  --verilog <ruta.v> | --verilog-synth <ruta.v> | --vcd <ruta.vcd> | --riscv <ruta.asm> | --avr-hex <ruta.hex>\n"
            "  --verilog-require-bitstream-roundtrip  Con --verilog-synth: exige SHA-256 y reempaquetado iCE40 identico.\n"
            "  --plc-modbus-loopback | --plc-opcua-loopback | --v4-plc <spec> | --v4-scada-sim <escenario>\n"
            "  --v4-fpga-synth <verilog|ruta> [--v4-fpga-family ice40|ecp5|xilinx] | --v4-fem-adaptive <modo>\n"
            "  --v4-quantum-tcad <3nm:gaafet|7nm:finfet> | --hdg-scpi <cmd> | --gdm-scpi <cmd>\n"
            "  --export-ms14 <ruta.ms14> | --export-pdsprj <ruta.pdsprj> | --v3-stl-repair <in.stl> <out.stl> | --kicad-drc <ruta.kicad_pcb>\n"
            "  --v4-em2d <modo> | --v4-em3d <modo> | --v4-vlsi-cmos <spec> | --v4-vlsi-tcad <modo> | --v4-gdsii <celda>\n"
            "  --v4-catalog-summary | --v4-catalog-search <q> | --v4-plan809 | --pv-sweep | --ads1115-bpm <bpm>\n",
            stdout);
    };

    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h") || !std::strcmp(argv[i], "/?")) {
            printHelp();
            return 0;
        }
        if (!std::strcmp(argv[i], "--v4-mc-tol") && i + 1 < argc) { v4McTolMode = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-trials") && i + 1 < argc) { v4McTrials = std::atoi(argv[++i]); continue; }
        if (!std::strcmp(argv[i], "--v4-passive-scale") && i + 1 < argc) { v4PassiveScaleKind = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-subsystem") && i + 1 < argc) { v4SubsystemSpec = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-mcu-arch") && i + 1 < argc) { v4McuArch = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-vhdl-fpga") && i + 1 < argc) { v4VhdlFpgaMode = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-payload") && i + 1 < argc) { v4Payload = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-fem-stl") && i + 1 < argc) { v4FemStlPath = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v3-hdf5") && i + 1 < argc) { v3Hdf5Path = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v3-eagle-circuit") && i + 1 < argc) { v3EagleCircuitPath = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v3-qucs-circuit") && i + 1 < argc) { v3QucsCircuitPath = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-fpga-synth") && i + 1 < argc) { v4FpgaSynthSpec = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-fpga-family") && i + 1 < argc) { v4FpgaFamily = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-scada-sim") && i + 1 < argc) { v4ScadaSpec = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-fem-adaptive") && i + 1 < argc) { v4FemAdaptiveMode = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v4-quantum-tcad") && i + 1 < argc) { v4QuantumTcadSpec = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--export-pdsprj") && i + 1 < argc) { pdsprjExportOut = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v3-stl-repair") && i + 2 < argc) { stlRepairIn = argv[++i]; stlRepairOut = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v3-f3d-export-mesh") && i + 2 < argc) { v3F3dMeshIn = argv[++i]; v3F3dMeshOut = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v3-f3d-export-step") && i + 2 < argc) { v3F3dStepIn = argv[++i]; v3F3dStepOut = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--v3-kicad-sch") && i + 1 < argc) { v3KicadSchPath = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--kicad-drc") && i + 1 < argc) { kicadDrcPath = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--hdg-scpi") && i + 1 < argc) { hdgScpiCmd = argv[++i]; continue; }
        if (!std::strcmp(argv[i], "--gdm-scpi") && i + 1 < argc) { gdmScpiCmd = argv[++i]; continue; }

        // MSVC limits nesting in long else-if chains. A flag consumed here
        // must never be reconsidered by the second group, including its value.
        bool handled = true;
        if (!std::strcmp(argv[i], "--preset") && i + 1 < argc) preset = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--state-in") && i + 1 < argc) stateIn = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-galvanometer")) {
            const auto spec = ++i < argc ? splitSpec(argv[i]) : std::vector<std::string>{};
            double ohms = 0.0, fs = 0.0;
            if (spec.size() != 3 || spec[0].empty() || !readNumber(spec[1], ohms) || ohms < 1e-3 ||
                !readNumber(spec[2], fs) || fs <= 0.0 ||
                !galvanometers.try_emplace(spec[0], ohms, fs).second)
                return invalidSpec("--v4-galvanometer ID:ohm:A_fondo_escala");
        }
        else if (!std::strcmp(argv[i], "--kicad-out")) {
            if (i+1>=argc || !kicadOut.empty() || !argv[i+1][0] ||
                std::string_view(argv[i+1]).starts_with("--")) {
                std::fputs("Use --kicad-out una vez con una ruta .kicad_sch nueva\n",stderr);
                return 2;
            }
            kicadOut=argv[++i];
        }
        else if (!std::strcmp(argv[i], "--kicad-pcb-out")) {
            if (i+1>=argc || !kicadPcbOut.empty() || !argv[i+1][0] ||
                std::string_view(argv[i+1]).starts_with("--")) {
                std::fputs("Use --kicad-pcb-out una vez con una ruta .kicad_pcb nueva\n",stderr);
                return 2;
            }
            kicadPcbOut=argv[++i];
        }
        else if (!std::strcmp(argv[i], "--kicad-pcb-layers") && i+1<argc) {
            const int reqL = std::atoi(argv[++i]);
            kicadPcbLayers = (reqL >= 8) ? 8 : (reqL >= 6) ? 6 : (reqL >= 4) ? 4 : 2;
        }
        else if (!std::strcmp(argv[i], "--kicad-pcb-diffpair-out") && i+1<argc) {
            const auto outP = cliUtf8Path(argv[++i]);
            const int nL = (kicadPcbLayers >= 8) ? 8 : 6;
            const std::string pcb = schematics::exportControlledImpedanceKiCadPcb(nL, 90.0, 0.20);
            std::ofstream os(outP, std::ios::binary | std::ios::trunc);
            if (!os) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo escribir PCB\"}", "-", false);
            os << pcb;
            os.close();
            return emitJsonOut("{\"ok\":true,\"format\":\"kicad_pcb_diffpair\",\"layers\":" +
                               std::to_string(nL) + ",\"bytes\":" + std::to_string(pcb.size()) + "}", "-");
        }
        else if (!std::strcmp(argv[i], "--kicad-footprints-list")) {
            cmdKicadFootprintsList = true;
        }
        else if (!std::strcmp(argv[i], "--kicad-footprint")) {
            if (i+1>=argc) {
                std::fputs("Falta --kicad-footprint ID=Biblioteca:Huella\n",stderr);
                return 2;
            }
            std::string assignment=argv[++i];
            const auto eq=assignment.find('=');
            if (eq==std::string::npos || eq==0 || eq+1==assignment.size() ||
                assignment.size()>512 || assignment.find('=',eq+1)!=std::string::npos ||
                !kicadFootprints.emplace(assignment.substr(0,eq),assignment.substr(eq+1)).second) {
                std::fputs("Use --kicad-footprint ID=Biblioteca:Huella; no repita un ID\n",stderr);
                return 2;
            }
        }
        else if (!std::strcmp(argv[i], "--state-out") && i + 1 < argc) stateOut = argv[++i];
        else if (!std::strcmp(argv[i], "--samples-out") && i+1<argc) samplesOut=argv[++i];
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) { outJson = argv[++i]; explicitOut = true; }
        else if (!std::strcmp(argv[i], "--probe") && i + 1 < argc) probe1 = argv[++i];
        else if (!std::strcmp(argv[i], "--screen-attn") && i + 1 < argc) screenAttn = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--dmm-jack") && i+1<argc) dmmJack=argv[++i];
        else if (!std::strcmp(argv[i], "--dmm-mode") && i + 1 < argc) dmmMode = argv[++i];
        else if (!std::strcmp(argv[i], "--dmm-probes") && i + 1 < argc) dmmProbes = argv[++i];
        else if (!std::strcmp(argv[i], "--wave")) {
            if (++i >= argc) return invalidSpec("--wave");
            genWave = argv[i];
            // Modulation is independent of the carrier waveform.
            if (genWave != "sine" && genWave != "square" && genWave != "triangle" &&
                genWave != "ramp" && genWave != "pulse" && genWave != "noise" && genWave != "dc")
                return invalidSpec("--wave: sine|square|triangle|ramp|pulse|noise|dc");
        }
        else if (!std::strcmp(argv[i], "--freq") && i + 1 < argc) genFreq = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--vpp") && i + 1 < argc) genVpp = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--vdiv1") && i + 1 < argc) vdiv1 = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--sdiv") && i + 1 < argc) sdiv = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-v") && i + 1 < argc) psuV = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-i") && i + 1 < argc) psuI = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-ch2-v") && i + 1 < argc) psuCh2V = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-ch2-i") && i + 1 < argc) psuCh2I = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-mode") && i + 1 < argc) psuModeStr = argv[++i];
        else if (!std::strcmp(argv[i], "--trig") && i + 1 < argc) trigLvl = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--trig-slope") && i + 1 < argc) trigSlope = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--stop")) stopRun = 0;
        else if (!std::strcmp(argv[i], "--run")) stopRun = 1;
        else if (!std::strcmp(argv[i], "--solver") && i + 1 < argc) solverArg = argv[++i];
        else if (!std::strcmp(argv[i], "--export-spice") && i + 1 < argc) exportSpice = argv[++i];
        else if (!std::strcmp(argv[i], "--export-csv") && i + 1 < argc) exportCsv = argv[++i];
        else if (!std::strcmp(argv[i], "--isolate-gnd") && i + 1 < argc) isolateGndArg = argv[++i];
        else if (!std::strcmp(argv[i], "--math")) {
            if (i+1>=argc || !readNumber(argv[++i],mathModeArg) || mathModeArg<0 || mathModeArg>3) {
                std::fprintf(stderr,"--math expects 0 (off), 1 (-), 2 (+) or 3 (product V2)\n");
                return 1;
            }
        }
        else if (!std::strcmp(argv[i], "--tec-areas")) cmdTecAreas = true;
        else if (!std::strcmp(argv[i], "--tec-practices")) cmdTecPractices = true;
        else if (!std::strcmp(argv[i], "--tec-software")) cmdTecSoftware = true;
        else if (!std::strcmp(argv[i], "--tec-resources")) cmdTecResources = true;
        else if (!std::strcmp(argv[i], "--area") && i + 1 < argc) areaFilter = argv[++i];
        else if (!std::strcmp(argv[i], "--tec-course")) {
            if (++i >= argc) return invalidSpec("--tec-course");
            resourceCourse = argv[i];
        }
        else if (!std::strcmp(argv[i], "--tec-ext")) {
            if (++i >= argc) return invalidSpec("--tec-ext");
            resourceExt = argv[i];
        }
        else if (!std::strcmp(argv[i], "--tec-query")) {
            if (++i >= argc) return invalidSpec("--tec-query");
            resourceQuery = argv[i];
        }
        else if (!std::strcmp(argv[i], "--tec-limit")) {
            if (++i >= argc || !readNumber(std::string(argv[i]), resourceLimit) ||
                resourceLimit < 1 || resourceLimit > 500)
                return invalidSpec("--tec-limit (1..500)");
        }
        else if (!std::strcmp(argv[i], "--import-file") && i + 1 < argc) importPath = argv[++i];
        else if (!std::strcmp(argv[i], "--ac-sweep")) cmdAcSweep = true;
        else if (!std::strcmp(argv[i], "--control-plant") && i + 1 < argc) controlPlant = argv[++i];
        else if (!std::strcmp(argv[i], "--control-mode") && i + 1 < argc) controlMode = argv[++i];
        else if (!std::strcmp(argv[i], "--slx") && i + 1 < argc) slxPath = argv[++i];
        else if (!std::strcmp(argv[i], "--matlab") && i + 1 < argc) matlabArg = argv[++i];
        else if (!std::strcmp(argv[i], "--dsp-mode")) {
            if (++i >= argc || !*argv[i]) return invalidSpec("--dsp-mode");
            dspMode = argv[i];
        }
        else if (!std::strcmp(argv[i], "--em-smith")) cmdEmSmith = true;
        else if (!std::strcmp(argv[i], "--em-smith-spec") || !std::strcmp(argv[i], "--em-plane-wave")) {
            const std::string opt = argv[i];
            auto& spec = opt == "--em-smith-spec" ? emSmithSpec : emPlaneWaveSpec;
            if (++i >= argc || !*argv[i] || !spec.empty()) return invalidSpec(opt.c_str());
            spec = argv[i];
        }
        else if (!std::strcmp(argv[i], "--verilog") && i + 1 < argc) verilogSrc = argv[++i];
        else if (!std::strcmp(argv[i], "--verilog-synth")) {
            if (++i >= argc || !argv[i][0] || std::string_view(argv[i]).starts_with("--"))
                return invalidSpec("--verilog-synth requiere fuente o ruta Verilog");
            verilogSynthSrc = argv[i];
        }
        else if (!std::strcmp(argv[i], "--verilog-require-bitstream-roundtrip"))
            verilogRequireBitstreamRoundTrip = true;
        else if (!std::strcmp(argv[i], "--verilog-top") && i + 1 < argc) verilogTop = argv[++i];
        else if (!std::strcmp(argv[i], "--vcd") && i + 1 < argc) vcdPath = argv[++i];
        else if (!std::strcmp(argv[i], "--riscv") && i + 1 < argc) riscvArg = argv[++i];
        else if (!std::strcmp(argv[i], "--riscv-bp") && i + 1 < argc) riscvBps.push_back(argv[++i]);
        else if (!std::strcmp(argv[i], "--riscv-ecall-abi")) {
            if (++i >= argc) return invalidSpec("--riscv-ecall-abi: rars|venus");
            riscvEcallAbi = argv[i];
            if (riscvEcallAbi != "rars" && riscvEcallAbi != "venus")
                return invalidSpec("--riscv-ecall-abi: rars|venus");
        }
        else if (!std::strcmp(argv[i], "--pv-sweep")) cmdPvSweep = true;
        else if (!std::strcmp(argv[i], "--pv-irrad") && i + 1 < argc) pvIrrad = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--pv-temp") && i + 1 < argc) pvTemp = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--ads1115-bpm") && i + 1 < argc) ads1115Bpm = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--inspect-stl") && i + 1 < argc) stlPath = argv[++i];
        else if (!std::strcmp(argv[i], "--repair-stl") && i + 2 < argc) { stlRepairIn = argv[++i]; stlRepairOut = argv[++i]; }
        else if (!std::strcmp(argv[i], "--export-ms14") && i + 1 < argc) ms14ExportOut = argv[++i];
        else if (!std::strcmp(argv[i], "--pdsprj-infer-labels")) pdsprjInferLabels = true;
        else if (!std::strcmp(argv[i], "--inspect-ggb") && i + 1 < argc) ggbPath = argv[++i];
        else if (!std::strcmp(argv[i], "--avr-hex") && i + 1 < argc) avrHexPath = argv[++i];
        else if (!std::strcmp(argv[i], "--avr-ms") && i + 1 < argc) avrMs = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--avr-l298n") && i + 1 < argc) avrL298nArg = argv[++i];
        else if (!std::strcmp(argv[i], "--avr-uart-rx") && i + 1 < argc) avrUartRx = argv[++i];
        else if (!std::strcmp(argv[i], "--avr-aref") && i + 1 < argc) avrArefV = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--avr-lcd-addr") && i + 1 < argc) avrLcdAddr = static_cast<int>(std::strtol(argv[++i], nullptr, 0));
        else handled = false;
        if (handled) continue;

        if (!std::strcmp(argv[i], "--v3-inspect") && i + 1 < argc) v3InspectPath = argv[++i];
        else if (!std::strcmp(argv[i], "--v3-roundtrip") && i + 1 < argc) v3RoundTripPath = argv[++i];
        else if (!std::strcmp(argv[i], "--v3-edit") && i + 1 < argc) v3EditArg = argv[++i];
        else if (!std::strcmp(argv[i], "--v3-matrix")) cmdV3Matrix = true;
        else if (!std::strcmp(argv[i], "--v3-audit-drive")) cmdV3AuditDrive = true;
        else if (!std::strcmp(argv[i], "--v3-touchstone") && i + 1 < argc) v3TouchstonePath = argv[++i];
        else if (!std::strcmp(argv[i], "--v3-touchstone-interp") && i + 1 < argc) tsInterpHz = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--v3-touchstone-export") && i + 1 < argc) tsExportPath = argv[++i];
        else if (!std::strcmp(argv[i], "--v3-spice-export") && i + 1 < argc) spiceRoundtripOut = argv[++i];
        else if (!std::strcmp(argv[i], "--mat-inspect") && i + 1 < argc) matInspectPath = argv[++i];
        else if (!std::strcmp(argv[i], "--eda-inspect") && i + 1 < argc) edaInspectPath = argv[++i];
        else if (!std::strcmp(argv[i], "--dsp-chebyshev") && i + 1 < argc) dspChebSpec = argv[++i];
        else if (!std::strcmp(argv[i], "--em-qwave") && i + 1 < argc) emQwaveSpec = argv[++i];
        else if (!std::strcmp(argv[i], "--v3-ggb-eval") && i + 1 < argc) { v3GgbEvalPath = argv[++i]; continue; }
        else if (!std::strcmp(argv[i], "--v4-catalog-summary")) cmdV4Summary = true;
        else if (!std::strcmp(argv[i], "--v4-catalog-lab") && i + 1 < argc) v4Lab = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-catalog-course") && i + 1 < argc) v4Course = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-catalog-status") && i + 1 < argc) v4Status = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-repair-actions") && i + 1 < argc) {
            explicitRepair = true;
            repairActions = argv[++i];
        }
        else if (!std::strcmp(argv[i], "--v4-ecg")) {
            if (++i >= argc || !*argv[i]) return invalidSpec("--v4-ecg");
            v4Ecg = argv[i];
        }
        else if (!std::strcmp(argv[i], "--v4-wire")) {
            if (++i >= argc || !*argv[i]) return invalidSpec("--v4-wire");
            v4Wire = argv[i];
        }
        else if (!std::strcmp(argv[i], "--v4-trace") && i + 1 < argc) v4Trace = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-three-phase")) {
            if (++i >= argc || !*argv[i]) return invalidSpec("--v4-three-phase");
            v4ThreePhase = argv[i];
        }
        else if (!std::strcmp(argv[i], "--v4-digital-timing") && i + 1 < argc) v4Timing = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-material") && i + 1 < argc) cadMaterial = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-num-scans") || !std::strcmp(argv[i], "--v4-n-max") ||
                 !std::strcmp(argv[i], "--v4-fin-count")) {
            const std::string opt = argv[i];
            int& val = opt == "--v4-num-scans" ? plcScans : opt == "--v4-n-max" ? armMax : cadFins;
            if (++i >= argc || !readNumber(argv[i], val)) return invalidSpec(opt.c_str());
        }
        else if (!std::strcmp(argv[i], "--v4-p1") || !std::strcmp(argv[i], "--v4-p2") ||
                 !std::strcmp(argv[i], "--v4-p3") || !std::strcmp(argv[i], "--v4-tol1") ||
                 !std::strcmp(argv[i], "--v4-tol2") || !std::strcmp(argv[i], "--v4-rho-c-m3") ||
                 !std::strcmp(argv[i], "--v4-er") || !std::strcmp(argv[i], "--v4-cycle-ms") ||
                 !std::strcmp(argv[i], "--v4-ox-temp-c") || !std::strcmp(argv[i], "--v4-ox-time-min") ||
                 !std::strcmp(argv[i], "--v4-wavelength-nm") || !std::strcmp(argv[i], "--v4-na") ||
                 !std::strcmp(argv[i], "--v4-width-mm") || !std::strcmp(argv[i], "--v4-depth-mm") ||
                 !std::strcmp(argv[i], "--v4-height-mm") || !std::strcmp(argv[i], "--v4-power-w")) {
            const std::string opt = argv[i];
            if (++i >= argc || !readNumber(argv[i], v4Params[opt])) return invalidSpec(opt.c_str());
        }
        else if (!std::strcmp(argv[i], "--v4-plan809")) cmdV4Plan809 = true;
        else if (!std::strcmp(argv[i], "--v4-catalog-search") && i + 1 < argc) v4SearchQuery = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-synth-passive") && i + 1 < argc) v4SynthSpec = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-em2d") && i + 1 < argc) v4Em2dMode = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-motor") && i + 1 < argc) v4MotorSpec = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-converter") && i + 1 < argc) v4ConvSpec = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-vlsi-cmos") && i + 1 < argc) v4VlsiSpec = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-fault") && i + 1 < argc) v4FaultId = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-expand-ic") && i + 1 < argc) v4ExpandIc = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-physics") && i + 1 < argc) v4PhysicsExp = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-em3d") && i + 1 < argc) v4Em3dMode = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-plc") && i + 1 < argc) v4PlcSpec = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-vlsi-tcad") && i + 1 < argc) v4VlsiTcadMode = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-gdsii") || !std::strcmp(argv[i], "--v4-gdsii-out") ||
                 !std::strcmp(argv[i], "--v4-gdsii-svg")) {
            if (!std::strcmp(argv[i], "--v4-gdsii") && i + 1 < argc && !argv[i+1][0]) {
                std::fprintf(stderr, "%s\n", lab::physics::gdsiiEmptyCellError);
                return 2;
            }
            auto& value = !std::strcmp(argv[i], "--v4-gdsii") ? v4GdsiiCell :
                          !std::strcmp(argv[i], "--v4-gdsii-out") ? v4GdsiiOut : v4GdsiiSvgOut;
            if (!value.empty() || i + 1 >= argc || !argv[i+1][0] ||
                std::string_view(argv[i+1]).starts_with("--")) return invalidSpec(argv[i]);
            value = argv[++i];
        }
        else if (!std::strcmp(argv[i], "--v4-rf-ic") && i + 1 < argc) v4RfIcMode = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-cad") || !std::strcmp(argv[i], "--cad-step-out") ||
                 !std::strcmp(argv[i], "--cad-stl-out")) {
            auto& value = !std::strcmp(argv[i], "--v4-cad") ? v4CadMode :
                          !std::strcmp(argv[i], "--cad-step-out") ? cadStepOut : cadStlOut;
            if (!value.empty() || i + 1 >= argc || !argv[i+1][0] ||
                std::string_view(argv[i+1]).starts_with("--")) return invalidSpec(argv[i]);
            value = argv[++i];
        }
        else if (!std::strcmp(argv[i], "--arm-cortex-m") && i + 1 < argc) armMcuArg = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-sensor") && i + 1 < argc) v4SensorMode = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-robot6dof") && i + 1 < argc) v4RobotSpec = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-display") && i + 1 < argc) v4DisplayMode = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-vinstrument") && i + 1 < argc) v4VinstMode = argv[++i];
        else if (!std::strcmp(argv[i], "--v4-adv-device") && i + 1 < argc) v4AdvDeviceMode = argv[++i];
        else if (!std::strcmp(argv[i], "--transistor-level")) cmdTransistorLevel = true;
        else if (!std::strcmp(argv[i], "--plc-modbus-loopback")) cmdPlcModbusLoopback = true;
        else if (!std::strcmp(argv[i], "--plc-opcua-loopback")) cmdPlcOpcUaLoopback = true;
        else if (!std::strcmp(argv[i], "--mem-hierarchy") && i + 1 < argc) memHierMode = argv[++i];
        else if (!std::strcmp(argv[i], "--avr-pin") && i + 1 < argc) {
            std::string spec = argv[++i];
            auto eq = spec.find('=');
            if (eq != std::string::npos) avrPins[spec.substr(0, eq)] = std::atof(spec.substr(eq + 1).c_str());
        }
        else {
            std::fprintf(stderr, "Opcion desconocida o parametro faltante: %s\nUse --help para ver las opciones disponibles.\n", argv[i]);
            return 2;
        }
    }

    if (int(cmdEmSmith) + int(!emSmithSpec.empty()) + int(!emPlaneWaveSpec.empty()) + int(!emQwaveSpec.empty()) > 1)
        return invalidSpec("Elija un solo analisis EM");
    if (v4Params.contains("--v4-rho-c-m3") && v4Em2dMode != "parallel_plate")
        return invalidSpec("--v4-rho-c-m3 requiere --v4-em2d parallel_plate");
    if (verilogRequireBitstreamRoundTrip && verilogSynthSrc.empty())
        return invalidSpec("--verilog-require-bitstream-roundtrip requiere --verilog-synth");
    if (!riscvEcallAbi.empty() && riscvArg.empty())
        return invalidSpec("--riscv-ecall-abi requiere --riscv");

    const auto loadInputBench=[&](LabBenchState& st) -> int {
        if (stateIn.empty()) {
            st=makePresetBench(preset);
        } else {
            std::ifstream ifs(cliUtf8Path(stateIn),std::ios::binary);
            if (!ifs) { std::fprintf(stderr,"No se pudo leer %s\n",stateIn.c_str()); return 1; }
            std::ostringstream ss; ss << ifs.rdbuf();
            auto parsed=parseBenchStateJson(ss.str());
            if (!parsed) {
                std::fprintf(stderr,"Error JSON (%s): %s\n",stateIn.c_str(),parsed.error().c_str());
                return 2;
            }
            st=std::move(*parsed);
        }
        // Replace exactly one existing R per meter, preserving endpoints, lifted
        // leads and latched faults. The same loaded state feeds all exporters.
        for (const auto& [id, setting] : galvanometers) {
            const auto match = [&](const BenchComp& c) { return c.id == id; };
            auto target = std::find_if(st.comps.begin(), st.comps.end(), match);
            if (target == st.comps.end() || target->kind != "R" ||
                std::find_if(target + 1, st.comps.end(), match) != st.comps.end())
                return invalidSpec("--v4-galvanometer requiere una unica rama R por ID");
            target->nominal = target->actual = setting.first;
            target->tolPct = 0.0;
            target->param2 = setting.second;
            target->subtype = physics::galvanometerSubtype;
            if (!physics::validGalvanometer(*target))
                return invalidSpec("--v4-galvanometer requiere dos terminales de la rama R");
        }
        return 0;
    };

    if (cmdKicadFootprintsList) {
        return emitJsonOut(schematics::supportedKiCadFootprintsToJson(), explicitOut ? outJson : std::string("-"), true);
    }
    if (kicadOut.empty() && kicadPcbOut.empty() && !kicadFootprints.empty()) {
        std::fputs("--kicad-footprint requiere --kicad-out o --kicad-pcb-out\n",stderr);
        return 2;
    }
    if (!kicadPcbOut.empty()) {
        try {
            const auto path=cliUtf8Path(kicadPcbOut);
            if (path.extension()!=".kicad_pcb") {
                std::fputs("La salida KiCad PCB debe terminar en .kicad_pcb\n",stderr);
                return 2;
            }
            LabBenchState bench;
            if (const int code=loadInputBench(bench); code!=0) return code;
            const std::string pcb=schematics::exportBenchKiCadPcb(
                bench,"EL-2110 PCB",kicadFootprints,kicadPcbLayers);
            std::ofstream os(path,std::ios::binary | std::ios::noreplace);
            if (!os) {
                std::fputs("No se pudo crear la salida KiCad PCB; el destino debe ser nuevo y escribible\n",stderr);
                return 1;
            }
            os.write(pcb.data(),static_cast<std::streamsize>(pcb.size()));
            os.close();
            if (!os) {
                std::fputs("No se pudo terminar de escribir la PCB KiCad\n",stderr);
                return 1;
            }
            return emitJsonOut("{\"ok\":true,\"format\":\"kicad_pcb\",\"layers\":"+std::to_string(kicadPcbLayers)+
                               ",\"explicitFootprints\":"+
                               std::to_string(kicadFootprints.size())+",\"bytes\":"+std::to_string(pcb.size())+"}","-");
        } catch (const std::exception& e) {
            std::fprintf(stderr,"Exportacion KiCad PCB rechazada: %s\n",e.what());
            return 2;
        }
    }
    if (!kicadOut.empty()) {
        try {
            const auto path=cliUtf8Path(kicadOut);
            if (path.extension()!=".kicad_sch") {
                std::fputs("La salida KiCad debe terminar en .kicad_sch\n",stderr);
                return 2;
            }
            LabBenchState bench;
            if (const int code=loadInputBench(bench); code!=0) return code;
            // Validate the entire batch before creating a destination file.
            const std::string sch=schematics::exportBenchKiCadSchematicWithFootprints(
                bench,"EL-2110 Bench",kicadFootprints);
            std::ofstream os(path,std::ios::binary | std::ios::noreplace);
            if (!os) {
                std::fputs("No se pudo crear la salida KiCad; el destino debe ser nuevo y escribible\n",stderr);
                return 1;
            }
            os.write(sch.data(),static_cast<std::streamsize>(sch.size()));
            os.close();
            if (!os) {
                std::fputs("No se pudo terminar de escribir el esquema KiCad\n",stderr);
                return 1;
            }
            return emitJsonOut("{\"ok\":true,\"format\":\"kicad_sch\",\"explicitFootprints\":"+
                               std::to_string(kicadFootprints.size())+"}","-");
        } catch (const std::exception& e) {
            std::fprintf(stderr,"Exportacion KiCad rechazada: %s\n",e.what());
            return 2;
        }
    }

    const std::string suiteOut = explicitOut ? outJson : std::string("-");
    if (areaFilter == "ALL") areaFilter.clear(); // Same selector as the live TEC browser.
    if (cmdTecAreas) return emitJsonOut(lab::curriculum::tecAreasToJson(), suiteOut, true);
    if (cmdTecPractices) {
        if (!resourceCourse.empty())
            return emitJsonOut(lab::curriculum::tecCurriculumCourseToJson(resourceCourse, areaFilter), suiteOut, true);
        return emitJsonOut(lab::curriculum::tecCurriculumToJson(areaFilter), suiteOut, true);
    }
    if (cmdTecSoftware) return emitJsonOut(lab::curriculum::softwareCompatToJson(), suiteOut, true);
    if (cmdV3Matrix) return emitJsonOut(lab::project::masterInteroperabilityMatrixToJson(), suiteOut, true);
    if (cmdV3AuditDrive) {
        auto root = lab::curriculum::TecResourceIndex::discoverDriveRoot();
        if (!root) return emitJsonOut("{\"ok\":false,\"error\":\"Biblioteca de recursos locales no encontrada\"}", suiteOut, false);
        auto sub = *root / std::filesystem::path(u8"Tec San Carlos (copia parcial)");
        auto rep = lab::project::auditCorpusReadOnly(std::filesystem::is_directory(sub) ? sub : *root);
        return emitJsonOut(lab::project::corpusAuditToJson(rep), suiteOut, rep.ok);
    }
    if (!v3InspectPath.empty()) {
        const auto source = cliUtf8Path(v3InspectPath);
        auto proj = lab::project::inspectPathToUniversalProject(source);
        if (hasAsciiExtension(source, u8".pdsprj"))
            return emitProteusNeutralJson(lab::project::universalProjectToJson(proj), suiteOut, proj.ok, &proj);
        return emitJsonOut(lab::project::universalProjectToJson(proj), suiteOut, proj.ok);
    }
    if (!v3RoundTripPath.empty()) {
        const auto source = cliUtf8Path(v3RoundTripPath);
        const bool proteus = hasAsciiExtension(source, u8".pdsprj");
        auto proj = lab::project::inspectPathToUniversalProject(source);
        const auto report = [&](std::string json, bool ok) {
            return proteus ? emitProteusNeutralJson(std::move(json), suiteOut, ok, &proj)
                           : emitJsonOut(json, suiteOut, ok);
        };
        if (!proj.ok) return report(lab::project::universalProjectToJson(proj), false);
        std::string editId;
        double editVal = 0.0;
        if (!v3EditArg.empty()) {
            auto eq = v3EditArg.find('=');
            if (eq != std::string::npos) {
                editId = v3EditArg.substr(0, eq);
                editVal = std::atof(v3EditArg.substr(eq + 1).c_str());
            }
        }
        auto rt = lab::project::verifyUniversalProjectRoundTrip(proj, editId, editVal);
        return report(lab::project::roundTripReportToJson(rt), rt.ok);
    }
    if (!v3TouchstonePath.empty()) {
        auto ts = lab::importers::importTouchstoneFile(cliUtf8Path(v3TouchstonePath));
        if (ts.ok && !tsExportPath.empty()) {
            std::ofstream ofs(cliUtf8Path(tsExportPath), std::ios::binary | std::ios::trunc);
            if (ofs) {
                const std::string txt = lab::importers::exportTouchstoneText(ts);
                ofs.write(txt.data(), static_cast<std::streamsize>(txt.size()));
            }
        }
        if (ts.ok && tsInterpHz > 0.0) {
            bool iok = false;
            const auto pt = lab::importers::interpolateTouchstone(ts, tsInterpHz, &iok);
            std::ostringstream oss;
            oss << std::setprecision(10)
                << "{\"ok\":" << (iok ? "true" : "false")
                << ",\"nPorts\":" << ts.nPorts
                << ",\"freqHz\":" << pt.freqHz
                << ",\"s11Mag\":" << pt.s11Mag
                << ",\"vswr\":" << pt.vswr
                << ",\"returnLossDb\":" << pt.returnLossDb
                << ",\"insertionLossDb\":" << pt.insertionLossDb
                << ",\"zInRe\":" << pt.zIn.real()
                << ",\"zInIm\":" << pt.zIn.imag() << "}";
            return emitJsonOut(oss.str(), suiteOut, iok);
        }
        return emitJsonOut(lab::importers::touchstoneToJson(ts), suiteOut, ts.ok);
    }
    if (!matInspectPath.empty()) {
        auto mf = lab::importers::readMatV5File(cliUtf8Path(matInspectPath));
        return emitJsonOut(lab::importers::matV5ToJson(mf), suiteOut, mf.ok);
    }
    if (!edaInspectPath.empty()) {
        auto rep = lab::importers::inspectEdaOrMeshFile(cliUtf8Path(edaInspectPath));
        return emitJsonOut(lab::importers::edaInspectionToJson(rep), suiteOut, rep.ok);
    }
    if (!v3Hdf5Path.empty()) {
        const auto hp = cliUtf8Path(v3Hdf5Path);
        std::error_code ec;
        const auto sz = std::filesystem::file_size(hp, ec);
        if (ec || sz > (32u << 20)) {
            return emitJsonOut("{\"ok\":false,\"error\":\"Archivo HDF5/MAT v7.3 inaccesible o supera limite de 32 MiB\"}", suiteOut, false);
        }
        std::ifstream ifs(hp, std::ios::binary);
        if (!ifs) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo abrir archivo HDF5/MAT v7.3\"}", suiteOut, false);
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
        if (sz > 0) ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(sz));
        auto hr = lab::importers::readHdf5DatasetsBytes(bytes);
        return emitJsonOut(lab::importers::hdf5ReadResultToJson(hr), suiteOut, hr.ok);
    }
    if (!v3EagleCircuitPath.empty() || !v3QucsCircuitPath.empty()) {
        const bool isEagle = !v3EagleCircuitPath.empty();
        const std::string& targetPath = isEagle ? v3EagleCircuitPath : v3QucsCircuitPath;
        std::ifstream ifs(cliUtf8Path(targetPath), std::ios::binary);
        if (!ifs) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo abrir archivo de esquematico\"}", suiteOut, false);
        std::ostringstream ss; ss << ifs.rdbuf();
        auto imp = isEagle ? lab::importers::importEagleSchToCircuit(ss.str(), targetPath)
                           : lab::importers::importQucsSchToCircuit(ss.str(), targetPath);
        const std::string spice = lab::importers::exportElementsToSpiceNetlist(imp.elements, imp.sourceFormat);
        std::ostringstream j;
        j << "{\"ok\":" << (imp.ok ? "true" : "false")
          << ",\"format\":\"" << (isEagle ? "eagle_sch" : "qucs_sch") << "\""
          << ",\"elements\":" << imp.elements.size()
          << ",\"spiceBytes\":" << spice.size()
          << ",\"warnings\":" << imp.warnings.size() << "}";
        return emitJsonOut(j.str(), suiteOut, imp.ok);
    }
    if (!spiceRoundtripOut.empty()) {
        LabBenchState bench;
        if (const int code = loadInputBench(bench); code != 0) return code;
        const std::string rawSpice = exportBenchSpiceNetlist(bench);
        const auto imp = lab::importers::importSpiceNetlistText(rawSpice, "bench_preset");
        const std::string net = lab::importers::exportElementsToSpiceNetlist(imp.elements, "EL-2110 Elements Export");
        std::ofstream ofs(cliUtf8Path(spiceRoundtripOut), std::ios::binary | std::ios::trunc);
        if (!ofs) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo escribir archivo SPICE\"}", suiteOut, false);
        ofs.write(net.data(), static_cast<std::streamsize>(net.size()));
        return emitJsonOut("{\"ok\":" + std::string(imp.ok ? "true" : "false") +
                           ",\"elements\":" + std::to_string(imp.elements.size()) +
                           ",\"bytes\":" + std::to_string(net.size()) + "}", suiteOut, imp.ok);
    }
    if (!dspChebSpec.empty()) {
        int order = 4; double ripple = 1.0, fc = 1000.0, fs = 10000.0;
        std::sscanf(dspChebSpec.c_str(), "%d:%lf:%lf:%lf", &order, &ripple, &fc, &fs);
        const auto filt = lab::dsp::designChebyshev1Lowpass(order, ripple, fc, fs);
        const auto resp = lab::dsp::computeFilterResponse(filt, 64);
        std::ostringstream oss;
        oss << std::setprecision(8)
            << "{\"ok\":" << (filt.ok ? "true" : "false")
            << ",\"kind\":\"" << filt.kind << "\""
            << ",\"order\":" << order
            << ",\"rippleDb\":" << ripple
            << ",\"cutoffHz\":" << fc
            << ",\"fs\":" << fs
            << ",\"bCount\":" << filt.b.size()
            << ",\"aCount\":" << filt.a.size()
            << ",\"responsePoints\":" << resp.freqHz.size() << "}";
        return emitJsonOut(oss.str(), suiteOut, filt.ok);
    }
    if (!emQwaveSpec.empty()) {
        double z0 = 50.0, rLoad = 200.0, freq = 1e9, vf = 1.0;
        std::sscanf(emQwaveSpec.c_str(), "%lf:%lf:%lf:%lf", &z0, &rLoad, &freq, &vf);
        const auto qw = lab::dsp::designQuarterWaveTransformer(z0, rLoad, freq, vf);
        std::ostringstream oss;
        oss << std::setprecision(10)
            << "{\"ok\":" << (qw.ok ? "true" : "false")
            << ",\"zQuarterWave\":" << qw.zQuarterWave
            << ",\"lengthM\":" << qw.lengthM
            << ",\"zInRe\":" << qw.zInAtDesign.real()
            << ",\"zInIm\":" << qw.zInAtDesign.imag() << "}";
        return emitJsonOut(oss.str(), suiteOut, qw.ok);
    }
    if (!v3GgbEvalPath.empty()) {
        auto doc = lab::importers::parseGgbFile(cliUtf8Path(v3GgbEvalPath));
        if (!doc.ok) return emitJsonOut(lab::importers::ggbDocumentToJson(doc), suiteOut, false);
        auto ev = lab::importers::evaluateGgbDocument(doc);
        return emitJsonOut(lab::importers::ggbEvalResultToJson(ev), suiteOut, ev.ok);
    }
    const auto arg = [&v4Params](const char* key, double fallback) {
        const auto it = v4Params.find(key);
        return it == v4Params.end() ? fallback : it->second;
    };
    if (cmdV4Summary) {
        lab::catalog::MasterCatalogDb db;
        db.load();
        return emitJsonOut(db.summaryToJson(), suiteOut, db.loaded());
    }
    if (cmdV4Plan809) {
        lab::catalog::MasterCatalogDb db;
        db.load();
        return emitJsonOut(db.plan809ToJson(), suiteOut, db.loaded());
    }
    if (!v4SearchQuery.empty() || !v4Lab.empty() || !v4Course.empty() || !v4Status.empty()) {
        lab::catalog::MasterCatalogDb db;
        db.load();
        return emitJsonOut(db.searchToJson(v4SearchQuery == "*" ? std::string{} : v4SearchQuery, v4Lab, v4Course, v4Status), suiteOut, db.loaded());
    }
    if (!v4SynthSpec.empty()) {
        lab::catalog::PassiveSynthRequest req;
        const auto toks = splitSpec(v4SynthSpec);
        if (toks.size() > 6 || (toks.size() >= 2 && !readNumber(toks[1], req.requestedValue)) ||
            (toks.size() >= 4 && !readNumber(toks[3], req.tolerancePct)) ||
            (toks.size() >= 5 && !readNumber(toks[4], req.ratedPowerW)) ||
            (toks.size() >= 6 && !readNumber(toks[5], req.appliedVoltageV))) return invalidSpec("--v4-synth-passive");
        if (!toks[0].empty()) req.kind = toks[0];
        if (toks.size() >= 3 && !toks[2].empty()) req.eSeries = toks[2];
        auto r = lab::catalog::synthesizePassive(req);
        return emitJsonOut(lab::catalog::passiveSynthToJson(r), suiteOut, r.ok);
    }
    if (!v4Trace.empty()) {
        // L[m]:W[mm]:Cu[um]:h[mm]:T[C]:f[Hz]:dT[C]:I[A RMS]:conductor:substrate
        const auto f = splitSpec(v4Trace);
        lab::catalog::TracePhysicsRequest req;
        if (f.size() != 10 || !readNumber(f[0], req.lengthM) || !readNumber(f[1], req.widthMm) ||
            !readNumber(f[2], req.thicknessUm) || !readNumber(f[3], req.substrateHeightMm) ||
            !readNumber(f[4], req.tempC) || !readNumber(f[5], req.freqHz) ||
            !readNumber(f[6], req.tempRiseC) || !readNumber(f[7], req.currentArms) ||
            f[8].empty() || f[9].empty()) return invalidSpec("--v4-trace");
        req.conductorMaterialId = f[8];
        req.substrateMaterialId = f[9];
        lab::catalog::MasterCatalogDb db;
        if (!db.load()) return emitJsonOut(db.summaryToJson(), suiteOut, false);
        const auto r = lab::catalog::computeTraceAndWirePhysics(db, req);
        return emitJsonOut(lab::catalog::tracePhysicsToJson(r), suiteOut, r.ok);
    }
    if (!v4Wire.empty()) {
        // Single solid round conductor: L[m]:diameter[mm]:T[C]:f[Hz]:I[A RMS]:material
        const auto f = splitSpec(v4Wire);
        lab::catalog::RoundWireRequest req;
        if (f.size() != 6 || !readNumber(f[0], req.lengthM) || !readNumber(f[1], req.diameterMm) ||
            !readNumber(f[2], req.tempC) || !readNumber(f[3], req.freqHz) ||
            !readNumber(f[4], req.currentArms) || f[5].empty()) return invalidSpec("--v4-wire");
        req.conductorMaterialId = f[5];
        lab::catalog::MasterCatalogDb db;
        if (!db.load()) return emitJsonOut(db.summaryToJson(), suiteOut, false);
        const auto r = lab::catalog::computeRoundWire(db, req);
        return emitJsonOut(lab::catalog::roundWireToJson(r), suiteOut, r.ok);
    }
    if (!v4ThreePhase.empty()) {
        // Vline[RMS]:Ra:Xa:Rb:Xb:Rc:Xc:Y|Y_floating|delta (ohms; Y has a solid neutral)
        const auto f = splitSpec(v4ThreePhase);
        if (f.size() != 8 || (f[7] != "Y" && f[7] != "Y_floating" && f[7] != "delta"))
            return invalidSpec("--v4-three-phase");
        double v[7]{};
        for (int i = 0; i < 7; ++i)
            if (!readNumber(f[i], v[i])) return invalidSpec("--v4-three-phase");
        const auto r = lab::physics::analyzeThreePhaseNetwork(v[0], v[1], v[2], v[3], v[4], v[5], v[6],
                                                             f[7] == "delta", f[7] == "Y_floating");
        return emitJsonOut(lab::physics::threePhaseToJson(r), suiteOut, r.ok);
    }
    if (!v4Timing.empty()) {
        const auto f = splitSpec(v4Timing);
        double setup, hold;
        if (f.size() != 5 || !readNumber(f[1], setup) || !readNumber(f[2], hold) ||
            f[3].empty() || (f[4] != "0" && f[4] != "1")) return invalidSpec("--v4-digital-timing");
        using lab::digital::Logic;
        std::vector<Logic> bus;
        for (const char c : f[3]) {
            switch (c) {
            case '0': bus.push_back(Logic::Zero); break;
            case '1': bus.push_back(Logic::One); break;
            case 'X': bus.push_back(Logic::X); break;
            case 'Z': bus.push_back(Logic::Z); break;
            default: return invalidSpec("--v4-digital-timing");
            }
        }
        const auto r = lab::physics::analyzeDigitalTiming(f[0], setup, hold, bus, f[4] == "1");
        return emitJsonOut(lab::physics::digitalTimingToJson(r), suiteOut, r.ok);
    }
    if (!v4Em2dMode.empty()) {
        if (v4Em2dMode == "parallel_plate" || v4Em2dMode == "coax") {
            auto r = lab::physics::solveElectrostatic2D(v4Em2dMode, 65, arg("--v4-p1", 10.0),
                                                        arg("--v4-p2", 4.4), arg("--v4-rho-c-m3", 0.0));
            return emitJsonOut(lab::physics::em2dElectrostaticToJson(r), suiteOut, r.ok);
        }
        const double current = arg("--v4-p1", 2.0), radius = arg("--v4-p2", 0.1);
        auto r = lab::physics::solveMagnetostatic2D(v4Em2dMode, current, radius);
        return emitJsonOut(lab::physics::em2dMagnetostaticToJson(r), suiteOut, r.ok);
    }
    if (!v4MotorSpec.empty()) {
        lab::physics::DcMotorParams mp;
        const auto f = splitSpec(v4MotorSpec);
        if (f.size() > 3 || !readNumber(f[0], mp.vaV) ||
            (f.size() > 1 && !readNumber(f[1], mp.loadTorqueNm)) ||
            (f.size() > 2 && f[2] != "0" && f[2] != "1")) return invalidSpec("--v4-motor");
        mp.lockedRotorFault = f.size() > 2 && f[2] == "1";
        if (mp.lockedRotorFault) mp.durationS = 8.0;
        auto r = lab::physics::simulateDcMotorCoupled(mp);
        return emitJsonOut(lab::physics::dcMotorToJson(r), suiteOut, r.ok);
    }
    if (!v4ConvSpec.empty()) {
        lab::physics::PowerConverterParams cp;
        const auto f = splitSpec(v4ConvSpec);
        if (f.size() > 4 || (f.size() > 1 && !readNumber(f[1], cp.vinV)) ||
            (f.size() > 2 && !readNumber(f[2], cp.duty)) ||
            (f.size() > 3 && !readNumber(f[3], cp.rLoadOhms))) return invalidSpec("--v4-converter");
        if (!f[0].empty()) cp.topology = f[0];
        auto r = lab::physics::simulatePowerConverter(cp);
        return emitJsonOut(lab::physics::powerConverterToJson(r), suiteOut, r.ok);
    }
    if (!v4VlsiSpec.empty()) {
        lab::physics::VlsiCmosParams vp;
        const auto f = splitSpec(v4VlsiSpec);
        if (f.size() > 3 || !readNumber(f[0], vp.vddV) || (f.size() > 1 && !readNumber(f[1], vp.wnUm)) ||
            (f.size() > 2 && !readNumber(f[2], vp.wpUm))) return invalidSpec("--v4-vlsi-cmos");
        auto r = lab::physics::simulateVlsiCmosInverter(vp);
        return emitJsonOut(lab::physics::vlsiCmosToJson(r), suiteOut, r.ok);
    }
    if (!v4FaultId.empty()) {
        auto r = explicitRepair ? lab::catalog::simulateFaultAndRepair(v4FaultId, splitSpec(repairActions, ','))
                                : lab::catalog::simulateFaultAndRepair(v4FaultId);
        return emitJsonOut(lab::catalog::faultSimulationToJson(r), suiteOut, r.ok);
    }
    if (!v4ExpandIc.empty()) {
        auto r = lab::catalog::expandIcToTransistors(v4ExpandIc);
        return emitJsonOut(lab::catalog::transistorExpansionToJson(r), suiteOut, r.ok);
    }
    if (!v4Ecg.empty()) {
        // Synthetic teaching signal only: BPM, 60 Hz interference (V), sample rate (Hz).
        const auto f = splitSpec(v4Ecg);
        double bpm, hum, fs;
        if (f.size() != 3 || !readNumber(f[0], bpm) || !readNumber(f[1], hum) ||
            !readNumber(f[2], fs) || bpm < 40 || bpm > 180 || hum < 0 || fs < 125 || fs > 1000)
            return invalidSpec("--v4-ecg");
        const auto r = lab::physics::simulateEcgAd8232(bpm, hum, fs);
        return emitJsonOut(lab::physics::ecgEducationalToJson(r), suiteOut, r.ok);
    }
    if (!v4PhysicsExp.empty()) {
        const auto f = splitSpec(v4PhysicsExp);
        double a = 0, b = 0, c = 0;
        if (f.size() != 1 && (f.size() != 4 || !readNumber(f[1], a) || !readNumber(f[2], b) ||
                              !readNumber(f[3], c) || (a == 0 && b == 0 && c == 0))) return invalidSpec("--v4-physics");
        auto r = lab::physics::simulatePhysicsExperiment(f[0], a, b, c);
        return emitJsonOut(lab::physics::physicsBenchToJson(r), suiteOut, r.ok);
    }
    if (!v4Em3dMode.empty()) {
        if (v4Em3dMode == "fdtd" || v4Em3dMode == "fdtd_cavity") {
            lab::physics::Em3dFdtdParams fp;
            fp.er = arg("--v4-er", fp.er);
            auto r = lab::physics::solveEm3dFdtdCavity(fp);
            return emitJsonOut(lab::physics::em3dFdtdToJson(r), suiteOut, r.ok);
        }
        if (v4Em3dMode == "waveguide" || v4Em3dMode == "waveguide_te10" || v4Em3dMode == "waveguide_cutoff") {
            lab::physics::Em3dWaveguideParams wp;
            wp.er = arg("--v4-er", wp.er);
            if (v4Em3dMode == "waveguide_cutoff") wp.freqGHz = 4.0;
            auto r = lab::physics::solveEm3dWaveguideTe10(wp);
            return emitJsonOut(lab::physics::em3dWaveguideToJson(r), suiteOut, r.ok);
        }
        if (v4Em3dMode == "pml" || v4Em3dMode == "fdtd_pml") {
            lab::physics::Em3dPmlParams pp;
            pp.er = arg("--v4-er", pp.er);
            auto r = lab::physics::solveEm3dFdtdPml(pp);
            return emitJsonOut(lab::physics::em3dPmlToJson(r), suiteOut, r.ok);
        }
        if (v4Em3dMode == "fem_coax_p2" || v4Em3dMode == "coax_3d_tet_p2") {
            auto r = lab::physics::solveEm3dFemCurvedCoaxP2(4, 16, 2, 10.0, arg("--v4-er", 4.4));
            return emitJsonOut(lab::physics::em3dFemToJson(r), suiteOut, r.ok);
        }
        if (v4Em3dMode == "fem_parallel_plate" || v4Em3dMode == "fem_coax" ||
            v4Em3dMode == "fem_stl_box" || v4Em3dMode == "fem_stl_lshape" || v4Em3dMode == "fem_step_heatsink") {
            const std::string presetName = (v4Em3dMode == "fem_coax") ? "coax_3d_tet"
                                         : (v4Em3dMode == "fem_parallel_plate") ? "parallel_plate_tet"
                                         : v4Em3dMode;
            auto r = lab::physics::solveEm3dFemPreset(presetName, v4Em3dMode == "fem_parallel_plate" ? 5 : 6,
                                                      10.0, arg("--v4-er", 4.4));
            return emitJsonOut(lab::physics::em3dFemToJson(r), suiteOut, r.ok);
        }
        auto r = lab::physics::solveElectrostatic3D(v4Em3dMode, 25, 10.0, arg("--v4-er", 4.4));
        return emitJsonOut(lab::physics::em3dElectrostaticToJson(r), suiteOut, r.ok);
    }
    if (!v4FemStlPath.empty()) {
        auto r = lab::physics::solveEm3dFemFromStlFile(v4FemStlPath, 6, 10.0, arg("--v4-er", 4.4));
        return emitJsonOut(lab::physics::em3dFemToJson(r), suiteOut, r.ok);
    }
    if (!v4McTolMode.empty()) {
        auto r = lab::physics::runMonteCarloPassiveTolerance(
            v4McTolMode, arg("--v4-p1", 10000.0), arg("--v4-tol1", 5.0),
            arg("--v4-p2", 10000.0), arg("--v4-tol2", 5.0), v4McTrials, 2110u);
        return emitJsonOut(lab::physics::monteCarloToleranceToJson(r), suiteOut, r.ok);
    }
    if (!v4PassiveScaleKind.empty()) {
        auto r = lab::physics::analyzePassiveFullRange(
            v4PassiveScaleKind, arg("--v4-p1", 1e-6), arg("--v4-p2", 10000.0),
            arg("--v4-p3", arg("--v4-power-w", 0.5)), arg("--v4-ox-temp-c", 25.0));
        return emitJsonOut(lab::physics::passiveScaleToJson(r), suiteOut, r.ok);
    }
    if (!v4SubsystemSpec.empty()) {
        const auto sep = v4SubsystemSpec.find(':');
        if (sep == std::string::npos || sep == 0 || sep + 1 >= v4SubsystemSpec.size())
            return invalidSpec("--v4-subsystem dominio:modelo");
        const auto domain = v4SubsystemSpec.substr(0, sep);
        const auto model = v4SubsystemSpec.substr(sep + 1);
        const auto d = lab::physics::subsystemDefaults(domain, model);
        auto r = lab::physics::simulateSubsystemModel(
            domain, model, arg("--v4-p1", d.p1), arg("--v4-p2", d.p2),
            arg("--v4-p3", arg("--v4-power-w", d.p3)));
        return emitJsonOut(lab::physics::subsystemModelToJson(r), suiteOut, r.ok);
    }
    if (!v4McuArch.empty()) {
        auto r = lab::mcu::runMultiArchProfile(v4McuArch, armMax);
        return emitJsonOut(lab::mcu::multiArchResultToJson(r), suiteOut, r.ok);
    }
    if (!v4VhdlFpgaMode.empty()) {
        auto r = lab::digital::runVhdlFpgaOrBomIc(v4VhdlFpgaMode, arg("--v4-p1", 0.0), arg("--v4-p2", 0.0), v4Payload);
        return emitJsonOut(lab::digital::fpgaTargetResultToJson(r), suiteOut, r.ok);
    }
    if (!v4FpgaSynthSpec.empty()) {
        lab::digital::FpgaBuildRequest req;
        req.family = v4FpgaFamily.empty() ? "ice40" : v4FpgaFamily;
        req.topModule = verilogTop;
        const auto p = cliUtf8Path(v4FpgaSynthSpec);
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::ifstream ifs(p, std::ios::binary);
            std::ostringstream ss; ss << ifs.rdbuf();
            req.verilogSource = ss.str();
        } else if (v4FpgaSynthSpec == "blink" || v4FpgaSynthSpec == "counter") {
            req.verilogSource = "module top(input wire clk, input wire rst, output reg [3:0] q); "
                                "always @(posedge clk) if (rst) q <= 4'b0; else q <= q + 4'b1; endmodule\n";
            if (req.topModule.empty()) req.topModule = "top";
        } else {
            req.verilogSource = v4FpgaSynthSpec;
        }
        auto r = lab::digital::runFpgaToolchainFlow(req);
        return emitJsonOut(lab::digital::fpgaBuildResultToJson(r), suiteOut, r.ok);
    }
    if (!v4ScadaSpec.empty()) {
        auto r = lab::control::runScadaClosedLoopDemo(v4ScadaSpec, arg("--v4-p1", 75.0), plcScans > 0 ? plcScans : 16);
        return emitJsonOut(lab::control::scadaClosedLoopResultToJson(r), suiteOut, r.ok);
    }
    if (!v4FemAdaptiveMode.empty()) {
        lab::physics::AdaptiveFemParams p;
        p.geometry = v4FemAdaptiveMode;
        p.polyOrder = static_cast<int>(arg("--v4-p1", 2.0));
        p.maxLevels = static_cast<int>(arg("--v4-p2", 3.0));
        p.er = arg("--v4-er", 2.25);
        p.stepPath = v4FemStlPath;
        auto r = lab::physics::solveEmFemAdaptive(p);
        return emitJsonOut(lab::physics::adaptiveFemResultToJson(r), suiteOut, r.ok);
    }
    if (!v4QuantumTcadSpec.empty()) {
        lab::physics::QuantumTcadParams p;
        const auto parts = splitSpec(v4QuantumTcadSpec, ':');
        if (!parts.empty() && !parts[0].empty()) p.node = parts[0];
        if (parts.size() >= 2 && !parts[1].empty()) p.architecture = parts[1];
        if (parts.size() >= 3 && !parts[2].empty()) p.channelMaterial = parts[2];
        if (v4Params.contains("--v4-p1")) p.gateLengthNm = v4Params.at("--v4-p1");
        if (v4Params.contains("--v4-p2")) p.vddV = v4Params.at("--v4-p2");
        auto r = lab::physics::simulateQuantumTcad(p);
        return emitJsonOut(lab::physics::quantumTcadResultToJson(r), suiteOut, r.ok);
    }
    if (!pdsprjExportOut.empty()) {
        std::vector<lab::importers::PdsExportDevice> devs{
            {"S_CLK", "LOGICSTATE", {{"Q0", "CLK"}}},
            {"S_MR",  "LOGICSTATE", {{"Q0", "MR"}}},
            {"S_DN",  "LOGICSTATE", {{"Q0", "DN"}}},
            {"S_LD",  "LOGICSTATE", {{"Q0", "LD"}}},
            {"U1",    "74LS193",    {{"UP", "CLK"}, {"DOWN", "DN"}, {"MR", "MR"}, {"LOAD", "LD"},
                                     {"Q0", "Q0"}, {"Q1", "Q1"}, {"Q2", "Q2"}, {"Q3", "Q3"}}},
            {"P0",    "LOGICPROBE", {{"D0", "Q0"}}},
            {"P1",    "LOGICPROBE", {{"D0", "Q1"}}},
        };
        auto wr = lab::importers::exportPdsprjFromScratch(devs, "Lab Preview");
        if (!wr.ok) {
            return emitJsonOut("{\"ok\":false,\"error\":\"exportPdsprjFromScratch failed\"}", suiteOut, false);
        }
        const auto outP = cliUtf8Path(pdsprjExportOut);
        std::ofstream of(outP, std::ios::binary | std::ios::trunc);
        if (!of) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo escribir .pdsprj\"}", suiteOut, false);
        of.write(reinterpret_cast<const char*>(wr.bytes.data()), static_cast<std::streamsize>(wr.bytes.size()));
        of.close();
        std::ostringstream os;
        os << "{\"ok\":true,\"formatStatus\":\"INFERRED_DIGITAL_PREVIEW\",\"bytes\":" << wr.bytes.size()
           << ",\"badEndpointCount\":" << wr.badEndpointCount
           << ",\"roundTripVerified\":" << (wr.roundTripVerified ? "true" : "false") << "}";
        return emitJsonOut(os.str(), suiteOut, true);
    }
    if (!kicadDrcPath.empty()) {
        const auto pcbP = cliUtf8Path(kicadDrcPath);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(pcbP, ec)) {
            return emitJsonOut("{\"ok\":false,\"error\":\"Archivo .kicad_pcb no encontrado\"}", suiteOut, false);
        }
        std::filesystem::path cliExe;
        for (const auto& cand : {
                std::filesystem::path("D:/DevTools/KiCad/10.0/bin/kicad-cli.exe"),
                std::filesystem::path("D:/DevTools/KiCad/9.0/bin/kicad-cli.exe"),
                std::filesystem::path("C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")}) {
            if (std::filesystem::is_regular_file(cand, ec)) { cliExe = cand; break; }
        }
        if (cliExe.empty()) {
            return emitJsonOut("{\"ok\":false,\"available\":false,\"error\":\"kicad-cli no encontrado\"}", suiteOut, false);
        }
        const auto tmpJson = std::filesystem::temp_directory_path(ec) / "lab_kicad_drc_report.json";
        std::string cmd = "\"" + cliExe.string() + "\" pcb drc --severity-all --format json --output \"" +
                          tmpJson.string() + "\" \"" + pcbP.string() + "\"";
        const int rc = std::system(cmd.c_str());
        std::ifstream ifs(tmpJson, std::ios::binary);
        if (!ifs) {
            return emitJsonOut("{\"ok\":false,\"available\":true,\"exitCode\":" + std::to_string(rc) +
                               ",\"error\":\"kicad-cli no genero reporte JSON\"}", suiteOut, false);
        }
        std::ostringstream ss; ss << ifs.rdbuf();
        ifs.close();
        std::filesystem::remove(tmpJson, ec);
        return emitJsonOut(ss.str(), suiteOut, rc == 0);
    }
    if (!v4SensorMode.empty()) {
        auto r = lab::physics::simulateSensorDevice(v4SensorMode, arg("--v4-p1", 0.0), arg("--v4-p2", 0.0), v4Payload);
        return emitJsonOut(lab::physics::sensorSuiteToJson(r), suiteOut, r.ok);
    }
    if (!v4RobotSpec.empty()) {
        std::array<double, 6> q{10.0, 20.0, -15.0, 0.0, 30.0, 0.0};
        std::array<double, 3> tgt{220.0, 120.0, 260.0};
        const bool doIk = (v4RobotSpec == "ik");
        auto r = lab::physics::solveRobotArm6Dof(q, doIk, tgt);
        return emitJsonOut(lab::physics::robotArm6DofToJson(r), suiteOut, r.ok);
    }
    if (!v4DisplayMode.empty()) {
        std::vector<std::uint32_t> data;
        if (v4DisplayMode == "ws2812b") {
            // 1 LED: G=0x00, R=0xFF, B=0x80
            const std::uint32_t grb = 0x00FF80u;
            for (int b = 23; b >= 0; --b) data.push_back(((grb >> b) & 1u) ? 800u : 400u);
        } else {
            data = {0x1002Au, 0, 0, 0, 1, 0x1002Bu, 0, 0, 0, 1, 0x1002Cu, 0xF800u, 0x07E0u, 0x001Fu};
        }
        auto r = lab::physics::simulateDisplayPeripheral(v4DisplayMode, data);
        return emitJsonOut(lab::physics::displayPeripheralToJson(r), suiteOut, r.ok);
    }
    if (!v4VinstMode.empty()) {
        auto r = lab::physics::simulateVirtualInstrument(
            v4VinstMode, arg("--v4-p1", 0.0), arg("--v4-p2", 0.0), arg("--v4-p3", arg("--v4-power-w", 0.0)));
        return emitJsonOut(lab::physics::virtualInstrumentToJson(r), suiteOut, r.ok);
    }
    if (!v4AdvDeviceMode.empty()) {
        auto r = lab::physics::simulateAdvancedDevice(
            v4AdvDeviceMode, arg("--v4-p1", 0.0),
            arg("--v4-p2", lab::physics::advancedDeviceDefaultP2(v4AdvDeviceMode)),
            arg("--v4-power-w", 0.0));
        return emitJsonOut(lab::physics::advancedDeviceToJson(r), suiteOut, r.ok);
    }
    // CAD and GDSII each export two representations plus an optional JSON.
    // Reject aliases before opening any destination, even if it does not yet exist.
    const auto validArtifactOutputs = [&suiteOut](const std::string& first, const std::string& second) {
        namespace fs = std::filesystem;
        std::vector<fs::path> paths;
        for (const auto& name : {first, second, suiteOut == "-" ? std::string{} : suiteOut}) {
            if (name.empty()) continue;
            std::error_code ec;
            const auto absolutePath = fs::absolute(cliUtf8Path(name), ec);
            if (ec || !absolutePath.has_filename()) return false;
#ifdef _WIN32
            // Win32 aliases a trailing space/dot and interprets colons as streams.
            const auto leaf = absolutePath.filename().native();
            if (leaf.ends_with(L' ') || leaf.ends_with(L'.') || leaf.find(L':') != std::wstring::npos)
                return false;
#endif
            const auto path = fs::weakly_canonical(absolutePath, ec);
            if (ec || !fs::is_directory(path.parent_path(), ec) || fs::is_directory(path, ec))
                return false;
            for (const auto& other : paths) {
                bool same = path == other || fs::equivalent(path, other, ec);
#ifdef _WIN32
                same |= CompareStringOrdinal(path.c_str(), -1, other.c_str(), -1, TRUE) == CSTR_EQUAL;
#endif
                if (same) return false;
            }
            paths.push_back(path);
        }
        return true;
    };
    const auto writeArtifact = [](const std::string& name, const auto& data) {
        std::ofstream out(cliUtf8Path(name), std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        out.close();
        return out.good();
    };
    const auto emitArtifactJson = [&](const std::string& json, bool ok) {
        if (!suiteOut.empty() && suiteOut != "-") return writeArtifact(suiteOut, json + "\n") && ok ? 0 : 1;
        return emitJsonOut(json, "-", ok);
    };
    if (v4CadMode.empty() && (!cadStepOut.empty() || !cadStlOut.empty())) return invalidSpec("--v4-cad");
    if (!v4GdsiiCell.empty() || !v4GdsiiOut.empty() || !v4GdsiiSvgOut.empty()) {
        if (!v4CadMode.empty() || !validArtifactOutputs(v4GdsiiOut, v4GdsiiSvgOut))
            return invalidSpec("GDSII/SVG/JSON: use rutas validas distintas y un solo modo");
        const auto r = v4GdsiiCell.empty() ? lab::physics::generateAndVerifyGdsii()
                                           : lab::physics::generateAndVerifyGdsii(v4GdsiiCell);
        auto json = lab::physics::gdsiiResultToJson(r);
        if (r.ok && !v4GdsiiOut.empty()) {
            if (!writeArtifact(v4GdsiiOut, r.gdsBytes))
                return emitArtifactJson("{\"ok\":false,\"error\":\"No se pudo escribir GDSII\"}", false);
            json.insert(json.size() - 1, ",\"gdsWritten\":true");
        }
        if (r.ok && !v4GdsiiSvgOut.empty()) {
            const auto svg = lab::physics::renderGdsiiRectsToSvg(r.cellName, r.parsedRects, 960, 640);
            if (!writeArtifact(v4GdsiiSvgOut, svg))
                return emitArtifactJson("{\"ok\":false,\"error\":\"No se pudo escribir SVG\"}", false);
            // Preserve the byte-count contract of the original standalone SVG command.
            json.insert(json.size() - 1, ",\"bytes\":" + std::to_string(svg.size()));
        }
        return emitArtifactJson(json, r.ok);
    }
    if (cmdPlcModbusLoopback) {
        lab::control::ModbusTcpServer srv(32, 32);
        std::string err;
        if (!srv.start("127.0.0.1", 0, &err))
            return emitJsonOut("{\"ok\":false,\"error\":\"" + err + "\"}", suiteOut, false);
        srv.bindCoilToTag(0, "START", false);
        srv.bindCoilToTag(1, "STOP", false);
        srv.bindCoilToTag(2, "MOTOR", true);
        srv.bindHoldingRegToTag(0, "SETPOINT", false, 1.0);
        srv.bindHoldingRegToTag(1, "OUT_SCALED", true, 1.0);
        lab::control::ModbusTcpClient cli;
        if (!cli.connectTo("127.0.0.1", srv.port(), 2000, &err)) {
            srv.stop();
            return emitJsonOut("{\"ok\":false,\"error\":\"" + err + "\"}", suiteOut, false);
        }
        auto w1 = cli.writeSingleCoil(0, true);
        auto w2 = cli.writeSingleRegister(0, 1250);
        lab::control::PlcRuntime plc;
        const std::string st = "MOTOR := START AND NOT STOP;\nOUT_SCALED := SETPOINT * 2;\n";
        auto plcRes = srv.syncAndRunStructuredText(plc, st, 2, 10.0);
        auto rCoil = cli.readCoils(2, 1);
        auto rReg = cli.readHoldingRegisters(1, 1);
        cli.close();
        const std::uint16_t boundPort = srv.port();
        srv.stop();
        const bool ok = w1.ok && w2.ok && plcRes.ok && rCoil.ok && rReg.ok &&
                        !rCoil.bits.empty() && rCoil.bits[0] &&
                        !rReg.regs.empty() && rReg.regs[0] == 2500u;
        std::ostringstream os;
        os << "{\"ok\":" << (ok ? "true" : "false")
           << ",\"protocol\":\"modbus_tcp\",\"port\":" << boundPort
           << ",\"motorCoil\":" << (!rCoil.bits.empty() && rCoil.bits[0] ? "true" : "false")
           << ",\"outScaledReg\":" << (!rReg.regs.empty() ? rReg.regs[0] : 0u) << "}";
        return emitJsonOut(os.str(), suiteOut, ok);
    }
    if (cmdPlcOpcUaLoopback) {
        lab::control::OpcUaTcpServer srv;
        srv.registerNode("ns=2;s=PLC.START", "START", lab::control::OpcUaVariant::fromBool(false), true, "START", false);
        srv.registerNode("ns=2;s=PLC.SETPOINT", "SETPOINT", lab::control::OpcUaVariant::fromDouble(0.0), true, "SETPOINT", false);
        srv.registerNode("ns=2;s=PLC.MOTOR", "MOTOR", lab::control::OpcUaVariant::fromBool(false), false, "MOTOR", true);
        srv.registerNode("ns=2;s=PLC.OUT_SCALED", "OUT_SCALED", lab::control::OpcUaVariant::fromDouble(0.0), false, "OUT_SCALED", true);
        std::string err;
        bool ok = srv.start("127.0.0.1", 0, &err);
        const auto boundPort = srv.port();
        lab::control::OpcUaTcpClient cli;
        lab::control::OpcUaResponse rMotor, rScaled;
        if (ok && cli.connectTo("127.0.0.1", boundPort, 2000, &err)) {
            cli.writeNode("ns=2;s=PLC.START", lab::control::OpcUaVariant::fromBool(true));
            cli.writeNode("ns=2;s=PLC.SETPOINT", lab::control::OpcUaVariant::fromDouble(42.5));
            lab::control::PlcRuntime plc;
            const auto run = srv.syncAndRunStructuredText(
                plc, "MOTOR := START; IF MOTOR THEN OUT_SCALED := SETPOINT * 2.0; END_IF;\n", 2, 10.0);
            rMotor = cli.readNode("ns=2;s=PLC.MOTOR");
            rScaled = cli.readNode("ns=2;s=PLC.OUT_SCALED");
            ok = run.ok && rMotor.ok && rMotor.value.boolVal && rScaled.ok && std::fabs(rScaled.value.doubleVal - 85.0) < 1e-6;
            cli.close();
        } else {
            ok = false;
        }
        srv.stop();
        std::ostringstream os;
        os << "{\"ok\":" << (ok ? "true" : "false")
           << ",\"protocol\":\"opcua_tcp\",\"port\":" << boundPort
           << ",\"motor\":" << (rMotor.value.boolVal ? "true" : "false")
           << ",\"outScaled\":" << rScaled.value.doubleVal << "}";
        return emitJsonOut(os.str(), suiteOut, ok);
    }
    if (!v4PlcSpec.empty()) {
        if (v4PlcSpec == "motor_starter" || v4PlcSpec == "tank_level" || v4PlcSpec == "conveyor_counter" || v4PlcSpec == "ladder_blocks") {
            auto r = lab::control::PlcRuntime::runPresetScenario(v4PlcSpec, plcScans, arg("--v4-cycle-ms", 0.0));
            return emitJsonOut(lab::control::plcResultToJson(r), suiteOut, r.ok);
        }
        lab::control::PlcRuntime plc;
        auto r = plc.runStructuredText(v4PlcSpec, std::clamp(plcScans ? plcScans : 40, 1, 10000),
                                       std::max(0.1, arg("--v4-cycle-ms", 10.0)));
        return emitJsonOut(lab::control::plcResultToJson(r), suiteOut, r.ok);
    }
    if (!v4VlsiTcadMode.empty()) {
        lab::physics::VlsiTcadParams tp;
        if (v4VlsiTcadMode != "wet" && v4VlsiTcadMode != "dry") return invalidSpec("--v4-vlsi-tcad");
        tp.wetOxidation = (v4VlsiTcadMode != "dry");
        tp.oxTempC = arg("--v4-ox-temp-c", tp.oxTempC);
        tp.oxTimeMin = arg("--v4-ox-time-min", tp.oxTimeMin);
        tp.wavelengthNm = arg("--v4-wavelength-nm", tp.wavelengthNm);
        tp.numericalAperture = arg("--v4-na", tp.numericalAperture);
        auto r = lab::physics::simulateVlsiProcessTcad(tp);
        return emitJsonOut(lab::physics::vlsiTcadToJson(r), suiteOut, r.ok);
    }
    if (!v4RfIcMode.empty()) {
        if (v4RfIcMode == "pll" || v4RfIcMode == "cd4046") {
            lab::physics::PllParams pp;
            pp.fRefStartHz = arg("--v4-p1", pp.fRefStartHz);
            pp.fRefStepHz = arg("--v4-p2", pp.fRefStepHz);
            auto r = lab::physics::simulatePllCd4046(pp);
            return emitJsonOut(lab::physics::pllResultToJson(r), suiteOut, r.ok);
        }
        if (v4RfIcMode == "dds" || v4RfIcMode == "ad9833") {
            lab::physics::DdsParams dp;
            dp.targetFreqHz = arg("--v4-p1", dp.targetFreqHz);
            dp.mclkHz = arg("--v4-p2", dp.mclkHz);
            auto r = lab::physics::simulateDdsAd9833(dp);
            return emitJsonOut(lab::physics::ddsResultToJson(r), suiteOut, r.ok);
        }
        lab::physics::Ad633Params ap;
        if (v4RfIcMode == "ad633_am") ap.mode = "am_modulator";
        else if (v4RfIcMode == "ad633_dsb_sc") ap.mode = "dsb_sc";
        else if (v4RfIcMode == "ad633_doubler") ap.mode = "frequency_doubler";
        else if (v4RfIcMode == "ad633_dc") ap.mode = "dc_point";
        else return invalidSpec("--v4-rf-ic");
        ap.y1V = arg("--v4-p1", ap.y1V);
        ap.modIndex = arg("--v4-p2", ap.modIndex);
        auto r = lab::physics::simulateAd633Multiplier(ap);
        return emitJsonOut(lab::physics::ad633ResultToJson(r), suiteOut, r.ok);
    }
    if (!v4CadMode.empty()) {
        lab::importers::ParametricCadParams cp;
        cp.mode = v4CadMode;
        if (v4CadMode == "heatsink") { cp.material = "Aluminum_6061"; cp.finCount = 10; cp.powerDissipationW = 15.0; }
        if (!cadMaterial.empty()) cp.material = cadMaterial;
        cp.widthMm = arg("--v4-width-mm", cp.widthMm);
        cp.depthMm = arg("--v4-depth-mm", cp.depthMm);
        cp.heightMm = arg("--v4-height-mm", cp.heightMm);
        cp.finCount = cadFins;
        cp.powerDissipationW = arg("--v4-power-w", cp.powerDissipationW);
        if (!validArtifactOutputs(cadStepOut, cadStlOut))
            return invalidSpec("STEP/STL/JSON: use rutas validas distintas");
        auto r = lab::importers::generateParametricCadModel(cp);
        if (r.ok && !cadStepOut.empty() && !writeArtifact(cadStepOut, r.stepText))
            return emitArtifactJson("{\"ok\":false,\"error\":\"No se pudo escribir STEP\"}", false);
        if (r.ok && !cadStlOut.empty() && !writeArtifact(cadStlOut, r.stlBytes))
            return emitArtifactJson("{\"ok\":false,\"error\":\"No se pudo escribir STL\"}", false);
        return emitArtifactJson(lab::importers::parametricCadToJson(r, true), r.ok);
    }
    if (!armMcuArg.empty()) {
        lab::mcu::ArmCortexMCore arm;
        std::string err;
        bool loaded = false;
        if (armMcuArg == "demo") {
            loaded = arm.loadThumbWords(lab::mcu::ArmCortexMCore::buildSumAndUartDemoThumb(static_cast<std::uint8_t>(std::clamp(armMax, 1, 200))));
        } else {
            std::ifstream ifs(cliUtf8Path(armMcuArg), std::ios::binary);
            if (!ifs) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo abrir archivo ARM .hex\"}", suiteOut, false);
            std::ostringstream ss; ss << ifs.rdbuf();
            loaded = arm.loadIntelHex(ss.str(), err);
        }
        if (!loaded) return emitJsonOut("{\"ok\":false,\"error\":\"" + err + "\"}", suiteOut, false);
        auto rr = arm.run(5000);
        return emitJsonOut(arm.toJson(), suiteOut, rr.ok);
    }
    if (!memHierMode.empty()) {
        if (memHierMode != "strided" && memHierMode != "sequential") return invalidSpec("--mem-hierarchy");
        lab::mcu::MemoryHierarchyConfig mcfg;
        std::vector<std::uint32_t> trace;
        if (memHierMode == "strided") {
            for (int i = 0; i < 512; ++i) trace.push_back(static_cast<std::uint32_t>(i) * 4096u);
        } else {
            for (int p = 0; p < 4; ++p)
                for (std::uint32_t a = 0; a < 2048; a += 4) trace.push_back(a);
        }
        auto r = lab::mcu::simulateMemoryHierarchy(mcfg, trace);
        return emitJsonOut(lab::mcu::memoryHierarchyToJson(r), suiteOut, r.ok);
    }
    if (cmdTecResources) {
        lab::curriculum::TecResourceIndex idx;
        if (auto r = lab::curriculum::TecResourceIndex::discoverDriveRoot()) idx.load(*r);
        auto result = idx.queryToJson(areaFilter, resourceCourse, resourceExt, resourceQuery, false, true,
                                      static_cast<std::size_t>(resourceLimit));
        // Igual que el bridge en vivo: métricas de copia sin exponer rutas ni nombres.
        result.pop_back();
        result += ",\"summary\":" + idx.summaryToJson(true) + "}";
        return emitJsonOut(result, suiteOut, true);
    }
    if (!avrHexPath.empty()) {
        std::ifstream ifs(cliUtf8Path(avrHexPath), std::ios::binary);
        if (!ifs) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo leer archivo .hex\"}", suiteOut, false);
        std::ostringstream ss; ss << ifs.rdbuf();
        lab::mcu::ArduinoUno uno;
        std::string err;
        if (!uno.loadIntelHex(ss.str(), err)) {
            return emitJsonOut("{\"ok\":false,\"error\":\"" + err + "\"}", suiteOut, false);
        }
        if (!avrL298nArg.empty()) {
            int p1 = -1, p2 = -1, pe = -1;
            if (std::sscanf(avrL298nArg.c_str(), "%d,%d,%d", &p1, &p2, &pe) == 3) {
                uno.bindL298nPins(p1, p2, pe);
            }
        }
        if (avrArefV > 0.0) uno.setArefVolts(avrArefV);
        if (avrLcdAddr >= 0 && avrLcdAddr <= 0x7F) uno.setLcdI2cAddress(static_cast<std::uint8_t>(avrLcdAddr));
        if (!avrUartRx.empty()) uno.sendUartRx(avrUartRx);
        if (!avrPins.empty()) uno.applyExternalPinVoltages(avrPins);
        uno.setMaxCyclesPerStep(16000000ULL);
        const double totalSec = std::max(0.001, avrMs * 1e-3);
        const int slices = std::max(1, static_cast<int>(std::ceil(totalSec / 0.02)));
        for (int s = 0; s < slices; ++s) {
            if (avrArefV > 0.0) uno.setArefVolts(avrArefV);
            if (!avrPins.empty()) uno.applyExternalPinVoltages(avrPins);
            uno.step(totalSec / static_cast<double>(slices));
        }
        return emitJsonOut(uno.toJson(), suiteOut, true);
    }
    if (!controlPlant.empty()) {
        auto pl = lab::control::findCurricularPlant(controlPlant);
        if (!pl) return emitJsonOut("{\"ok\":false,\"error\":\"Planta desconocida\"}", suiteOut, false);
        if (controlMode == "bode") return emitJsonOut(lab::control::controlBodeToJson(lab::control::computeControlBode(pl->tf)), suiteOut, true);
        if (controlMode == "nyquist") return emitJsonOut(lab::control::nyquistToJson(lab::control::computeNyquist(pl->tf)), suiteOut, true);
        if (controlMode == "rlocus") return emitJsonOut(lab::control::rootLocusToJson(lab::control::computeRootLocus(pl->tf)), suiteOut, true);
        if (controlMode == "pid") return emitJsonOut(lab::control::timeResponseToJson(lab::control::simulateClosedLoopPid(pl->tf, pl->suggestedPid, pl->suggestedTEnd)), suiteOut, true);
        return emitJsonOut(lab::control::timeResponseToJson(lab::control::simulateStep(pl->tf, pl->suggestedTEnd)), suiteOut, true);
    }
    if (!slxPath.empty()) {
        const auto p = cliUtf8Path(slxPath);
        auto m = (p.extension() == ".mdl")
            ? lab::importers::parseMdlFile(p)
            : lab::importers::parseSlxFile(p);
        if (m.ok && m.status == "ready") {
            auto sim = lab::importers::simulateSlxModel(m);
            return emitJsonOut(lab::importers::slxSimulationToJson(sim), suiteOut, sim.ok);
        }
        return emitJsonOut(lab::importers::slxModelToJson(m), suiteOut, m.ok);
    }
    if (!matlabArg.empty()) {
        auto p = cliUtf8Path(matlabArg);
        std::error_code ec;
        auto r = std::filesystem::is_regular_file(p, ec)
            ? lab::importers::executeMatlabFile(p)
            : lab::importers::executeMatlabCode(matlabArg);
        return emitJsonOut(lab::importers::matlabResultToJson(r), suiteOut, r.ok);
    }
    if (!dspMode.empty()) {
        if (dspMode == "am_dsb_sc" || dspMode == "am_dsb_sc_tec") {
            const auto r = dspMode == "am_dsb_sc_tec" ? lab::dsp::simulateAmDsbScTec() : lab::dsp::simulateAmDsbSc();
            return emitJsonOut(lab::dsp::amSimToJson(r), suiteOut, r.ok);
        }
        if (dspMode == "butterworth" || dspMode == "chebyshev1" || dspMode == "notch") {
            const auto pair = lab::dsp::designFilterPair(dspMode);
            return emitJsonOut(lab::dsp::filterPairToJson(pair), suiteOut, pair.ok);
        }
        if (dspMode == "am_dsb_lc") return emitJsonOut(lab::dsp::amSimToJson(lab::dsp::simulateAmDsbLc()), suiteOut, true);
        if (dspMode == "fm" || dspMode == "pm") {
            const auto r = lab::dsp::simulateFmPm(20000., .05, 100., 1500., 3., dspMode == "pm");
            return emitJsonOut(lab::dsp::fmPmSimToJson(r), suiteOut, r.ok);
        }
        // Symbol-domain DSP only. No voltage-source or generator state is changed.
        using Scheme = lab::dsp::DigitalModScheme;
        const auto emitDigital = [&](Scheme scheme) {
            const auto r = lab::dsp::simulateDigitalMod(scheme);
            return emitJsonOut(lab::dsp::digitalModToJson(r), suiteOut, r.ok);
        };
        if (dspMode == "ask") return emitDigital(Scheme::ASK);
        if (dspMode == "fsk") return emitDigital(Scheme::FSK);
        if (dspMode == "bpsk") return emitDigital(Scheme::BPSK);
        if (dspMode == "qpsk") return emitDigital(Scheme::QPSK);
        if (dspMode == "info_theory") {
            const auto r = lab::dsp::analyzeInformationTheory({0.2, 0.2, 0.3, 0.3}, {}, 1e6, 100.0);
            return emitJsonOut(lab::dsp::infoTheoryToJson(r), suiteOut, r.ok);
        }
        if (dspMode == "ecc_hamming") {
            const auto r = lab::dsp::simulateHamming74({1, 0, 1, 1}, 5);
            return emitJsonOut(lab::dsp::hamming74ToJson(r), suiteOut, r.ok);
        }
        if (dspMode == "ecc_conv") {
            const auto r = lab::dsp::encodeConvolutional({1, 0, 0, 1, 1, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1, 1});
            return emitJsonOut(lab::dsp::convEncodeToJson(r), suiteOut, r.ok);
        }
        if (dspMode == "link_budget") {
            const auto r = lab::dsp::computeFriisLinkBudget(20.0, 2.15, 2.15, 2.4e9, 1000.0, 5.0, 1e6);
            return emitJsonOut(lab::dsp::linkBudgetToJson(r), suiteOut, r.ok);
        }
        if (dspMode == "rect" || dspMode == "tri" || dspMode == "sinc" ||
            dspMode == "triple_sinc" || dspMode == "step" || dspMode == "pulse" || dspMode == "chirp") {
            const double fs = 1024.0;
            const auto t = lab::dsp::timeAxis(fs, 512, dspMode == "rect" || dspMode == "tri" || dspMode == "sinc" || dspMode == "triple_sinc");
            std::vector<double> x;
            if (dspMode == "rect") x = lab::dsp::genRect(t, 0.1, 0.0);
            else if (dspMode == "tri") x = lab::dsp::genTri(t, 0.1, 0.0);
            else if (dspMode == "sinc") x = lab::dsp::genSinc(t, 20.0);
            else if (dspMode == "triple_sinc") x = lab::dsp::genTripleSinc(t, 0.02);
            else if (dspMode == "step") x = lab::dsp::genStep(t, 0.1);
            else if (dspMode == "pulse") x = lab::dsp::genPulse(t, 50.0, 0.35);
            else x = lab::dsp::genChirp(t, 20.0, 220.0);
            return emitJsonOut(lab::dsp::spectrumToJson(lab::dsp::computeSpectrum(x, fs)), suiteOut, !x.empty());
        }
        if (dspMode != "fft") return invalidSpec("--dsp-mode");
        auto t = lab::dsp::timeAxis(1024.0, 512, false);
        auto x = lab::dsp::genMultitone(t, {50.0, 200.0}, {1.5, 0.7});
        return emitJsonOut(lab::dsp::spectrumToJson(lab::dsp::computeSpectrum(x, 1024.0)), suiteOut, true);
    }
    if (cmdEmSmith) {
        auto tl = lab::dsp::analyzeTransmissionLine({50.0, {100.0, 50.0}, 0.25, 300e6, 1.0, 0.0});
        return emitJsonOut(lab::dsp::transmissionLineToJson(tl), suiteOut, tl.ok);
    }
    if (!emSmithSpec.empty()) {
        const auto f = splitSpec(emSmithSpec);
        lab::dsp::TransmissionLineParams p;
        double r = 0.0, x = 0.0;
        if (f.size() != 8 || !readNumber(f[0], p.z0) || !readNumber(f[1], r) ||
            !readNumber(f[2], x) || !readNumber(f[3], p.lengthM) || !readNumber(f[4], p.freqHz) ||
            !readNumber(f[5], p.velocityFactor) || !readNumber(f[6], p.alphaNpM) ||
            (f[7] != "0" && f[7] != "1") || p.z0 <= 0.0 || r < 0.0 || p.lengthM < 0.0 ||
            p.freqHz <= 0.0 || p.velocityFactor <= 0.0 || p.alphaNpM < 0.0)
            return invalidSpec("--em-smith-spec Z0:R:X:L_m:f_Hz:vf:alpha_Np_m:0|1");
        p.zLoad = {r, x};
        const auto tl = lab::dsp::analyzeTransmissionLine(p);
        if (tl.ok && (!(tl.wavelengthM > 0.0) || !std::isfinite(tl.wavelengthM) ||
            !std::isfinite(tl.electricalLengthDeg) || !std::isfinite(std::abs(tl.gammaIn)) ||
            !std::isfinite(std::abs(tl.zIn))))
            return emitJsonOut("{\"ok\":false,\"error\":\"Resultado de linea fuera de rango numerico\"}", suiteOut, false);
        auto json = lab::dsp::transmissionLineToJson(tl);
        json.pop_back();
        std::ostringstream out;
        out << json << std::setprecision(17) << ",\"mode\":\"smith\",\"z0\":" << p.z0
            << ",\"rLoad\":" << r << ",\"xLoad\":" << x << ",\"lengthM\":" << p.lengthM
            << ",\"freqHz\":" << p.freqHz << ",\"velocityFactor\":" << p.velocityFactor
            << ",\"alphaNpM\":" << p.alphaNpM;
        if (f[7] == "1" && tl.ok && r > 0.0) {
            const auto st = lab::dsp::designSingleShuntStub(p.z0, p.zLoad);
            out << ",\"singleStub\":" << lab::dsp::singleStubToJson(st);
            if (std::fabs(x) < 1e-6) {
                const auto qw = lab::dsp::designQuarterWaveTransformer(p.z0, r, p.freqHz, p.velocityFactor);
                if (qw.ok) out << ",\"quarterWave\":{\"zQuarterWave\":" << qw.zQuarterWave
                    << ",\"lengthM\":" << qw.lengthM << ",\"zInRe\":" << qw.zInAtDesign.real()
                    << ",\"zInIm\":" << qw.zInAtDesign.imag() << '}';
            }
            out << ",\"stubAssumesLosslessLine\":true";
        }
        out << '}';
        return emitJsonOut(out.str(), suiteOut, tl.ok);
    }
    if (!emPlaneWaveSpec.empty()) {
        const auto f = splitSpec(emPlaneWaveSpec);
        lab::dsp::PlaneWaveParams p;
        if (f.size() != 5 || !readNumber(f[0], p.freqHz) || !readNumber(f[1], p.er1) ||
            !readNumber(f[2], p.er2) || !readNumber(f[3], p.sigma2) || !readNumber(f[4], p.incidenceDeg) ||
            p.freqHz <= 0.0 || p.er1 <= 0.0 || p.er2 <= 0.0 || p.sigma2 < 0.0 ||
            p.incidenceDeg < 0.0 || p.incidenceDeg > 89.999)
            return invalidSpec("--em-plane-wave f_Hz:er1:er2:sigma2_S_m:incidencia_deg");
        const auto pw = lab::dsp::analyzePlaneWave(p);
        if (pw.ok && (!(pw.beta2 > 0.0) || !std::isfinite(pw.beta2) || std::isnan(pw.skinDepthM) ||
            !std::isfinite(std::abs(pw.eta1)) || !std::isfinite(std::abs(pw.eta2)) ||
            !std::isfinite(pw.reflectancePerp) || !std::isfinite(pw.reflectancePar)))
            return emitJsonOut("{\"ok\":false,\"error\":\"Resultado de onda fuera de rango numerico\"}", suiteOut, false);
        auto json = lab::dsp::planeWaveToJson(pw);
        json.pop_back();
        std::ostringstream out;
        out << json << std::setprecision(17) << ",\"mode\":\"plane_wave\",\"freqHz\":" << p.freqHz
            << ",\"er1\":" << p.er1 << ",\"er2\":" << p.er2 << ",\"sigma2\":" << p.sigma2
            << ",\"incidenceDeg\":" << p.incidenceDeg << '}';
        return emitJsonOut(out.str(), suiteOut, pw.ok);
    }
    if (!verilogSynthSrc.empty()) {
        auto p = cliUtf8Path(verilogSynthSrc);
        std::error_code ec;
        std::string src = verilogSynthSrc;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::ifstream ifs(p, std::ios::binary);
            std::ostringstream ss;
            ss << ifs.rdbuf();
            src = ss.str();
        }
        const auto bitstreamMode = verilogRequireBitstreamRoundTrip
            ? lab::digital::FpgaBitstreamMode::RequireCanonicalRoundTrip
            : lab::digital::FpgaBitstreamMode::PackIfAvailable;
        auto r = lab::digital::synthesizeVerilogWithYosys(src, verilogTop, "up5k", "sg48", true, bitstreamMode);
        return emitJsonOut(lab::digital::fpgaSynthesisToJson(r), suiteOut, r.ok);
    }
    if (!verilogSrc.empty()) {
        auto p = cliUtf8Path(verilogSrc);
        std::error_code ec;
        auto r = std::filesystem::is_regular_file(p, ec)
            ? lab::digital::runVerilogFile(p)
            : lab::digital::runVerilogSource(verilogSrc);
        return emitJsonOut(lab::digital::verilogResultToJson(r), suiteOut, r.ok);
    }
    if (!vcdPath.empty()) {
        std::ifstream ifs(cliUtf8Path(vcdPath), std::ios::binary);
        if (!ifs) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo abrir .vcd\"}", suiteOut, false);
        std::ostringstream ss; ss << ifs.rdbuf();
        auto tr = lab::digital::parseVcd(ss.str());
        std::ostringstream j;
        j << "{\"ok\":true,\"timescale\":\"" << tr.timescale << "\",\"endTime\":" << tr.endTime
          << ",\"channelCount\":" << tr.channels.size() << "}";
        return emitJsonOut(j.str(), suiteOut, true);
    }
    if (!riscvArg.empty()) {
        lab::mcu::RiscvCpu cpu;
        const bool venus = riscvEcallAbi == "venus";
        if (venus) cpu.setEcallAbi(lab::mcu::RiscvEcallAbi::Venus);
        std::string err;
        bool loaded = false;
        if (riscvArg == "fibonacci") {
            const std::string body = ".text\nli t0,7\nli t1,0\nli t2,1\nL: beq t0,zero,D\n"
                                     "add t3,t1,t2\nmv t1,t2\nmv t2,t3\naddi t0,t0,-1\nj L\nD: ";
            loaded = cpu.assemble(body + (venus ? "mv a1,t1\nli a0,1\necall\nli a0,10\necall\n"
                                                : "mv a0,t1\nli a7,1\necall\nli a7,10\necall\n"), err);
        } else {
            auto p = cliUtf8Path(riscvArg);
            std::error_code ec;
            loaded = std::filesystem::is_regular_file(p, ec) ? cpu.loadFile(p, err) : cpu.assemble(riscvArg, err);
        }
        if (!loaded) return emitJsonOut("{\"ok\":false,\"error\":\"" + err + "\"}", suiteOut, false);
        for (const auto& bp : riscvBps) {
            if (auto it = cpu.symbols().find(bp); it != cpu.symbols().end()) {
                cpu.addBreakpoint(it->second);
            } else {
                char* endp = nullptr;
                const auto addr = std::strtoul(bp.c_str(), &endp, 0);
                if (endp && *endp == '\0') cpu.addBreakpoint(static_cast<std::uint32_t>(addr));
            }
        }
        auto rr = cpu.run(50000);
        return emitJsonOut(cpu.toJson(), suiteOut, rr.ok);
    }
    if (cmdPvSweep) {
        lab::Element pv; pv.id = "PV1"; pv.kind = lab::Element::Kind::PvCell;
        pv.a = "p"; pv.b = "0"; pv.cellsSeries = 36.0; pv.iPhoto = 3.2; pv.irradianceWm2 = pvIrrad; pv.tempC = pvTemp;
        auto c = lab::sweepPvCurve(pv, 48);
        std::ostringstream j;
        j << "{\"ok\":" << (c.ok ? "true" : "false") << ",\"vocV\":" << c.vocV << ",\"iscA\":" << c.iscA
          << ",\"vmppV\":" << c.vmppV << ",\"imppA\":" << c.imppA << ",\"pmppW\":" << c.pmppW
          << ",\"fillFactor\":" << c.fillFactor << ",\"pointCount\":" << c.points.size() << "}";
        return emitJsonOut(j.str(), suiteOut, c.ok);
    }
    if (ads1115Bpm > 0.0) {
        lab::electronics::PpgSynthParams sp; sp.targetBpm = ads1115Bpm;
        auto r = lab::electronics::simulateAndAnalyzePpg(sp);
        return emitJsonOut(lab::electronics::ppgAnalysisToJson(r), suiteOut, r.ok);
    }
    if (!v3F3dMeshIn.empty() && !v3F3dMeshOut.empty()) {
        std::string err;
        const auto outP = cliUtf8Path(v3F3dMeshOut);
        const bool asObj = hasAsciiExtension(outP, u8".obj");
        const bool ok = lab::importers::exportF3dOgsMesh(cliUtf8Path(v3F3dMeshIn), outP, asObj, &err);
        std::ostringstream os;
        os << "{\"ok\":" << (ok ? "true" : "false")
           << ",\"format\":\"" << (asObj ? "obj" : "stl") << "\""
           << ",\"error\":\"" << err << "\"}";
        return emitJsonOut(os.str(), suiteOut, ok);
    }
    if (!v3F3dStepIn.empty() && !v3F3dStepOut.empty()) {
        const auto doc = lab::importers::inspectF3dFile(cliUtf8Path(v3F3dStepIn));
        const auto outP = cliUtf8Path(v3F3dStepOut);
        std::string stepText;
        bool ok = doc.ok;
        if (ok) {
            stepText = lab::importers::exportF3dSmbToStepAp214(doc, outP.stem().string());
            std::ofstream ofs(outP, std::ios::binary | std::ios::trunc);
            ok = static_cast<bool>(ofs) && !stepText.empty();
            if (ok) ofs << stepText;
        }
        std::ostringstream os;
        os << "{\"ok\":" << (ok ? "true" : "false")
           << ",\"format\":\"step_ap214\",\"bytes\":" << stepText.size()
           << ",\"brepCount\":" << doc.brepDetails.size() << "}";
        return emitJsonOut(os.str(), suiteOut, ok);
    }
    if (!v3KicadSchPath.empty()) {
        const auto r = lab::importers::importKicadSchFile(cliUtf8Path(v3KicadSchPath));
        std::ostringstream os;
        os << "{\"ok\":" << (r.ok ? "true" : "false")
           << ",\"format\":\"kicad_sch\",\"elements\":" << r.elements.size()
           << ",\"nets\":" << r.nets.size()
           << ",\"hierarchical_sheets\":" << (r.metadata.count("hierarchical_sheets") ? r.metadata.at("hierarchical_sheets") : "0")
           << ",\"warnings\":" << r.warnings.size() << "}";
        return emitJsonOut(os.str(), suiteOut, r.ok);
    }
    if (!stlRepairIn.empty() && !stlRepairOut.empty()) {
        auto rep = lab::importers::repairStlFile(cliUtf8Path(stlRepairIn), cliUtf8Path(stlRepairOut));
        return emitJsonOut(lab::importers::stlRepairReportToJson(rep), suiteOut, rep.ok);
    }
    if (!stlPath.empty()) {
        auto m = lab::importers::inspectStlFile(cliUtf8Path(stlPath));
        return emitJsonOut(lab::importers::stlMetricsToJson(m), suiteOut, m.ok);
    }
    if (!ggbPath.empty()) {
        auto d = lab::importers::parseGgbFile(cliUtf8Path(ggbPath));
        return emitJsonOut(lab::importers::ggbDocumentToJson(d), suiteOut, d.ok);
    }
    if (!importPath.empty()) {
        const auto p = cliUtf8Path(importPath);
        const std::string ext = p.extension().string();
        if (ext == ".ms14") return emitJsonOut(lab::importers::ms14Json(p), suiteOut, true);
        if (hasAsciiExtension(p, u8".pdsprj"))
            return emitProteusNeutralJson(lab::importers::pdsprjJson(p, pdsprjInferLabels), suiteOut, true);
        if (ext == ".ggb") { auto d = lab::importers::parseGgbFile(p); return emitJsonOut(lab::importers::ggbDocumentToJson(d), suiteOut, d.ok); }
        if (ext == ".stl") { auto m = lab::importers::inspectStlFile(p); return emitJsonOut(lab::importers::stlMetricsToJson(m), suiteOut, m.ok); }
        if (ext == ".slx") { auto m = lab::importers::parseSlxFile(p); return emitJsonOut(lab::importers::slxModelToJson(m), suiteOut, m.ok); }
        if (ext == ".f3d") { auto d = lab::importers::inspectF3dFile(p); return emitJsonOut(lab::importers::f3dDocumentToJson(d), suiteOut, d.ok); }
        if (ext == ".cir" || ext == ".sp" || ext == ".spi" || ext == ".net") {
            auto r = lab::importers::importSpiceNetlistFile(p);
            std::ostringstream os;
            os << "{\"ok\":" << (r.ok ? "true" : "false") << ",\"format\":\"spice\",\"elements\":" << r.elements.size()
               << ",\"nets\":" << r.nets.size() << ",\"warnings\":" << r.warnings.size() << "}";
            return emitJsonOut(os.str(), suiteOut, r.ok);
        }
        if (ext == ".asc") {
            auto r = lab::importers::importLtspiceAscFile(p);
            std::ostringstream os;
            os << "{\"ok\":" << (r.ok ? "true" : "false") << ",\"format\":\"ltspice_asc\",\"elements\":" << r.elements.size()
               << ",\"nets\":" << r.nets.size() << ",\"warnings\":" << r.warnings.size() << "}";
            return emitJsonOut(os.str(), suiteOut, r.ok);
        }
        auto up = lab::project::inspectPathToUniversalProject(p);
        return emitJsonOut(lab::project::universalProjectToJson(up), suiteOut, up.ok);
    }

    LabBenchState st;
    if (const int code=loadInputBench(st); code!=0) return code;
    if (!ms14ExportOut.empty()) {
        const auto wr = lab::importers::exportBenchToMs14Bytes(st, "Lab Bench");
        if (!wr.ok) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo generar .ms14\"}", suiteOut, false);
        const auto outP = cliUtf8Path(ms14ExportOut);
        std::ofstream of(outP, std::ios::binary | std::ios::trunc);
        if (!of) return emitJsonOut("{\"ok\":false,\"error\":\"No se pudo escribir .ms14\"}", suiteOut, false);
        of.write(reinterpret_cast<const char*>(wr.bytes.data()), static_cast<std::streamsize>(wr.bytes.size()));
        of.close();
        const auto checkRep = lab::importers::importMs14Bytes(wr.bytes);
        std::ostringstream os;
        os << "{\"ok\":" << (checkRep.ok ? "true" : "false")
           << ",\"formatStatus\":\"INFERRED\""
           << ",\"bytes\":" << wr.bytes.size()
           << ",\"dclRoundTripVerified\":" << (wr.dclRoundTripVerified ? "true" : "false")
           << ",\"roundtripMapped\":" << checkRep.mapped.size()
           << ",\"roundtripUnsupported\":" << checkRep.unsupported.size() << "}";
        return emitJsonOut(os.str(), suiteOut, checkRep.ok);
    }
    if (!hdgScpiCmd.empty()) {
        lab::hdg3000b::HdgScpi scpi(st);
        const auto r = scpi.execute(hdgScpiCmd);
        if (!stateOut.empty()) {
            std::ofstream ofs(cliUtf8Path(stateOut));
            if (ofs) ofs << benchStateToJson(st);
        }
        auto esc = [](const std::string& s) {
            std::string o = "\"";
            for (char c : s) {
                if (c == '"' || c == '\\') { o.push_back('\\'); o.push_back(c); }
                else if (c == '\n') o += "\\n";
                else if (c == '\r') o += "\\r";
                else o.push_back(c);
            }
            o.push_back('"');
            return o;
        };
        std::ostringstream os;
        os << "{\"ok\":" << (r.ok ? "true" : "false")
           << ",\"instrument\":\"HDG3000B\""
           << ",\"reply\":" << esc(r.reply)
           << ",\"error\":" << esc(r.error)
           << ",\"mutated\":" << (r.mutated ? "true" : "false")
           << ",\"triggered\":" << (r.triggered ? "true" : "false") << "}";
        return emitJsonOut(os.str(), suiteOut, r.ok);
    }
    if (!gdmScpiCmd.empty()) {
        lab::gdm8341::GdmScpi scpi(st);
        const auto r = scpi.execute(gdmScpiCmd);
        if (!stateOut.empty()) {
            std::ofstream ofs(cliUtf8Path(stateOut));
            if (ofs) ofs << benchStateToJson(st);
        }
        auto esc = [](const std::string& s) {
            std::string o = "\"";
            for (char c : s) {
                if (c == '"' || c == '\\') { o.push_back('\\'); o.push_back(c); }
                else if (c == '\n') o += "\\n";
                else if (c == '\r') o += "\\r";
                else o.push_back(c);
            }
            o.push_back('"');
            return o;
        };
        std::ostringstream os;
        os << "{\"ok\":" << (r.ok ? "true" : "false")
           << ",\"instrument\":\"GDM8341\""
           << ",\"reply\":" << esc(r.reply)
           << ",\"error\":" << esc(r.error)
           << ",\"mutated\":" << (r.mutated ? "true" : "false")
           << ",\"measured\":" << (r.measured ? "true" : "false") << "}";
        return emitJsonOut(os.str(), suiteOut, r.ok);
    }
    if (!probe1.empty()) st.scope.probe1 = probe1;
    if (screenAttn == 1 || screenAttn == 10) st.scope.screenAttn1 = screenAttn;
    if (!dmmMode.empty()) {
        st.dmm.mode = dmmMode;
        // Legacy command-line convenience; the physical Qt panel never auto-routes.
        if (stateIn.empty()) st.dmm.lowJack=dmmMode=="DCI" || dmmMode=="ACI";
    }
    if (!dmmJack.empty()) st.dmm.lowJack=dmmJack=="mA";
    if (dmmProbes == "off") { st.dmm.probeR.clear(); st.dmm.probeB.clear(); }
    if (!genWave.empty()) st.gen.wave = genWave;
    if (genFreq > 0) st.gen.freq = genFreq;
    if (genVpp > 0) st.gen.vpp = genVpp;
    if (vdiv1 > 0) st.scope.vdiv1 = vdiv1;
    if (sdiv > 0) st.scope.sdiv = sdiv;
    if (psuV >= 0) st.psu.voltage = psuV;
    if (psuI > 0) st.psu.ilimit = psuI;
    if (psuCh2V >= 0) st.psu.ch2Voltage = psuCh2V;
    if (psuCh2I > 0) st.psu.ch2Ilimit = psuCh2I;
    if (psuModeStr == "indep") st.psu.mode = 0;
    else if (psuModeStr == "series") st.psu.mode = 1;
    else if (psuModeStr == "parallel") st.psu.mode = 2;
    if (trigLvl < 1e8) st.scope.trigLevel = trigLvl;
    if (trigSlope == 0 || trigSlope == 1) st.scope.trigSlope = trigSlope;
    if (stopRun >= 0) st.scope.run = (stopRun != 0);
    if (!solverArg.empty()) st.solverBackend = solverArg;
    if (!isolateGndArg.empty()) st.scope.earthIsolated = (isolateGndArg == "on" || isolateGndArg == "1" || isolateGndArg == "true");
    if (mathModeArg >= 0) {
        st.scope.mathMode = mathModeArg;
        if (mathModeArg>0) st.scope.fftOn=false;
    }
    if (cmdTransistorLevel) st.transistorLevelIcs = true;

    if (cmdAcSweep) {
        const auto ac = solveBenchAC(st, 10.0, 1e6, 20, {}, solverArg == "ngspice");
        std::ostringstream j;
        j << "{\"ok\":" << (ac.ok ? "true" : "false")
          << ",\"cutoffMinus3DbHz\":" << ac.cutoffMinus3DbHz
          << ",\"resonanceHz\":" << ac.resonanceHz
          << ",\"qualityFactorQ\":" << ac.qualityFactorQ
          << ",\"pointCount\":" << ac.points.size() << "}";
        return emitJsonOut(j.str(), suiteOut, ac.ok);
    }

    LabBenchOutput out = advanceBench(st);
    if (!explicitOut && !galvanometers.empty()) outJson = "-";
    if ((!samplesOut.empty() || !exportCsv.empty()) && (!out.ok || !out.tr.ok)) {
        // Reject before opening any destination, including an existing capture.
        std::fprintf(stderr, "Adquisicion no valida; no se exportaron muestras: %s\n",
                     out.solverCheck.solverError.empty() ? "banco sin resolver" : out.solverCheck.solverError.c_str());
        if (outJson == "-") return emitJsonOut(benchOutputToJson(st, out), outJson, false);
        return 1;
    }
    if (outJson != "-") {
        std::ofstream ofs(cliUtf8Path(outJson));
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", outJson.c_str()); return 1; }
        ofs << benchOutputToJson(st, out);
    }
    if (!samplesOut.empty()) {
        // Full synchronous acquisition, not a resampled preview. Empty = absent.
        std::ofstream fp(cliUtf8Path(samplesOut));
        if (!fp) return 1;
        fp << scopeOutputToCsv(st, out, ScopeCsvKind::Synchronous);
        if (!fp) return 1;
    }
    if (!stateOut.empty()) {
        std::ofstream ofs(cliUtf8Path(stateOut));
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", stateOut.c_str()); return 1; }
        ofs << benchStateToJson(st);
    }
    if (!exportSpice.empty()) {
        std::ofstream ofs(cliUtf8Path(exportSpice));
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", exportSpice.c_str()); return 1; }
        ofs << exportBenchSpiceNetlist(st);
    }
    if (!exportCsv.empty()) {
        std::ofstream ofs(cliUtf8Path(exportCsv));
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", exportCsv.c_str()); return 1; }
        ofs << scopeOutputToCsv(st, out);
    }
    if (outJson == "-") return emitJsonOut(benchOutputToJson(st, out), outJson, out.ok);
    std::printf("preset=%d probe=%s ch1=%.6fV dmm=%s%s -> %s\n",
                st.presetId, st.scope.probe1.c_str(), out.ch1Dc,
                out.dmmMain.formatted.c_str(), out.dmmMain.unit.c_str(), outJson.c_str());
    return out.ok ? 0 : 1;
}

#ifdef _WIN32
int wmain(int argc, wchar_t** wargv) {
    // Preserve full UTF-16 Windows paths (including NFD combining accents such as "Electro\u0301nica")
    // without ANSI codepage corruption before passing UTF-8 argv to labCliMain.
    std::vector<std::string> storage;
    storage.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        const wchar_t* ws = wargv[i] ? wargv[i] : L"";
        const int len = static_cast<int>(std::wcslen(ws));
        if (len == 0) {
            storage.emplace_back();
            continue;
        }
        const int nBytes = WideCharToMultiByte(CP_UTF8, 0, ws, len, nullptr, 0, nullptr, nullptr);
        std::string utf8(nBytes > 0 ? static_cast<std::size_t>(nBytes) : 0u, '\0');
        if (nBytes > 0) {
            WideCharToMultiByte(CP_UTF8, 0, ws, len, utf8.data(), nBytes, nullptr, nullptr);
        }
        storage.push_back(std::move(utf8));
    }
    std::vector<char*> argvPtrs;
    argvPtrs.reserve(storage.size() + 1);
    for (auto& s : storage) argvPtrs.push_back(s.data());
    argvPtrs.push_back(nullptr);
    return labCliMain(argc, argvPtrs.data());
}
#else
int main(int argc, char** argv) {
    return labCliMain(argc, argv);
}
#endif
