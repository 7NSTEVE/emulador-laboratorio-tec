#pragma once
// Native C++23 VHDL IEEE 1076/1164 Subset Simulator, FPGA/CPLD Target Fabric & STA
// (Xilinx Artix-7 Nexys 4 DDR, Spartan-7, Zynq, Intel Cyclone/MAX10/Arria, Lattice iCE40/ECP5,
// CPLD XC9500/MAX II/ATF150x) and BOM Concrete Digital ICs (74LS384N Booth Multiplier,
// CD40192B BCD Up/Down Counter, 74LS194A Shift Register, 2181AS 7-Segment Display).
// Pure C++23 STL (zero Qt or external dependencies).

#include "digital/digital_engine.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lab::digital {

struct VhdlSimResult {
    bool ok = false;
    std::string error;
    std::string entityName;
    std::string archName;
    std::vector<std::string> inputPorts;
    std::vector<std::string> outputPorts;
    std::vector<std::map<std::string, Logic>> history;
    std::map<std::string, Logic> finalSignals;
    int cyclesEvaluated = 0;
};

// Simulates a synthesizable VHDL-93/2008 subset (entity/architecture, std_logic 4-state
// concurrent logic expressions, conditional when..else, and clocked rising_edge processes).
VhdlSimResult runVhdlSource(const std::string& source,
                            const std::vector<std::map<std::string, Logic>>& stimulusVectors);
std::string vhdlSimResultToJson(const VhdlSimResult& r);

struct FpgaTargetResult {
    bool ok = false;
    std::string error;
    std::string mode;
    std::string vendor;
    std::string device;
    bool referenceParityVerified = false;
    std::map<std::string, double> metrics;
    std::string summary;
};

// Unified entry point for VHDL, FPGA/CPLD fabric + STA (incl. Digilent Nexys 4 DDR),
// and BOM concrete digital ICs (74ls384n, cd40192b, 74ls194a, 2181as).
// Supported modes:
//   vhdl_eval, nexys4ddr, artix7, spartan7, zynq7020,
//   cyclone_iv, max10, arria10, ice40_hx8k, ecp5_85f,
//   cpld_xc9572xl, cpld_max2, cpld_atf1504,
//   74ls384n, cd40192b, 74ls194a, 2181as
FpgaTargetResult runVhdlFpgaOrBomIc(const std::string& mode,
                                    double p1 = 0.0,
                                    double p2 = 0.0,
                                    const std::string& vhdlOrPinSpec = {});
std::string fpgaTargetResultToJson(const FpgaTargetResult& r);

} // namespace lab::digital
