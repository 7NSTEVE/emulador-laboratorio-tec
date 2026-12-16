#include "digital/fpga_toolchain.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

namespace {
int g_pass = 0;
int g_fail = 0;
void check(bool cond, const std::string& label, const std::string& detail = {}) {
    if (cond) {
        ++g_pass;
        std::cout << "[PASS] " << label << (detail.empty() ? "" : " | " + detail) << "\n";
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << label << (detail.empty() ? "" : " | " + detail) << "\n";
    }
}
} // namespace

int main() {
    using namespace lab::digital;

    const auto tc = detectOssCadToolchain();
    check(tc.yosys && tc.nextpnrIce40 && tc.icepack && tc.iceunpack,
          "OSS CAD Suite detected with yosys + nextpnr-ice40 + icepack/iceunpack",
          "binDir=" + tc.binDir);
    const auto isSha256 = [](const std::string& hash) {
        return hash.size() == 64 && std::all_of(hash.begin(), hash.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        });
    };

    const auto diagnose = [](const FpgaBuildResult& r) {
        if (!r.error.empty()) std::cerr << "[diagnostic " << r.family << "] " << r.error << "\n";
        for (const auto& warning : r.warnings) std::cerr << "[diagnostic] " << warning << "\n";
    };

    const std::string counterV = R"V(
module cnt8_fpga(
    input clk,
    input rst,
    input en,
    output reg [7:0] q
);
    always @(posedge clk) begin
        if (rst) q <= 8'd0;
        else if (en) q <= q + 8'd1;
    end
endmodule
)V";

    // 1. iCE40 UP5K native synth/P&R and strict local binary round-trip; no board or STA claim.
    {
        FpgaBuildRequest req;
        req.verilogSource = counterV;
        req.topModule = "cnt8_fpga";
        req.family = "ice40";
        req.device = "up5k";
        req.package = "sg48";
        req.verifyBitstreamRoundTrip = true;
        const auto res = runFpgaToolchainFlow(req);
        diagnose(res);
        const auto js = fpgaBuildResultToJson(res);
        check(res.ok && res.yosysOk && res.jsonNetlistBytes > 0 && res.pnrOk && res.bitstreamOk && res.bitstreamVerified,
              "iCE40 UP5K synth, P&R and strict binary round-trip succeed",
              "LUT4=" + std::to_string(res.lutCount) + " DFF=" + std::to_string(res.dffCount) +
              " Fmax=" + std::to_string(res.fmaxMhz) + "MHz critNs=" + std::to_string(res.criticalPathNs) +
              " bin=" + std::to_string(res.bitstreamBytes) + "B sha=" + res.bitstreamSha256.substr(0, 12));
        check(res.lutCount >= 4 && res.dffCount == 8 && res.bitstreamBytes > 10000 &&
              isSha256(res.bitstreamSha256) && res.bitstreamSha256 == res.unpackedVerifySha256 &&
              js.find("\"family\":\"ice40\"") != std::string::npos,
              "iCE40 expected counter resources and equal SHA-256 for original/repacked binaries");
        check(std::isfinite(res.fmaxMhz) && res.fmaxMhz > 0.0,
              "iCE40 nextpnr reports finite positive routed Fmax (tool estimate)");
    }

    // 2. ECP5 25K pack-only: no recovered text claimed as binary verification.
    if (tc.nextpnrEcp5 && tc.ecppack) {
        FpgaBuildRequest req;
        req.verilogSource = counterV;
        req.topModule = "cnt8_fpga";
        req.family = "ecp5";
        req.device = "25k";
        req.package = "CABGA381";
        req.verifyBitstreamRoundTrip = false;
        const auto res = runFpgaToolchainFlow(req);
        diagnose(res);
        check(res.ok && res.yosysOk && res.jsonNetlistBytes > 0 && res.pnrOk && res.bitstreamOk && !res.bitstreamVerified &&
              res.unpackedVerifySha256.empty() && isSha256(res.bitstreamSha256) &&
              res.bitstreamBytes > 10000 && res.dffCount == 8,
              "ECP5 25K synth, P&R and pack-only succeed without claiming inverse verification",
              "LUT=" + std::to_string(res.lutCount) + " DFF=" + std::to_string(res.dffCount) +
              " Fmax=" + std::to_string(res.fmaxMhz) + "MHz bit=" + std::to_string(res.bitstreamBytes) + "B");
        if (tc.ecpunpack) {
            req.verifyBitstreamRoundTrip = true;
            const auto resRt = runFpgaToolchainFlow(req);
            diagnose(resRt);
            check(resRt.ok && resRt.bitstreamOk && resRt.bitstreamVerified &&
                  isSha256(resRt.bitstreamSha256) && resRt.bitstreamSha256 == resRt.unpackedVerifySha256,
                  "ECP5 25K binary round-trip (design.bit -> ecpunpack -> ecppack -> repacked.bit) SHA-256 identical",
                  "sha=" + resRt.bitstreamSha256.substr(0, 12));
        }
    } else {
        std::cout << "[SKIP] ECP5 packing tools not available\n";
    }

    // 3. Artix-7 Xilinx honest synthesis without fabricating proprietary .bit
    {
        FpgaBuildRequest req;
        req.verilogSource = counterV;
        req.topModule = "cnt8_fpga";
        req.family = "xilinx";
        req.device = "xc7a100t";
        req.package = "csg324";
        const auto res = runFpgaToolchainFlow(req);
        diagnose(res);
        check(res.ok && res.yosysOk && res.jsonNetlistBytes > 0 && !res.bitstreamOk && res.bitstreamProprietaryBlocked && res.dffCount == 8,
              "Xilinx Artix-7 synthesizes real netlist and honestly flags proprietary .bit limit",
              "LUT=" + std::to_string(res.lutCount) + " DFF=" + std::to_string(res.dffCount));
    }

    // 4. Negative tests: invalid syntax & invalid family
    {
        FpgaBuildRequest bad;
        bad.verilogSource = "module broken(input a; assign ; endmodule";
        bad.topModule = "broken";
        bad.family = "ice40";
        const auto rBad = runFpgaToolchainFlow(bad);
        check(!rBad.ok && !rBad.error.empty(), "Invalid Verilog syntax cleanly rejected by Yosys");

        FpgaBuildRequest badFam;
        badFam.verilogSource = counterV;
        badFam.family = "unknown_fpga_xyz";
        const auto rFam = runFpgaToolchainFlow(badFam);
        check(!rFam.ok && !rFam.error.empty(), "Unknown FPGA family cleanly rejected");
    }

    std::cout << "FPGA_SYNTH_PNR_TESTS: pass=" << g_pass << " fail=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
