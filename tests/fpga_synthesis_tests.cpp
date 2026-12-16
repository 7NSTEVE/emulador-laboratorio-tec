#include "digital/verilog_runner.h"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <string>

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++gPass;
    } else {
        ++gFail;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

} // namespace

int main(int argc, char** argv) {
    using namespace lab::digital;
    const bool roundTripOnly = argc == 2 && std::string(argv[1]) == "--ice40-roundtrip-only";
    if (argc != 1 && !roundTripOnly) {
        std::cerr << "Usage: fpga_synthesis_tests [--ice40-roundtrip-only]\n";
        return 2;
    }

    // Shared, self-contained RTL fixture for both test modes.
    const std::string cnt8Rtl = R"(
module cnt8(input clk, input rst, output reg [7:0] q);
  always @(posedge clk) begin
    if (rst) q <= 8'd0;
    else q <= q + 8'd1;
  end
endmodule
)";
    const auto tc = detectFpgaSynthToolchain();
    check(tc.yosysAvailable, "Yosys native executable detected");
    check(tc.nextpnrAvailable, "nextpnr-ice40 native executable detected");
    check(tc.icepackAvailable, "icepack native executable detected");

    const auto isSha256 = [](const std::string& hash) {
        return hash.size() == 64 && std::all_of(hash.begin(), hash.end(), [](char ch) {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        });
    };

    if (roundTripOnly) {
        constexpr auto strict = FpgaBitstreamMode::RequireCanonicalRoundTrip;
        check(tc.iceunpackAvailable, "iceunpack native executable detected");
        const auto noRoute = synthesizeVerilogWithYosys(cnt8Rtl, "cnt8", "up5k", "sg48", false, strict);
        check(!noRoute.ok && !noRoute.yosysOk && !noRoute.bitstreamRoundTripOk &&
              noRoute.bitstreamVerificationStatus == "failed" && !noRoute.bitstreamVerificationError.empty(),
              "Strict mode rejects synthesis-only before running any tool");
        const auto otherTarget = synthesizeVerilogWithYosys(cnt8Rtl, "cnt8", "hx8k", "ct256", true, strict);
        check(!otherTarget.ok && !otherTarget.yosysOk && !otherTarget.bitstreamRoundTripOk &&
              otherTarget.bitstreamVerificationStatus == "failed" && !otherTarget.bitstreamVerificationError.empty(),
              "Strict fixture supports only iCE40 UP5K/SG48");
        const auto verified = synthesizeVerilogWithYosys(cnt8Rtl, "cnt8", "up5k", "sg48", true, strict);
        check(verified.ok && verified.yosysOk && verified.placeRouteOk && verified.bitstreamOk &&
              verified.targetDevice == "ice40_up5k_sg48" && verified.dffCount == 8,
              "Strict cnt8 actually runs the local iCE40 pack flow with the expected design");
        check(verified.bitstreamRoundTripOk && verified.bitstreamVerificationStatus == "verified" &&
              verified.bitstreamVerificationError.empty(),
              "Strict cnt8 completes IceStorm unpack and repack");
        check(verified.bitstreamBytes > 50000 && verified.bitstreamRoundTripBytes == verified.bitstreamBytes &&
              isSha256(verified.bitstreamSha256) && verified.bitstreamRoundTripSha256 == verified.bitstreamSha256,
              "Strict original and repacked bitstreams match byte count and SHA-256");
        if (gFail != 0 && !verified.error.empty()) std::cerr << verified.error << '\n';
        std::cout << fpgaSynthesisToJson(verified) << '\n';
        std::printf("fpga_ice40_roundtrip: %d/%d checks\n", gPass, gPass + gFail);
        return gFail == 0 ? 0 : 1;
    }

    const auto r1 = synthesizeVerilogWithYosys(cnt8Rtl, "cnt8", "up5k", "sg48", true);
    check(r1.ok, "cnt8 synthesis + P&R succeeded");
    check(r1.yosysOk && r1.placeRouteOk && r1.bitstreamOk, "cnt8 Yosys + nextpnr-ice40 + icepack all ok");
    check(r1.dffCount == 8, "cnt8 maps exactly 8 flip-flops (SB_DFF*)");
    check(r1.lut4Count >= 7, "cnt8 maps >= 7 SB_LUT4 cells");
    check(r1.carryCount >= 6, "cnt8 uses iCE40 SB_CARRY chain (>= 6)");
    check(r1.fmaxMhz > 20.0 && r1.fmaxMhz < 1000.0, "cnt8 reports realistic post-route Fmax MHz");
    check(r1.jsonNetlistBytes > 500, "cnt8 produced non-empty JSON netlist");
    check(r1.ascBytes > 500, "cnt8 produced non-empty iCE40 .asc routing");
    check(r1.bitstreamBytes > 50000, "cnt8 produced genuine iCE40 UP5K binary bitstream (>50 KiB)");
    check(isSha256(r1.bitstreamSha256) && !r1.bitstreamRoundTripOk &&
          r1.bitstreamVerificationStatus == "not_requested" && r1.bitstreamRoundTripSha256.empty(),
          "Legacy pack adds a hash without claiming verification it did not request");
    check(r1.gateVerilog.find("SB_LUT4") != std::string::npos, "cnt8 gate-level Verilog contains SB_LUT4");

    // 3. Synthesize + P&R for a 3-bit Gray counter (matching digital logic lab design)
    const std::string grayRtl = R"(
module gray3(input clk, input rst, output [2:0] g);
  reg [2:0] b;
  always @(posedge clk) begin
    if (rst) b <= 3'd0;
    else b <= b + 3'd1;
  end
  assign g = b ^ (b >> 1);
endmodule
)";
    const auto r2 = synthesizeVerilogWithYosys(grayRtl, "", "up5k", "sg48", true);
    check(r2.ok && r2.topModule == "gray3", "gray3 auto-detected top module and synthesized + P&R");
    check(r2.dffCount == 3 && r2.lut4Count >= 3, "gray3 mapped 3 DFFs and >= 3 LUT4s");
    check(r2.bitstreamOk && r2.bitstreamBytes == r1.bitstreamBytes, "gray3 produced full UP5K bitstream");

    // 4. Verify RTL simulation matches expected 3-bit Gray sequence in native Verilog runner
    const std::string grayTb = grayRtl + R"(
module tb;
  reg clk, rst;
  wire [2:0] g;
  gray3 dut(.clk(clk), .rst(rst), .g(g));
  initial begin
    clk = 0; rst = 1;
    #5 clk = 1; #5 clk = 0; rst = 0;
    // 5 rising edges -> binary 5 -> gray = 5 ^ 2 = 7
    #5 clk = 1; #5 clk = 0;
    #5 clk = 1; #5 clk = 0;
    #5 clk = 1; #5 clk = 0;
    #5 clk = 1; #5 clk = 0;
    #5 clk = 1; #5 clk = 0;
    $finish;
  end
endmodule
)";
    const auto sim = runVerilogSource(grayTb);
    check(sim.ok, "gray3 native Verilog simulation succeeded");
    const auto itG = sim.finalSignals.find("g");
    check(itG != sim.finalSignals.end() && itG->second == 7u, "gray3 binary=5 produces Gray code 3'b111 (7)");

    // 4b. Post-synthesis Yosys JSON gate-level simulation parity against RTL (SB_LUT4/SB_CARRY/SB_DFF*)
    {
        std::vector<std::map<std::string, std::uint64_t>> cntCycles;
        cntCycles.push_back({{"rst", 1}});
        for (int i = 0; i < 19; ++i) cntCycles.push_back({{"rst", 0}});
        const auto psCnt = simulateYosysJsonNetlist(r1.jsonNetlist, "cnt8", cntCycles);
        bool cntExact = psCnt.ok && psCnt.cycleOutputs.size() == cntCycles.size() && psCnt.lut4Count >= 7 && psCnt.dffCount == 8;
        for (std::size_t i = 0; cntExact && i < psCnt.cycleOutputs.size(); ++i) {
            if (psCnt.cycleOutputs[i].at("q") != i) cntExact = false;
        }
        check(cntExact, "cnt8 Yosys JSON post-synthesis netlist matches RTL bit-for-bit across 20 cycles (0..19)");

        std::vector<std::map<std::string, std::uint64_t>> grayCycles;
        grayCycles.push_back({{"rst", 1}});
        for (int i = 0; i < 9; ++i) grayCycles.push_back({{"rst", 0}});
        const auto psGray = simulateYosysJsonNetlist(r2.jsonNetlist, "gray3", grayCycles);
        const std::uint64_t expGray[10] = {0, 1, 3, 2, 6, 7, 5, 4, 0, 1};
        bool grayExact = psGray.ok && psGray.cycleOutputs.size() == 10 && psGray.dffCount == 3;
        for (std::size_t i = 0; grayExact && i < 10; ++i) {
            if (psGray.cycleOutputs[i].at("g") != expGray[i]) grayExact = false;
        }
        check(grayExact, "gray3 Yosys JSON post-synthesis netlist matches RTL Gray sequence bit-for-bit across 10 cycles (incl. wraparound)");
    }

    // 5. Negative tests: invalid syntax & empty source must fail cleanly
    const auto bad1 = synthesizeVerilogWithYosys("", "cnt8");
    check(!bad1.ok && !bad1.error.empty(), "Empty Verilog rejected cleanly");
    const auto bad2 = synthesizeVerilogWithYosys("module broken(input a; assign ;;; endmodule", "broken");
    check(!bad2.ok && !bad2.yosysOk, "Malformed Verilog fails Yosys synthesis cleanly");

    std::printf("PASS fpga_synthesis_tests: %d/%d checks (cnt8: LUT4=%d DFF=%d CARRY=%d Fmax=%.2fMHz bit=%zuB; gray3: LUT4=%d DFF=%d Fmax=%.2fMHz)\n",
                gPass, gPass + gFail,
                r1.lut4Count, r1.dffCount, r1.carryCount, r1.fmaxMhz, r1.bitstreamBytes,
                r2.lut4Count, r2.dffCount, r2.fmaxMhz);
    return gFail == 0 ? 0 : 1;
}
