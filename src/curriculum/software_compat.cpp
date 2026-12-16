#include "curriculum/software_compat.h"

#include <sstream>

namespace lab::curriculum {

namespace {

std::string jsonEsc(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

} // namespace

const std::vector<SoftwareCompatEntry>& softwareCompatMatrix() {
    static const std::vector<SoftwareCompatEntry> kMatrix = {
        {
            "multisim14",
            "NI Multisim 14",
            ".ms14",
            "02 Electrónica Analógica / 03 Sistemas Digitales",
            "native_importer",
            "src/importers/ms14_importer + pkware_blast + labengine/ngspice-47",
            "Descompresor PKWARE DCL y parser XML nativo en C++23 con mapeo a protoboard 3D, análisis AC/Bode, motor digital secuencial y reporte de componentes no mapeados.",
            true
        },
        {
            "proteus8",
            "Proteus 8 ISIS",
            ".pdsprj",
            "03 Sistemas Digitales",
            "metadata_and_twin",
            "src/importers/pdsprj_importer + src/digital/digital_engine",
            "Lectura ZIP nativa de PROJECT.XML, PWRRAILS.DAT y cabecera ROOT.DSN enlazada a circuitos gemelos digitales ejecutables (Contador Gray y FSM mínimos flip-flops).",
            true
        },
        {
            "simulink",
            "MATLAB Simulink",
            ".slx",
            "05 Control",
            "native_importer",
            "src/importers/slx_importer + src/control/control_engine",
            "Descompresor ZIP + parser XML de simulink/systems/system_root.xml con integración RK4 del grafo de bloques, stepinfo y detección de variables de workspace faltantes.",
            true
        },
        {
            "matlab",
            "MATLAB / Octave",
            ".m",
            "02 Analógica / 04 Señales y Comms / 05 Control",
            "native_engine",
            "src/importers/matlab_subset + puente opt-in MathEnv_Stable (sympy)",
            "Intérprete numérico nativo de vectores, tf/feedback/step/stepinfo/rlocus, fft/fftshift/filter y señales didácticas; puente opcional a sympy para scripts syms/solve.",
            true
        },
        {
            "verilog_vcd",
            "Icarus Verilog / GTKWave",
            ".v, .vcd",
            "06 Electivas (Verificación Funcional)",
            "native_engine",
            "src/digital/verilog_runner + src/digital/vcd_parser",
            "Simulador Verilog RTL nativo C++23 + analizador lógico vectorial IEEE 1364 VCD con detección opcional de iverilog/vvp si están instalados en el sistema.",
            true
        },
        {
            "rars_riscv",
            "RARS / Venus RISC-V",
            ".asm",
            "03 Sistemas Digitales (Diseño de Sistemas / Arquitectura)",
            "native_engine",
            "src/mcu/riscv_cpu",
            "Ensamblador y simulador nativo RV32IM paso a paso con banco de 32 registros, memoria .data/.text, ecall y visualización de pipeline de 5 etapas con riesgos RAW/Load-Use.",
            true
        },
        {
            "arduino_ide",
            "Arduino IDE / AVR",
            ".ino, .pde, .hex",
            "03 Sistemas Digitales (Diseño Lógico)",
            "native_engine",
            "src/mcu/arduino_uno",
            "Emulador ATmega328P AVR con carga Intel .hex, I2C (Wire + LiquidCrystal_I2C 0x27), múltiples servos, puente H L298N y acoplamiento eléctrico MNA.",
            true
        },
        {
            "geogebra",
            "GeoGebra Classic 5",
            ".ggb",
            "04 Señales y Comunicaciones (Señales / EM I)",
            "native_importer",
            "src/importers/ggb_importer + src/dsp/em_engine",
            "Extracción ZIP de geogebra.xml y miniatura junto con motor analítico 1D de líneas de transmisión, Carta de Smith, ondas planas y señales.",
            true
        },
        {
            "kicad10",
            "KiCad 10 / SPICE",
            ".kicad_sch, .cir, .stl",
            "01–09 Todas las áreas",
            "native_engine",
            "src/schematics/kicad_exporter + src/ngspice_backend + src/importers/stl_inspector",
            "Esquemático 2D sincronizado, exportación .kicad_sch/.cir/.svg/BOM validada con kicad-cli, simulación ngspice-47 e inspector de mallas STL.",
            true
        },
        {
            "office_docs",
            "Visores de documentos (PDF / DOCX / Office)",
            ".pdf, .docx, .pptx, .xlsx",
            "08 Software / Documentación de cursos",
            "external_viewer",
            "Apertura bajo clic del usuario en visor del sistema operativo",
            "Los documentos de estudio se indexan en solo lectura y se abren en la aplicación predeterminada del sistema cuando el usuario selecciona Abrir documento.",
            false
        }
    };
    return kMatrix;
}

std::string softwareCompatToJson() {
    return "{\"count\":" + std::to_string(softwareCompatMatrix().size()) +
           ",\"software\":" + softwareCompatArrayToJson() + "}";
}

std::string softwareCompatArrayToJson() {
    std::ostringstream os;
    os << "[";
    const auto& m = softwareCompatMatrix();
    for (std::size_t i = 0; i < m.size(); ++i) {
        if (i) os << ",";
        const auto& e = m[i];
        os << "{"
           << "\"id\":\"" << jsonEsc(e.id) << "\","
           << "\"toolName\":\"" << jsonEsc(e.toolName) << "\","
           << "\"fileFormats\":\"" << jsonEsc(e.fileFormats) << "\","
           << "\"driveArea\":\"" << jsonEsc(e.driveArea) << "\","
           << "\"nativeSupport\":\"" << jsonEsc(e.nativeSupport) << "\","
           << "\"emulatorModule\":\"" << jsonEsc(e.emulatorModule) << "\","
           << "\"technicalNotes\":\"" << jsonEsc(e.technicalNotes) << "\","
           << "\"executableInEmulator\":" << (e.executableInEmulator ? "true" : "false")
           << "}";
    }
    os << "]";
    return os.str();
}

} // namespace lab::curriculum
