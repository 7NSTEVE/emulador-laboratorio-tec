#include "curriculum/tec_resource_index.h"
#include "digital/digital_engine.h"
#include "digital/vcd_parser.h"
#include "digital/verilog_runner.h"
#include "mcu/arduino_uno.h"
#include "mcu/arm_cortex_m.h"
#include "mcu/riscv_cpu.h"
#include "physics/multidomain_engines.h"
#include <algorithm>
#include <bit>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

std::string readText(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return {};
    std::ostringstream os;
    os << ifs.rdbuf();
    return os.str();
}

void checkVcdAliases() {
    using namespace lab::digital;
    auto trace = parseVcd(R"(
$timescale 10 ps $end
$scope module top $end
$var reg 4 n0 data [3:0] $end
$var real 1 ! v $end
$scope module child $end
$var wire 4 n0 input_data [3:0] $end
$var realtime 1 ! voltage $end
$upscope $end
$upscope $end
$enddefinitions $end
#0 $dumpvars bX n0 r1.25 ! $end
#2 b1 n0 bZ n0 r-0.75 !
#5 b10XZ n0
)");
    // A new local signal must not steal n0 from the imported bus even if inserted first.
    trace.channels.insert(trace.channels.begin(), VcdSignal{"top.local", 1, {{0, "0"}, {2, "1"}}});
    const auto rt = parseVcd(trace.serialize());
    const auto &a = rt.find("top.data"), &b = rt.find("top.child.input_data");
    check(rt.timescale == "10ps" && rt.endTime == 5 && rt.channels.size() == 5 &&
          a.id == "n0" && b.id == a.id && rt.find("top.local").id != a.id &&
          rt.find("top.local").at(2) == "1" && a.range == "[3:0]" && b.range == a.range,
          "VCD retains imported IDs/aliases and allocates noncolliding IDs for local signals");
    check(a.changes.size() == 4 && b.changes.size() == 4 && a.at(0) == "xxxx" &&
          b.changes[1].value == "0001" && a.at(2) == "zzzz" && b.at(5) == "10xz",
          "VCD aliases emit a single ordered series including two transitions in one timestamp");
    check(rt.find("top.v").id == "!" && rt.find("top.child.voltage").id == "!" &&
          rt.find("top.child.voltage").at(2) == "-0.75", "Real VCD aliases survive re-export");
    check(!a.lastUnsigned() && !rt.find("top.v").lastUnsigned() &&
          !VcdSignal{"missing", 1}.lastUnsigned() &&
          !VcdSignal{"tooWide", 65, {{0, std::string(65, '1')}}}.lastUnsigned() &&
          VcdSignal{"zero", 1, {{0, "0"}}}.lastUnsigned() == 0 &&
          VcdSignal{"max", 64, {{0, std::string(64, '1')}}}.lastUnsigned() == UINT64_MAX,
          "VCD integer conversion retains zero/uint64 max, rejects unknown, real, absent and wide signals");
    auto rejects = [](auto operation) {
        try { operation(); }
        catch (const std::runtime_error &) { return true; }
        return false;
    };
    trace.channels[3].changes.back().value = "0000";
    check(rejects([&] { trace.serialize(); }), "VCD cannot silently overwrite divergent alias data");
    check(rejects([] { parseVcd("$var wire 1 # a $end $var real 1 # b $end $enddefinitions $end"); }),
          "VCD rejects mixed binary/real identifier before the first value change");
}

// The rows and columns are 0, 1, X and Z respectively. The expected results
// below do not use the implementation's mux/reduce helpers.
void checkDigitalMatrices() {
    using namespace lab::digital;
    constexpr auto lo = Logic::Zero, hi = Logic::One, x = Logic::X, z = Logic::Z;
    constexpr Logic levels[] = {lo, hi, x, z};
    using lab::physics::analyzeDigitalTiming;
    const auto ls = analyzeDigitalTiming("74LS", 10.0, 5.0, {lo, hi}, true);
    check(ls.ok && ls.setupViolation && !ls.holdViolation && ls.flipFlopQ == x &&
          ls.busContention && ls.resolvedBus == x && ls.staticHazardGlitch && ls.glitchWidthNs == 9,
          "74LS static-1 transport pulse, contention and setup-only violation");
    const auto hc = analyzeDigitalTiming("74HC", 12.0, 3.0, {lo, z}, false);
    check(hc.ok && !hc.setupViolation && !hc.holdViolation && hc.flipFlopQ == hi &&
          !hc.busContention && hc.resolvedBus == lo && !hc.staticHazardGlitch && hc.glitchWidthNs == 0,
          "74HC exact boundaries pass, high impedance ignored, hazard stimulus disabled");
    const auto cd = analyzeDigitalTiming("CD4000", 40.0, 9.9, {x, z}, true);
    check(cd.ok && !cd.setupViolation && cd.holdViolation && cd.flipFlopQ == x &&
          !cd.busContention && cd.resolvedBus == x && cd.staticHazardGlitch && cd.glitchWidthNs == 60,
          "CD4000 static-1 pulse, unknown without contention and hold-only violation");
    check(analyzeDigitalTiming("74HC", 12, 3, {}, true).resolvedBus == z &&
          !analyzeDigitalTiming("unsupported", 10, 5, {}, true).ok &&
          !analyzeDigitalTiming("74LS", std::numeric_limits<double>::quiet_NaN(), 5, {}, true).ok,
          "Floating bus and invalid logic timing inputs");
    constexpr char chars[] = "01XZ";
    auto binaryTable = [&](Gate kind, const char* label, const char* table) {
        for (unsigned a = 0; a < 4; ++a) {
            for (unsigned b = 0; b < 4; ++b) {
                const auto actual = gate(kind, {levels[a], levels[b]});
                check(chars[static_cast<unsigned>(actual)] == table[a * 4 + b],
                      std::string(label) + " " + chars[a] + chars[b]);
            }
        }
    };
    binaryTable(Gate::And, "AND", "0000" "01XX" "0XXX" "0XXX");
    binaryTable(Gate::Nand, "NAND", "1111" "10XX" "1XXX" "1XXX");
    binaryTable(Gate::Or, "OR", "01XX" "1111" "X1XX" "X1XX");
    binaryTable(Gate::Nor, "NOR", "10XX" "0000" "X0XX" "X0XX");
    binaryTable(Gate::Xor, "XOR", "01XX" "10XX" "XXXX" "XXXX");
    binaryTable(Gate::Xnor, "XNOR", "10XX" "01XX" "XXXX" "XXXX");
    binaryTable(Gate::TriState, "tristate", "Z0XX" "Z1XX" "ZXXX" "ZZZZ");
    binaryTable(Gate::Resolve, "resolver", "0XX0" "X1X1" "XXXX" "01XZ");
    for (unsigned i = 0; i < 4; ++i) {
        check(chars[static_cast<unsigned>(gate(Gate::Not, {levels[i]}))] == "10XX"[i],
              std::string("NOT ") + chars[i]);
        check(chars[static_cast<unsigned>(gate(Gate::Buffer, {levels[i]}))] == "01XX"[i],
              std::string("buffer ") + chars[i]);
        for (Logic a : levels) for (Logic b : levels) {
            const auto expected = i == 0 ? a : i == 1 ? b : a == b ? a : x;
            check(gate(Gate::Mux, {a, b, levels[i]}) == expected,
                  std::string("mux ") + chars[static_cast<unsigned>(a)] +
                  chars[static_cast<unsigned>(b)] + " sel=" + chars[i]);
        }
    }
    auto word = [](unsigned value, unsigned width) {
        Bits v;
        for (unsigned bit = 0; bit < width; ++bit)
            v.push_back(logic((value & (1u << bit)) != 0));
        return v;
    };
    for (unsigned a = 0; a < 16; ++a) {
        const auto addr = word(a, 4);
        const auto oneHot = word(1u << a, 16);
        check(decode(addr) == oneHot && demux(hi, addr) == oneHot && demux(lo, addr) == Bits(16, lo),
              "1:16 decode/demux select " + std::to_string(a));
        for (unsigned b = 0; b < 16; ++b) for (unsigned cin = 0; cin < 2; ++cin) {
            check(ls283(addr, word(b, 4), logic(cin != 0)) == word(a + b + cin, 5),
                  "4-bit adder vector " + std::to_string(a * 32 + b * 2 + cin));
        }
    }
    check(demux(hi, {x, lo}) == Bits{x, x, lo, lo}, "Unknown select only affects reachable outputs");
    check(rom({5, 3, 0}, {z, lo}, 3) == Bits(3, x) && rom({5, 3, 0}, {hi, hi}, 3) == Bits(3, x),
          "ROM does not alias unknown or unmapped addresses");
    for (unsigned q = 0; q < 2; ++q) {
        for (unsigned d = 0; d < 4; ++d) {
            Sequential ff{Sequence::D};
            ff.state = word(q, 1);
            check(ff.sample(lo, lo, {levels[d]}) == word(q, 1) &&
                  ff.sample(hi, lo, {levels[d]}) == Bits{d < 2 ? levels[d] : x} &&
                  ff.sample(hi, hi) == Bits{lo}, "D capture, hold, asynchronous clear");
        }
        for (unsigned jk = 0; jk < 4; ++jk) {
            Sequential ff{Sequence::JK};
            ff.state = word(q, 1);
            const auto expected = q == 0 ? jk & 1u : 1u - (jk >> 1);
            check(ff.sample(hi, lo, word(jk, 2)) == word(expected, 1),
                  "JK vector " + std::to_string(q * 4 + jk));
        }
    }
    Sequential shift{Sequence::Shift, 4};
    check(shift.sample(hi, lo, {lo, lo, hi, hi, lo}, hi) == word(6, 4) &&
          shift.sample(lo, lo, {hi}) == word(6, 4) && shift.sample(hi, lo, {hi}) == word(13, 4),
          "Shift parallel load, hold and serial input");
    Sequential counter{Sequence::Binary, 3};
    counter.sample(lo, hi);
    check(counter.sample(x, lo) == Bits{x, lo, lo}, "Ambiguous rise: 000 or 001");
    counter.sample(lo, lo);
    check(counter.sample(hi, lo) == Bits{x, x, lo}, "Next rise: 001 or 010, unknown carry cannot freeze count");
    counter.sample(lo, hi);
    for (unsigned i = 1; i <= 8; ++i) {
        check(counter.sample(hi, lo) == word(i, 3), "Counter wrap " + std::to_string(i));
        counter.sample(lo, lo);
    }
    auto fsm = DigitalCircuit::minimumFsm();
    fsm.drive("reset", hi, 0);
    fsm.drive("clk", lo, 0);
    fsm.drive("reset", lo, 1);
    for (unsigned i = 0; i < 5; ++i) {
        const auto t = 2u + 3u * i;
        fsm.drive("in", logic(i % 2 == 0), t);
        fsm.drive("clk", hi, t + 1);
        fsm.drive("clk", lo, t + 2);
        fsm.run(t + 2);
        check(fsm.read("detected") == logic(i == 2 || i == 4), "Moore 10101 overlapping " + std::to_string(i));
    }
    // Actual transport simulation: the direct branch falls before the inverted one rises.
    DigitalCircuit hazard;
    hazard.addGate("n", Gate::Not, {"a"}, 3);
    hazard.addGate("y", Gate::Or, {"a", "n"});
    hazard.drive("a", hi, 0);
    hazard.drive("a", lo, 10);
    hazard.run(9);
    check(hazard.read("y") == hi, "Stable output before the hazard");
    hazard.run(10);
    check(hazard.read("y") == lo, "Static hazard starts on the direct path");
    hazard.run(12);
    check(hazard.read("y") == lo, "Delayed path has not switched yet");
    hazard.run(13);
    check(hazard.read("y") == hi, "Hazard lasts exactly three ticks");
}

void checkRiscvLabelsAndBreakpoints() {
    using lab::mcu::RiscvCpu;
    RiscvCpu cpu;
    std::string error;
    check(!cpu.assemble(".text\nloop: nop\nloop: ebreak\n", error) &&
          error == "Linea 3: etiqueta duplicada 'loop' (definida en linea 2)" &&
          cpu.program().empty() && cpu.symbols().empty(),
          "RV32 rejects repeated text label and locates both definitions");
    check(!cpu.assemble(".data\nsame: .word 7\n.text\nsame: ebreak\n", error) &&
          error == "Linea 4: etiqueta duplicada 'same' (definida en linea 2)" &&
          cpu.program().empty() && cpu.symbols().empty(),
          "RV32 rejects the same symbol across sections");
    check(!cpu.assemble(".text\nsame: same: ebreak\n", error) &&
          error == "Linea 2: etiqueta duplicada 'same' (definida en linea 2)",
          "RV32 rejects the same symbol twice on one line");

    const bool assembled = cpu.assemble(".text\nmain: alias: li a0, 7\nend: ebreak\n", error);
    check(assembled && error.empty() && cpu.symbols().contains("main") && cpu.symbols().contains("alias") &&
          cpu.symbols().at("main") == cpu.symbols().at("alias"),
          "RV32 accepts distinct aliases at the same PC and clears stale diagnostics");
    if (!assembled || !cpu.symbols().contains("end")) return;
    const auto entry = cpu.pc(), end = cpu.symbols().at("end");
    cpu.addBreakpoint(entry);
    cpu.addBreakpoint(end);
    const auto first = cpu.run(10);
    check(first.ok && first.hitBreakpoint && !first.halted && first.instructionsExecuted == 0 &&
          first.cycles == 0 && cpu.pc() == entry && cpu.regByName("a0") == 0,
          "RV32 breakpoint at initial PC precedes instruction and cycle effects");
    check(cpu.run(0).instructionsExecuted == 0 && cpu.pc() == entry, "RV32 zero budget cannot consume a resume");
    const auto next = cpu.run(10);
    check(next.hitBreakpoint && next.instructionsExecuted == 1 && cpu.pc() == end && cpu.regByName("a0") == 7,
          "RV32 continues through the paused entry once and stops at the following breakpoint");
    const auto done = cpu.run(10);
    check(done.halted && !done.hitBreakpoint && done.instructionsExecuted == 2,
          "RV32 continues from the following breakpoint without a repeated stop");
    cpu.reset();
    const auto reset = cpu.run(1);
    check(reset.hitBreakpoint && reset.instructionsExecuted == 0 && cpu.pc() == entry,
          "RV32 reset rearms an initial breakpoint");
    cpu.removeBreakpoint(entry);
    cpu.addBreakpoint(entry);
    check(cpu.run(1).hitBreakpoint && cpu.pc() == entry, "RV32 remove/re-add discards a pending resume");
    cpu.clearBreakpoints();
    cpu.addBreakpoint(entry);
    check(cpu.run(1).hitBreakpoint && cpu.pc() == entry, "RV32 clear/re-add discards a pending resume");
    check(cpu.step() && cpu.pc() == end && cpu.regByName("a0") == 7,
          "RV32 explicit step can execute the paused instruction");

    // A loop must rearm the same address, not treat it as permanently bypassed.
    cpu.clearBreakpoints();
    const bool loop = cpu.assemble(".text\nagain: addi a0,a0,1\nj again\n", error);
    check(loop, "RV32 assemble synthetic breakpoint loop");
    if (!loop) return;
    const auto loopPc = cpu.pc();
    cpu.addBreakpoint(loopPc);
    const auto stopA = cpu.run(10);
    const auto stopB = cpu.run(10);
    check(stopA.hitBreakpoint && stopA.instructionsExecuted == 0 && stopB.hitBreakpoint &&
          stopB.instructionsExecuted == 2 && cpu.pc() == loopPc && cpu.regByName("a0") == 1,
          "RV32 re-arms after the next loop returns to the same breakpoint");

    cpu.clearBreakpoints();
    check(cpu.assemble(".text\nli a0,7\nnext: addi a0,a0,1\nebreak\n", error), "RV32 assemble sliced test");
    const auto slice = cpu.run(1);
    cpu.addBreakpoint(cpu.pc());
    const auto stop = cpu.run(1);
    check(!slice.hitBreakpoint && slice.instructionsExecuted == 1 && stop.hitBreakpoint &&
          stop.instructionsExecuted == 1 && cpu.regByName("a0") == 7,
          "RV32 honors a breakpoint at the first PC of a new run slice");
}

void checkRiscvEcallAbi() {
    using lab::mcu::RiscvCpu;
    using lab::mcu::RiscvEcallAbi;
    RiscvCpu cpu;
    std::string error;
    const std::string both = R"(
.text
li a7,1
li a0,11
li a1,65
ecall
li a7,10
li a0,10
ecall
)";
    check(cpu.ecallAbi() == RiscvEcallAbi::Rars &&
          cpu.assemble(both, error) && cpu.run(20).consoleOut == "11" &&
          cpu.toJson().find(R"("ecall_abi":"rars")") != std::string::npos,
          "Default RARS ecall selects a7 and prints its a0 argument");
    cpu.setEcallAbi(RiscvEcallAbi::Venus);
    check(cpu.assemble(both, error) && cpu.run(20).consoleOut == "A" &&
          cpu.toJson().find(R"("ecall_abi":"venus")") != std::string::npos,
          "Explicit Venus interprets the same instructions as a0 service/a1 character");
    cpu.reset();
    check(cpu.ecallAbi() == RiscvEcallAbi::Venus && cpu.run(20).consoleOut == "A",
          "Reset preserves the chosen ecall ABI");
    check(cpu.assemble(".text\nli a0,1\nli a1,121\necall\n", error) &&
          cpu.run(5).consoleOut == "121", "Historical Venus fixture prints 121");

    const bool loaded = cpu.assemble(R"(
.data
msg: .asciiz "TEC"
.text
li a0,4
la a1,msg
ecall
li a0,17
li a1,-23
ecall
li a2,99
)", error);
    const auto venus = loaded ? cpu.run(20) : lab::mcu::RiscvRunResult{};
    check(venus.ok && venus.halted && venus.consoleOut == "TEC" && venus.exitCode == -23 &&
          cpu.regByName("a2") == 0 && cpu.toJson().find(R"("exit_code":-23)") != std::string::npos,
          "Venus string reads simulated memory; exit2 returns a1 without executing the next instruction");

    // CS61C Venus defines ecall 9 (sbrk), 34 (hex), 35 (bin), 36 (uint); verify truly unsupported services reject cleanly.
    for (const int service : {30, 93, 99, -1}) {
        const bool ok = cpu.assemble(".text\nli a7,1\nli a0," + std::to_string(service) +
                                     "\nli a1,5\necall\n", error);
        const auto r = ok ? cpu.run(20) : lab::mcu::RiscvRunResult{};
        check(r.faulted && !r.ok && r.consoleOut.empty() && r.instructionsExecuted == 3 &&
              r.error.starts_with("ECALL Venus " + std::to_string(service) + ":"),
              "Venus rejects unsupported service " + std::to_string(service) + " without using a7");
    }
    check(cpu.assemble(".text\nli a0,11\nli a1,128\necall\n", error) &&
          cpu.run(8).error == "ECALL Venus 11: caracter fuera de ASCII" && cpu.consoleOutput().empty(),
          "Venus does not mask a non-ASCII character into an ASCII character");
    check(cpu.assemble(".text\nli a0,4\nli a1,0\necall\n", error) &&
          cpu.run(8).error == "ECALL Venus 4: cadena fuera de memoria" && cpu.consoleOutput().empty(),
          "Venus string does not read outside mapped simulated memory");
    const auto stringProgram = [](std::size_t size) {
        return ".data\nmsg: .ascii \"" + std::string(size, 'A') +
               "\"\n.text\nli a0,4\nla a1,msg\necall\n";
    };
    check(cpu.assemble(stringProgram(1023), error) && cpu.run(8).consoleOut == std::string(1023, 'A'),
          "Venus accepts a NUL at the last supported string byte");
    check(cpu.assemble(stringProgram(1024), error) &&
          cpu.run(8).error == "ECALL Venus 4: cadena sin terminador NUL en 1024 bytes" &&
          cpu.consoleOutput().empty(), "Venus does not publish a partially read string");

    const bool trapLoaded = cpu.assemble(R"(
.text
main:
la t0,handler
csrw mtvec,t0
la t0,guest
csrw mepc,t0
csrw mstatus,zero
mret
guest:
li a0,1
li a1,42
ecall
li s1,77
ebreak
handler:
csrr s0,mcause
ebreak
)", error);
    const auto trap = trapLoaded ? cpu.run(80) : lab::mcu::RiscvRunResult{};
    check(trap.ok && trap.halted && trap.trapCount == 1 && trap.consoleOut.empty() &&
          cpu.regByName("s0") == 8 && cpu.regByName("s1") == 0,
          "Architectural user-mode ecall trap takes precedence over the Venus console");

    cpu.setEcallAbi(RiscvEcallAbi::Rars);
    check(cpu.assemble(".text\nli a0,42\nli a7,93\necall\nli a2,99\n", error) &&
          cpu.run(8).exitCode == 42 && cpu.regByName("a2") == 0,
          "Switching back preserves RARS exit2 (a7=93, status in a0)");

    // Extended RARS syscalls: 5 (read int), 6 (read float), 8 (read string), 9 (sbrk), 12 (read char)
    cpu.setEcallAbi(RiscvEcallAbi::Rars);
    const bool rarsExtLoaded = cpu.assemble(R"(
.text
main:
    li a7, 5
    ecall
    mv s0, a0
    li a7, 6
    ecall
    fmv.x.w s1, fa0
    li a7, 12
    ecall
    mv s2, a0
    li a7, 9
    li a0, 32
    ecall
    mv s3, a0
    li a7, 8
    mv a0, s3
    li a1, 16
    ecall
    li a7, 4
    mv a0, s3
    ecall
    li a7, 10
    ecall
)", error);
    cpu.setStdin("1234\n2.5\nZhello\n");
    const auto rarsExtRes = rarsExtLoaded ? cpu.run(100) : lab::mcu::RiscvRunResult{};
    check(rarsExtRes.ok && rarsExtRes.halted &&
          cpu.regByName("s0") == 1234 &&
          static_cast<std::uint32_t>(cpu.regByName("s1")) == 0x40200000u &&
          cpu.regByName("s2") == static_cast<std::int32_t>('Z') &&
          static_cast<std::uint32_t>(cpu.regByName("s3")) >= RiscvCpu::kDataBase &&
          rarsExtRes.consoleOut.find("hello") != std::string::npos,
          "RARS syscalls 5/6/8/9/12 (read int/float/string/char + sbrk) execute cleanly");

    // Extended Venus syscalls: 9 (sbrk), 34 (hex), 35 (binary), 36 (unsigned)
    cpu.setEcallAbi(RiscvEcallAbi::Venus);
    const bool venusExtLoaded = cpu.assemble(R"(
.text
main:
    li a0, 9
    li a1, 16
    ecall
    mv s0, a0
    li a0, 34
    li a1, 0x2A
    ecall
    li a0, 11
    li a1, 32
    ecall
    li a0, 35
    li a1, 5
    ecall
    li a0, 11
    li a1, 32
    ecall
    li a0, 36
    li a1, -1
    ecall
    li a0, 10
    ecall
)", error);
    const auto venusExtRes = venusExtLoaded ? cpu.run(80) : lab::mcu::RiscvRunResult{};
    check(venusExtRes.ok && venusExtRes.halted &&
          static_cast<std::uint32_t>(cpu.regByName("s0")) >= RiscvCpu::kDataBase &&
          venusExtRes.consoleOut == "0x0000002a 0b00000000000000000000000000000101 4294967295",
          "Venus syscalls 9/34/35/36 (sbrk/hex/bin/unsigned) produce exact output (" + venusExtRes.consoleOut + ")");
    cpu.setEcallAbi(RiscvEcallAbi::Rars);
}

void testRiscvFloat() {
    using U32 = std::uint32_t;
    using lab::mcu::RiscvCpu;
    constexpr U32 one = 0x3f800000u, two = 0x40000000u, neg = 0x80000000u;
    constexpr U32 infinity = 0x7f800000u, quiet = 0x7fc12345u, signaling = 0x7f800123u;
    constexpr U32 canonical = 0x7fc00000u, ulpHalf = 0x33800000u, maxFinite = 0x7f7fffffu;
    RiscvCpu cpu;
    std::string error;
    const auto bits = [&](int reg) { return std::bit_cast<U32>(cpu.freg(reg)); };
    const auto execute = [&](const std::string& source, U32 a, U32 b, U32 c) {
        if (!cpu.assemble(".text\n" + source + "\n", error)) return false;
        cpu.setFreg(1, std::bit_cast<float>(a));
        cpu.setFreg(2, std::bit_cast<float>(b));
        cpu.setFreg(3, std::bit_cast<float>(c));
        const auto status = cpu.run(100);
        return status.ok && status.halted;
    };
    const auto fp = [&](const std::string& op, U32 a, U32 b, U32 c, U32 expected, U32 flags) {
        const bool ok = execute(op, a, b, c);
        check(ok && bits(0) == expected && cpu.readCsr(1) == flags,
              "RV32F " + op + " bits=" + std::to_string(bits(0)) + " flags=" + std::to_string(cpu.readCsr(1)));
    };
    // All ten FCLASS bits, both signs of zero, sNaN and non-canonical qNaN.
    const U32 classes[] = {neg|infinity, neg|one, neg|1u, neg, 0, 1, one, infinity, signaling, quiet};
    for (unsigned i = 0; i < 10; ++i) {
        check(execute("fclass.s a0, f1", classes[i], 0, 0) &&
              cpu.reg(10) == (1 << i) && cpu.readCsr(1) == 0, "RV32F FCLASS bit " + std::to_string(i));
    }
    fp("fmin.s f0,f1,f2", 0, neg, 0, neg, 0);
    fp("fmax.s f0,f1,f2", neg, 0, 0, 0, 0);
    fp("fmin.s f0,f1,f2", signaling, one, 0, one, 16);
    fp("fmax.s f0,f1,f2", quiet, quiet | neg, 0, canonical, 0);
    fp("fsgnj.s f0,f1,f2", signaling, neg, 0, signaling | neg, 0);
    fp("fsgnjn.s f0,f1,f2", quiet, neg, 0, quiet, 0);
    fp("fsgnjx.s f0,f1,f2", quiet|neg, neg, 0, quiet, 0);
    fp("fmadd.s f0,f1,f2,f3", two, two, one, 0x40a00000u, 0);
    fp("fmsub.s f0,f1,f2,f3", two, two, one, 0x40400000u, 0);
    fp("fnmsub.s f0,f1,f2,f3", two, two, one, 0xc0400000u, 0);
    fp("fnmadd.s f0,f1,f2,f3", two, two, one, 0xc0a00000u, 0);
    // (1+2^-23)(1-2^-23)-1 = -2^-46; a separate multiply and add would return zero.
    fp("fmsub.s f0,f1,f2,f3,rne", one + 1u, one - 2u, one, 0xa8800000u, 0);
    fp("fmadd.s f0,f1,f2,f3", infinity, 0, quiet, canonical, 16);
    fp("fmadd.s f0,f1,f2,f3", maxFinite, two, maxFinite | neg, maxFinite, 0);
    fp("fadd.s f0,f1,f2,rne", one, ulpHalf, 0, one, 1);
    fp("fadd.s f0,f1,f2,rmm", one, ulpHalf, 0, one + 1u, 1);
    fp("fadd.s f0,f1,f2,rup", one, 1, 0, one + 1u, 1);
    fp("fsub.s f0,f1,f2,rdn", one, one, 0, neg, 0);
    fp("fsub.s f0,f1,f2,rtz", one, 1, 0, one - 1u, 1);
    fp("fmul.s f0,f1,f2", maxFinite, two, 0, infinity, 5);
    fp("fmul.s f0,f1,f2,rtz", maxFinite, two, 0, maxFinite, 5);
    fp("fdiv.s f0,f1,f2", 2, two, 0, 1, 0);
    fp("fdiv.s f0,f1,f2", 1, two, 0, 0, 3);
    fp("fdiv.s f0,f1,f2,rmm", 1, two, 0, 1, 3);
    fp("fdiv.s f0,f1,f2", one, 0, 0, infinity, 8);
    fp("fdiv.s f0,f1,f2", 0, 0, 0, canonical, 16);
    fp("fdiv.s f0,f1,f2", one, 0x40400000u, 0, 0x3eaaaaabu, 1);
    fp("fsqrt.s f0,f1", neg, 0, 0, neg, 0);
    fp("fsqrt.s f0,f1", neg|one, 0, 0, canonical, 16);
    fp("fsqrt.s f0,f1", two, 0, 0, 0x3fb504f3u, 1);
    fp("fsqrt.s f0,f1,rup", two, 0, 0, 0x3fb504f4u, 1);

    check(execute("feq.s a0,f1,f2\nfrflags a1\nflt.s a2,f1,f2\nfrflags a3", quiet, one, 0) &&
          !cpu.reg(10) && !cpu.reg(11) && !cpu.reg(12) && cpu.reg(13) == 16,
          "RV32F FEQ quiet, FLT signaling for qNaN");
    check(execute("feq.s a0,f1,f2\nfle.s a1,f1,f2\nflt.s a2,f1,f2", neg, 0, 0) &&
          cpu.reg(10) == 1 && cpu.reg(11) == 1 && !cpu.reg(12), "RV32F signed zeros compare equal");
    check(execute("fcvt.w.s a0,f1,rne\nfcvt.w.s a1,f1,rmm\nfcvt.w.s a2,f2,rdn\nfcvt.wu.s a3,f2,rtz",
                  0x40200000u, 0xbf000000u, 0) && cpu.reg(10) == 2 && cpu.reg(11) == 3 &&
          cpu.reg(12) == -1 && cpu.reg(13) == 0 && cpu.readCsr(1) == 1, "RV32F signed and unsigned FCVT ties");
    check(execute("fcvt.w.s a0,f1\nfcvt.wu.s a1,f1\nfcvt.wu.s a2,f2\nfcvt.w.s a3,f3",
                  quiet|neg, neg|one, infinity|neg) && cpu.reg(10) == 2147483647 && cpu.reg(11) == -1 &&
          cpu.reg(12) == 0 && cpu.reg(13) == std::numeric_limits<std::int32_t>::min() && cpu.readCsr(1) == 16,
          "RV32F saturation and NV without spurious NX");
    check(execute("li t0,-1\nfcvt.s.wu f0,t0,rtz\nfcvt.s.wu f1,t0,rne\nfcvt.s.w f2,t0", 0, 0, 0) &&
          bits(0) == 0x4f7fffffu && bits(1) == 0x4f800000u && bits(2) == (one|neg) && cpu.readCsr(1) == 1,
          "RV32F unsigned 0xffffffff directed rounding and signed -1");
    check(execute("fsrmi 3\nfadd.s f0,f1,f2,dyn\nfdiv.s f4,f1,f3\nfrcsr a0\nfsflagsi a1,0\n"
                  "csrr a2,frm\ncsrr a3,fflags\ncsrr a4,fcsr", one, ulpHalf, 0) && bits(0) == one + 1u &&
          cpu.reg(10) == 105 && cpu.reg(11) == 9 && cpu.reg(12) == 3 && !cpu.reg(13) && cpu.reg(14) == 96 &&
          cpu.toJson().find("\"fcsr\":96") != std::string::npos, "RV32F dynamic rounding, sticky bits, CSR aliases and JSON");
    check(execute("li t0,-1\nfscsr t0\nfrcsr a0\nfadd.s f0,f1,f2,rne", one, one, 0) &&
          cpu.reg(10) == 255 && bits(0) == two, "RV32F reserved high bits masked, static rm overrides reserved frm");
    check(!execute("fsrmi 7\nfadd.s f0,f1,f2", one, one, 0) && cpu.isFaulted(),
          "RV32F illegal dynamic mode trapped, not silently coerced");
    check(!cpu.assemble(".text\nfmadd.s f0,f1,f2\n", error) &&
          !cpu.assemble(".text\nfadd.s f0,f1,f2,bad\n", error) &&
          !cpu.assemble(".text\nfsflagsi 32\n", error), "RV32F malformed operands rejected");
    check(execute("flw f0,0(gp)\nfmadd.s f31,f1,f2,f0\nfsw f31,4(gp)\nflw f2,4(gp)\naddi x2,x2,4",
                  one, two, 0) && cpu.loadUseStallCount() == 1 && cpu.rawForwardCount() == 1 && bits(2) == two,
          "RV32F RAW across f0, rs3 and store, no false dependency between f2 and x2");
}

// Independent pin table from EL-3307 P2 / Arduino/Codigo/Codigo.ino.
// Controller OUTPUTS go to the board's INPUTS. This is a logical harness,
// not an execution of the source or a claim about wires on a protoboard.
void checkCourseP2() {
    using namespace lab::digital;
    using namespace lab::mcu;
    auto board = std::make_unique<ArduinoUno>();
    auto& uno = *board;
    const auto ids = ArduinoUno::builtinSketchIds();
    std::string published = "\"builtinSketchIds\":[";
    for (const auto& id : ids) {
        if (published.back() != '[') published += ',';
        published += '"' + id + '"';
    }
    published += ']';
    check(uno.toJson().find(published) != std::string::npos &&
          std::count(ids.begin(), ids.end(), "dl_p2_codigo_ino") == 1 &&
          std::count(ids.begin(), ids.end(), "dl_p2_i2c_servos_l298n") == 1,
          "P2 live state publishes the complete registry with both distinct profiles");
    check(uno.selectSketch("dl_p2_codigo_ino"), "P2 original profile selectable");
    check(!uno.selectSketch("dl_p2_codigo_ino_invalid") &&
          uno.toJson().find("\"sketchId\":\"dl_p2_codigo_ino\"") != std::string::npos,
          "P2 unknown ID is rejected without changing the active sketch");
    uno.step(.5);
    check(uno.actuators().lcdLine0 == "> HOLA USUARIO <" && uno.actuators().lcdI2cAddr == 0x27,
          "P2 greeting before first second, I2C 0x27");
    uno.step(.5);
    check(uno.actuators().lcdLine0.starts_with("P2 SIN DATOS"), "P2 does not simulate missing inputs as zero");
    auto pins = [](unsigned cmd, unsigned seconds) {
        auto level = [](unsigned bit) { return bit ? 5. : 0.; };
        return std::map<std::string, double>{
            {"D8", level(cmd & 1)}, {"D11", level(cmd & 2)}, {"D12", level(cmd & 4)},
            {"D13", level(cmd & 8)}, {"D4", level(cmd & 16)},
            {"A3", level(seconds & 64)}, {"A2", level(seconds & 32)},
            {"A1", level(seconds & 16)}, {"A0", level(seconds & 8)},
            {"D7", level(seconds & 4)}, {"D2", level(seconds & 2)}, {"D0", level(seconds & 1)}};
    };
    auto apply = [&](const std::map<std::string, double>& values) {
        uno.clearExternalPinDrives();
        uno.applyExternalPinVoltages(values);
        uno.step(.001);
    };
    MixerP2 mixer;
    constexpr unsigned command[] = {0, 1, 2, 4, 16, 8}; // Init, Fill1..3, Mix, Empty
    for (unsigned state = MixerP2::Init; state <= MixerP2::Empty; ++state) {
        mixer.state = state;
        check(mixer.unoInputs() == pins(command[state], 0), "P2 pin map for state " + std::to_string(state));
        mixer.tick({.start = true, .stop = true});
        check(mixer.state == MixerP2::Init && mixer.unoInputs() == pins(0, 0) && !mixer.pst && !mixer.tm,
              "P2 STOP dominates start at state " + std::to_string(state));
    }
    for (unsigned code : {6u, 7u}) {
        mixer.state = code;
        mixer.tick({});
        check(mixer.alarm && mixer.state == MixerP2::Init && mixer.unoInputs() == pins(0, 0),
              "P2 reserved code alarms and clears outputs");
    }
    bool rejected = false;
    try { mixer.tick({.start = true, .seconds = 128}); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected && mixer.state == MixerP2::Init, "P2 rejects seconds=128 before changing state");

    unsigned mapped = 0, displayed = 0;
    for (unsigned seconds = 0; seconds <= 127; ++seconds) {
        mixer.state = MixerP2::Fill2;
        mixer.tick({.l2 = true, .seconds = seconds});
        const auto inputs = mixer.unoInputs();
        mapped += mixer.pst && mixer.state == MixerP2::Mix && inputs == pins(16, seconds);
        apply(inputs);
        displayed += uno.digitalRead(10) && uno.actuators().lcdLine0 == "=> MEZCLANDO <= " &&
                     uno.actuators().lcdLine1 == ("   Tiempo: " + std::to_string(seconds) + " s   ").substr(0, 16);
    }
    check(mapped == 128 && displayed == 128, "P2 every 7-bit time including 0/1/127 via MixerP2 to LCD");
    mixer.tick({}, false);
    check(mixer.remaining == 127 && !mixer.tm && !mixer.pst, "P2 timer held without a second");
    mixer.tick({});
    check(mixer.remaining == 126 && mixer.tm, "P2 single countdown tick");
    mixer.tick({.stop = true});
    check(!mixer.remaining && mixer.unoInputs() == pins(0, 0), "P2 STOP clears running timer");
    for (unsigned seconds : {0u, 1u, 127u}) {
        mixer.tick({.start = true});
        mixer.tick({.l1 = true});
        mixer.tick({.threeIngredients = true, .l2 = true});
        const bool third = mixer.unoInputs() == pins(4, 0);
        mixer.tick({.l3 = true, .seconds = seconds});
        for (unsigned i = 0; i < seconds; ++i) mixer.tick({});
        const bool atZero = mixer.unoInputs() == pins(16, 0);
        mixer.tick({});
        const bool draining = mixer.unoInputs() == pins(8, 0);
        mixer.tick({.l0 = true});
        check(third && atZero && draining && mixer.unoInputs() == pins(0, 0),
              "P2 three-stage timer, drain and reset: " + std::to_string(seconds));
    }
    auto adc = pins(16, 127);
    adc["A3"] = 5. * 1022. / 1023.;
    apply(adc);
    check(uno.analogRead(3) == 1022 && uno.actuators().lcdLine1.starts_with("   Tiempo: 63 s"),
          "P2 exactly 1023, not merely a HIGH, sets bit 6");

    unsigned modes = 0, priority = 0, independent = 0;
    for (unsigned cmd = 0; cmd < 32; ++cmd) {
        const auto previous = uno.actuators().lcdLine1;
        apply(pins(cmd, 127));
        const auto& a = uno.actuators();
        modes += uno.pinSpec(10).mode == PinMode::Output && uno.digitalRead(10) == bool(cmd & 16) &&
                 uno.pinSpec(7).mode == PinMode::Input && uno.pinSpec(2).mode == PinMode::Input &&
                 uno.pinSpec(0).mode == PinMode::Input && a.l298nPwm == 0.;
        const std::string label = cmd & 4 ? " TERCER LIQUIDO " : cmd & 2 ? " SEGUNDO LIQUIDO" :
                                  cmd & 1 ? " PRIMER LIQUIDO " : previous;
        priority += (cmd & 16) ? a.lcdLine0 == "=> MEZCLANDO <= " && a.lcdLine1 == "   Tiempo: 127 s" :
                    (cmd & 8) ? a.lcdLine0 == " VACIANDO TANQUE" && a.lcdLine1 == label :
                    cmd ? a.lcdLine0 == " => AGREGANDO <=" && a.lcdLine1 == label :
                          a.lcdLine0 == "ESPERANDO INICIO" && a.lcdLine1 == std::string(16, ' ');
        unsigned bit = 1;
        for (int pin : {3, 5, 6, 9}) {
            const bool open = (cmd & bit) != 0;
            independent += a.servoAnglesByPin.contains(pin) && a.servoAnglesByPin.at(pin) == (open ? 180. : 1.) &&
                           std::abs(uno.pinSpec(pin).pwmDuty * 20000. - (open ? 2500. : 511.)) < 1e-6;
            bit <<= 1;
        }
    }
    check(modes == 32, "P2 D7/D2/D0 inputs and digital D10, no L298N PWM");
    check(priority == 32, "P2 LCD MX > VE > V3 > V2 > V1; VE leaves row 1 intact");
    check(independent == 128, "P2 four independent 1/180 degree commands and 511/2500 us");
    unsigned missing = 0;
    for (const auto& [pin, ignored] : pins(31, 127)) {
        auto partial = pins(31, 127);
        partial.erase(pin);
        apply(partial);
        missing += uno.actuators().lcdLine0.starts_with("P2 SIN DATOS") && !uno.digitalRead(10) &&
                   uno.actuators().servoAnglesByPin.empty();
    }
    check(missing == 12, "P2 no stale commands after omitting each of the twelve inputs");
    apply(pins(16, 1));
    check(uno.actuators().lcdLine1.starts_with("   Tiempo: 1 s") && uno.digitalRead(10),
          "P2 recovers on a new complete input frame");
    check(uno.selectSketch("dl_p2_i2c_servos_l298n"), "P2 H-bridge extension remains selectable");
    uno.step(.05);
    uno.applyExternalPinVoltages({{"D8", 5.}, {"D4", 5.}});
    uno.step(.05);
    check(uno.pinSpec(7).mode == PinMode::Output && uno.pinSpec(2).mode == PinMode::Output &&
          uno.pinSpec(10).mode == PinMode::PwmOutput && uno.actuators().l298nPwm > .7 &&
          uno.actuators().lcdLine1.find("PRIMER LIQUIDO") != std::string::npos,
          "P2 extension still uses motor PWM, original priority not leaked");
}

} // namespace

int main() {
    using namespace lab::digital;
    using namespace lab::mcu;

    checkDigitalMatrices();
    checkVcdAliases();
    checkCourseP2();
    checkRiscvLabelsAndBreakpoints();
    checkRiscvEcallAbi();

    // =========================================================================
    // 1. Motor Digital Secuencial (4 estados 0/1/X/Z, 74LS283, 74LS47, ROM, Gray, MultiplierP3)
    // =========================================================================
    {
        check(gate(Gate::And, {Logic::One, Logic::One}) == Logic::One, "Gate AND 1&1=1");
        check(gate(Gate::And, {Logic::Zero, Logic::X}) == Logic::Zero, "Gate AND 0&X=0 (dominante)");
        check(gate(Gate::Or, {Logic::One, Logic::X}) == Logic::One, "Gate OR 1|X=1 (dominante)");
        check(gate(Gate::Xor, {Logic::One, Logic::X}) == Logic::X, "Gate XOR 1^X=X");
        check(gate(Gate::TriState, {Logic::One, Logic::Zero}) == Logic::Z, "TriState disabled -> Z");

        // 74LS283: 7 (0111) + 9 (1001) = 16 -> sum=0000, carry=1
        Bits a = {Logic::One, Logic::One, Logic::One, Logic::Zero};
        Bits b = {Logic::One, Logic::Zero, Logic::Zero, Logic::One};
        Bits s = ls283(a, b, Logic::Zero);
        check(s.size() == 5 && s[0] == Logic::Zero && s[1] == Logic::Zero &&
              s[2] == Logic::Zero && s[3] == Logic::Zero && s[4] == Logic::One,
              "74LS283 7 + 9 = 16 (sum=0, carry=1)");

        // 74LS47: BCD 0 -> segmentos a..f activos bajos (Zero), g apagado (One)
        Bits seg0 = ls47({Logic::Zero, Logic::Zero, Logic::Zero, Logic::Zero});
        check(seg0.size() == 7 && seg0[0] == Logic::Zero && seg0[6] == Logic::One, "74LS47 BCD 0");

        // ROM/LUT
        Bits romOut = rom({0x0A, 0x05, 0x0F, 0x03}, {Logic::Zero, Logic::One}, 4); // addr=2 -> 0x0F
        check(romOut.size() == 4 && romOut[0] == Logic::One && romOut[3] == Logic::One, "ROM LUT addr=2 -> 0xF");

        // Contador Gray 3 bits: verificar secuencia exacta y distancia de Hamming = 1
        auto gc = DigitalCircuit::grayCounter(3);
        gc.drive("reset", Logic::One, 0);
        gc.drive("clk", Logic::Zero, 0);
        gc.drive("reset", Logic::Zero, 5);
        const std::uint64_t expectedGray[8] = {0, 1, 3, 2, 6, 7, 5, 4};
        std::vector<std::uint64_t> observed;
        gc.run(6);
        observed.push_back(gc.bus("q", 3));
        for (int cyc = 0; cyc < 7; ++cyc) {
            const std::uint64_t tRise = static_cast<std::uint64_t>(10 + cyc * 10);
            gc.drive("clk", Logic::One, tRise);
            gc.drive("clk", Logic::Zero, tRise + 5);
            gc.run(tRise + 6);
            observed.push_back(gc.bus("q", 3));
        }
        bool grayMatch = (observed.size() == 8);
        for (int i = 0; i < 8 && grayMatch; ++i) {
            if (observed[static_cast<std::size_t>(i)] != expectedGray[i]) grayMatch = false;
        }
        check(grayMatch, "Gray 3-bit counter sequence 0,1,3,2,6,7,5,4 exact");
        check(gc.vcd().find("$enddefinitions") != std::string::npos, "DigitalCircuit VCD export ok");

        // Multiplicador P3 (5x5 bits, control Hardwired y Microcode): 13 * 19 = 247
        for (auto mode : {MultiplierP3::Control::Hardwired, MultiplierP3::Control::Microcode}) {
            MultiplierP3 mp;
            mp.control = mode;
            mp.tick(true, 13, 19);
            for (int k = 0; k < 40 && !mp.done; ++k) mp.tick(false, 13, 19);
            check(mp.done && mp.product() == 247u, "MultiplierP3 13 * 19 == 247");
        }

        // ShiftMultiplier 32x32=64 bits: 123456 * 654321 = 80779853376
        ShiftMultiplier sm;
        sm.start(123456u, 654321u);
        for (int k = 0; k < 40 && sm.state != ShiftMultiplier::State::Done; ++k) sm.tick();
        check(sm.state == ShiftMultiplier::State::Done && sm.accumulator == 80779853376ULL,
              "ShiftMultiplier 32x32 exact 64-bit product");
    }

    // =========================================================================
    // 2. Verilog Runner nativo C++23: sumador 2-bit + multiplicador 32x32=64-bit + VCD
    // =========================================================================
    {
        auto tc = detectIcarusVerilog();
        std::cout << "[INFO] Icarus Verilog available=" << (tc.available ? "yes" : "no") << "\n";

        // 2a. Sumador 2 bits sintético (equivalente a suma.v + testbench.v)
        const std::string sumaV = R"(
module suma(input [1:0] A, input [1:0] B, output [2:0] S);
    assign S = A + B;
endmodule
module tb;
    reg [1:0] A;
    reg [1:0] B;
    wire [2:0] S;
    suma uut(.A(A), .B(B), .S(S));
    initial begin
        A = 2'b00; B = 2'b00; #10;
        A = 2'b01; B = 2'b01; #10;
        A = 2'b10; B = 2'b01; #10;
        A = 2'b11; B = 2'b11; #10;
        $display("S=%d", S);
        $finish;
    end
endmodule
)";
        auto rs = runVerilogSource(sumaV);
        check(rs.ok && rs.finished && rs.backend == "native_cpp23", "Verilog suma 2-bit native simulation ok");
        check(rs.finalSignals["S"] == 6u, "Verilog suma 3+3 == 6");
        check(rs.consoleLog.find("S=6") != std::string::npos, "Verilog $display S=6");
        check(rs.vcdText.find("$enddefinitions") != std::string::npos, "Verilog generates valid VCD");

        // 2b. Multiplicador secuencial 32x32=64 bits en Verilog RTL nativo!
        const std::string mult64V = R"(
`timescale 1ns / 1ns
module Mult32x32(
    input wire clk,
    input wire rst,
    input wire start,
    input wire [31:0] multiplicand,
    input wire [31:0] multiplier,
    output reg [63:0] product,
    output reg done
);
    reg [63:0] M;
    reg [31:0] Q;
    reg [63:0] P;
    reg [5:0] count;
    reg running;
    always @(posedge clk or posedge rst) begin
        if (rst) begin
            P <= 64'b0; M <= 64'b0; Q <= 32'b0; count <= 6'b0;
            done <= 1'b0; running <= 1'b0; product <= 64'b0;
        end else if (start && !running) begin
            P <= 64'b0; M <= {32'b0, multiplicand}; Q <= multiplier;
            count <= 6'd32; done <= 1'b0; running <= 1'b1;
        end else if (running && count > 0) begin
            if (Q[0] == 1'b1) begin
                P <= P + M;
            end
            M <= M << 1;
            Q <= Q >> 1;
            count <= count - 1;
        end else if (running && count == 0) begin
            product <= P;
            done <= 1'b1;
            running <= 1'b0;
        end
    end
endmodule

module mult_tb;
    reg clk; reg rst; reg start;
    reg [31:0] multiplicand;
    reg [31:0] multiplier;
    wire [63:0] product;
    wire done;
    Mult32x32 uut(.clk(clk), .rst(rst), .start(start),
                  .multiplicand(multiplicand), .multiplier(multiplier),
                  .product(product), .done(done));
    always #5 clk = ~clk;
    initial begin
        clk = 0; rst = 1; start = 0;
        multiplicand = 0; multiplier = 0;
        #20; rst = 0; #10;
        multiplicand = 100000;
        multiplier = 100000;
        start = 1; #10; start = 0;
        repeat (50) begin
            if (done) begin
                $display("PROD=%d", product);
                #10; $finish;
            end
            #10;
        end
        $finish;
    end
endmodule
)";
        auto rm = runVerilogSource(mult64V);
        check(rm.ok && rm.finished && rm.backend == "native_cpp23", "Verilog 32x32=64-bit multiplier native simulation ok");
        check(rm.finalSignals["done"] == 1u, "Verilog 32x32 multiplier done=1");
        check(rm.finalSignals["product"] == 10000000000ULL,
              "Verilog 32x32 exact 64-bit product 100000*100000=10000000000");
        check(rm.consoleLog.find("PROD=10000000000") != std::string::npos, "Verilog 64-bit $display ok");

        // Negativo Verilog
        auto rBad = runVerilogSource("not valid verilog without module");
        check(!rBad.ok && !rBad.error.empty(), "Neg: invalid Verilog rejected cleanly");
    }

    // =========================================================================
    // 3. Arduino Uno I2C (0x27) + LiquidCrystal_I2C + 4 Servos + L298N
    // =========================================================================
    {
        ArduinoUno uno;
        check(uno.selectSketch("dl_p2_i2c_servos_l298n"), "Select DL-P2 I2C+Servos+L298N builtin");
        uno.step(0.05);
        check(uno.actuators().i2cActive && uno.actuators().lcdI2cAddr == 0x27, "Arduino I2C LCD 0x27 active");
        check(uno.actuators().lcdLine0.find("HOLA USUARIO") != std::string::npos, "DL-P2 greeting on LCD");

        // Activar L1 (D8=5V) y MX (D4=5V) -> Servo V1 (D3)=180 deg, L298N CW PWM 78%
        uno.applyExternalPinVoltages({{"ARD:D8", 5.0}, {"ARD:D4", 5.0}});
        uno.step(0.05);
        check(uno.actuators().servoAnglesByPin.count(3) &&
              std::fabs(uno.actuators().servoAnglesByPin.at(3) - 180.0) < 1e-3,
              "DL-P2 Servo V1 (D3) = 180 deg");
        check(uno.actuators().l298nDirection == "CW" && uno.actuators().l298nPwm > 0.7,
              "DL-P2 L298N CW motor active");
        check(uno.actuators().lcdLine1.find("PRIMER LIQUIDO") != std::string::npos, "DL-P2 LCD shows PRIMER LIQUIDO");

        // Custom sketch con Wire + LiquidCrystal_I2C + 2 Servos
        const std::string customI2c = R"(
#include <Wire.h>
#include <Servo.h>
#include <LiquidCrystal_I2C.h>
Servo s1;
Servo s2;
void setup() {
  Wire.begin();
  Wire.beginTransmission(0x27);
  Wire.write(0x41);
  Wire.endTransmission();
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("TEC I2C OK");
  s1.attach(3);
  s2.attach(5);
  s1.write(45);
  s2.write(135);
}
void loop() {
  delay(100);
}
)";
        std::string err;
        check(uno.loadSketchSource(customI2c, err), "Custom I2C+MultiServo sketch compiles (" + err + ")");
        uno.step(0.05);
        check(uno.actuators().i2cActive && uno.actuators().i2cBusLog.count(0x27) &&
              !uno.actuators().i2cBusLog.at(0x27).empty(), "Wire I2C transaction logged at 0x27");
        check(uno.actuators().lcdLine0.find("TEC I2C OK") != std::string::npos, "Custom LCD I2C line0");
        check(std::fabs(uno.actuators().servoAnglesByPin.at(3) - 45.0) < 1e-3 &&
              std::fabs(uno.actuators().servoAnglesByPin.at(5) - 135.0) < 1e-3,
              "Multi-servo D3=45 deg, D5=135 deg");
    }

    // 3b. Verilog localparam FSM (IDLE -> RUN -> DONE)
    {
        const std::string vFsm = R"(
`timescale 1ns/1ps
module fsm_tb;
    localparam IDLE = 2'd0, RUN = 2'd1, DONE = 2'd2;
    reg clk = 0;
    reg start = 0;
    reg [1:0] state = 0;
    wire done_flag;
    assign done_flag = (state == DONE);
    always #5 clk = ~clk;
    always @(posedge clk) begin
        case (state)
            IDLE: if (start) state <= RUN;
            RUN:  state <= DONE;
            DONE: state <= DONE;
            default: state <= IDLE;
        endcase
    end
    initial begin
        state = IDLE;
        #2 start = 1;
        #30 $finish;
    end
endmodule
)";
        auto rf = runVerilogSource(vFsm, {}, {}, 100);
        check(rf.ok && rf.finished && rf.finalSignals["state"] == 2u && rf.finalSignals["done_flag"] == 1u,
              "Verilog localparam FSM IDLE->RUN->DONE verified (state=2, done_flag=1)");
    }

    // =========================================================================
    // 4. RISC-V RV32IM: Fibonacci, Factorial, Pipeline Hazards y Pruebas Negativas
    // =========================================================================
    {
        // 4a. Pipeline hazards (RAW_FORWARD, LOAD_USE_STALL, BRANCH_FLUSH) + .data + ecall
        const std::string asmPipe = R"(
.data
val: .word 42
msg: .asciiz "OK:"
.text
main:
    la s0, val
    lw t0, 0(s0)        # carga 42
    add t1, t0, t0      # LOAD_USE_STALL (depende de lw t0) -> 84
    addi t2, t1, 6      # RAW_FORWARD (depende de add t1) -> 90
    li t3, 3
    div a0, t2, t3      # RV32M div: 90 / 3 = 30
    bne a0, zero, done  # BRANCH_FLUSH
    addi a0, zero, 999
done:
    la a0, msg
    li a7, 4
    ecall
    li a0, 30
    li a7, 1
    ecall
    li a7, 10
    ecall
)";
        RiscvCpu cpu;
        std::string err;
        check(cpu.assemble(asmPipe, err), "RISC-V pipeline/ecall assemble ok (" + err + ")");
        auto rr = cpu.run(500);
        check(rr.ok && rr.halted && !rr.faulted, "RISC-V pipeline/ecall run ok");
        check(cpu.regByName("a0") == 30, "RISC-V RV32M div result a0 == 30");
        check(rr.consoleOut == "OK:30", "RISC-V ecall console == 'OK:30' (got '" + rr.consoleOut + "')");
        check(rr.loadUseStallCount >= 1, "Pipeline detected LOAD_USE_STALL");
        check(rr.rawForwardCount >= 1, "Pipeline detected RAW_FORWARD");
        check(rr.branchFlushCount >= 1, "Pipeline detected BRANCH_FLUSH");
        check(cpu.toJson().find("\"pipeline\"") != std::string::npos, "RISC-V JSON serialization ok");

        // 4b. Negativo 1: opcode inválido
        RiscvCpu cpuBadOp;
        std::string badErr;
        check(!cpuBadOp.assemble("main:\n  foobar x1, x2, x3\n", badErr) && !badErr.empty(),
              "Neg RISC-V: invalid opcode rejected");

        // 4c. Negativo 2: división por cero (ISA + trap)
        RiscvCpu cpuDiv0;
        check(cpuDiv0.assemble("main:\n  li t0, 10\n  div a0, t0, zero\n", badErr), "RISC-V div0 assembles");
        auto rSpec = cpuDiv0.run(50);
        check(rSpec.divByZeroCount == 1 && cpuDiv0.regByName("a0") == -1,
              "Neg RISC-V: div by zero follows RV32M spec (-1) and counts divByZero");
        cpuDiv0.reset();
        cpuDiv0.setTrapOnDivByZero(true);
        auto rTrap = cpuDiv0.run(50);
        check(rTrap.faulted && !rTrap.ok, "Neg RISC-V: div by zero traps cleanly when trap enabled");

        // 4d. Negativo 3: acceso fuera de memoria (OOB)
        RiscvCpu cpuOob;
        check(cpuOob.assemble("main:\n  lw a0, 0(zero)\n", badErr), "RISC-V OOB assembles");
        auto rOob = cpuOob.run(50);
        check(rOob.faulted && !rOob.ok, "Neg RISC-V: out-of-bounds memory read faults cleanly");

        testRiscvFloat();

        // 4e. RISC-V RV32F Floating-Point (flw, fmul.s, fadd.s, fsqrt.s, fcvt.w.s, ecall 2)
        const std::string asmFp = R"(
.data
f_a: .float 3.0
f_b: .float 4.0
.text
main:
    la t0, f_a
    flw ft0, 0(t0)
    flw ft1, 4(t0)
    fmul.s ft2, ft0, ft0
    fmul.s ft3, ft1, ft1
    fadd.s ft4, ft2, ft3
    fsqrt.s fa0, ft4
    fcvt.w.s a0, fa0
    li a7, 2
    ecall
    li a7, 10
    ecall
)";
        RiscvCpu cpuFp;
        check(cpuFp.assemble(asmFp, err), "RISC-V RV32F program assembles (" + err + ")");
        auto rFp = cpuFp.run(100);
        check(rFp.ok && rFp.halted && cpuFp.regByName("a0") == 5 &&
              std::fabs(cpuFp.fregByName("fa0") - 5.0f) < 1e-5f && rFp.consoleOut == "5",
              "RISC-V RV32F sqrt(3^2+4^2) == 5.0, ecall 2='" + rFp.consoleOut + "'");

        // 4f. RISC-V Supervisor Mode + Sv32 2-level Virtual Memory MMU + Page Fault Trap (mcause=15 -> mtvec -> mret)
        // Page tables placed inside .data (0x10010000 is 4 KB aligned):
        //   L1 Root PT @ 0x10010000 (PPN=0x10010), satp = 0x80010010
        //   L0 PT      @ 0x10011000 (PPN=0x10011) -> L1[2] (VPN1=2 -> VA 0x00800000..0x00BFFFFF)
        //   Data Page  @ 0x10012000 (PPN=0x10012):
        //     L0[0] (VA 0x00800000): R|W|V (0x07) -> writable Supervisor page!
        //     L0[1] (VA 0x00801000): R|V   (0x03) -> read-only page -> store triggers Sv32 Store Page Fault (mcause=15)!
        const std::string asmSv32 = R"(
.data
.space 16384
.text
main:
    # Build L1 PTE[2] @ 0x10010008 -> pointer to L0 PT (PPN=0x10011, V=1)
    li t0, 0x10010008
    li t1, 0x04004401
    sw t1, 0(t0)
    # Build L0 PTE[0] @ 0x10011000 -> VA 0x00800000 -> PA 0x10012000 (R|W|V = 0x07)
    li t0, 0x10011000
    li t1, 0x04004807
    sw t1, 0(t0)
    # Build L0 PTE[1] @ 0x10011004 -> VA 0x00801000 -> PA 0x10012000 (R|V = 0x03, NO W!)
    li t1, 0x04004803
    sw t1, 4(t0)
    # Install M-mode trap handler at trap_handler
    la t0, trap_handler
    csrw mtvec, t0
    # Enable Sv32 (MODE=1 << 31 | PPN=0x10010)
    li t0, 0x80010010
    csrw satp, t0
    sfence.vma
    # Drop from Machine to Supervisor mode via mret (mstatus.MPP = 01 -> 0x0800)
    li t0, 0x0800
    csrw mstatus, t0
    la t0, s_entry
    csrw mepc, t0
    mret
s_entry:
    # Write 0x12345678 through Sv32 virtual address 0x00800000 -> physical 0x10012000
    li s0, 0x00800000
    li s1, 0x12345678
    sw s1, 0(s0)
    lw s2, 0(s0)        # second access hits TLB!
    # Trigger intentional Sv32 Store Page Fault on read-only page VA 0x00801000
    li s3, 0x00801000
    sw s1, 0(s3)
    ebreak
trap_handler:
    csrr a1, mcause     # must be 15 (Store/AMO Page Fault)
    csrr a2, mtval      # must be 0x00801000
    csrr t0, mepc
    addi t0, t0, 4      # skip faulting store
    csrw mepc, t0
    mret
)";
        RiscvCpu cpuMmu;
        check(cpuMmu.assemble(asmSv32, err), "RISC-V Sv32 MMU + CSR program assembles (" + err + ")");
        auto rMmu = cpuMmu.run(300);
        std::int32_t physWord = 0;
        cpuMmu.readMem32(0x10012000u, physWord);
        check(rMmu.ok && rMmu.halted && cpuMmu.regByName("s2") == 0x12345678 && physWord == 0x12345678 &&
              rMmu.tlbHits >= 1 && rMmu.tlbMisses >= 1,
              "RISC-V Sv32 2-level MMU VA 0x00800000 -> PA 0x10012000 & TLB verified");
        check(rMmu.pageFaultCount >= 1 && rMmu.trapCount >= 1 &&
              cpuMmu.regByName("a1") == 15 && cpuMmu.regByName("a2") == 0x00801000,
              "RISC-V Sv32 Store Page Fault trapped (mcause=15, mtval=0x00801000) & returned via mret");
        check(rMmu.l1iHits + rMmu.l1iMisses > 0 && rMmu.l1dHits + rMmu.l1dMisses > 0,
              "RISC-V L1 I-Cache & D-Cache counters active");

        std::uint32_t pa = 0, cause = 0;
        std::int32_t pte = 0;
        check(cpuMmu.readMem32(0x10011000u, pte) && pte == 0x040048C7 &&
              cpuMmu.readMem32(0x10011004u, pte) && pte == 0x04004803,
              "Sv32 successful store sets A/D, rejected store leaves read-only PTE intact");
        cpuMmu.writeMem32(0x10011008u, 0x04004819); // executable user page
        cpuMmu.writeCsr(0x100, (1u << 18) | (1u << 19));
        check(cpuMmu.translateSv32(0x00802020u, 1, pa, cause) && pa == 0x10012020u &&
              !cpuMmu.translateSv32(0x00802020u, 0, pa, cause) && cause == 12u,
              "Sv32 SUM + MXR allow S-mode data, never execution from U pages");
        cpuMmu.writeCsr(0x100, 1u << 18);
        check(!cpuMmu.translateSv32(0x00802020u, 1, pa, cause) && cause == 13u,
              "Sv32 MXR revoked immediately on cached translation");
        cpuMmu.writeCsr(0x100, 1u << 19);
        check(!cpuMmu.translateSv32(0x00802020u, 1, pa, cause) && cause == 13u,
              "Sv32 SUM revoked immediately on cached translation");
        cpuMmu.writeMem32(0x1001100Cu, 0x04004807);
        check(cpuMmu.translateSv32(0x00803000u, 1, pa, cause) &&
              cpuMmu.readMem32(0x1001100Cu, pte) && pte == 0x04004847 &&
              cpuMmu.translateSv32(0x00803000u, 2, pa, cause) &&
              cpuMmu.readMem32(0x1001100Cu, pte) && pte == 0x040048C7,
              "Sv32 TLB promotion from read to write updates dirty bit");
        cpuMmu.writeMem32(0x10011010u, 0x44004807);
        check(!cpuMmu.translateSv32(0x00804000u, 1, pa, cause),
              "Sv32 unsupported high physical bits cannot wrap to low addresses");
        RiscvCpu user;
        check(user.assemble(R"(
.text
main:
    la t0, trap
    csrw mtvec, t0
    la t0, u_entry
    csrw mepc, t0
    csrw mstatus, zero
    mret
u_entry:
    csrr s0, mstatus
    ebreak
trap:
    csrr a0, mcause
    ebreak
)", err) && user.run(20).trapCount == 1 && user.regByName("a0") == 2 &&
              user.regByName("s0") == 0, "Zicsr U-mode cannot read machine status");
        RiscvCpu readOnly;
        check(readOnly.assemble(".text\ncsrw cycle, zero\n", err) && readOnly.run(2).faulted,
              "Zicsr read-only counter cannot be written");

        // 4g. Native ARM Cortex-M0/M3 Thumb-16 Core (STM32F1-style Flash/SRAM/GPIO/USART1)
        ArmCortexMCore arm;
        check(arm.loadThumbWords(ArmCortexMCore::buildSumAndUartDemoThumb(10)), "ARM Cortex-M Thumb image loaded");
        const auto armRes = arm.run(500);
        bool sramOk = false;
        const std::uint32_t sramVal = arm.readWord(ArmCortexMCore::kSramBase, &sramOk);
        check(armRes.ok && armRes.halted && armRes.regs[0] == 55u && sramOk && sramVal == 55u &&
              armRes.gpioA == 0x20u && armRes.uartTx == "OK\n",
              "ARM Cortex-M Thumb sum(1..10)=55, SRAM=55, GPIOA=0x20, USART1='OK\\n'");

        // Negative ARM Cortex-M test: invalid Thumb opcode triggers UsageFault
        ArmCortexMCore armBad;
        armBad.loadThumbWords({0xDE00u}); // permanently undefined UDF
        const auto armBadRes = armBad.run(10);
        check(armBadRes.faulted && !armBadRes.ok, "Neg ARM Cortex-M: undefined Thumb opcode triggers UsageFault");

        using Arm = ArmCortexMCore;
        Arm tick;
        tick.loadThumbWords({0xBF00, 0xBF00, 0xBF00, 0xBF00, 0xBF00, 0xBF00, 0xBE00});
        tick.writeWord(Arm::REG_SYST_RVR, 2);
        tick.writeWord(Arm::REG_SYST_CSR, 5);
        check(tick.run(2).sysTickCount == 0 && tick.readWord(Arm::REG_SYST_CVR) == 1 &&
              tick.run(1).sysTickCount == 1 && tick.readWord(Arm::REG_SYST_CVR) == 0,
              "SysTick reload=2: no early pulse, counts only 1->0");
        check(tick.readWord(Arm::REG_SYST_CSR) == 0x10005 && tick.readWord(Arm::REG_SYST_CSR) == 5 &&
              tick.run(3).sysTickCount == 2, "SysTick COUNTFLAG read-clear, reload+1 period");
        tick.writeWord(Arm::REG_SYST_CVR, 99);
        check(tick.readWord(Arm::REG_SYST_CSR) == 5 && tick.readWord(Arm::REG_SYST_CVR) == 0,
              "SysTick CVR write clears count and COUNTFLAG");
        Arm wide;
        wide.loadThumbWords({0xF241, 0x2034, 0xF6CA, 0x30CD, 0xBE00}); // MOVW r0,#1234; MOVT r0,#ABCD
        check(wide.run(8).regs[0] == 0xABCD1234u, "Thumb-2 MOVW/MOVT immediate reconstruction");
        wide.loadThumbWords({0xF000, 0x0000, 0xBE00});
        check(wide.run(8).faulted, "Unsupported Thumb-32 opcode is not silently skipped");

        // Real vectors into a compact Flash image, including a preempting IRQ.
        std::vector<std::uint8_t> image(0x140, 0);
        auto word = [&](unsigned ofs, std::uint32_t v) {
            for (int b = 0; b < 4; ++b) image[ofs+b] = static_cast<std::uint8_t>(v >> (8*b));
        };
        constexpr auto sp = Arm::kSramBase + 1020u; // force alignment padding
        word(0, sp); word(4, Arm::kFlashBase + 0x101u);
        word(15*4, Arm::kFlashBase + 0x111u);
        word(16*4, Arm::kFlashBase + 0x121u);
        word(17*4, Arm::kFlashBase + 0x131u);
        word(0x100, 0xB6722007u); // MOVS r0,#7; CPSID i
        word(0x104, 0xB662BF00u); // NOP; CPSIE i
        word(0x108, 0xBE00BF00u); // NOP; BKPT
        word(0x110, 0x47703601u); // SysTick: ADDS r6,#1; BX lr
        word(0x120, 0x34012055u); // IRQ0: MOVS r0,#85; ADDS r4,#1
        word(0x124, 0xBF004770u); // BX lr
        word(0x130, 0x47703501u); // IRQ1: ADDS r5,#1; BX lr
        Arm irq;
        irq.loadRawBinary(image);
        irq.run(2);
        irq.writeWord(Arm::REG_NVIC_ISPR, 3);
        irq.writeWord(Arm::REG_NVIC_ICPR, 2);
        irq.writeWord(Arm::REG_NVIC_ISER, 3);
        irq.writeWord(Arm::REG_NVIC_IPR, 0xC0);
        check(irq.run(2).pc == Arm::kFlashBase + 0x108u &&
              irq.readWord(Arm::REG_NVIC_ISPR) == 1 && !((irq.xpsr()) & 511u),
              "NVIC retained pending IRQ through CPSID/CPSIE, ICPR write-one-clear");
        check(irq.step() && (irq.xpsr() & 511u) == 16 && irq.reg(0) == 85 &&
              irq.reg(14) == 0xFFFFFFF9u && irq.reg(13) == sp-36 &&
              irq.readWord(sp-36) == 7 && irq.readWord(sp-12) == Arm::kFlashBase+0x108u,
              "NVIC stacks aligned MSP frame and enters IRQ0 via vector 16");
        irq.writeWord(Arm::REG_NVIC_ISPR, 2);
        check(irq.step() && (irq.xpsr() & 511u) == 17 && irq.reg(14) == 0xFFFFFFF1u &&
              irq.reg(5) == 1 && irq.step() && (irq.xpsr() & 511u) == 16,
              "NVIC higher-priority IRQ1 preempts IRQ0 and returns to handler");
        check(irq.run(8).halted && (irq.xpsr() & 511u) == 0 && irq.reg(0) == 7 &&
              irq.reg(4) == 1 && irq.reg(13) == sp && irq.readWord(Arm::REG_NVIC_ISPR) == 0,
              "BX LR exception return restores interrupted thread PC, R0 and MSP");
        irq.loadRawBinary(image);
        irq.writeWord(Arm::REG_SYST_RVR, 3);
        irq.writeWord(Arm::REG_SYST_CSR, 7);
        check(irq.run(4).sysTickCount == 1 && (irq.readWord(Arm::REG_SCB_ICSR) & (1u << 26)) &&
              irq.step() && (irq.xpsr() & 511u) == 15 && irq.reg(6) == 1,
              "SysTick TICKINT pends and enters vector 15");
        irq.writeWord(Arm::REG_SYST_CSR, 0);
        check(irq.run(6).halted && irq.reg(6) == 1 && irq.reg(13) == sp, "SysTick handler returns cleanly");
        irq.loadRawBinary(image);
        irq.writeWord(Arm::REG_NVIC_ISER, 4);
        irq.writeWord(Arm::REG_NVIC_ICER, 4);
        irq.writeWord(Arm::REG_NVIC_ISPR, 4);
        check(irq.step() && irq.readWord(Arm::REG_NVIC_ISER) == 0 &&
              irq.readWord(Arm::REG_NVIC_ISPR) == 4, "Disabled IRQ is latched without dispatch");
        irq.writeWord(Arm::REG_NVIC_ISER, 4);
        check(irq.run(1).faulted && irq.reg(13) == sp, "Invalid interrupt vector cannot corrupt stack");

        // 4h. Memory Hierarchy Simulator (L1/L2 LRU Cache + SDRAM Row-Buffer Timing)
        MemoryHierarchyConfig tiny;
        tiny.l1SizeBytes = 32; tiny.l1Ways = 1;
        tiny.l2SizeBytes = 64; tiny.l2Ways = 2;
        tiny.sdramRowBytes = 64;
        const auto lr = simulateMemoryHierarchy(tiny, {0, 4, 32, 0, 64, 32});
        check(lr.ok && lr.l1Hits == 1 && lr.l2Hits == 1 && lr.l2Misses == 4 &&
              lr.sdramRowMisses == 3 && lr.sdramRowHits == 1 && lr.totalCycles == 230,
              "Exact LRU replacement, SDRAM row conflicts and AMAT trace");
        tiny.l1Ways = SIZE_MAX;
        check(!simulateMemoryHierarchy(tiny, {0}).ok, "Reject overflowing cache geometry before allocation");
        tiny.l1Ways = 1; tiny.l2HitCycles = -1;
        check(!simulateMemoryHierarchy(tiny, {0}).ok, "Reject negative cycle latency");
        MemoryHierarchyConfig mcfg;
        std::vector<std::uint32_t> seqTrace;
        for (int pass = 0; pass < 4; ++pass) {
            for (std::uint32_t a = 0; a < 2048; a += 4) seqTrace.push_back(a);
        }
        const auto mSeq = simulateMemoryHierarchy(mcfg, seqTrace);
        std::vector<std::uint32_t> strideTrace;
        for (int i = 0; i < 512; ++i) strideTrace.push_back(static_cast<std::uint32_t>(i) * 4096u);
        const auto mStride = simulateMemoryHierarchy(mcfg, strideTrace);
        check(mSeq.ok && mSeq.l1HitRatePct > 90.0 && mStride.ok && mStride.l1HitRatePct < 5.0 &&
              mSeq.amatCycles < mStride.amatCycles * 0.2,
              "Memory Hierarchy L1/L2+SDRAM: sequential L1=" + std::to_string(mSeq.l1HitRatePct) +
                  "% (AMAT=" + std::to_string(mSeq.amatCycles) + ") vs strided AMAT=" + std::to_string(mStride.amatCycles));
    }

    // =========================================================================
    // 5. Validación con archivos REALES del Drive TEC (si existe localmente)
    // =========================================================================
    const auto driveRoot = lab::curriculum::TecResourceIndex::discoverDriveRoot();
    if (driveRoot) {
        const auto copyRoot = *driveRoot / "Tec San Carlos (copia parcial)";
        if (std::filesystem::exists(copyRoot)) {
            // 5a. VCD reales: testbench.vcd y multiplier_tb.vcd
            const auto verifS1 = copyRoot / u8"06 Electivas" / u8"Verificación Funcional de Circuitos Integrados" / u8"Videos" / u8"S1";
            const auto vcd1 = verifS1 / u8"testbench.vcd";
            const auto vcd2 = verifS1 / u8"Multiplicador_32" / u8"multiplier_tb.vcd";
            check(std::filesystem::exists(vcd1), "Drive testbench.vcd encontrado");
            check(std::filesystem::exists(vcd2), "Drive multiplier_tb.vcd encontrado");
            if (std::filesystem::exists(vcd1)) {
                auto t1 = parseVcd(readText(vcd1));
                const auto &s = t1.find("testbench.S");
                check(t1.timescale == "1ns" && t1.endTime == 50 && t1.channels.size() == 6 &&
                      s.at(0) == "000" && s.at(10) == "010" && s.at(20) == "011" &&
                      s.at(30) == "100" && s.at(40) == "110" && t1.find("testbench.uut.S").at(50) == "110",
                      "Real VCD testbench.vcd: 0,2,3,4,6 at 10 ns intervals");
            }
            if (std::filesystem::exists(vcd2)) {
                auto t2 = parseVcd(readText(vcd2));
                const auto rt = parseVcd(t2.serialize());
                check(rt.timescale == "1ps" && rt.endTime == 100000 &&
                      rt.find("multiplier_tb.uut.count").at(rt.endTime) == "011010" &&
                      rt.find("multiplier_tb.done").at(rt.endTime) == "0" &&
                      rt.find("multiplier_tb.product").at(rt.endTime) == std::string(64, '0'),
                      "Real Drive VCD ends mid-run at 100 ns (26 iterations left), not at done");
                for (const std::string net : {"clk", "rst", "start", "done"}) {
                    const auto &src = t2.find("multiplier_tb." + net);
                    const auto &top = rt.find("multiplier_tb." + net);
                    const auto &uut = rt.find("multiplier_tb.uut." + net);
                    check(src.id == top.id && top.id == uut.id && src.changes.size() == uut.changes.size() &&
                          std::equal(src.changes.begin(), src.changes.end(), uut.changes.begin(),
                                     [](const auto &a, const auto &b) { return a.time == b.time && a.value == b.value; }),
                          "Real Drive VCD preserves parent/child alias and transitions: " + net);
                }
            }

            // 5b. Verilog reales: testbench.v (con `include "suma.v"`) y multiplier_tb.v (con `include "multiplier.v"`)
            const auto tbSuma = verifS1 / u8"testbench.v";
            const auto tbMult = verifS1 / u8"Multiplicador_32" / u8"multiplier_tb.v";
            check(std::filesystem::exists(tbSuma), "Drive testbench.v encontrado");
            check(std::filesystem::exists(tbMult), "Drive multiplier_tb.v encontrado");
            if (std::filesystem::exists(tbSuma)) {
                auto r = runVerilogFile(tbSuma);
                check(r.ok && r.finished && r.backend == "native_cpp23" && r.finalSignals["S"] == 6u,
                      "Real Drive testbench.v + suma.v simulated (S=6)");
            }
            if (std::filesystem::exists(tbMult)) {
                auto r = runVerilogFile(tbMult, 2000);
                // The unedited multiplier.v assigns P <= P + 0 after its conditional
                // P <= P + M in the same clocked block. Do not substitute a corrected DUT.
                check(r.ok && r.finished && r.backend == "native_cpp23" && r.finalSignals["done"] == 1u &&
                      r.finalSignals.contains("product") && r.finalSignals.at("product") == 0u,
                      "Real Drive multiplier.v finishes with product=0, not the mathematical 3*2=6");
            }

            // 5c. RISC-V reales: fibonacci.asm (fib(7)=13) y factorial.asm (4!=24)
            const auto riscDir = copyRoot / u8"03 Sistemas Digitales" / u8"Diseño de Sistemas Digitales" / u8"Prácticas" / u8"Practice With RISC V";
            const auto fibAsm = riscDir / u8"fibonacci.asm";
            const auto facAsm = riscDir / u8"factorial.asm";
            check(std::filesystem::exists(fibAsm), "Drive fibonacci.asm encontrado");
            check(std::filesystem::exists(facAsm), "Drive factorial.asm encontrado");
            if (std::filesystem::exists(fibAsm)) {
                RiscvCpu cpu;
                std::string err;
                check(cpu.loadFile(fibAsm, err), "Real Drive fibonacci.asm assembled (" + err + ")");
                auto rr = cpu.run(50000);
                check(rr.ok && rr.halted && cpu.regByName("a0") == 13,
                      "Real Drive fibonacci.asm fib(7) == 13 (got " + std::to_string(cpu.regByName("a0")) + ")");
            }
            if (std::filesystem::exists(facAsm)) {
                RiscvCpu cpu;
                std::string err;
                check(cpu.loadFile(facAsm, err), "Real Drive factorial.asm assembled (" + err + ")");
                auto rr = cpu.run(50000);
                check(rr.ok && rr.halted && cpu.regByName("a0") == 24,
                      "Real Drive factorial.asm 4! == 24 (got " + std::to_string(cpu.regByName("a0")) + ")");
            }
        }
    }
    // No Drive resources required for synthetic RVC, RARS bitmap or breakpoint coverage.
    {
        // RISC-V RVC 16-bit Compressed ISA (assembly + raw 16-bit binary halfwords) + RARS Bitmap MMIO + Breakpoints
        {
            const std::string asmRvc = R"(
.text
main:
    c.li a0, 0
    c.li a1, 5
loop_c:
    c.add a0, a1
    c.addi a1, -1
    c.bnez a1, loop_c
    li t0, 0x10040000
    li t1, 0x00FF8040
    sw t1, 0(t0)
    li a7, 42
    li a1, 100
    ecall
    c.mv s0, a0
    li a7, 10
    ecall
)";
            RiscvCpu cpuRvc;
            std::string rvcErr;
            check(cpuRvc.assemble(asmRvc, rvcErr), "RISC-V RVC 16-bit program assembles (" + rvcErr + ")");
            // Verify 2-byte PC spacing for compressed instructions
            check(cpuRvc.program().size() >= 5 &&
                  cpuRvc.program()[1].pc == RiscvCpu::kTextBase + 2u &&
                  cpuRvc.program()[2].pc == RiscvCpu::kTextBase + 4u,
                  "RVC compressed instructions advance PC by 2 bytes");
            // Verify breakpoint stops execution cleanly before loop finishes
            cpuRvc.addBreakpoint(cpuRvc.symbols().at("loop_c"));
            auto rBp = cpuRvc.run(500);
            check(rBp.ok && rBp.hitBreakpoint && cpuRvc.pc() == cpuRvc.symbols().at("loop_c"),
                  "RISC-V breakpoint halts execution at exact target label PC");
            cpuRvc.clearBreakpoints();
            auto rFull = cpuRvc.run(500);
            check(rFull.ok && rFull.halted && cpuRvc.rvcInstructionCount() >= 10 &&
                  cpuRvc.bitmapPixel(0, 0) == 0x00FF8040u && cpuRvc.bitmapNonZeroPixels() == 1 &&
                  cpuRvc.regByName("s0") >= 0 && cpuRvc.regByName("s0") < 100,
                  "RISC-V RVC 16-bit loop + RARS Bitmap MMIO (0x10040000) + ecall 42 PRNG OK");

            // Raw 16-bit binary RVC opcodes:
            //   C.LI a0(x10), 7   -> funct3=010(2), imm[5]=0, rd=10(01010), imm[4:0]=7(00111), op=01 => 0x451D
            //   C.ADDI a0(x10), 5 -> funct3=000(0), imm[5]=0, rd=10(01010), imm[4:0]=5(00101), op=01 => 0x0515
            //   C.SLLI a0(x10), 1 -> funct3=000(0), sh[5]=0,  rd=10(01010), sh[4:0]=1(00001),  op=10 => 0x0506
            //   C.EBREAK          -> 0x9002
            RiscvCpu cpuBin;
            check(cpuBin.loadRvcBinary({0x451Du, 0x0515u, 0x0506u, 0x9002u}, rvcErr),
                  "RISC-V raw 16-bit RVC binary decoder loaded 4 compressed opcodes");
            auto rBin = cpuBin.run(50);
            check(rBin.ok && rBin.halted && cpuBin.reg(10) == 24 && cpuBin.rvcInstructionCount() == 4,
                  "RISC-V raw RVC binary execution ((7 + 5) << 1 == 24) OK");

            // RV32C reserved encodings (bit12=1 in C.SLLI / C.SRLI / C.SRAI / C.SUBW) MUST be rejected
            RiscvInstruction decOut;
            check(!RiscvCpu::decodeRvc16(0x1506u, RiscvCpu::kTextBase, decOut),
                  "RV32C decodeRvc16 rejects C.SLLI with shamt[5]=1 (0x1506)");
            check(!RiscvCpu::decodeRvc16(0x9005u, RiscvCpu::kTextBase, decOut),
                  "RV32C decodeRvc16 rejects C.SRLI with shamt[5]=1 (0x9005)");
            check(!RiscvCpu::decodeRvc16(0x9405u, RiscvCpu::kTextBase, decOut),
                  "RV32C decodeRvc16 rejects C.SRAI with shamt[5]=1 (0x9405)");
            check(!RiscvCpu::decodeRvc16(0x9C01u, RiscvCpu::kTextBase, decOut),
                  "RV32C decodeRvc16 rejects RV64C/reserved C.SUBW bit12=1 (0x9C01)");

            // .section .rodata / .section .text + c.addi4spn + reset() clearing bitmapMem_
            cpuRvc.reset();
            check(cpuRvc.bitmapNonZeroPixels() == 0 && cpuRvc.bitmapPixel(0, 0) == 0u,
                  "RISC-V reset() clears RARS Bitmap MMIO framebuffer");

            const std::string asmSec = R"(
.section .rodata
const_val:
    .word 77
.section .text
    c.addi4spn a0, sp, 16
    la t0, const_val
    lw a1, 0(t0)
    li a7, 10
    ecall
)";
            RiscvCpu cpuSec;
            std::string secErr;
            check(cpuSec.assemble(asmSec, secErr),
                  "RISC-V .section .rodata/.text + c.addi4spn assembles (" + secErr + ")");
            auto rSec = cpuSec.run(100);
            check(rSec.ok && rSec.halted &&
                  static_cast<std::uint32_t>(cpuSec.regByName("a0")) == (RiscvCpu::kStackInit + 16u) &&
                  cpuSec.regByName("a1") == 77,
                  "RISC-V .section .rodata/.text & c.addi4spn execute cleanly (a1==77, a0==sp+16)");
        }
    }

    std::cout << "[SUMMARY] digital_verilog_riscv_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
