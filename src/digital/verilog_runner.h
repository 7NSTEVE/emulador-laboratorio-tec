#pragma once
// verilog_runner — simulador Verilog RTL nativo en C++23 STL puro (subconjunto IEEE 1364
// didáctico y sintetizable) con generación VCD en memoria y detección opt-in de iverilog/vvp.
#include "digital/vcd_parser.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace lab::digital {

struct ExternalVerilogToolchain {
    bool available = false;
    std::string iverilogPath;
    std::string vvpPath;
};

struct FpgaSynthToolchain {
    bool yosysAvailable = false;
    bool nextpnrAvailable = false;
    bool icepackAvailable = false;
    bool iceunpackAvailable = false;
    std::string yosysPath;
    std::string nextpnrPath;
    std::string icepackPath;
    std::string iceunpackPath;
    std::string binDir;
    std::string libDir;
};

enum class FpgaBitstreamMode { PackIfAvailable, RequireCanonicalRoundTrip };

struct FpgaSynthesisResult {
    bool ok = false;
    std::string error;
    std::string topModule;
    std::string targetDevice = "ice40_up5k_sg48";
    bool yosysOk = false;
    bool placeRouteOk = false;
    bool bitstreamOk = false;
    int lut4Count = 0;
    int dffCount = 0;
    int carryCount = 0;
    int ioCount = 0;
    int totalCells = 0;
    double fmaxMhz = 0.0;
    std::size_t jsonNetlistBytes = 0;
    std::size_t ascBytes = 0;
    std::size_t bitstreamBytes = 0;
    std::string bitstreamSha256;
    bool bitstreamRoundTripOk = false;
    std::size_t bitstreamRoundTripBytes = 0;
    std::string bitstreamRoundTripSha256;
    std::string bitstreamVerificationStatus = "not_requested";
    std::string bitstreamVerificationError;
    std::string jsonNetlist;
    std::string gateVerilog;
    std::string yosysLog;
    std::string nextpnrLog;
};

struct PostSynthSimResult {
    bool ok = false;
    std::string error;
    int cellsEvaluated = 0;
    int lut4Count = 0;
    int dffCount = 0;
    int carryCount = 0;
    std::vector<std::map<std::string, std::uint64_t>> cycleOutputs;
};

// Simula ciclo a ciclo la netlist JSON post-síntesis emitida por Yosys (SB_LUT4/SB_CARRY/SB_DFF* y primitivas $_*).
PostSynthSimResult simulateYosysJsonNetlist(
    const std::string& yosysJson,
    const std::string& topModule,
    const std::vector<std::map<std::string, std::uint64_t>>& inputCycles,
    const std::string& clockPort = "clk");

// Detecta Yosys / nextpnr-ice40 / icepack / iceunpack en la misma OSS CAD Suite.
FpgaSynthToolchain detectFpgaSynthToolchain();

// Sintetiza Verilog RTL con Yosys (synth_ice40), ejecuta place-and-route con nextpnr-ice40
// y genera bitstream binario iCE40 con icepack cuando la toolchain nativa está disponible.
// El modo estricto exige P&R para UP5K/SG48 y reempaquetado idéntico; no
// verifica pines de placa ni exporta los archivos temporales.
FpgaSynthesisResult synthesizeVerilogWithYosys(
    const std::string& verilogSource, const std::string& topModule = {},
    const std::string& device = "up5k", const std::string& package = "sg48",
    bool runPlaceAndRoute = true, FpgaBitstreamMode bitstreamMode = FpgaBitstreamMode::PackIfAvailable);

std::string fpgaSynthesisToJson(const FpgaSynthesisResult& r);

struct VerilogSimResult {
    bool ok = false;
    std::string error;
    std::string backend = "native_cpp23";
    std::string topModule;
    std::string timescale = "1ns";
    std::uint64_t endTime = 0;
    bool finished = false;
    std::string consoleLog;
    std::string vcdText;
    VcdTrace trace;
    std::map<std::string, std::uint64_t> finalSignals;
    std::map<std::string, unsigned> signalWidths;
    std::vector<std::string> warnings;
};

// Solo detecta iverilog / vvp; no lanza procesos. En Windows, la simulación recurre
// a ellos ante un fallo de análisis nativo solo si LAB_VERILOG_ICARUS=1.
ExternalVerilogToolchain detectIcarusVerilog();

// Simula código fuente Verilog en memoria (con mapa opcional de archivos `include`).
VerilogSimResult runVerilogSource(const std::string& source,
                                  const std::filesystem::path& baseDir = {},
                                  const std::map<std::string, std::string>& includeMap = {},
                                  std::uint64_t maxSimTime = 50000);

// Simula un archivo .v desde disco resolviendo `include relativo a su carpeta (solo lectura).
VerilogSimResult runVerilogFile(const std::filesystem::path& path,
                                std::uint64_t maxSimTime = 50000);

std::string verilogResultToJson(const VerilogSimResult& r);

} // namespace lab::digital
