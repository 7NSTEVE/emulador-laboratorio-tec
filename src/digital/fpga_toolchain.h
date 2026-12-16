#pragma once
// fpga_toolchain — Flujo completo FPGA nativo Windows x64 sobre OSS CAD Suite:
// Yosys (synth_ice40 / synth_ecp5 / synth_xilinx), Place-and-Route (nextpnr-ice40 /
// nextpnr-ecp5 / nextpnr-himbaechel), STA real (icetime en ns), y generacion +
// verificacion inversa de bitstreams reales (icepack/iceunpack, ecppack/ecpunpack).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lab::digital {

struct FpgaOssToolchainInfo {
    bool yosys = false;
    bool nextpnrIce40 = false;
    bool nextpnrEcp5 = false;
    bool nextpnrHimbaechel = false;
    bool icetime = false;
    bool icepack = false;
    bool iceunpack = false;
    bool ecppack = false;
    bool ecpunpack = false;
    std::string binDir;
    std::string yosysPath;
    std::string nextpnrIce40Path;
    std::string nextpnrEcp5Path;
    std::string nextpnrHimbaechelPath;
    std::string icetimePath;
    std::string icepackPath;
    std::string iceunpackPath;
    std::string ecppackPath;
    std::string ecpunpackPath;
};

struct FpgaBuildRequest {
    std::string verilogSource;
    std::string topModule;
    std::string family = "ice40";   // "ice40" | "ecp5" | "xilinx"
    std::string device = "up5k";    // e.g. "up5k", "hx1k", "25k" (ECP5), "xc7a100t" (Artix-7)
    std::string package = "sg48";   // e.g. "sg48", "tq144", "CABGA381", "csg324"
    std::string constraintsText;    // optional .pcf (iCE40), .lpf (ECP5) or .xdc (Xilinx)
    bool runPlaceAndRoute = true;
    bool verifyBitstreamRoundTrip = true;
    int timeoutMs = 45000;
};

struct FpgaBuildResult {
    bool ok = false;
    std::string error;
    std::string family;
    std::string device;
    std::string package;
    std::string topModule;
    bool yosysOk = false;
    bool pnrOk = false;
    bool staOk = false;
    bool bitstreamOk = false;
    bool bitstreamVerified = false;
    bool bitstreamProprietaryBlocked = false;
    std::string bitstreamNote;
    int lutCount = 0;
    int dffCount = 0;
    int bramCount = 0;
    int dspCount = 0;
    int carryCount = 0;
    int ioCount = 0;
    int latchWarnings = 0;
    double fmaxMhz = 0.0;
    double criticalPathNs = 0.0;
    double utilizationPct = 0.0;
    std::size_t jsonNetlistBytes = 0;
    std::size_t bitstreamBytes = 0;
    std::string bitstreamSha256;
    std::string unpackedVerifySha256;
    std::string jsonNetlist;
    std::string staSummary;
    std::vector<std::string> warnings;
};

FpgaOssToolchainInfo detectOssCadToolchain();
FpgaBuildResult runFpgaToolchainFlow(const FpgaBuildRequest& req);
std::string fpgaBuildResultToJson(const FpgaBuildResult& r);

} // namespace lab::digital
