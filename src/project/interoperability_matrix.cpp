#include "project/interoperability_matrix.h"

#include "curriculum/json_text.h"
#include "importers/compressed_detail.h"
#include "importers/universal_format_importers.h"
#include "importers/zip_inflate.h"
#include "project/universal_project_ir.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace lab::project {
namespace {

std::array<bool, 9> mkLevels(std::initializer_list<int> ls) {
    std::array<bool, 9> a{};
    for (int k : ls) if (k >= 1 && k <= 9) a[static_cast<std::size_t>(k - 1)] = true;
    return a;
}

int contiguousLevel(const std::array<bool, 9>& a) {
    int n = 0;
    for (bool passed : a) {
        if (!passed) break;
        ++n;
    }
    return n;
}

int highestIndependentLevel(const std::array<bool, 9>& a) {
    int m = 0;
    for (int i = 0; i < 9; ++i) if (a[static_cast<std::size_t>(i)]) m = i + 1;
    return m;
}

FormatMatrixRow row(std::string id, std::string eco, std::string cat, std::string prio,
                    std::vector<std::string> exts, int driveCnt,
                    std::initializer_list<int> achieved, int target,
                    std::string mod, std::string test, std::string gap) {
    FormatMatrixRow r;
    r.id = std::move(id);
    r.ecosystem = std::move(eco);
    r.category = std::move(cat);
    r.priority = std::move(prio);
    r.extensions = std::move(exts);
    r.observedDriveCount = driveCnt;
    r.levels = mkLevels(achieved);
    r.achievedLevel = contiguousLevel(r.levels);
    r.targetLevel = target;
    r.implementationModule = std::move(mod);
    r.verificationTest = std::move(test);
    r.remainingGap = std::move(gap);
    return r;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::vector<FormatMatrixRow> buildMasterInteroperabilityMatrix() {
    return {
        // --- P0: Motores principales observados en Drive TEC ---
        row("multisim_ms14", "NI Multisim", "drive_observed", "P0",
            {".ms14", ".ms13", ".ms12", ".ms11", ".ms10"}, 39,
            {1,2,7,8}, 9,
            "src/importers/ms14_importer.cpp + universal_project_ir.cpp",
            "importers_ms14_pdsprj_tests + universal_interoperability_v3_tests",
            "39 .ms14 observados; 38 topologias parciales y ninguno preparado para DC completo. Edicion/relectura neutral y SPICE solo en el subconjunto validado."),
        row("proteus_pdsprj", "Proteus Design Suite", "drive_observed", "P0",
            {".pdsprj", ".dsn", ".cdb"}, 2,
            {1,2,7,8}, 9,
            "src/importers/pdsprj_importer.cpp (ROOT.CDB + ROOT.DSN -> DigitalCircuit)",
            "importers_ms14_pdsprj_tests + universal_interoperability_v3_tests",
            "Dos PDS observados con conexiones y modelos parciales. Las pruebas de subgrafos y fixtures no validan los proyectos completos."),
        row("simulink_slx", "Simulink", "drive_observed", "P0",
            {".slx", ".mdl", ".sldd"}, 9,
            {1,2,7,8}, 9,
            "src/importers/slx_importer.cpp (OPC completo + ModelWorkspace original + RK4 en eventos Step)",
            "control_slx_matlab_tests + control_scipy_crosscheck_tests",
            "9/9 SLX del corpus simulados y contrastados contra SciPy; faltan .mdl legacy, .sldd, S-Functions, Stateflow y paridad general con Simulink."),
        row("matlab_m", "MATLAB / GNU Octave", "drive_observed", "P0",
            {".m", ".asv", ".mat", ".mlx"}, 24,
            {1,2,3,4,5,7,8}, 9,
            "src/importers/matlab_subset.cpp (auto-sibling .slx + .mat v5/v7/v7.3 HDF5 + .mlx ejecutable + load() + SymPy opt-in)",
            "control_slx_matlab_tests + universal_interoperability_v3_tests",
            "L6/L9 pendiente para toolboxes comerciales, classdef OOP y gráficos GUI nativos de MATLAB"),
        row("arduino_avr", "Arduino / AVR MCU", "drive_observed", "P0",
            {".ino", ".pde", ".hex"}, 7,
            {1,2,3,4,5,7,8}, 9,
            "src/mcu/arduino_uno.cpp (ATmega328P TWI/SPI/EEPROM/WDT/SLEEP/ACSR/ICP1/Servo/L298N) + tools/compile_tec_sketches.py",
            "arduino_uno_tests + arduino_real_hex_tests",
            "Pruebas de firmware/AVR por escenario (incluye SPI, EEPROM, WDT, SLEEP, ACSR, ICP1); Codigo_pantalla.ino original no compila: identificador binario_txt no declarado (línea 49). Sin paridad general."),
        row("verilog_vcd", "Verilog RTL / VCD", "drive_observed", "P0",
            {".v", ".sv", ".vcd"}, 7,
            {1,2,3,4,5,7,8}, 9,
            "src/digital/verilog_runner.cpp + vcd_parser.cpp + Icarus Verilog 13.0",
            "digital_verilog_riscv_tests + verilog_iverilog_crosscheck_tests",
            "Fixtures y trazas acotados. La VCD original del multiplicador no llega a done; falta SystemVerilog avanzado y sintesis FPGA."),
        row("riscv_asm", "RISC-V / Ensamblador", "drive_observed", "P0",
            {".asm", ".s"}, 16,
            {1,2,3,4,5,7,8}, 9,
            "src/mcu/riscv_cpu.cpp (RV32IMC + pipeline 5 etapas + Sv32 MMU/TLB + syscalls RARS/Venus + Bitmap MMIO)",
            "digital_verilog_riscv_tests",
            "L9 pendiente en programas multinucleo SMP y syscalls graficos avanzados"),
        row("c_cpp_projects", "C / C++ / Makefiles", "drive_observed", "P0",
            {".c", ".cpp", ".h", "Makefile", "compile_command"}, 48,
            {1,2,3,6,7,8}, 8,
            "src/importers/universal_format_importers.cpp + universal_project_ir.cpp",
            "universal_interoperability_v3_tests",
            "L5 compilacion y ejecucion sandboxed de proyectos graficos SDL/C multiarchivo pendiente"),

        // --- P1: Ecosistemas de ingeniería adicionales y formatos CAD/Math/RF/Python ---
        row("spice_netlist", "SPICE / ngspice", "ecosystem_recommended", "P1",
            {".cir", ".sp", ".spi", ".net", ".lib", ".sub", ".mod"}, 0,
            {1,2,3,4,5,7,8}, 9,
            "src/importers/universal_format_importers.cpp (.subckt/.ends/.param/.model) + engine.cpp + ngspice_backend.cpp",
            "universal_interoperability_v3_tests + test_v3_roundtrip_and_parity.py",
            "Cotejo ngspice DC/AC + expansion jerarquica .subckt/.param + modelos Level-1 MOS/D/BJT/JFET; faltan BSIM/EKV y dialectos propietarios."),
        row("kicad_sch", "KiCad", "ecosystem_recommended", "P1",
            {".kicad_sch", ".kicad_pro", ".kicad_pcb", ".kicad_sym", ".kicad_mod"}, 0,
            {1,2,3,4,5,7,8}, 9,
            "src/schematics/kicad_exporter.cpp (.kicad_sch jerarquico + THT/SMD + PCB 2/4/6/8L A*/diff-pair/zonas + Gerber/NC-Drill) + universal_format_importers.cpp",
            "kicad_exporter_tests + kicad_cli_verify + pcb_multilayer_impedance_tests + universal_interoperability_v3_tests",
            "Certificacion DRC externa de fabricante y edicion grafica interactiva multipagina en KiCad GUI pendientes; ERC 0 y DRC 0/0/0 verificados en KiCad 10"),
        row("ltspice_asc", "LTspice", "ecosystem_recommended", "P1",
            {".asc", ".asy", ".raw", ".plt"}, 0,
            {1,2,3,4,5,7,8}, 9,
            "src/importers/universal_format_importers.cpp (importLtspiceAsc + importLtspiceRaw + importLtspiceAsy)",
            "universal_interoperability_v3_tests + test_v3_roundtrip_and_parity.py",
            "Archivos .plt y modelos propietarios LTspice pendientes; .asc, .raw (ASCII/binario) y .asy decodificados en C++23"),
        row("fusion360_f3d", "Fusion 360 CAD", "drive_observed", "P1",
            {".f3d", ".f3z", ".smb", ".smbh", ".protein", ".dsgcfg"}, 2,
            {1,2,7,8}, 6,
            "src/importers/f3d_importer.cpp (ZIP/Zstd + Manifest + B-Rep/OGS/Protein/PNG)",
            "universal_interoperability_v3_tests",
            "L3-L5 requieren kernel B-Rep parametrico completo para geometria ASM (.smb/.smbh)"),
        row("mesh_stl", "Modelos 3D STL / OBJ / PLY / STEP", "drive_observed", "P1",
            {".stl", ".obj", ".glb", ".gltf", ".3mf", ".ply", ".step", ".stp"}, 1,
            {1,2,3,7,8}, 7,
            "src/importers/stl_inspector.cpp + universal_format_importers.cpp (OBJ/PLY) + cad_brep_step.cpp (STEP AP214)",
            "signals_em_community_tests + universal_interoperability_v3_tests + advanced_multidomain_solvers_tests",
            "Edicion interactiva de mallas CAD y formatos IGES/FBX/3MF pendientes; STL/OBJ/PLY y generacion STEP AP214 operativos en C++23"),
        row("geogebra_ggb", "GeoGebra Dinamico", "drive_observed", "P1",
            {".ggb", ".js"}, 4,
            {1,2,3,4,5,7,8}, 9,
            "src/importers/ggb_importer.cpp (evaluador dinamico deslizadores/curvas/derivadas/3D + JS preservado)",
            "signals_em_community_tests + universal_interoperability_v3_tests",
            "L6/L9: motor CAS completo y ejecucion interactiva controlada de scripts JS complejos"),
        row("python_biomedical_7z", "Python Multi-Archivo / 7-Zip", "drive_observed", "P1",
            {".7z", ".py", ".pyc"}, 1,
            {1,2,3,6,7,8}, 8,
            "src/importers/universal_format_importers.cpp + electronics/ads1115_bpm.cpp",
            "dsp_scipy_crosscheck_tests + universal_interoperability_v3_tests",
            "Arquitectura completa MAX30102(0x57)+ADS1115(0x48)+GPIO+MQTT+Airtable+GTK/Pygame extraida en solo lectura sin ejecutar Python externo"),
        row("rf_touchstone", "Radiofrecuencia Touchstone", "ecosystem_recommended", "P1",
            {".s1p", ".s2p", ".s3p", ".s4p", ".snp"}, 0,
            {1,2,3,4,5,7,8}, 9,
            "src/importers/universal_format_importers.cpp (1..16 puertos + interpolacion) + dsp/em_engine.cpp + physics/multidomain_advanced.cpp",
            "universal_interoperability_v3_tests + advanced_multidomain_solvers_tests",
            "Touchstone 1..16 puertos e interpolacion + EM 2D/3D Yee FDTD/guia de onda TE10 implementados; faltan mallas FEM tetraedricas no estructuradas (.msh/.aedt/.mph)"),
        row("elf_vvp_binaries", "Binarios ELF / VVP / Ejecutables", "drive_observed", "P1",
            {"Emulator_RISC_V", ".exe", "code_complete"}, 3,
            {1,2,7,8}, 3,
            "src/importers/universal_format_importers.cpp (ELF64/PE/Icarus VVP magic sniffer)",
            "universal_interoperability_v3_tests",
            "Inspeccion segura en solo lectura sin ejecucion de binarios externos"),

        // --- P2: Documentos académicos, multimedia, contenedores y metadatos ---
        row("academic_docs", "Documentos PDF / Office / Texto", "drive_observed", "P2",
            {".pdf", ".docx", ".pptx", ".xlsx", ".txt", ".md"}, 1255,
            {1,2,7,8}, 4,
            "src/importers/universal_format_importers.cpp (PDF/OOXML ZIP/texto)",
            "universal_interoperability_v3_tests",
            "Visor/editor nativo de Office y anotacion PDF fuera del alcance del motor electrico"),
        row("multimedia", "Imagenes, Video y Audio", "drive_observed", "P2",
            {".jpg", ".jpeg", ".jfif", ".bmp", ".png", ".gif", ".mp4", ".mp3"}, 330,
            {1,7,8}, 3,
            "src/importers/universal_format_importers.cpp (cabeceras PNG/BMP/JPEG/GIF/MP4/MP3)",
            "universal_interoperability_v3_tests",
            "Reproductor multimedia embebido no requerido para simulacion electrica"),
        row("archives_misc", "Contenedores ZIP / JAR / Config / Metadatos", "drive_observed", "P2",
            {".zip", ".jar", ".json", ".properties", ".sh", ".ds_store"}, 11,
            {1,2,7,8}, 4,
            "src/importers/universal_format_importers.cpp (ZIP/JAR manifest + inventario interno)",
            "universal_interoperability_v3_tests",
            "Preservacion estructural completa (incluyendo .goodnotesmeta, .o, ._*, .class)"),

        // --- Ecosistemas EDA/PCB/HDL/FEM adicionales ---
        row("pcb_eda_future", "Gerber / Excellon / VHDL / EAGLE / Qucs / Altium / OrCAD", "ecosystem_recommended", "P2",
            {".PrjPCB", ".SchDoc", ".PcbDoc", ".brd", ".lbr", ".opj", ".gbr", ".drl", ".grc", ".vhd", ".vhdl", ".step", ".stp", ".igs", ".wfm", ".tdms", ".h5", ".msh", ".mph", ".aedt"}, 0,
            {1,2}, 6,
            "src/importers/universal_format_importers.cpp (Gerber/Excellon/VHDL/EAGLE XML/Qucs) + cad_brep_step.cpp (STEP)",
            "universal_interoperability_v3_tests",
            "Inspectores nativos C++23 operativos para Gerber RS-274X, Excellon, VHDL, EAGLE XML, Qucs y STEP; pendientes Altium binario, OrCAD, GNU Radio, WFM/TDMS/HDF5 y mallas FEM")
    };
}

std::string masterInteroperabilityMatrixToJson() {
    using namespace curriculum::detail;
    const auto rows = buildMasterInteroperabilityMatrix();
    std::ostringstream os;
    os << "{\"schema\":\"tec.interoperability-matrix/3.0\","
          "\"assessmentScope\":\"catalog-summary-not-per-file-certification\","
          "\"achievedLevelMeaning\":\"contiguous-declared-gates\","
          "\"rowCount\":" << rows.size() << ",\"rows\":[";
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (i > 0) os << ',';
        const auto& r = rows[i];
        os << "{\"id\":" << q(r.id)
           << ",\"ecosystem\":" << q(r.ecosystem)
           << ",\"category\":" << q(r.category)
           << ",\"priority\":" << q(r.priority)
           << ",\"extensions\":" << array(r.extensions, q)
           << ",\"observedDriveCount\":" << r.observedDriveCount
           << ",\"achievedLevel\":" << r.achievedLevel
           << ",\"highestIndependentLevel\":" << highestIndependentLevel(r.levels)
           << ",\"targetLevel\":" << r.targetLevel
           << ",\"levels\":[";
        for (int k = 0; k < 9; ++k) {
            if (k > 0) os << ',';
            os << boolean(r.levels[static_cast<std::size_t>(k)]);
        }
        os << "],\"implementationModule\":" << q(r.implementationModule)
           << ",\"verificationTest\":" << q(r.verificationTest)
           << ",\"remainingGap\":" << q(r.remainingGap) << "}";
    }
    os << "]}";
    return os.str();
}

CorpusAuditReport auditCorpusReadOnly(const std::filesystem::path& rootDir) {
    CorpusAuditReport rep;
    auto u8r = rootDir.u8string();
    rep.rootPath.assign(reinterpret_cast<const char*>(u8r.data()), u8r.size());

    std::error_code ec;
    if (!std::filesystem::is_directory(rootDir, ec)) {
        rep.error = "Directorio raiz inexistente: " + rep.rootPath;
        return rep;
    }

    for (auto it = std::filesystem::recursive_directory_iterator(
             rootDir, std::filesystem::directory_options::skip_permission_denied, ec);
         it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ++rep.accessErrors; ec.clear(); continue; }
        if (!it->is_regular_file(ec)) continue;
        ++rep.totalFiles;

        const auto p = it->path();
        auto u8fn = p.filename().u8string();
        std::string fn(reinterpret_cast<const char*>(u8fn.data()), u8fn.size());
        std::string ext = toLowerAscii(p.extension().string());
        if (ext.empty() && fn.size() > 1 && fn[0] == '.') {
            ext = toLowerAscii(fn); // ej. ".ds_store"
        }
        rep.byExtension[ext.empty() ? "(sin_ext)" : ext]++;

        std::uint8_t head[128]{};
        std::size_t got = 0;
        {
            std::ifstream ifs(p, std::ios::binary);
            if (!ifs) { ++rep.accessErrors; continue; }
            ifs.read(reinterpret_cast<char*>(head), sizeof(head));
            got = static_cast<std::size_t>(ifs.gcount());
        }
        const auto sn = sniffFileMagic(std::span<const std::uint8_t>(head, got), fn);
        rep.byDetectedFormat[sn.formatId]++;
        if (sn.formatId == "generic_data") ++rep.unclassifiedFiles;
        // Only count operations actually done on this file, not capabilities
        // declared in the format catalog or a result from an unrelated fixture.
        bool archiveDirectoryInspected = false;
        // Contar miembros internos de contenedores clave (.pdsprj, .slx, .f3d, .ggb, .jar, .zip, .7z)
        if (ext == ".pdsprj" || ext == ".slx" || ext == ".f3d" || ext == ".ggb" || ext == ".jar" || ext == ".zip") {
            auto zip = importers::openZipFile(p, 128u << 20, 16384);
            if (zip.ok) {
                archiveDirectoryInspected = true;
                ++rep.containerArchivesInspected;
                for (const auto& ze : zip.entries) {
                    if (ze.name.ends_with("/")) continue;
                    ++rep.embeddedEntriesInspected;
                    std::string eExt = toLowerAscii(std::filesystem::path(ze.name).extension().string());
                    rep.embeddedByExtension[eExt.empty() ? "(sin_ext)" : eExt]++;
                }
            }
        } else if (ext == ".7z") {
            auto a7 = importers::inspect7zArchiveReadOnly(p);
            if (a7.ok) {
                archiveDirectoryInspected = true;
                ++rep.containerArchivesInspected;
                for (const auto& en : a7.entries) {
                    ++rep.embeddedEntriesInspected;
                    std::string eExt = toLowerAscii(std::filesystem::path(en).extension().string());
                    rep.embeddedByExtension[eExt.empty() ? "(sin_ext)" : eExt]++;
                }
            }
        }
        const int levelHere = archiveDirectoryInspected ? 2 :
            (sn.formatId == "generic_data" ? 0 : 1);
        rep.byHighestLevel["L" + std::to_string(levelHere)]++;
    }

    rep.ok = (rep.totalFiles > 0 && rep.accessErrors == 0);
    return rep;
}

std::string corpusAuditToJson(const CorpusAuditReport& rep) {
    using namespace curriculum::detail;
    auto emitMap = [](std::ostringstream& os, const std::map<std::string, int>& m) {
        os << "{";
        bool first = true;
        for (const auto& [k, v] : m) {
            if (!first) os << ',';
            first = false;
            os << q(k) << ":" << v;
        }
        os << "}";
    };
    std::ostringstream os;
    os << "{\"ok\":" << boolean(rep.ok)
       << ",\"error\":" << q(rep.error)
       << ",\"rootPath\":" << q(rep.rootPath)
       << ",\"totalFiles\":" << rep.totalFiles
       << ",\"accessErrors\":" << rep.accessErrors
       << ",\"unclassifiedFiles\":" << rep.unclassifiedFiles
       << ",\"extensionCategoryCount\":" << rep.byExtension.size()
       << ",\"containerArchivesInspected\":" << rep.containerArchivesInspected
       << ",\"embeddedEntriesInspected\":" << rep.embeddedEntriesInspected
       << ",\"byExtension\":";
    emitMap(os, rep.byExtension);
    os << ",\"byDetectedFormat\":";
    emitMap(os, rep.byDetectedFormat);
    os << ",\"levelScope\":\"file-recognition-and-container-directory-only\""
          ",\"byHighestLevel\":";
    emitMap(os, rep.byHighestLevel);
    os << ",\"embeddedByExtension\":";
    emitMap(os, rep.embeddedByExtension);
    os << "}";
    return os.str();
}

} // namespace lab::project
