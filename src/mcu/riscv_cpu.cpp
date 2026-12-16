#include "mcu/riscv_cpu.h"
#include "curriculum/json_text.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <string_view>

namespace lab::mcu {
namespace {

// RV32F v2.2: finite values are sign * significand * 2^scale.  Keep the
// product exact (24 x 24 bits) and round only once, including for fused ops.
// This does not change the host FP environment or depend on its FTZ/DAZ bits.
namespace rvf {
using U32 = std::uint32_t;
using U64 = std::uint64_t;
constexpr U32 sign = 0x80000000u, inf = 0x7f800000u, nan = 0x7fc00000u;
constexpr U32 nx = 1u, uf = 2u, of = 4u, dz = 8u, nv = 16u;
constexpr int rne = 0, rtz = 1, rdn = 2, rup = 3, rmm = 4, dyn = 7;
constexpr bool isNan(U32 a) { return (a & ~sign) > inf; }
constexpr bool signaling(U32 a) { return isNan(a) && !(a & 0x00400000u); }
constexpr bool isInf(U32 a) { return (a & ~sign) == inf; }
constexpr bool zero(U32 a) { return (a & ~sign) == 0; }
constexpr U32 classify(U32 a) {
    if (isNan(a)) return signaling(a) ? 0x100u : 0x200u;
    if (isInf(a)) return a & sign ? 1u : 0x80u;
    if (zero(a)) return a & sign ? 8u : 0x10u;
    if (!(a & inf)) return a & sign ? 4u : 0x20u;
    return a & sign ? 2u : 0x40u;
}
// Ordered inputs only. -0 sorts before +0 for MIN/MAX, not for comparisons.
constexpr bool less(U32 a, U32 b) {
    return ((a ^ b) & sign) ? (a & sign) != 0 : ((a & sign) ? a > b : a < b);
}

struct Finite {
    U64 mag;
    int scale;
    U32 polarity;
};
Finite decode(U32 bits) {
    const int exponent = static_cast<int>((bits >> 23) & 255u);
    const U32 mantissa = bits & 0x7fffffu;
    return exponent ? Finite{mantissa | 0x800000u, exponent - 150, bits & sign}
                    : Finite{mantissa, -149, bits & sign};
}
void normalize(Finite& f, int top) {
    const int n = top + 1 - static_cast<int>(std::bit_width(f.mag)); // f.mag != 0
    f.mag <<= n;
    f.scale -= n;
}

// Shift, retaining guard and sticky information even for very disparate exponents.
U64 rounded(U64 mag, int shift, int mode, U32 polarity, U32& flags) {
    if (shift <= 0) return mag << -shift;
    const U64 base = shift < 64 ? mag >> shift : 0;
    const U64 tail = shift < 64 ? mag - (base << shift) : mag;
    if (!tail) return base;
    flags |= nx;
    const U64 half = shift <= 64 ? U64{1} << (shift - 1) : 0;
    const bool up = (mode == rup && !polarity) || (mode == rdn && polarity) ||
        ((mode == rne || mode == rmm) && half &&
         (tail > half || (tail == half && (mode == rmm || (base & 1)))));
    return base + static_cast<unsigned>(up);
}

U32 pack(Finite f, int mode, U32& flags) {
    if (!f.mag) return f.polarity;
    const int top = static_cast<int>(std::bit_width(f.mag)) - 1;
    int exp = f.scale + top;
    U32 local = 0;
    U64 mantissa = rounded(f.mag, top - 23, mode, f.polarity, local);
    if (mantissa == 0x1000000u) { mantissa >>= 1; ++exp; }
    if (exp > 127) {
        flags |= of | nx;
        const bool clip = mode == rtz || (mode == rdn && !f.polarity) || (mode == rup && f.polarity);
        return f.polarity | (clip ? inf - 1u : inf);
    }
    if (f.scale + top < -126) {
        // Detect tininess after precision rounding with unbounded exponent,
        // then quantize the original value directly on the subnormal grid.
        local = 0;
        mantissa = rounded(f.mag, -149 - f.scale, mode, f.polarity, local);
        if (local && exp < -126) local |= uf;
        flags |= local;
        return f.polarity | static_cast<U32>(mantissa);
    }
    flags |= local;
    return f.polarity | (static_cast<U32>(exp + 127) << 23) | (static_cast<U32>(mantissa) & 0x7fffffu);
}

// A 62-bit leading position leaves space for one carry and 14 extra bits
// below even the widest product. Cancellation of nearby operands is exact.
Finite sum(Finite a, Finite b, int mode) {
    if (!a.mag && !b.mag)
        return {0, 0, a.polarity == b.polarity ? a.polarity : (mode == rdn ? sign : 0u)};
    if (!b.mag) return a;
    if (!a.mag) return b;
    normalize(a, 62);
    normalize(b, 62);
    if (a.scale < b.scale || (a.scale == b.scale && a.mag < b.mag)) std::swap(a, b);
    const int distance = a.scale - b.scale;
    const U64 aligned = distance >= 64 ? 1u :
        ((b.mag >> distance) | static_cast<U64>(((b.mag >> distance) << distance) != b.mag));
    if (a.polarity == b.polarity) a.mag += aligned;
    else a.mag -= aligned;
    if (!a.mag) a.polarity = mode == rdn ? sign : 0u;
    return a;
}

U32 toInt(U32 bits, bool uns, int mode, U32& flags) {
    const auto f = decode(bits);
    const U32 maximum = uns ? 0xffffffffu : 0x7fffffffu;
    const U32 minimum = uns ? 0 : sign;
    U32 local = 0;
    // A scale above eight implies a magnitude >= 2^32 for any normal input.
    const U64 mag = f.scale > 8 ? U64{1} << 32 : rounded(f.mag, -f.scale, mode, f.polarity, local);
    if (isNan(bits) || mag > (f.polarity ? minimum : maximum)) {
        flags |= nv; // Invalid takes precedence over inexact for FCVT.
        return f.polarity && !isNan(bits) ? minimum : maximum;
    }
    flags |= local;
    return f.polarity ? 0u - static_cast<U32>(mag) : static_cast<U32>(mag);
}

U32 arithmetic(std::string_view op, U32 x, U32 y, U32 z, int mode, U32& flags) {
    const bool root = op == "fsqrt.s";
    const bool add = op == "fadd.s" || op == "fsub.s";
    const bool fused = !add && !root && op != "fmul.s" && op != "fdiv.s";
    if (root) y = 0;
    if (!fused) z = 0;
    if (op == "fsub.s") y ^= sign;
    if (op == "fnmadd.s" || op == "fnmsub.s") x ^= sign;
    if (op == "fmsub.s" || op == "fnmadd.s") z ^= sign;
    const auto invalid = [&]() { flags |= nv; return nan; };
    if (signaling(x) || signaling(y) || signaling(z)) return invalid();
    // RISC-V requires NV for infinity * zero even with a quiet NaN addend.
    if ((fused || op == "fmul.s") && ((isInf(x) && zero(y)) || (zero(x) && isInf(y)))) return invalid();
    if (isNan(x) || isNan(y) || isNan(z)) return nan;
    auto a = decode(x), b = decode(y);
    const U32 polarity = (x ^ y) & sign;
    if (root) {
        if (zero(x)) return x;
        if (x & sign) return invalid();
        if (isInf(x)) return x;
        normalize(a, 23);
        if (a.scale % 2) { a.mag <<= 1; --a.scale; }
        const U64 radicand = a.mag << 36;
        U64 q = 0;
        for (U64 bit = U64{1} << 30; bit; bit >>= 1) {
            const U64 guess = q | bit;
            if (guess * guess <= radicand) q = guess;
        }
        if (q * q != radicand) q |= 1u;
        return pack({q, a.scale / 2 - 18, 0}, mode, flags);
    }
    if (add) {
        if (isInf(x) && isInf(y) && polarity) return invalid();
        if (isInf(x) || isInf(y)) return isInf(x) ? x : y;
        return pack(sum(a, b, mode), mode, flags);
    }
    if (op == "fdiv.s") {
        if ((zero(x) && zero(y)) || (isInf(x) && isInf(y))) return invalid();
        if (isInf(x)) return polarity | inf;
        if (zero(y)) { flags |= dz; return polarity | inf; }
        if (zero(x) || isInf(y)) return polarity;
        normalize(a, 23);
        normalize(b, 23);
        const U64 numerator = a.mag << 32;
        const U64 q = numerator / b.mag | static_cast<U64>(numerator % b.mag != 0);
        return pack({q, a.scale - b.scale - 32, polarity}, mode, flags);
    }
    if (isInf(x) || isInf(y)) {
        if (isInf(z) && (z & sign) != polarity) return invalid();
        return polarity | inf;
    }
    if (isInf(z)) return z;
    const Finite product{a.mag * b.mag, a.scale + b.scale, polarity};
    return pack(fused ? sum(product, decode(z), mode) : product, mode, flags);
}
} // namespace rvf

std::string trim(std::string s) {
    auto sp = [](unsigned char c) { return c <= ' '; };
    while (!s.empty() && sp(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && sp(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string stripComment(const std::string& line) {
    bool inStr = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"' && (i == 0 || line[i - 1] != '\\')) inStr = !inStr;
        if (!inStr && line[i] == '#') return line.substr(0, i);
        if (!inStr && i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') return line.substr(0, i);
    }
    return line;
}

std::vector<std::string> splitOperands(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    bool inStr = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '"' && (i == 0 || s[i - 1] != '\\')) inStr = !inStr;
        if (!inStr && c == ',') {
            std::string t = trim(cur);
            if (!t.empty()) out.push_back(t);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    std::string t = trim(cur);
    if (!t.empty()) out.push_back(t);
    return out;
}

bool parseIntLiteral(const std::string& raw, std::int64_t& valOut) {
    std::string s = trim(raw);
    if (s.empty()) return false;
    if (s.size() == 3 && s[0] == '\'' && s[2] == '\'') {
        valOut = static_cast<unsigned char>(s[1]);
        return true;
    }
    char* end = nullptr;
    valOut = std::strtoll(s.c_str(), &end, 0);
    return end && *end == '\0';
}

bool parseMemOperand(const std::string& op,
                     const std::map<std::string, std::int64_t>& eqvs,
                     std::int32_t& immOut,
                     int& baseRegOut) {
    auto lp = op.find('(');
    auto rp = op.rfind(')');
    if (lp == std::string::npos || rp == std::string::npos || rp <= lp + 1) return false;
    std::string immStr = trim(op.substr(0, lp));
    std::string regStr = trim(op.substr(lp + 1, rp - lp - 1));
    int r = RiscvCpu::parseRegName(regStr);
    if (r < 0) return false;
    std::int64_t imm = 0;
    if (!immStr.empty()) {
        if (auto it = eqvs.find(immStr); it != eqvs.end()) {
            imm = it->second;
        } else if (!parseIntLiteral(immStr, imm)) {
            return false;
        }
    }
    immOut = static_cast<std::int32_t>(imm);
    baseRegOut = r;
    return true;
}

std::string unescapeStringLiteral(const std::string& raw) {
    std::string s = trim(raw);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        s = s.substr(1, s.size() - 2);
    }
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            switch (s[i]) {
                case 'n': out.push_back('\n'); break;
                case 't': out.push_back('\t'); break;
                case 'r': out.push_back('\r'); break;
                case '0': out.push_back('\0'); break;
                default: out.push_back(s[i]); break;
            }
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

} // namespace

RiscvCpu::RiscvCpu() : dataMem_(kDataSize, 0), bitmapMem_(kBitmapSize, 0), stackMem_(kStackSize, 0) {
    reset();
}

const char* RiscvCpu::abiName(int index) {
    static constexpr const char* kAbi[32] = {
        "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2",
        "s0",   "s1", "a0", "a1", "a2", "a3", "a4", "a5",
        "a6",   "a7", "s2", "s3", "s4", "s5", "s6", "s7",
        "s8",   "s9", "s10","s11","t3", "t4", "t5", "t6"
    };
    return (index >= 0 && index < 32) ? kAbi[index] : "invalid";
}

int RiscvCpu::parseRegName(const std::string& raw) {
    const std::string s = toLower(trim(raw));
    if (s.empty()) return -1;
    if (s == "zero") return 0;
    if (s == "ra") return 1;
    if (s == "sp") return 2;
    if (s == "gp") return 3;
    if (s == "tp") return 4;
    if (s == "fp") return 8;
    if (s[0] == 'x' && s.size() >= 2) {
        std::int64_t idx = -1;
        if (parseIntLiteral(s.substr(1), idx) && idx >= 0 && idx < 32) return static_cast<int>(idx);
    }
    if (s[0] == 'a' && s.size() == 2 && s[1] >= '0' && s[1] <= '7') return 10 + (s[1] - '0');
    if (s[0] == 't' && s.size() == 2 && s[1] >= '0' && s[1] <= '6') {
        int n = s[1] - '0';
        return (n <= 2) ? (5 + n) : (25 + n); // t0..t2=5..7, t3..t6=28..31
    }
    if (s[0] == 's' && s.size() >= 2) {
        std::int64_t n = -1;
        if (parseIntLiteral(s.substr(1), n) && n >= 0 && n <= 11) {
            return (n <= 1) ? static_cast<int>(8 + n) : static_cast<int>(16 + n); // s0..s1=8..9, s2..s11=18..27
        }
    }
    return -1;
}

int RiscvCpu::parseFregName(const std::string& raw) {
    const std::string s = toLower(trim(raw));
    if (s.empty()) return -1;
    if (s[0] == 'f' && s.size() >= 2 && std::isdigit(static_cast<unsigned char>(s[1]))) {
        std::int64_t idx = -1;
        if (parseIntLiteral(s.substr(1), idx) && idx >= 0 && idx < 32) return static_cast<int>(idx);
    }
    if (s.rfind("ft", 0) == 0 && s.size() >= 3) {
        std::int64_t n = -1;
        if (parseIntLiteral(s.substr(2), n) && n >= 0 && n <= 11) {
            return (n <= 7) ? static_cast<int>(n) : static_cast<int>(20 + n); // ft0..7=f0..7, ft8..11=f28..31
        }
    }
    if (s.rfind("fs", 0) == 0 && s.size() >= 3) {
        std::int64_t n = -1;
        if (parseIntLiteral(s.substr(2), n) && n >= 0 && n <= 11) {
            return (n <= 1) ? static_cast<int>(8 + n) : static_cast<int>(16 + n); // fs0..1=f8..9, fs2..11=f18..27
        }
    }
    if (s.rfind("fa", 0) == 0 && s.size() == 3 && s[2] >= '0' && s[2] <= '7') {
        return 10 + (s[2] - '0');
    }
    return -1;
}

int RiscvCpu::parseCsrName(const std::string& raw) {
    const std::string s = toLower(trim(raw));
    if (s == "fflags") return 0x001;
    if (s == "frm") return 0x002;
    if (s == "fcsr") return 0x003;
    if (s == "sstatus") return 0x100;
    if (s == "sie") return 0x104;
    if (s == "stvec") return 0x105;
    if (s == "sscratch") return 0x140;
    if (s == "sepc") return 0x141;
    if (s == "scause") return 0x142;
    if (s == "stval") return 0x143;
    if (s == "sip") return 0x144;
    if (s == "satp") return 0x180;
    if (s == "mstatus") return 0x300;
    if (s == "misa") return 0x301;
    if (s == "medeleg") return 0x302;
    if (s == "mideleg") return 0x303;
    if (s == "mie") return 0x304;
    if (s == "mtvec") return 0x305;
    if (s == "mscratch") return 0x340;
    if (s == "mepc") return 0x341;
    if (s == "mcause") return 0x342;
    if (s == "mtval") return 0x343;
    if (s == "mip") return 0x344;
    if (s == "mcycle") return 0xB00;
    if (s == "minstret") return 0xB02;
    if (s == "cycle") return 0xC00;
    if (s == "instret") return 0xC02;
    std::int64_t num = -1;
    if (parseIntLiteral(s, num) && num >= 0 && num <= 0xFFF) return static_cast<int>(num);
    return -1;
}

void RiscvCpu::reset() {
    pausedAtBreakpoint_.reset();
    regs_.fill(0);
    fregs_.fill(0.0f);
    regs_[2] = static_cast<std::int32_t>(kStackInit); // sp
    regs_[3] = static_cast<std::int32_t>(kDataBase);  // gp
    pc_ = kTextBase;
    priv_ = RiscvPrivilege::Machine;
    csrs_.clear();
    // MISA: RV32IMFCSU (bit 30=RV32, I=8, M=12, F=5, C=2, S=18, U=20)
    csrs_[0x301] = 0x40141124u;
    csrs_[0x300] = 0x00001800u; // mstatus MPP=Machine
    tlb_.clear();
    bht_.fill(1); // weakly not-taken
    l1iTags_.fill(0); l1iValid_.fill(false);
    l1dTags_.fill(0); l1dValid_.fill(false);
    std::fill(stackMem_.begin(), stackMem_.end(), 0);
    std::fill(bitmapMem_.begin(), bitmapMem_.end(), 0);
    halted_ = false;
    faulted_ = false;
    heapPtr_ = kDataBase + 32768u;
    stdinPos_ = 0;
    exitCode_ = 0;
    faultMsg_.clear();
    consoleOut_.clear();
    instCount_ = 0;
    cycleCount_ = 0;
    rawForwards_ = 0;
    loadUseStalls_ = 0;
    branchFlushes_ = 0;
    divByZeroCount_ = 0;
    trapCount_ = 0;
    pageFaultCount_ = 0;
    tlbHits_ = 0;
    tlbMisses_ = 0;
    bhtPredictions_ = 0;
    bhtCorrect_ = 0;
    l1iHits_ = 0;
    l1iMisses_ = 0;
    l1dHits_ = 0;
    l1dMisses_ = 0;
    rvcInstCount_ = 0;
    rngState_ = 0x12345678u;
    pipeStages_ = {"NOP", "NOP", "NOP", "NOP", "NOP"};
    prevHasInst_ = false;
    prevRd_ = 0;
    prevWritesRd_ = false;
    prevIsLoad_ = false;
    pipeHistory_.clear();
}

float RiscvCpu::freg(int index) const {
    return (index >= 0 && index < 32) ? fregs_[static_cast<std::size_t>(index)] : 0.0f;
}

float RiscvCpu::fregByName(const std::string& name) const {
    int idx = parseFregName(name);
    return (idx >= 0) ? freg(idx) : 0.0f;
}

void RiscvCpu::setFreg(int index, float val) {
    if (index >= 0 && index < 32) fregs_[static_cast<std::size_t>(index)] = val;
}

std::uint32_t RiscvCpu::readCsr(std::uint16_t addr) const {
    if (addr == 0x001) return readCsr(0x003) & 31u;
    if (addr == 0x002) return (readCsr(0x003) >> 5) & 7u;
    if (addr == 0xB00 || addr == 0xC00) return static_cast<std::uint32_t>(cycleCount_ & 0xFFFFFFFFu);
    if (addr == 0xB02 || addr == 0xC02) return static_cast<std::uint32_t>(instCount_ & 0xFFFFFFFFu);
    if (addr == 0x100) return readCsr(0x300) & 0x000DE133u; // sstatus view of mstatus
    auto it = csrs_.find(addr);
    return (it == csrs_.end()) ? 0u : it->second;
}

void RiscvCpu::writeCsr(std::uint16_t addr, std::uint32_t val) {
    if (addr == 0x001) { csrs_[0x003] = (readCsr(0x003) & 0xe0u) | (val & 31u); return; }
    if (addr == 0x002) { csrs_[0x003] = (readCsr(0x003) & 31u) | ((val & 7u) << 5); return; }
    if (addr == 0x003) { csrs_[addr] = val & 0xffu; return; }
    if (addr == 0x301) return; // misa read-only
    if (addr == 0x100) {
        constexpr std::uint32_t kSmask = 0x000DE133u;
        csrs_[0x300] = (readCsr(0x300) & ~kSmask) | (val & kSmask);
        return;
    }
    csrs_[addr] = val;
    if (addr == 0x180) { // satp change flushes TLB
        tlb_.clear();
    }
}

bool RiscvCpu::readBytePhys(std::uint32_t addr, std::uint8_t& out) const {
    if (addr >= kDataBase && addr < kDataBase + kDataSize) {
        out = dataMem_[addr - kDataBase];
        return true;
    }
    if (addr >= kStackBase && addr < kStackBase + kStackSize) {
        out = stackMem_[addr - kStackBase];
        return true;
    }
    return false;
}

bool RiscvCpu::writeBytePhys(std::uint32_t addr, std::uint8_t val) {
    if (addr >= kDataBase && addr < kDataBase + kDataSize) {
        dataMem_[addr - kDataBase] = val;
        return true;
    }
    if (addr >= kStackBase && addr < kStackBase + kStackSize) {
        stackMem_[addr - kStackBase] = val;
        return true;
    }
    return false;
}

bool RiscvCpu::readWordPhys(std::uint32_t addr, std::uint32_t& out) const {
    std::uint8_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
    if (!readBytePhys(addr, b0) || !readBytePhys(addr + 1, b1) ||
        !readBytePhys(addr + 2, b2) || !readBytePhys(addr + 3, b3)) return false;
    out = static_cast<std::uint32_t>(b0) |
          (static_cast<std::uint32_t>(b1) << 8) |
          (static_cast<std::uint32_t>(b2) << 16) |
          (static_cast<std::uint32_t>(b3) << 24);
    return true;
}

bool RiscvCpu::translateSv32(std::uint32_t vaddr, int accessType, std::uint32_t& paddrOut, std::uint32_t& faultCauseOut) {
    // accessType: 0=fetch (cause 12), 1=load (cause 13), 2=store (cause 15)
    faultCauseOut = (accessType == 0) ? 12u : ((accessType == 2) ? 15u : 13u);
    const std::uint32_t satp = readCsr(0x180);
    const auto status = readCsr(0x300);
    auto effective = priv_;
    if (accessType != 0 && priv_ == RiscvPrivilege::Machine && (status & (1u << 17)))
        effective = static_cast<RiscvPrivilege>((status >> 11) & 3u); // MPRV applies to data only
    if (effective == RiscvPrivilege::Machine || (satp & 0x80000000u) == 0) {
        paddrOut = vaddr;
        return true;
    }

    auto checkPerm = [&](std::uint8_t flags) -> bool {
        const bool r = (flags & 0x02u) != 0;
        const bool w = (flags & 0x04u) != 0;
        const bool x = (flags & 0x08u) != 0;
        const bool u = (flags & 0x10u) != 0;
        if (!r && w) return false; // reserved invalid PTE encoding
        if (effective == RiscvPrivilege::User && !u) return false;
        const bool sum = (status & (1u << 18)) != 0, mxr = (status & (1u << 19)) != 0;
        if (effective == RiscvPrivilege::Supervisor && u && (!sum || accessType == 0)) return false;
        if (accessType == 0 && !x) return false;
        if (accessType == 1 && !r && !(mxr && x)) return false;
        if (accessType == 2 && !w) return false;
        return true;
    };

    const std::uint32_t vpn = vaddr >> 12;
    // A cached read may still require a new walk to set D on the first write.
    if (auto it = tlb_.find(vpn); it != tlb_.end() && (accessType != 2 || (it->second.flags & 0x80u))) {
        ++tlbHits_;
        if (!checkPerm(it->second.flags)) { ++pageFaultCount_; return false; }
        paddrOut = it->second.superpage
            ? ((it->second.ppn & 0xFFFFFC00u) << 12) | (vaddr & 0x003FFFFFu)
            : (it->second.ppn << 12) | (vaddr & 0x00000FFFu);
        return true;
    }

    ++tlbMisses_;
    // The virtual machine has a 32-bit physical bus. Do not alias the top
    // two bits of a 34-bit Sv32 physical address onto low memory.
    const std::uint32_t rootPpn = satp & 0x003FFFFFu;
    if (rootPpn > 0xFFFFFu) { ++pageFaultCount_; return false; }
    auto install = [&](std::uint32_t addr, std::uint32_t ppn, std::uint8_t flags, bool large) {
        const auto next = static_cast<std::uint8_t>(flags | 0x40u | (accessType == 2 ? 0x80u : 0u));
        if (ppn > 0xFFFFFu || (flags != next && !writeBytePhys(addr, next))) {
            ++pageFaultCount_;
            return false;
        }
        tlb_[vpn] = {ppn, next, large};
        paddrOut = (ppn << 12) | (vaddr & (large ? 0x003FFFFFu : 0xFFFu));
        return true;
    };
    const std::uint32_t vpn1 = (vaddr >> 22) & 0x3FFu;
    const std::uint32_t vpn0 = (vaddr >> 12) & 0x3FFu;
    std::uint32_t pte1 = 0;
    if (!readWordPhys((rootPpn << 12) + vpn1 * 4u, pte1) || (pte1 & 0x01u) == 0) {
        ++pageFaultCount_;
        return false;
    }
    const std::uint8_t f1 = static_cast<std::uint8_t>(pte1 & 0xFFu);
    if ((f1 & 0x0Eu) != 0) { // Leaf 4MB superpage
        const std::uint32_t ppn = (pte1 >> 10) & 0x003FFFFFu;
        if ((ppn & 0x3FFu) != 0 || !checkPerm(f1)) { ++pageFaultCount_; return false; }
        return install((rootPpn << 12) + vpn1 * 4u, ppn, f1, true);
    }
    if ((f1 & 0xD0u) || (pte1 >> 30)) { ++pageFaultCount_; return false; } // U/A/D reserved on pointers
    // Level 0 page table walk
    const std::uint32_t l0Base = ((pte1 >> 10) & 0x003FFFFFu) << 12;
    std::uint32_t pte0 = 0;
    if (!readWordPhys(l0Base + vpn0 * 4u, pte0) || (pte0 & 0x01u) == 0) {
        ++pageFaultCount_;
        return false;
    }
    const std::uint8_t f0 = static_cast<std::uint8_t>(pte0 & 0xFFu);
    if ((f0 & 0x0Eu) == 0 || !checkPerm(f0)) { ++pageFaultCount_; return false; }
    const std::uint32_t ppn0 = (pte0 >> 10) & 0x003FFFFFu;
    return install(l0Base + vpn0 * 4u, ppn0, f0, false);
}

bool RiscvCpu::raiseTrap(std::uint32_t cause, std::uint32_t tval, std::uint32_t& nextPcOut) {
    const std::uint32_t medeleg = readCsr(0x302);
    const std::uint32_t stvec = readCsr(0x105);
    const std::uint32_t mtvec = readCsr(0x305);
    const bool delegateToS = (priv_ != RiscvPrivilege::Machine) && (cause < 32u) &&
                             ((medeleg & (1u << cause)) != 0) && (stvec != 0);
    if (delegateToS) {
        writeCsr(0x141, pc_);    // sepc
        writeCsr(0x142, cause);  // scause
        writeCsr(0x143, tval);   // stval
        std::uint32_t ms = readCsr(0x300);
        ms = (ms & ~(1u << 8)) | ((priv_ == RiscvPrivilege::Supervisor ? 1u : 0u) << 8); // SPP
        csrs_[0x300] = (ms & ~0x22u) | ((ms & 2u) << 4); // SPIE <- SIE; SIE <- 0
        priv_ = RiscvPrivilege::Supervisor;
        nextPcOut = stvec & ~3u;
        ++trapCount_;
        return true;
    }
    if (mtvec != 0) {
        writeCsr(0x341, pc_);    // mepc
        writeCsr(0x342, cause);  // mcause
        writeCsr(0x343, tval);   // mtval
        std::uint32_t ms = readCsr(0x300);
        ms = (ms & ~(3u << 11)) | (static_cast<std::uint32_t>(priv_) << 11); // MPP
        csrs_[0x300] = (ms & ~0x88u) | ((ms & 8u) << 4); // MPIE <- MIE; MIE <- 0
        priv_ = RiscvPrivilege::Machine;
        nextPcOut = mtvec & ~3u;
        ++trapCount_;
        return true;
    }
    return false;
}

void RiscvCpu::accessL1I(std::uint32_t addr) {
    const std::size_t setIdx = (addr >> 5) & 63u;
    const std::uint32_t tag = addr >> 11;
    if (l1iValid_[setIdx] && l1iTags_[setIdx] == tag) {
        ++l1iHits_;
    } else {
        ++l1iMisses_;
        l1iValid_[setIdx] = true;
        l1iTags_[setIdx] = tag;
    }
}

void RiscvCpu::accessL1D(std::uint32_t addr) {
    const std::size_t setIdx = (addr >> 5) & 63u;
    const std::uint32_t tag = addr >> 11;
    if (l1dValid_[setIdx] && l1dTags_[setIdx] == tag) {
        ++l1dHits_;
    } else {
        ++l1dMisses_;
        l1dValid_[setIdx] = true;
        l1dTags_[setIdx] = tag;
    }
}

void RiscvCpu::updateBht(std::uint32_t pc, bool taken) {
    const std::size_t idx = (pc >> 2) & 63u;
    const bool predTaken = bht_[idx] >= 2u;
    ++bhtPredictions_;
    if (predTaken == taken) ++bhtCorrect_;
    if (taken) { if (bht_[idx] < 3u) ++bht_[idx]; }
    else { if (bht_[idx] > 0u) --bht_[idx]; }
}

std::int32_t RiscvCpu::reg(int index) const {
    if (index <= 0 || index >= 32) return 0;
    return regs_[static_cast<std::size_t>(index)];
}

std::int32_t RiscvCpu::regByName(const std::string& name) const {
    int idx = parseRegName(name);
    return (idx >= 0) ? reg(idx) : 0;
}

void RiscvCpu::setReg(int index, std::int32_t val) {
    if (index > 0 && index < 32) regs_[static_cast<std::size_t>(index)] = val;
}

bool RiscvCpu::readByte(std::uint32_t addr, std::uint8_t& out) const {
    if (addr >= kDataBase && addr < kDataBase + kDataSize) {
        out = dataMem_[addr - kDataBase];
        return true;
    }
    if (addr >= kBitmapBase && addr < kBitmapBase + kBitmapSize) {
        out = bitmapMem_[addr - kBitmapBase];
        return true;
    }
    if (addr >= kStackBase && addr < kStackBase + kStackSize) {
        out = stackMem_[addr - kStackBase];
        return true;
    }
    return false;
}

bool RiscvCpu::writeByte(std::uint32_t addr, std::uint8_t val) {
    if (addr >= kDataBase && addr < kDataBase + kDataSize) {
        dataMem_[addr - kDataBase] = val;
        return true;
    }
    if (addr >= kBitmapBase && addr < kBitmapBase + kBitmapSize) {
        bitmapMem_[addr - kBitmapBase] = val;
        return true;
    }
    if (addr >= kStackBase && addr < kStackBase + kStackSize) {
        stackMem_[addr - kStackBase] = val;
        return true;
    }
    return false;
}

std::uint32_t RiscvCpu::bitmapPixel(std::uint32_t x, std::uint32_t y) const {
    if (x >= kBitmapW || y >= kBitmapH) return 0;
    const std::size_t off = static_cast<std::size_t>((y * kBitmapW + x) * 4u);
    return static_cast<std::uint32_t>(bitmapMem_[off]) |
           (static_cast<std::uint32_t>(bitmapMem_[off + 1]) << 8) |
           (static_cast<std::uint32_t>(bitmapMem_[off + 2]) << 16) |
           (static_cast<std::uint32_t>(bitmapMem_[off + 3]) << 24);
}

std::size_t RiscvCpu::bitmapNonZeroPixels() const {
    std::size_t cnt = 0;
    for (std::uint32_t y = 0; y < kBitmapH; ++y) {
        for (std::uint32_t x = 0; x < kBitmapW; ++x) {
            if (bitmapPixel(x, y) != 0u) ++cnt;
        }
    }
    return cnt;
}

bool RiscvCpu::decodeRvc16(std::uint16_t hw, std::uint32_t pc, RiscvInstruction& out) {
    // Official RISC-V C Extension (RVC 16-bit compressed ISA, quadrants 00, 01, 10)
    const std::uint16_t quad = hw & 0x0003u;
    if (quad == 3u) return false; // 32-bit instruction, not RVC
    const std::uint16_t funct3 = (hw >> 13) & 0x07u;
    auto signExt = [](std::uint32_t val, unsigned bits) -> std::int32_t {
        const std::uint32_t mask = 1u << (bits - 1u);
        return static_cast<std::int32_t>((val ^ mask) - mask);
    };
    out = RiscvInstruction{};
    out.pc = pc;
    out.instSizeBytes = 2;

    if (quad == 0u) {
        const int rdp = 8 + static_cast<int>((hw >> 2) & 0x7u);
        const int rs1p = 8 + static_cast<int>((hw >> 7) & 0x7u);
        if (funct3 == 0u) { // C.ADDI4SPN rd', x2, nzuimm
            const std::uint32_t nzuimm = (((hw >> 6) & 1u) << 2) | (((hw >> 5) & 1u) << 3) |
                                         (((hw >> 11) & 3u) << 4) | (((hw >> 7) & 0xFu) << 6);
            if (nzuimm == 0u) return false;
            out.op = "addi"; out.rd = rdp; out.rs1 = 2; out.imm = static_cast<std::int32_t>(nzuimm);
            out.writesRd = true; out.readsRs1 = true;
            return true;
        }
        const std::uint32_t uimmLwSw = (((hw >> 6) & 1u) << 2) | (((hw >> 10) & 7u) << 3) | (((hw >> 5) & 1u) << 6);
        if (funct3 == 2u) { // C.LW rd', offset(rs1')
            out.op = "lw"; out.rd = rdp; out.rs1 = rs1p; out.imm = static_cast<std::int32_t>(uimmLwSw);
            out.writesRd = true; out.readsRs1 = true; out.isLoad = true;
            return true;
        }
        if (funct3 == 6u) { // C.SW rs2', offset(rs1')
            out.op = "sw"; out.rs2 = rdp; out.rs1 = rs1p; out.imm = static_cast<std::int32_t>(uimmLwSw);
            out.readsRs1 = true; out.readsRs2 = true; out.isStore = true;
            return true;
        }
        return false;
    }

    if (quad == 1u) {
        const int rd = static_cast<int>((hw >> 7) & 0x1Fu);
        const int rdp = 8 + static_cast<int>((hw >> 7) & 0x7u);
        const int rs2p = 8 + static_cast<int>((hw >> 2) & 0x7u);
        const std::uint32_t imm6 = (((hw >> 12) & 1u) << 5) | ((hw >> 2) & 0x1Fu);
        if (funct3 == 0u) { // C.NOP / C.ADDI
            if (rd == 0) { out.op = "nop"; return true; }
            out.op = "addi"; out.rd = rd; out.rs1 = rd; out.imm = signExt(imm6, 6);
            out.writesRd = true; out.readsRs1 = true;
            return true;
        }
        if (funct3 == 1u || funct3 == 5u) { // C.JAL (rd=1) / C.J (rd=0)
            const std::uint32_t jimm =
                (((hw >> 3) & 0x7u) << 1) | (((hw >> 11) & 1u) << 4) |
                (((hw >> 2) & 1u) << 5)   | (((hw >> 7) & 1u) << 6) |
                (((hw >> 6) & 1u) << 7)   | (((hw >> 9) & 3u) << 8) |
                (((hw >> 8) & 1u) << 10)  | (((hw >> 12) & 1u) << 11);
            const std::int32_t off = signExt(jimm, 12);
            out.op = "jal";
            out.rd = (funct3 == 1u) ? 1 : 0;
            out.imm = static_cast<std::int32_t>(pc + static_cast<std::uint32_t>(off));
            out.writesRd = (out.rd != 0);
            out.isBranchOrJump = true;
            return true;
        }
        if (funct3 == 2u) { // C.LI rd, imm6
            out.op = "li"; out.rd = rd; out.imm = signExt(imm6, 6);
            out.writesRd = (rd != 0);
            return true;
        }
        if (funct3 == 3u) {
            if (rd == 2) { // C.ADDI16SP
                const std::uint32_t nz = (((hw >> 6) & 1u) << 4) | (((hw >> 2) & 1u) << 5) |
                                         (((hw >> 5) & 1u) << 6) | (((hw >> 3) & 3u) << 7) |
                                         (((hw >> 12) & 1u) << 9);
                if (nz == 0u) return false;
                out.op = "addi"; out.rd = 2; out.rs1 = 2; out.imm = signExt(nz, 10);
                out.writesRd = true; out.readsRs1 = true;
                return true;
            }
            if (rd != 0) { // C.LUI rd, nzimm[17:12]
                if (imm6 == 0u) return false;
                out.op = "lui"; out.rd = rd; out.imm = signExt(imm6, 6);
                out.writesRd = true;
                return true;
            }
            return false;
        }
        if (funct3 == 4u) {
            const std::uint16_t sub2 = (hw >> 10) & 3u;
            const bool bit12 = ((hw >> 12) & 1u) != 0;
            if (sub2 == 0u) {
                if (bit12) return false; // RV32C: shamt[5] must be 0
                out.op = "srli"; out.rd = rdp; out.rs1 = rdp; out.imm = static_cast<std::int32_t>(imm6 & 0x1Fu); out.writesRd = true; out.readsRs1 = true; return true;
            }
            if (sub2 == 1u) {
                if (bit12) return false; // RV32C: shamt[5] must be 0
                out.op = "srai"; out.rd = rdp; out.rs1 = rdp; out.imm = static_cast<std::int32_t>(imm6 & 0x1Fu); out.writesRd = true; out.readsRs1 = true; return true;
            }
            if (sub2 == 2u) { out.op = "andi"; out.rd = rdp; out.rs1 = rdp; out.imm = signExt(imm6, 6); out.writesRd = true; out.readsRs1 = true; return true; }
            if (bit12) return false; // RV32C: bit12=1 is RV64C/reserved (C.SUBW/C.ADDW)
            const std::uint16_t alu = (hw >> 5) & 3u;
            static constexpr const char* kAlu[4] = {"sub", "xor", "or", "and"};
            out.op = kAlu[alu]; out.rd = rdp; out.rs1 = rdp; out.rs2 = rs2p;
            out.writesRd = true; out.readsRs1 = true; out.readsRs2 = true;
            return true;
        }
        if (funct3 == 6u || funct3 == 7u) { // C.BEQZ / C.BNEZ
            const std::uint32_t bimm =
                (((hw >> 3) & 3u) << 1) | (((hw >> 10) & 3u) << 3) |
                (((hw >> 2) & 1u) << 5) | (((hw >> 5) & 3u) << 6) |
                (((hw >> 12) & 1u) << 8);
            const std::int32_t off = signExt(bimm, 9);
            out.op = (funct3 == 6u) ? "beq" : "bne";
            out.rs1 = rdp; out.rs2 = 0;
            out.imm = static_cast<std::int32_t>(pc + static_cast<std::uint32_t>(off));
            out.readsRs1 = true; out.isBranchOrJump = true;
            return true;
        }
        return false;
    }

    // quad == 2
    const int rd = static_cast<int>((hw >> 7) & 0x1Fu);
    const int rs2 = static_cast<int>((hw >> 2) & 0x1Fu);
    const std::uint32_t uimm6 = (((hw >> 12) & 1u) << 5) | ((hw >> 2) & 0x1Fu);
    if (funct3 == 0u) { // C.SLLI rd, shamt
        if (rd == 0 || ((hw >> 12) & 1u) != 0) return false; // RV32C: shamt[5] must be 0
        out.op = "slli"; out.rd = rd; out.rs1 = rd; out.imm = static_cast<std::int32_t>(uimm6 & 0x1Fu);
        out.writesRd = true; out.readsRs1 = true;
        return true;
    }
    if (funct3 == 2u) { // C.LWSP rd, offset(x2)
        if (rd == 0) return false;
        const std::uint32_t off = (((hw >> 4) & 7u) << 2) | (((hw >> 12) & 1u) << 5) | (((hw >> 2) & 3u) << 6);
        out.op = "lw"; out.rd = rd; out.rs1 = 2; out.imm = static_cast<std::int32_t>(off);
        out.writesRd = true; out.readsRs1 = true; out.isLoad = true;
        return true;
    }
    if (funct3 == 4u) {
        const bool bit12 = ((hw >> 12) & 1u) != 0;
        if (!bit12) {
            if (rs2 == 0) { // C.JR rs1
                if (rd == 0) return false;
                out.op = "jalr"; out.rd = 0; out.rs1 = rd; out.imm = 0;
                out.readsRs1 = true; out.isBranchOrJump = true;
                return true;
            }
            // C.MV rd, rs2
            out.op = "mv"; out.rd = rd; out.rs1 = rs2;
            out.writesRd = (rd != 0); out.readsRs1 = true;
            return true;
        }
        if (rd == 0 && rs2 == 0) { out.op = "ebreak"; return true; }
        if (rs2 == 0) { // C.JALR rs1
            out.op = "jalr"; out.rd = 1; out.rs1 = rd; out.imm = 0;
            out.writesRd = true; out.readsRs1 = true; out.isBranchOrJump = true;
            return true;
        }
        // C.ADD rd, rs2
        out.op = "add"; out.rd = rd; out.rs1 = rd; out.rs2 = rs2;
        out.writesRd = (rd != 0); out.readsRs1 = true; out.readsRs2 = true;
        return true;
    }
    if (funct3 == 6u) { // C.SWSP rs2, offset(x2)
        const std::uint32_t off = (((hw >> 9) & 0xFu) << 2) | (((hw >> 7) & 3u) << 6);
        out.op = "sw"; out.rs2 = rs2; out.rs1 = 2; out.imm = static_cast<std::int32_t>(off);
        out.readsRs1 = true; out.readsRs2 = true; out.isStore = true;
        return true;
    }
    return false;
}

bool RiscvCpu::loadRvcBinary(const std::vector<std::uint16_t>& halfwords, std::string& errOut) {
    program_.clear();
    pcToIndex_.clear();
    symbols_.clear();
    std::fill(dataMem_.begin(), dataMem_.end(), 0);
    std::fill(bitmapMem_.begin(), bitmapMem_.end(), 0);
    reset();
    std::uint32_t pc = kTextBase;
    for (std::size_t i = 0; i < halfwords.size(); ++i) {
        RiscvInstruction ins;
        if (!decodeRvc16(halfwords[i], pc, ins)) {
            errOut = "RVC 16-bit opcode invalido en indice " + std::to_string(i);
            return false;
        }
        ins.sourceLine = static_cast<int>(i + 1);
        ins.rawText = "c." + ins.op;
        pcToIndex_[pc] = program_.size();
        program_.push_back(std::move(ins));
        pc += 2u;
    }
    pc_ = kTextBase;
    return true;
}

bool RiscvCpu::readHalf(std::uint32_t addr, std::uint16_t& out) const {
    std::uint8_t b0 = 0, b1 = 0;
    if (!readByte(addr, b0) || !readByte(addr + 1, b1)) return false;
    out = static_cast<std::uint16_t>(b0 | (static_cast<std::uint16_t>(b1) << 8));
    return true;
}

bool RiscvCpu::writeHalf(std::uint32_t addr, std::uint16_t val) {
    return writeByte(addr, static_cast<std::uint8_t>(val & 0xFFu)) &&
           writeByte(addr + 1, static_cast<std::uint8_t>((val >> 8) & 0xFFu));
}

bool RiscvCpu::readWord(std::uint32_t addr, std::uint32_t& out) const {
    std::uint8_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
    if (!readByte(addr, b0) || !readByte(addr + 1, b1) ||
        !readByte(addr + 2, b2) || !readByte(addr + 3, b3)) return false;
    out = static_cast<std::uint32_t>(b0) |
          (static_cast<std::uint32_t>(b1) << 8) |
          (static_cast<std::uint32_t>(b2) << 16) |
          (static_cast<std::uint32_t>(b3) << 24);
    return true;
}

bool RiscvCpu::writeWord(std::uint32_t addr, std::uint32_t val) {
    return writeByte(addr, static_cast<std::uint8_t>(val & 0xFFu)) &&
           writeByte(addr + 1, static_cast<std::uint8_t>((val >> 8) & 0xFFu)) &&
           writeByte(addr + 2, static_cast<std::uint8_t>((val >> 16) & 0xFFu)) &&
           writeByte(addr + 3, static_cast<std::uint8_t>((val >> 24) & 0xFFu));
}

bool RiscvCpu::readMem32(std::uint32_t addr, std::int32_t& out) const {
    std::uint32_t w = 0;
    if (!readWord(addr, w)) return false;
    out = static_cast<std::int32_t>(w);
    return true;
}

bool RiscvCpu::writeMem32(std::uint32_t addr, std::int32_t val) {
    return writeWord(addr, static_cast<std::uint32_t>(val));
}

void RiscvCpu::addBreakpoint(std::uint32_t pc) { breakpoints_.insert(pc); }
void RiscvCpu::removeBreakpoint(std::uint32_t pc) {
    breakpoints_.erase(pc);
    if (pausedAtBreakpoint_ == pc) pausedAtBreakpoint_.reset();
}
void RiscvCpu::clearBreakpoints() {
    breakpoints_.clear();
    pausedAtBreakpoint_.reset();
}

void RiscvCpu::setFault(const std::string& msg) {
    faulted_ = true;
    halted_ = true;
    faultMsg_ = msg;
}

bool RiscvCpu::executeVenusEcall(std::string* errOut) {
    // Venus uses a0 as the service ID and a1 as the first argument.
    // https://github.com/kvakil/venus/wiki/Environmental-Calls
    const auto svc = reg(10), arg = reg(11);
    const auto fail = [&](const std::string& reason) {
        setFault("ECALL Venus " + std::to_string(svc) + ": " + reason);
        if (errOut) *errOut = faultMsg_;
        return false;
    };
    switch (svc) {
        case 1:
            consoleOut_ += std::to_string(arg);
            return true;
        case 4: {
            const auto start = static_cast<std::uint32_t>(arg);
            constexpr std::uint32_t maxStringBytes = 1024;
            std::string value;
            for (std::uint32_t i = 0; i < maxStringBytes; ++i) {
                std::uint8_t ch = 0;
                if (i > std::numeric_limits<std::uint32_t>::max() - start || !readByte(start + i, ch))
                    return fail("cadena fuera de memoria");
                if (ch == 0) {
                    consoleOut_ += value;
                    return true;
                }
                value.push_back(static_cast<char>(ch));
            }
            return fail("cadena sin terminador NUL en 1024 bytes");
        }
        case 9: { // Venus Sbrk: a1 = bytes -> returns base address in a0
            if (arg < 0) return fail("sbrk tamano negativo");
            const std::uint32_t nBytes = (static_cast<std::uint32_t>(arg) + 3u) & ~3u;
            if (heapPtr_ + nBytes > kDataBase + kDataSize) return fail("sbrk sin memoria en heap");
            const std::uint32_t ptr = heapPtr_;
            heapPtr_ += nBytes;
            setReg(10, static_cast<std::int32_t>(ptr));
            return true;
        }
        case 10:
        case 17:
            exitCode_ = (svc == 17) ? arg : 0;
            halted_ = true;
            return true;
        case 11:
            if (arg < 0 || arg > 127) return fail("caracter fuera de ASCII");
            consoleOut_.push_back(static_cast<char>(arg));
            return true;
        case 34: { // Venus PrintHex
            char buf[24];
            std::snprintf(buf, sizeof(buf), "0x%08x", static_cast<std::uint32_t>(arg));
            consoleOut_ += buf;
            return true;
        }
        case 35: { // Venus PrintBin
            const std::uint32_t val = static_cast<std::uint32_t>(arg);
            std::string bits = "0b";
            for (int b = 31; b >= 0; --b) bits.push_back(((val >> b) & 1u) ? '1' : '0');
            consoleOut_ += bits;
            return true;
        }
        case 36: // Venus PrintUInt
            consoleOut_ += std::to_string(static_cast<std::uint32_t>(arg));
            return true;
        default:
            return fail("servicio no soportado en el emulador");
    }
}

bool RiscvCpu::assemble(const std::string& source, std::string& errOut) {
    errOut.clear();
    program_.clear();
    pcToIndex_.clear();
    symbols_.clear();
    std::fill(dataMem_.begin(), dataMem_.end(), 0);
    std::fill(bitmapMem_.begin(), bitmapMem_.end(), 0);
    reset();

    std::map<std::string, std::int64_t> eqvs;
    std::map<std::string, int> labelLines;
    struct PendingLine {
        int lineNum = 0;
        std::string text;
        std::uint32_t pc = 0;
    };
    std::vector<PendingLine> textLines;

    bool inData = false;
    std::uint32_t dataPtr = kDataBase;
    std::uint32_t textPtr = kTextBase;

    auto emitDataByte = [&](std::uint8_t b) {
        if (dataPtr >= kDataBase && dataPtr < kDataBase + kDataSize) {
            dataMem_[dataPtr - kDataBase] = b;
        }
        ++dataPtr;
    };

    std::istringstream iss(source);
    std::string rawLine;
    int lineNum = 0;
    while (std::getline(iss, rawLine)) {
        ++lineNum;
        std::string s = trim(stripComment(rawLine));
        if (s.empty()) continue;

        // Extraer etiquetas al inicio de la línea (label: ...)
        while (true) {
            auto colon = s.find(':');
            if (colon == std::string::npos) break;
            // Verificar que ':' no esté dentro de comillas
            auto quote = s.find('"');
            if (quote != std::string::npos && quote < colon) break;
            std::string lbl = trim(s.substr(0, colon));
            if (lbl.empty() || lbl.find(' ') != std::string::npos) break;
            const auto [first, inserted] = labelLines.emplace(lbl, lineNum);
            if (!inserted) {
                errOut = "Linea " + std::to_string(lineNum) + ": etiqueta duplicada '" + lbl +
                         "' (definida en linea " + std::to_string(first->second) + ")";
                symbols_.clear();
                std::fill(dataMem_.begin(), dataMem_.end(), 0);
                return false;
            }
            symbols_.emplace(lbl, inData ? dataPtr : textPtr);
            s = trim(s.substr(colon + 1));
            if (s.empty()) break;
        }
        if (s.empty()) continue;

        // Directivas
        if (s[0] == '.') {
            std::istringstream ds(s);
            std::string dir;
            ds >> dir;
            std::string rest;
            std::getline(ds, rest);
            rest = trim(rest);
            const std::string dl = toLower(dir);
            if (dl == ".data" || dl == ".rodata" || dl == ".bss") { inData = true; continue; }
            if (dl == ".text") { inData = false; continue; }
            if (dl == ".section") {
                std::string secName = rest;
                const auto sep = secName.find_first_of(" ,\t");
                if (sep != std::string::npos) secName = secName.substr(0, sep);
                secName = toLower(trim(secName));
                if (secName.starts_with(".text")) inData = false;
                else if (secName.starts_with(".data") || secName.starts_with(".rodata") ||
                         secName.starts_with(".sdata") || secName.starts_with(".sbss") ||
                         secName.starts_with(".bss")) inData = true;
                continue;
            }
            if (dl == ".globl" || dl == ".global" || dl == ".extern" ||
                dl == ".align" || dl == ".balign" || dl == ".p2align") { continue; }
            if (dl == ".eqv") {
                auto ops = splitOperands(rest);
                if (ops.size() < 2) {
                    std::istringstream es(rest);
                    std::string k, v;
                    if (es >> k >> v) {
                        std::int64_t num = 0;
                        if (parseIntLiteral(v, num)) eqvs[k] = num;
                    }
                } else {
                    std::int64_t num = 0;
                    if (parseIntLiteral(ops[1], num)) eqvs[ops[0]] = num;
                }
                continue;
            }
            if (inData) {
                if (dl == ".word") {
                    while ((dataPtr & 3u) != 0) emitDataByte(0);
                    for (const auto& tok : splitOperands(rest)) {
                        std::int64_t v = 0;
                        if (!parseIntLiteral(tok, v) && eqvs.count(tok)) v = eqvs[tok];
                        std::uint32_t u = static_cast<std::uint32_t>(v);
                        emitDataByte(static_cast<std::uint8_t>(u & 0xFFu));
                        emitDataByte(static_cast<std::uint8_t>((u >> 8) & 0xFFu));
                        emitDataByte(static_cast<std::uint8_t>((u >> 16) & 0xFFu));
                        emitDataByte(static_cast<std::uint8_t>((u >> 24) & 0xFFu));
                    }
                } else if (dl == ".half") {
                    while ((dataPtr & 1u) != 0) emitDataByte(0);
                    for (const auto& tok : splitOperands(rest)) {
                        std::int64_t v = 0; parseIntLiteral(tok, v);
                        std::uint16_t u = static_cast<std::uint16_t>(v);
                        emitDataByte(static_cast<std::uint8_t>(u & 0xFFu));
                        emitDataByte(static_cast<std::uint8_t>((u >> 8) & 0xFFu));
                    }
                } else if (dl == ".byte") {
                    for (const auto& tok : splitOperands(rest)) {
                        std::int64_t v = 0; parseIntLiteral(tok, v);
                        emitDataByte(static_cast<std::uint8_t>(v & 0xFF));
                    }
                } else if (dl == ".space" || dl == ".zero") {
                    std::int64_t cnt = 0; parseIntLiteral(rest, cnt);
                    for (std::int64_t k = 0; k < std::clamp<std::int64_t>(cnt, 0, 16384); ++k) emitDataByte(0);
                } else if (dl == ".float") {
                    while ((dataPtr & 3u) != 0) emitDataByte(0);
                    for (const auto& tok : splitOperands(rest)) {
                        float fv = std::strtof(tok.c_str(), nullptr);
                        std::uint32_t u = std::bit_cast<std::uint32_t>(fv);
                        emitDataByte(static_cast<std::uint8_t>(u & 0xFFu));
                        emitDataByte(static_cast<std::uint8_t>((u >> 8) & 0xFFu));
                        emitDataByte(static_cast<std::uint8_t>((u >> 16) & 0xFFu));
                        emitDataByte(static_cast<std::uint8_t>((u >> 24) & 0xFFu));
                    }
                } else if (dl == ".asciiz" || dl == ".string" || dl == ".ascii") {
                    std::string str = unescapeStringLiteral(rest);
                    for (unsigned char ch : str) emitDataByte(ch);
                    if (dl != ".ascii") emitDataByte(0);
                }
            }
            continue;
        }

        if (!inData) {
            std::istringstream cs(s);
            std::string firstTok;
            cs >> firstTok;
            const std::string fl = toLower(firstTok);
            const std::uint32_t stepBytes = fl.starts_with("c.") ? 2u : 4u;
            textLines.push_back({lineNum, s, textPtr});
            textPtr += stepBytes;
        }
    }

    auto resolveImmOrSym = [&](const std::string& tok, std::int32_t& out) -> bool {
        std::string t = trim(tok);
        if (auto it = eqvs.find(t); it != eqvs.end()) {
            out = static_cast<std::int32_t>(it->second);
            return true;
        }
        if (auto it = symbols_.find(t); it != symbols_.end()) {
            out = static_cast<std::int32_t>(it->second);
            return true;
        }
        std::int64_t v = 0;
        if (parseIntLiteral(t, v)) {
            out = static_cast<std::int32_t>(v);
            return true;
        }
        return false;
    };

    // Segunda pasada: decodificar instrucciones y resolver etiquetas
    for (const auto& pl : textLines) {
        std::istringstream ls(pl.text);
        std::string mnem;
        ls >> mnem;
        std::string rest;
        std::getline(ls, rest);
        const std::string op = toLower(mnem);
        const auto ops = splitOperands(rest);

        RiscvInstruction ins;
        ins.pc = pl.pc;
        ins.sourceLine = pl.lineNum;
        ins.rawText = pl.text;
        ins.op = op;
        if (op.starts_with("c.")) {
            ins.instSizeBytes = 2;
        }

        auto needOps = [&](std::size_t n) -> bool {
            if (ops.size() < n) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": operandos insuficientes para '" + op + "'";
                return false;
            }
            return true;
        };
        auto needReg = [&](const std::string& tok, int& out) -> bool {
            out = parseRegName(tok);
            if (out < 0) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": registro invalido '" + tok + "'";
                return false;
            }
            return true;
        };
        auto needTarget = [&](const std::string& tok, std::int32_t& addrOut) -> bool {
            if (auto it = symbols_.find(tok); it != symbols_.end()) {
                ins.targetLabel = tok;
                addrOut = static_cast<std::int32_t>(it->second);
                return true;
            }
            std::int64_t rel = 0;
            if (parseIntLiteral(tok, rel)) {
                addrOut = static_cast<std::int32_t>(static_cast<std::int64_t>(pl.pc) + rel);
                return true;
            }
            errOut = "Linea " + std::to_string(pl.lineNum) + ": etiqueta desconocida '" + tok + "'";
            return false;
        };

        if (op == "nop" || op == "c.nop" || op == "ecall" || op == "ebreak" || op == "c.ebreak" ||
            op == "mret" || op == "sret" || op == "sfence.vma") {
            if (op == "c.nop") ins.op = "nop";
            else if (op == "c.ebreak") ins.op = "ebreak";
            if (op == "mret" || op == "sret") ins.isBranchOrJump = true;
        } else if (op == "c.mv") {
            if (!needOps(2) || !needReg(ops[0], ins.rd) || !needReg(ops[1], ins.rs1)) return false;
            ins.op = "mv"; ins.writesRd = (ins.rd != 0); ins.readsRs1 = true;
        } else if (op == "c.li") {
            if (!needOps(2) || !needReg(ops[0], ins.rd) || !resolveImmOrSym(ops[1], ins.imm)) return false;
            ins.op = "li"; ins.writesRd = (ins.rd != 0);
        } else if (op == "c.lui") {
            if (!needOps(2) || !needReg(ops[0], ins.rd) || !resolveImmOrSym(ops[1], ins.imm)) return false;
            ins.op = "lui"; ins.writesRd = (ins.rd != 0);
        } else if (op == "c.addi" || op == "c.slli" || op == "c.srli" || op == "c.srai" || op == "c.andi") {
            if (!needOps(2) || !needReg(ops[0], ins.rd) || !resolveImmOrSym(ops[1], ins.imm)) return false;
            ins.op = op.substr(2); ins.rs1 = ins.rd; ins.writesRd = (ins.rd != 0); ins.readsRs1 = true;
        } else if (op == "c.addi16sp") {
            if (!needOps(1) || !resolveImmOrSym(ops.back(), ins.imm)) return false;
            ins.op = "addi"; ins.rd = 2; ins.rs1 = 2; ins.writesRd = true; ins.readsRs1 = true;
        } else if (op == "c.addi4spn") {
            if (ops.size() == 3) {
                int spReg = 0;
                if (!needReg(ops[0], ins.rd) || !needReg(ops[1], spReg) || spReg != 2 || !resolveImmOrSym(ops[2], ins.imm)) {
                    if (errOut.empty()) errOut = "Linea " + std::to_string(pl.lineNum) + ": c.addi4spn requiere sp como segundo operando";
                    return false;
                }
            } else if (ops.size() == 2) {
                if (!needReg(ops[0], ins.rd) || !resolveImmOrSym(ops[1], ins.imm)) return false;
            } else {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": c.addi4spn espera 2 o 3 operandos";
                return false;
            }
            if (ins.imm == 0 || (ins.imm & 3) != 0) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": c.addi4spn requiere nzuimm multiplo de 4 no nulo";
                return false;
            }
            ins.op = "addi"; ins.rs1 = 2; ins.writesRd = (ins.rd != 0); ins.readsRs1 = true;
        } else if (op == "c.add" || op == "c.sub" || op == "c.and" || op == "c.or" || op == "c.xor") {
            if (!needOps(2) || !needReg(ops[0], ins.rd) || !needReg(ops[1], ins.rs2)) return false;
            ins.op = op.substr(2); ins.rs1 = ins.rd;
            ins.writesRd = (ins.rd != 0); ins.readsRs1 = true; ins.readsRs2 = true;
        } else if (op == "c.lw" || op == "c.lwsp") {
            if (!needOps(2) || !needReg(ops[0], ins.rd)) return false;
            if (ops[1].find('(') != std::string::npos) {
                if (!parseMemOperand(ops[1], eqvs, ins.imm, ins.rs1)) return false;
            } else {
                ins.rs1 = 2;
                if (!resolveImmOrSym(ops[1], ins.imm)) return false;
            }
            ins.op = "lw"; ins.writesRd = (ins.rd != 0); ins.readsRs1 = true; ins.isLoad = true;
        } else if (op == "c.sw" || op == "c.swsp") {
            if (!needOps(2) || !needReg(ops[0], ins.rs2)) return false;
            if (ops[1].find('(') != std::string::npos) {
                if (!parseMemOperand(ops[1], eqvs, ins.imm, ins.rs1)) return false;
            } else {
                ins.rs1 = 2;
                if (!resolveImmOrSym(ops[1], ins.imm)) return false;
            }
            ins.op = "sw"; ins.readsRs1 = true; ins.readsRs2 = true; ins.isStore = true;
        } else if (op == "c.j" || op == "c.jal") {
            if (!needOps(1) || !needTarget(ops[0], ins.imm)) return false;
            ins.op = "jal"; ins.rd = (op == "c.jal") ? 1 : 0;
            ins.writesRd = (ins.rd != 0); ins.isBranchOrJump = true;
        } else if (op == "c.jr" || op == "c.jalr") {
            if (!needOps(1) || !needReg(ops[0], ins.rs1)) return false;
            ins.op = "jalr"; ins.rd = (op == "c.jalr") ? 1 : 0; ins.imm = 0;
            ins.writesRd = (ins.rd != 0); ins.readsRs1 = true; ins.isBranchOrJump = true;
        } else if (op == "c.beqz" || op == "c.bnez") {
            if (!needOps(2) || !needReg(ops[0], ins.rs1) || !needTarget(ops[1], ins.imm)) return false;
            ins.op = (op == "c.beqz") ? "beq" : "bne"; ins.rs2 = 0;
            ins.readsRs1 = true; ins.isBranchOrJump = true;
        } else if (op == "csrrw" || op == "csrrs" || op == "csrrc") {
            if (!needOps(3) || !needReg(ops[0], ins.rd) || !needReg(ops[2], ins.rs1)) return false;
            int csr = parseCsrName(ops[1]);
            if (csr < 0) { errOut = "Linea " + std::to_string(pl.lineNum) + ": CSR invalido '" + ops[1] + "'"; return false; }
            ins.csrAddr = static_cast<std::uint16_t>(csr);
            ins.writesRd = (ins.rd != 0); ins.readsRs1 = true;
        } else if (op == "csrrwi" || op == "csrrsi" || op == "csrrci") {
            if (!needOps(3) || !needReg(ops[0], ins.rd) || !resolveImmOrSym(ops[2], ins.imm)) return false;
            int csr = parseCsrName(ops[1]);
            if (csr < 0) { errOut = "Linea " + std::to_string(pl.lineNum) + ": CSR invalido '" + ops[1] + "'"; return false; }
            ins.csrAddr = static_cast<std::uint16_t>(csr);
            ins.writesRd = (ins.rd != 0);
        } else if (op == "csrr") {
            if (!needOps(2) || !needReg(ops[0], ins.rd)) return false;
            int csr = parseCsrName(ops[1]);
            if (csr < 0) { errOut = "Linea " + std::to_string(pl.lineNum) + ": CSR invalido '" + ops[1] + "'"; return false; }
            ins.op = "csrrs"; ins.csrAddr = static_cast<std::uint16_t>(csr); ins.rs1 = 0; ins.writesRd = (ins.rd != 0);
        } else if (op == "csrw" || op == "csrs" || op == "csrc") {
            if (!needOps(2) || !needReg(ops[1], ins.rs1)) return false;
            int csr = parseCsrName(ops[0]);
            if (csr < 0) { errOut = "Linea " + std::to_string(pl.lineNum) + ": CSR invalido '" + ops[0] + "'"; return false; }
            ins.op = (op == "csrw") ? "csrrw" : ((op == "csrs") ? "csrrs" : "csrrc");
            ins.csrAddr = static_cast<std::uint16_t>(csr); ins.rd = 0; ins.readsRs1 = true;
        } else if (op == "flw") {
            if (!needOps(2)) return false;
            ins.rd = parseFregName(ops[0]);
            if (ins.rd < 0) { errOut = "Linea " + std::to_string(pl.lineNum) + ": registro FP invalido '" + ops[0] + "'"; return false; }
            if (ops[1].find('(') != std::string::npos) {
                if (!parseMemOperand(ops[1], eqvs, ins.imm, ins.rs1)) return false;
                ins.readsRs1 = true;
            } else {
                ins.rs1 = 0;
                if (!resolveImmOrSym(ops[1], ins.imm)) return false;
            }
            ins.isLoad = true;
            ins.fpWrites = true;
        } else if (op == "fsw") {
            if (!needOps(2)) return false;
            ins.rs2 = parseFregName(ops[0]);
            if (ins.rs2 < 0) { errOut = "Linea " + std::to_string(pl.lineNum) + ": registro FP invalido '" + ops[0] + "'"; return false; }
            if (ops[1].find('(') != std::string::npos) {
                if (!parseMemOperand(ops[1], eqvs, ins.imm, ins.rs1)) return false;
                ins.readsRs1 = true;
            } else {
                ins.rs1 = 0;
                if (!resolveImmOrSym(ops[1], ins.imm)) return false;
            }
            ins.isStore = true;
            ins.fpReads = 1u << ins.rs2;
        } else if (op == "frcsr" || op == "frflags" || op == "frrm") {
            if (!needOps(1) || !needReg(ops[0], ins.rd)) return false;
            ins.op = "csrrs";
            ins.csrAddr = op == "frcsr" ? 3 : op == "frrm" ? 2 : 1;
            ins.writesRd = ins.rd != 0;
        } else if (op == "fscsr" || op == "fsflags" || op == "fsrm" ||
                   op == "fsflagsi" || op == "fsrmi") {
            if (!needOps(1) || ops.size() > 2) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": se esperaba [rd,] valor para " + op;
                return false;
            }
            if (ops.size() == 2 && !needReg(ops[0], ins.rd)) return false;
            ins.writesRd = ins.rd != 0;
            ins.csrAddr = op == "fscsr" ? 3 : op.starts_with("fsrm") ? 2 : 1;
            if (op.back() == 'i') {
                if (!resolveImmOrSym(ops.back(), ins.imm) || ins.imm < 0 || ins.imm > 31) {
                    errOut = "Linea " + std::to_string(pl.lineNum) + ": inmediato CSR fuera de 0..31";
                    return false;
                }
                ins.op = "csrrwi";
            } else {
                if (!needReg(ops.back(), ins.rs1)) return false;
                ins.readsRs1 = true;
                ins.op = "csrrw";
            }
        } else if (op == "fadd.s" || op == "fsub.s" || op == "fmul.s" || op == "fdiv.s" ||
                   op == "fmadd.s" || op == "fmsub.s" || op == "fnmadd.s" || op == "fnmsub.s" ||
                   op == "fmin.s" || op == "fmax.s" || op == "fsgnj.s" || op == "fsgnjn.s" ||
                   op == "fsgnjx.s" || op == "feq.s" || op == "flt.s" || op == "fle.s" ||
                   op == "fsqrt.s" || op == "fmv.s" || op == "fneg.s" || op == "fabs.s" ||
                   op == "fmv.x.w" || op == "fmv.w.x" || op == "fclass.s" || op == "fcvt.w.s" ||
                   op == "fcvt.wu.s" || op == "fcvt.s.w" || op == "fcvt.s.wu") {
            const bool fused = op == "fmadd.s" || op == "fmsub.s" || op == "fnmadd.s" || op == "fnmsub.s";
            const bool compare = op == "feq.s" || op == "flt.s" || op == "fle.s";
            const bool integerDest = compare || op == "fmv.x.w" || op == "fclass.s" || op.starts_with("fcvt.w");
            const bool integerSource = op == "fmv.w.x" || op.starts_with("fcvt.s.");
            const bool binary = op == "fadd.s" || op == "fsub.s" || op == "fmul.s" || op == "fdiv.s";
            const bool usesRounding = fused || binary || op == "fsqrt.s" || op.starts_with("fcvt.");
            const std::size_t count = fused ? 4u :
                (binary || compare || op == "fmin.s" || op == "fmax.s" || op.starts_with("fsgnj")) ? 3u : 2u;
            if (!needOps(count)) return false;
            if (ops.size() > count + (usesRounding ? 1u : 0u)) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": operandos extra para " + op;
                return false;
            }
            if (usesRounding) {
                const auto rm = ops.size() == count ? "dyn" : toLower(ops.back());
                if (rm == "rne") ins.rounding = rvf::rne;
                else if (rm == "rtz") ins.rounding = rvf::rtz;
                else if (rm == "rdn") ins.rounding = rvf::rdn;
                else if (rm == "rup") ins.rounding = rvf::rup;
                else if (rm == "rmm") ins.rounding = rvf::rmm;
                else if (rm == "dyn") ins.rounding = rvf::dyn;
                else {
                    errOut = "Linea " + std::to_string(pl.lineNum) + ": redondeo FP invalido '" + rm + "'";
                    return false;
                }
            }
            ins.rd = integerDest ? parseRegName(ops[0]) : parseFregName(ops[0]);
            ins.rs1 = integerSource ? parseRegName(ops[1]) : parseFregName(ops[1]);
            if (count >= 3) ins.rs2 = parseFregName(ops[2]);
            if (fused) ins.rs3 = parseFregName(ops[3]);
            if (ins.rd < 0 || ins.rs1 < 0 || ins.rs2 < 0 || ins.rs3 < 0) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": registro invalido para " + op;
                return false;
            }
            ins.writesRd = integerDest && ins.rd != 0;
            ins.fpWrites = !integerDest;
            ins.readsRs1 = integerSource;
            if (!integerSource) ins.fpReads |= 1u << ins.rs1;
            if (count >= 3) ins.fpReads |= 1u << ins.rs2;
            if (fused) ins.fpReads |= 1u << ins.rs3;
        } else if (op == "ret") {
            ins.op = "jalr"; ins.rd = 0; ins.rs1 = 1; ins.imm = 0;
            ins.readsRs1 = true; ins.isBranchOrJump = true;
        } else if (op == "jr") {
            if (!needOps(1) || !needReg(ops[0], ins.rs1)) return false;
            ins.op = "jalr"; ins.rd = 0; ins.imm = 0;
            ins.readsRs1 = true; ins.isBranchOrJump = true;
        } else if (op == "j" || op == "tail") {
            if (!needOps(1) || !needTarget(ops[0], ins.imm)) return false;
            ins.op = "jal"; ins.rd = 0; ins.isBranchOrJump = true;
        } else if (op == "call") {
            if (!needOps(1) || !needTarget(ops[0], ins.imm)) return false;
            ins.op = "jal"; ins.rd = 1; ins.writesRd = true; ins.isBranchOrJump = true;
        } else if (op == "jal") {
            if (ops.size() == 1) {
                ins.rd = 1; ins.writesRd = true;
                if (!needTarget(ops[0], ins.imm)) return false;
            } else {
                if (!needOps(2) || !needReg(ops[0], ins.rd) || !needTarget(ops[1], ins.imm)) return false;
                ins.writesRd = (ins.rd != 0);
            }
            ins.isBranchOrJump = true;
        } else if (op == "jalr") {
            if (ops.size() == 1) {
                ins.rd = 1; ins.writesRd = true;
                if (!needReg(ops[0], ins.rs1)) return false;
                ins.imm = 0;
            } else if (ops.size() == 2 && ops[1].find('(') != std::string::npos) {
                if (!needReg(ops[0], ins.rd)) return false;
                if (!parseMemOperand(ops[1], eqvs, ins.imm, ins.rs1)) {
                    errOut = "Linea " + std::to_string(pl.lineNum) + ": operando jalr invalido";
                    return false;
                }
                ins.writesRd = (ins.rd != 0);
            } else {
                if (!needOps(3) || !needReg(ops[0], ins.rd) || !needReg(ops[1], ins.rs1)) return false;
                if (!resolveImmOrSym(ops[2], ins.imm)) {
                    errOut = "Linea " + std::to_string(pl.lineNum) + ": inmediato jalr invalido";
                    return false;
                }
                ins.writesRd = (ins.rd != 0);
            }
            ins.readsRs1 = true; ins.isBranchOrJump = true;
        } else if (op == "li" || op == "la" || op == "lla") {
            if (!needOps(2) || !needReg(ops[0], ins.rd)) return false;
            if (!resolveImmOrSym(ops[1], ins.imm)) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": valor invalido '" + ops[1] + "'";
                return false;
            }
            ins.op = "li"; ins.writesRd = (ins.rd != 0);
        } else if (op == "lui" || op == "auipc") {
            if (!needOps(2) || !needReg(ops[0], ins.rd)) return false;
            if (!resolveImmOrSym(ops[1], ins.imm)) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": inmediato invalido '" + ops[1] + "'";
                return false;
            }
            ins.writesRd = (ins.rd != 0);
        } else if (op == "mv" || op == "not" || op == "neg" || op == "seqz" || op == "snez" || op == "sltz" || op == "sgtz") {
            if (!needOps(2) || !needReg(ops[0], ins.rd) || !needReg(ops[1], ins.rs1)) return false;
            ins.writesRd = (ins.rd != 0); ins.readsRs1 = true;
        } else if (op == "rdtime") {
            if (!needOps(1) || !needReg(ops[0], ins.rd)) return false;
            ins.writesRd = (ins.rd != 0);
        } else if (op == "add" || op == "sub" || op == "sll" || op == "slt" || op == "sltu" ||
                   op == "xor" || op == "srl" || op == "sra" || op == "or" || op == "and" ||
                   op == "mul" || op == "mulh" || op == "mulhsu" || op == "mulhu" ||
                   op == "div" || op == "divu" || op == "rem" || op == "remu") {
            if (!needOps(3) || !needReg(ops[0], ins.rd) || !needReg(ops[1], ins.rs1) || !needReg(ops[2], ins.rs2)) return false;
            ins.writesRd = (ins.rd != 0); ins.readsRs1 = true; ins.readsRs2 = true;
        } else if (op == "addi" || op == "slti" || op == "sltiu" || op == "xori" ||
                   op == "ori" || op == "andi" || op == "slli" || op == "srli" || op == "srai") {
            if (!needOps(3) || !needReg(ops[0], ins.rd) || !needReg(ops[1], ins.rs1)) return false;
            if (!resolveImmOrSym(ops[2], ins.imm)) {
                errOut = "Linea " + std::to_string(pl.lineNum) + ": inmediato invalido '" + ops[2] + "'";
                return false;
            }
            ins.writesRd = (ins.rd != 0); ins.readsRs1 = true;
        } else if (op == "lb" || op == "lh" || op == "lw" || op == "lbu" || op == "lhu") {
            if (!needOps(2) || !needReg(ops[0], ins.rd)) return false;
            if (ops[1].find('(') != std::string::npos) {
                if (!parseMemOperand(ops[1], eqvs, ins.imm, ins.rs1)) {
                    errOut = "Linea " + std::to_string(pl.lineNum) + ": direccion de carga invalida '" + ops[1] + "'";
                    return false;
                }
                ins.readsRs1 = true;
            } else {
                // Pseudo lw rd, symbol
                ins.rs1 = 0;
                if (!resolveImmOrSym(ops[1], ins.imm)) {
                    errOut = "Linea " + std::to_string(pl.lineNum) + ": simbolo de carga invalido '" + ops[1] + "'";
                    return false;
                }
            }
            ins.writesRd = (ins.rd != 0); ins.isLoad = true;
        } else if (op == "sb" || op == "sh" || op == "sw") {
            if (!needOps(2) || !needReg(ops[0], ins.rs2)) return false;
            if (ops[1].find('(') != std::string::npos) {
                if (!parseMemOperand(ops[1], eqvs, ins.imm, ins.rs1)) {
                    errOut = "Linea " + std::to_string(pl.lineNum) + ": direccion de escritura invalida '" + ops[1] + "'";
                    return false;
                }
                ins.readsRs1 = true;
            } else {
                // Pseudo RARS: sw rs, symbol, tmp
                ins.rs1 = 0;
                if (!resolveImmOrSym(ops[1], ins.imm)) {
                    errOut = "Linea " + std::to_string(pl.lineNum) + ": simbolo de escritura invalido '" + ops[1] + "'";
                    return false;
                }
            }
            ins.readsRs2 = true; ins.isStore = true;
        } else if (op == "beq" || op == "bne" || op == "blt" || op == "bge" || op == "bltu" || op == "bgeu" ||
                   op == "bgt" || op == "ble" || op == "bgtu" || op == "bleu") {
            if (!needOps(3) || !needReg(ops[0], ins.rs1) || !needReg(ops[1], ins.rs2) || !needTarget(ops[2], ins.imm)) return false;
            ins.readsRs1 = true; ins.readsRs2 = true; ins.isBranchOrJump = true;
        } else if (op == "beqz" || op == "bnez" || op == "blez" || op == "bgez" || op == "bltz" || op == "bgtz") {
            if (!needOps(2) || !needReg(ops[0], ins.rs1) || !needTarget(ops[1], ins.imm)) return false;
            ins.rs2 = 0; ins.readsRs1 = true; ins.isBranchOrJump = true;
        } else {
            errOut = "Linea " + std::to_string(pl.lineNum) + ": opcode RISC-V no soportado o invalido '" + mnem + "'";
            return false;
        }

        pcToIndex_[ins.pc] = program_.size();
        program_.push_back(std::move(ins));
    }

    // Punto de entrada: etiqueta 'main' si existe, si no kTextBase
    if (auto it = symbols_.find("main"); it != symbols_.end() && pcToIndex_.count(it->second)) {
        pc_ = it->second;
    } else {
        pc_ = kTextBase;
    }
    return true;
}

bool RiscvCpu::loadFile(const std::filesystem::path& path, std::string& errOut) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        errOut = "No se pudo abrir archivo RISC-V: " + path.filename().string();
        return false;
    }
    std::ostringstream os;
    os << ifs.rdbuf();
    return assemble(os.str(), errOut);
}

void RiscvCpu::advancePipeline(const RiscvInstruction& cur, bool branchTaken) {
    std::string hazard = "NONE";
    const bool depRs1 = cur.readsRs1 && cur.rs1 != 0 && cur.rs1 == prevRd_;
    const bool depRs2 = cur.readsRs2 && cur.rs2 != 0 && cur.rs2 == prevRd_;

    const bool depFp = prevRd_ >= 32 && (cur.fpReads & (1u << (prevRd_ - 32)));
    if (prevHasInst_ && prevWritesRd_ && (depRs1 || depRs2 || depFp)) {
        if (prevIsLoad_) {
            hazard = "LOAD_USE_STALL";
            ++loadUseStalls_;
            ++cycleCount_; // burbuja de 1 ciclo
        } else {
            hazard = "RAW_FORWARD";
            ++rawForwards_;
        }
    }
    if (branchTaken) {
        if (hazard == "NONE") hazard = "BRANCH_FLUSH";
        ++branchFlushes_;
        ++cycleCount_; // penalización de vaciado
    }

    // Desplazar etapas WB <- MEM <- EX <- ID <- IF
    pipeStages_[4] = pipeStages_[3];
    pipeStages_[3] = pipeStages_[2];
    pipeStages_[2] = pipeStages_[1];
    pipeStages_[1] = pipeStages_[0];
    pipeStages_[0] = cur.op;

    ++cycleCount_;
    if (pipeHistory_.size() < 128) {
        pipeHistory_.push_back({
            cycleCount_,
            pipeStages_[0], pipeStages_[1], pipeStages_[2], pipeStages_[3], pipeStages_[4],
            hazard
        });
    }

    prevHasInst_ = true;
    prevRd_ = cur.fpWrites ? 32 + cur.rd : cur.rd;
    prevWritesRd_ = cur.fpWrites || (cur.writesRd && cur.rd != 0);
    prevIsLoad_ = cur.isLoad;
}

bool RiscvCpu::step(std::string* errOut) {
    pausedAtBreakpoint_.reset();
    if (halted_) return false;
    accessL1I(pc_);
    auto it = pcToIndex_.find(pc_);
    if (it == pcToIndex_.end()) {
        // Fin natural del programa al superar la última instrucción (ej. etiqueta end:/Exit:)
        halted_ = true;
        return false;
    }
    const RiscvInstruction& ins = program_[it->second];
    const std::int32_t v1 = reg(ins.rs1);
    const std::int32_t v2 = reg(ins.rs2);
    const std::uint32_t u1 = static_cast<std::uint32_t>(v1);
    const std::uint32_t u2 = static_cast<std::uint32_t>(v2);
    std::uint32_t nextPc = pc_ + ins.instSizeBytes;
    if (ins.instSizeBytes == 2) ++rvcInstCount_;
    bool branchTaken = false;
    bool isCondBranch = false;

    const std::string& op = ins.op;
    const bool csr = op == "csrrw" || op == "csrrs" || op == "csrrc" ||
                     op == "csrrwi" || op == "csrrsi" || op == "csrrci";
    const bool writesCsr = csr && (op == "csrrw" || op == "csrrwi" ||
        (op.back() == 'i' ? (ins.imm & 31) != 0 : ins.rs1 != 0));
    const auto status = readCsr(0x300);
    const int mode = ins.rounding == rvf::dyn ? static_cast<int>(readCsr(0x002)) : ins.rounding;
    const bool badRounding = ins.rounding != 0xff && mode > rvf::rmm;
    const bool forbidden = badRounding ||
        (op == "mret" && priv_ != RiscvPrivilege::Machine) ||
        (op == "sret" && (priv_ == RiscvPrivilege::User ||
            (priv_ == RiscvPrivilege::Supervisor && (status & (1u << 22))))) ||
        (op == "sfence.vma" && priv_ == RiscvPrivilege::User) ||
        (priv_ == RiscvPrivilege::Supervisor && (status & (1u << 20)) &&
            (op == "sfence.vma" || (csr && ins.csrAddr == 0x180))) ||
        (csr && static_cast<unsigned>(priv_) < ((ins.csrAddr >> 8) & 3u)) ||
        (writesCsr && (ins.csrAddr & 0xC00u) == 0xC00u);
    if (forbidden) {
        if (!raiseTrap(2, 0u, nextPc)) {
            setFault(badRounding ? "Illegal instruction: modo de redondeo reservado" :
                                   "Illegal instruction: privilegio CSR/retorno");
            if (errOut) *errOut = faultMsg_;
            return false;
        }
        branchTaken = true;
    } else if (op == "nop" || op == "sfence.vma") {
        if (op == "sfence.vma") tlb_.clear();
    } else if (csr) {
        const std::uint32_t oldVal = readCsr(ins.csrAddr);
        const bool isImm = (op.size() == 6 && op.back() == 'i');
        const std::uint32_t srcVal = isImm ? (static_cast<std::uint32_t>(ins.imm) & 0x1Fu) : u1;
        if (op == "csrrw" || op == "csrrwi") {
            writeCsr(ins.csrAddr, srcVal);
        } else if (op == "csrrs" || op == "csrrsi") {
            if (isImm ? (srcVal != 0) : (ins.rs1 != 0)) writeCsr(ins.csrAddr, oldVal | srcVal);
        } else {
            if (isImm ? (srcVal != 0) : (ins.rs1 != 0)) writeCsr(ins.csrAddr, oldVal & ~srcVal);
        }
        setReg(ins.rd, static_cast<std::int32_t>(oldVal));
    } else if (op == "mret") {
        const std::uint32_t ms = readCsr(0x300);
        const std::uint32_t mpp = (ms >> 11) & 3u;
        priv_ = (mpp == 0u) ? RiscvPrivilege::User : ((mpp == 1u) ? RiscvPrivilege::Supervisor : RiscvPrivilege::Machine);
        csrs_[0x300] = (ms & ~0x1808u) | 0x80u | ((ms & 0x80u) >> 4);
        if (priv_ != RiscvPrivilege::Machine) csrs_[0x300] &= ~(1u << 17);
        nextPc = readCsr(0x341); // mepc
        branchTaken = true;
    } else if (op == "sret") {
        const std::uint32_t ms = readCsr(0x300);
        const std::uint32_t spp = (ms >> 8) & 1u;
        priv_ = (spp == 0u) ? RiscvPrivilege::User : RiscvPrivilege::Supervisor;
        csrs_[0x300] = (ms & ~0x20102u) | 0x20u | ((ms & 0x20u) >> 4);
        nextPc = readCsr(0x141); // sepc
        branchTaken = true;
    } else if (op == "flw") {
        const std::uint32_t vaddr = u1 + static_cast<std::uint32_t>(ins.imm);
        std::uint32_t paddr = vaddr, faultCause = 13u;
        if (!translateSv32(vaddr, 1, paddr, faultCause)) {
            if (raiseTrap(faultCause, vaddr, nextPc)) { branchTaken = true; }
            else { setFault("Sv32 Load Page Fault en FLW"); if (errOut) *errOut = faultMsg_; return false; }
        } else {
            accessL1D(paddr);
            std::uint32_t w = 0;
            if (!readWord(paddr, w)) { setFault("Lectura fuera de memoria en FLW"); if (errOut) *errOut = faultMsg_; return false; }
            setFreg(ins.rd, std::bit_cast<float>(w));
        }
    } else if (op == "fsw") {
        const std::uint32_t vaddr = u1 + static_cast<std::uint32_t>(ins.imm);
        std::uint32_t paddr = vaddr, faultCause = 15u;
        if (!translateSv32(vaddr, 2, paddr, faultCause)) {
            if (raiseTrap(faultCause, vaddr, nextPc)) { branchTaken = true; }
            else { setFault("Sv32 Store Page Fault en FSW"); if (errOut) *errOut = faultMsg_; return false; }
        } else {
            accessL1D(paddr);
            if (!writeWord(paddr, std::bit_cast<std::uint32_t>(freg(ins.rs2)))) {
                setFault("Escritura fuera de memoria en FSW"); if (errOut) *errOut = faultMsg_; return false;
            }
        }
    } else if (ins.fpWrites || ins.fpReads) {
        const auto x = std::bit_cast<std::uint32_t>(freg(ins.rs1));
        const auto y = std::bit_cast<std::uint32_t>(freg(ins.rs2));
        auto writeFloat = [&](std::uint32_t bits) { setFreg(ins.rd, std::bit_cast<float>(bits)); };
        std::uint32_t flags = 0;
        if (op == "fclass.s") {
            setReg(ins.rd, static_cast<std::int32_t>(rvf::classify(x)));
        } else if (op == "fmv.x.w") {
            setReg(ins.rd, std::bit_cast<std::int32_t>(x));
        } else if (op == "fmv.w.x") {
            writeFloat(u1);
        } else if (op.starts_with("fsgnj") || op == "fmv.s" || op == "fneg.s" || op == "fabs.s") {
            const auto source = op.starts_with("fsgnj") ? y : x;
            const auto polarity = (op == "fsgnjn.s" || op == "fneg.s") ? ~source :
                (op == "fsgnjx.s" || op == "fabs.s") ? source ^ x : source;
            writeFloat((x & ~rvf::sign) | (polarity & rvf::sign));
        } else if (op == "fmin.s" || op == "fmax.s") {
            if (rvf::signaling(x) || rvf::signaling(y)) flags |= rvf::nv;
            if (rvf::isNan(x)) writeFloat(rvf::isNan(y) ? rvf::nan : y);
            else if (rvf::isNan(y)) writeFloat(x);
            else writeFloat((rvf::less(x, y) == (op == "fmin.s")) ? x : y);
        } else if (op == "feq.s" || op == "flt.s" || op == "fle.s") {
            if (rvf::isNan(x) || rvf::isNan(y)) {
                if (op != "feq.s" || rvf::signaling(x) || rvf::signaling(y)) flags |= rvf::nv;
                setReg(ins.rd, 0);
            } else {
                const bool equal = x == y || (rvf::zero(x) && rvf::zero(y));
                setReg(ins.rd, equal ? op != "flt.s" : op != "feq.s" && rvf::less(x, y));
            }
        } else if (op == "fcvt.w.s" || op == "fcvt.wu.s") {
            setReg(ins.rd, std::bit_cast<std::int32_t>(rvf::toInt(x, op == "fcvt.wu.s", mode, flags)));
        } else if (op == "fcvt.s.w" || op == "fcvt.s.wu") {
            const bool negative = op == "fcvt.s.w" && v1 < 0;
            writeFloat(rvf::pack({negative ? 0u - u1 : u1, 0, negative ? rvf::sign : 0u}, mode, flags));
        } else {
            const auto z = std::bit_cast<std::uint32_t>(freg(ins.rs3));
            writeFloat(rvf::arithmetic(op, x, y, z, mode, flags));
        }
        if (flags) writeCsr(0x001, readCsr(0x001) | flags);
    } else if (op == "li") {
        setReg(ins.rd, ins.imm);
    } else if (op == "lui") {
        setReg(ins.rd, static_cast<std::int32_t>(static_cast<std::uint32_t>(ins.imm) << 12));
    } else if (op == "auipc") {
        setReg(ins.rd, static_cast<std::int32_t>(pc_ + (static_cast<std::uint32_t>(ins.imm) << 12)));
    } else if (op == "mv") {
        setReg(ins.rd, v1);
    } else if (op == "not") {
        setReg(ins.rd, ~v1);
    } else if (op == "neg") {
        setReg(ins.rd, static_cast<std::int32_t>(0u - u1));
    } else if (op == "seqz") {
        setReg(ins.rd, v1 == 0 ? 1 : 0);
    } else if (op == "snez") {
        setReg(ins.rd, v1 != 0 ? 1 : 0);
    } else if (op == "sltz") {
        setReg(ins.rd, v1 < 0 ? 1 : 0);
    } else if (op == "sgtz") {
        setReg(ins.rd, v1 > 0 ? 1 : 0);
    } else if (op == "rdtime") {
        setReg(ins.rd, static_cast<std::int32_t>(cycleCount_ + 1000));
    } else if (op == "add") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 + u2));
    } else if (op == "sub") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 - u2));
    } else if (op == "sll") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 << (u2 & 31u)));
    } else if (op == "slt") {
        setReg(ins.rd, v1 < v2 ? 1 : 0);
    } else if (op == "sltu") {
        setReg(ins.rd, u1 < u2 ? 1 : 0);
    } else if (op == "xor") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 ^ u2));
    } else if (op == "srl") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 >> (u2 & 31u)));
    } else if (op == "sra") {
        setReg(ins.rd, v1 >> (u2 & 31u));
    } else if (op == "or") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 | u2));
    } else if (op == "and") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 & u2));
    } else if (op == "mul") {
        setReg(ins.rd, static_cast<std::int32_t>(static_cast<std::int64_t>(v1) * static_cast<std::int64_t>(v2)));
    } else if (op == "mulh") {
        const std::int64_t p = static_cast<std::int64_t>(v1) * static_cast<std::int64_t>(v2);
        setReg(ins.rd, static_cast<std::int32_t>(p >> 32));
    } else if (op == "mulhsu") {
        const std::int64_t p = static_cast<std::int64_t>(v1) * static_cast<std::int64_t>(u2);
        setReg(ins.rd, static_cast<std::int32_t>(p >> 32));
    } else if (op == "mulhu") {
        const std::uint64_t p = static_cast<std::uint64_t>(u1) * static_cast<std::uint64_t>(u2);
        setReg(ins.rd, static_cast<std::int32_t>(p >> 32));
    } else if (op == "div") {
        if (v2 == 0) {
            ++divByZeroCount_;
            if (trapOnDivByZero_) { setFault("Division por cero en DIV"); if (errOut) *errOut = faultMsg_; return false; }
            setReg(ins.rd, -1); // Especificación RISC-V RV32M
        } else if (v1 == INT32_MIN && v2 == -1) {
            setReg(ins.rd, INT32_MIN);
        } else {
            setReg(ins.rd, v1 / v2);
        }
    } else if (op == "divu") {
        if (u2 == 0) {
            ++divByZeroCount_;
            if (trapOnDivByZero_) { setFault("Division por cero en DIVU"); if (errOut) *errOut = faultMsg_; return false; }
            setReg(ins.rd, -1);
        } else {
            setReg(ins.rd, static_cast<std::int32_t>(u1 / u2));
        }
    } else if (op == "rem") {
        if (v2 == 0) {
            ++divByZeroCount_;
            if (trapOnDivByZero_) { setFault("Residuo por cero en REM"); if (errOut) *errOut = faultMsg_; return false; }
            setReg(ins.rd, v1);
        } else if (v1 == INT32_MIN && v2 == -1) {
            setReg(ins.rd, 0);
        } else {
            setReg(ins.rd, v1 % v2);
        }
    } else if (op == "remu") {
        if (u2 == 0) {
            ++divByZeroCount_;
            if (trapOnDivByZero_) { setFault("Residuo por cero en REMU"); if (errOut) *errOut = faultMsg_; return false; }
            setReg(ins.rd, static_cast<std::int32_t>(u1));
        } else {
            setReg(ins.rd, static_cast<std::int32_t>(u1 % u2));
        }
    } else if (op == "addi") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 + static_cast<std::uint32_t>(ins.imm)));
    } else if (op == "slti") {
        setReg(ins.rd, v1 < ins.imm ? 1 : 0);
    } else if (op == "sltiu") {
        setReg(ins.rd, u1 < static_cast<std::uint32_t>(ins.imm) ? 1 : 0);
    } else if (op == "xori") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 ^ static_cast<std::uint32_t>(ins.imm)));
    } else if (op == "ori") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 | static_cast<std::uint32_t>(ins.imm)));
    } else if (op == "andi") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 & static_cast<std::uint32_t>(ins.imm)));
    } else if (op == "slli") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 << (static_cast<std::uint32_t>(ins.imm) & 31u)));
    } else if (op == "srli") {
        setReg(ins.rd, static_cast<std::int32_t>(u1 >> (static_cast<std::uint32_t>(ins.imm) & 31u)));
    } else if (op == "srai") {
        setReg(ins.rd, v1 >> (static_cast<std::uint32_t>(ins.imm) & 31u));
    } else if (op == "lb" || op == "lbu" || op == "lh" || op == "lhu" || op == "lw") {
        const std::uint32_t vaddr = u1 + static_cast<std::uint32_t>(ins.imm);
        std::uint32_t addr = vaddr, faultCause = 13u;
        if (!translateSv32(vaddr, 1, addr, faultCause)) {
            if (raiseTrap(faultCause, vaddr, nextPc)) {
                branchTaken = true;
            } else {
                char buf[64]; std::snprintf(buf, sizeof(buf), "Sv32 Load Page Fault en 0x%08X", vaddr);
                setFault(buf); if (errOut) *errOut = faultMsg_; return false;
            }
        } else {
            accessL1D(addr);
            bool ok = false;
            if (op == "lb") { std::uint8_t b = 0; ok = readByte(addr, b); if (ok) setReg(ins.rd, static_cast<std::int8_t>(b)); }
            else if (op == "lbu") { std::uint8_t b = 0; ok = readByte(addr, b); if (ok) setReg(ins.rd, b); }
            else if (op == "lh") { std::uint16_t h = 0; ok = readHalf(addr, h); if (ok) setReg(ins.rd, static_cast<std::int16_t>(h)); }
            else if (op == "lhu") { std::uint16_t h = 0; ok = readHalf(addr, h); if (ok) setReg(ins.rd, h); }
            else if (op == "lw") { std::uint32_t w = 0; ok = readWord(addr, w); if (ok) setReg(ins.rd, static_cast<std::int32_t>(w)); }
            if (!ok) {
                if (raiseTrap(5u, addr, nextPc)) { branchTaken = true; }
                else {
                    char buf[64]; std::snprintf(buf, sizeof(buf), "Lectura fuera de memoria en 0x%08X", addr);
                    setFault(buf); if (errOut) *errOut = faultMsg_; return false;
                }
            }
        }
    } else if (op == "sb" || op == "sh" || op == "sw") {
        const std::uint32_t vaddr = u1 + static_cast<std::uint32_t>(ins.imm);
        std::uint32_t addr = vaddr, faultCause = 15u;
        if (!translateSv32(vaddr, 2, addr, faultCause)) {
            if (raiseTrap(faultCause, vaddr, nextPc)) {
                branchTaken = true;
            } else {
                char buf[64]; std::snprintf(buf, sizeof(buf), "Sv32 Store Page Fault en 0x%08X", vaddr);
                setFault(buf); if (errOut) *errOut = faultMsg_; return false;
            }
        } else {
            accessL1D(addr);
            bool ok = false;
            if (op == "sb") ok = writeByte(addr, static_cast<std::uint8_t>(u2 & 0xFFu));
            else if (op == "sh") ok = writeHalf(addr, static_cast<std::uint16_t>(u2 & 0xFFFFu));
            else if (op == "sw") ok = writeWord(addr, u2);
            if (!ok) {
                if (raiseTrap(7u, addr, nextPc)) { branchTaken = true; }
                else {
                    char buf[64]; std::snprintf(buf, sizeof(buf), "Escritura fuera de memoria en 0x%08X", addr);
                    setFault(buf); if (errOut) *errOut = faultMsg_; return false;
                }
            }
        }
    } else if (op == "beq" || op == "beqz") {
        isCondBranch = true;
        if (v1 == v2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "bne" || op == "bnez") {
        isCondBranch = true;
        if (v1 != v2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "blt" || op == "bltz") {
        isCondBranch = true;
        if (v1 < v2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "bge" || op == "bgez") {
        isCondBranch = true;
        if (v1 >= v2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "bltu") {
        isCondBranch = true;
        if (u1 < u2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "bgeu") {
        isCondBranch = true;
        if (u1 >= u2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "bgt" || op == "bgtz") {
        isCondBranch = true;
        if (v1 > v2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "ble" || op == "blez") {
        isCondBranch = true;
        if (v1 <= v2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "bgtu") {
        isCondBranch = true;
        if (u1 > u2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "bleu") {
        isCondBranch = true;
        if (u1 <= u2) { nextPc = static_cast<std::uint32_t>(ins.imm); branchTaken = true; }
    } else if (op == "jal") {
        setReg(ins.rd, static_cast<std::int32_t>(pc_ + ins.instSizeBytes));
        nextPc = static_cast<std::uint32_t>(ins.imm);
        branchTaken = true;
    } else if (op == "jalr") {
        const std::uint32_t target = (u1 + static_cast<std::uint32_t>(ins.imm)) & ~1u;
        setReg(ins.rd, static_cast<std::int32_t>(pc_ + ins.instSizeBytes));
        nextPc = target;
        branchTaken = true;
    } else if (op == "ecall") {
        // Si mtvec/stvec esta configurado en modo privilegiado S/U, disparar trampa ecall arquitectonica (cause 8/9)
        const std::uint32_t ecallCause = (priv_ == RiscvPrivilege::User) ? 8u
                                       : ((priv_ == RiscvPrivilege::Supervisor) ? 9u : 11u);
        if (priv_ != RiscvPrivilege::Machine && raiseTrap(ecallCause, 0u, nextPc)) {
            branchTaken = true;
        } else if (ecallAbi_ == RiscvEcallAbi::Venus) {
            if (!executeVenusEcall(errOut)) return false;
        } else {
            // RARS: a7 (x17) = service id, a0 (x10) / fa0 = argument.
            const std::int32_t svc = reg(17);
            auto readLineStdin = [&]() -> std::string {
                if (stdinPos_ >= stdinBuf_.size()) return {};
                const auto nl = stdinBuf_.find('\n', stdinPos_);
                std::string line;
                if (nl == std::string::npos) {
                    line = stdinBuf_.substr(stdinPos_);
                    stdinPos_ = stdinBuf_.size();
                } else {
                    line = stdinBuf_.substr(stdinPos_, nl - stdinPos_);
                    stdinPos_ = nl + 1;
                }
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return line;
            };
            if (svc == 1) {
                consoleOut_ += std::to_string(reg(10));
            } else if (svc == 2 || svc == 3) { // PrintFloat (2) / PrintDouble (3)
                char buf[48];
                std::snprintf(buf, sizeof(buf), svc == 3 ? "%.8g" : "%.4g", static_cast<double>(freg(10)));
                consoleOut_ += buf;
            } else if (svc == 4) {
                std::uint32_t addr = static_cast<std::uint32_t>(reg(10));
                for (int k = 0; k < 1024; ++k) {
                    std::uint8_t ch = 0;
                    if (!readByte(addr + static_cast<std::uint32_t>(k), ch) || ch == 0) break;
                    consoleOut_.push_back(static_cast<char>(ch));
                }
            } else if (svc == 5) { // ReadInt -> a0
                const std::string ln = readLineStdin();
                setReg(10, ln.empty() ? 0 : static_cast<std::int32_t>(std::strtol(ln.c_str(), nullptr, 0)));
            } else if (svc == 6 || svc == 7) { // ReadFloat (6) / ReadDouble (7) -> fa0
                const std::string ln = readLineStdin();
                setFreg(10, ln.empty() ? 0.0f : static_cast<float>(std::strtod(ln.c_str(), nullptr)));
            } else if (svc == 8) { // ReadString(buf=a0, maxLen=a1)
                const std::uint32_t dst = static_cast<std::uint32_t>(reg(10));
                const int maxLen = std::max(0, static_cast<int>(reg(11)));
                const std::string ln = readLineStdin();
                if (maxLen > 0) {
                    const std::size_t n = std::min<std::size_t>(ln.size(), static_cast<std::size_t>(maxLen - 1));
                    for (std::size_t k = 0; k < n; ++k) writeByte(dst + static_cast<std::uint32_t>(k), static_cast<std::uint8_t>(ln[k]));
                    writeByte(dst + static_cast<std::uint32_t>(n), 0u);
                }
            } else if (svc == 9) { // Sbrk(bytes=a0) -> a0
                const std::uint32_t req = static_cast<std::uint32_t>(std::max(0, static_cast<int>(reg(10))));
                const std::uint32_t nBytes = (req + 3u) & ~3u;
                if (heapPtr_ + nBytes <= kDataBase + kDataSize) {
                    const std::uint32_t ptr = heapPtr_;
                    heapPtr_ += nBytes;
                    setReg(10, static_cast<std::int32_t>(ptr));
                } else {
                    setReg(10, -1);
                }
            } else if (svc == 11) {
                consoleOut_.push_back(static_cast<char>(reg(10) & 0x7F));
            } else if (svc == 12) { // ReadChar -> a0
                const std::int32_t ch = (stdinPos_ < stdinBuf_.size()) ? static_cast<std::int32_t>(static_cast<unsigned char>(stdinBuf_[stdinPos_++])) : 0;
                setReg(10, ch);
            } else if (svc == 30) { // RARS Time (ms since start, deterministic from cycleCount)
                setReg(10, static_cast<std::int32_t>(cycleCount_ & 0xFFFFFFFFu));
                setReg(11, static_cast<std::int32_t>((cycleCount_ >> 32) & 0xFFFFFFFFu));
            } else if (svc == 32) { // RARS Sleep (bounded deterministic no-op)
                cycleCount_ += 1;
            } else if (svc == 41 || svc == 42) { // RARS deterministic PRNG (RandInt / RandIntRange)
                rngState_ ^= rngState_ << 13;
                rngState_ ^= rngState_ >> 17;
                rngState_ ^= rngState_ << 5;
                if (svc == 42) {
                    const std::uint32_t bound = static_cast<std::uint32_t>(std::max(1, reg(11)));
                    setReg(10, static_cast<std::int32_t>(rngState_ % bound));
                } else {
                    setReg(10, static_cast<std::int32_t>(rngState_));
                }
            } else if (svc == 34) {
                char buf[24]; std::snprintf(buf, sizeof(buf), "0x%08x", static_cast<std::uint32_t>(reg(10)));
                consoleOut_ += buf;
            } else if (svc == 35) {
                std::uint32_t val = static_cast<std::uint32_t>(reg(10));
                std::string bits = "0b";
                for (int b = 31; b >= 0; --b) bits.push_back(((val >> b) & 1u) ? '1' : '0');
                consoleOut_ += bits;
            } else if (svc == 36) {
                consoleOut_ += std::to_string(static_cast<std::uint32_t>(reg(10)));
            } else if (svc == 10 || svc == 93) {
                exitCode_ = (svc == 93) ? reg(10) : 0;
                halted_ = true;
            }
        }
    } else if (op == "ebreak") {
        halted_ = true;
    }

    if (isCondBranch) updateBht(pc_, branchTaken);

    regs_[0] = 0; // x0 siempre es 0
    ++instCount_;
    advancePipeline(ins, branchTaken);
    pc_ = nextPc;
    if (!pcToIndex_.count(pc_)) halted_ = true;
    return true;
}

RiscvRunResult RiscvCpu::run(std::uint64_t maxSteps) {
    RiscvRunResult r;
    std::string err;
    for (std::uint64_t s = 0; s < maxSteps && !halted_ && !faulted_; ++s) {
        if (breakpoints_.contains(pc_) && pausedAtBreakpoint_ != pc_) {
            pausedAtBreakpoint_ = pc_;
            r.hitBreakpoint = true;
            break;
        }
        if (!step(&err)) break;
    }
    r.ok = !faulted_;
    r.halted = halted_;
    r.faulted = faulted_;
    r.error = faulted_ ? faultMsg_ : err;
    r.instructionsExecuted = instCount_;
    r.cycles = cycleCount_;
    r.rawForwardCount = rawForwards_;
    r.loadUseStallCount = loadUseStalls_;
    r.branchFlushCount = branchFlushes_;
    r.divByZeroCount = divByZeroCount_;
    r.trapCount = trapCount_;
    r.pageFaultCount = pageFaultCount_;
    r.tlbHits = tlbHits_;
    r.tlbMisses = tlbMisses_;
    r.bhtPredictions = bhtPredictions_;
    r.bhtCorrect = bhtCorrect_;
    r.l1iHits = l1iHits_;
    r.l1iMisses = l1iMisses_;
    r.l1dHits = l1dHits_;
    r.l1dMisses = l1dMisses_;
    r.exitCode = exitCode_;
    r.consoleOut = consoleOut_;
    return r;
}

std::string RiscvCpu::toJson() const {
    using namespace curriculum::detail;
    const char* privStr = (priv_ == RiscvPrivilege::Machine) ? "M"
                        : ((priv_ == RiscvPrivilege::Supervisor) ? "S" : "U");
    std::ostringstream os;
    os << "{\"pc\":" << pc_
       << ",\"privilege\":" << q(privStr)
       << ",\"ecall_abi\":" << q(ecallAbi_ == RiscvEcallAbi::Venus ? "venus" : "rars")
       << ",\"satp\":" << readCsr(0x180)
       << ",\"fcsr\":" << readCsr(0x003)
       << ",\"frm\":" << readCsr(0x002)
       << ",\"fflags\":" << readCsr(0x001)
       << ",\"halted\":" << boolean(halted_)
       << ",\"exit_code\":" << exitCode_
       << ",\"faulted\":" << boolean(faulted_)
       << ",\"fault\":" << q(faultMsg_)
       << ",\"instructions\":" << instCount_
       << ",\"cycles\":" << cycleCount_
       << ",\"cpi\":" << num(instCount_ > 0 ? (static_cast<double>(cycleCount_) / static_cast<double>(instCount_)) : 0.0)
       << ",\"raw_forwards\":" << rawForwards_
       << ",\"load_use_stalls\":" << loadUseStalls_
       << ",\"branch_flushes\":" << branchFlushes_
       << ",\"div_by_zero\":" << divByZeroCount_
       << ",\"traps\":" << trapCount_
       << ",\"page_faults\":" << pageFaultCount_
       << ",\"tlb_hits\":" << tlbHits_
       << ",\"tlb_misses\":" << tlbMisses_
       << ",\"bht_predictions\":" << bhtPredictions_
       << ",\"bht_correct\":" << bhtCorrect_
       << ",\"l1i_hits\":" << l1iHits_
       << ",\"l1i_misses\":" << l1iMisses_
       << ",\"l1d_hits\":" << l1dHits_
       << ",\"l1d_misses\":" << l1dMisses_
       << ",\"rvc_instructions\":" << rvcInstCount_
       << ",\"bitmap_non_zero_pixels\":" << bitmapNonZeroPixels()
       << ",\"breakpoints\":[";
    bool firstBp = true;
    for (std::uint32_t bp : breakpoints_) {
        if (!firstBp) os << ',';
        firstBp = false;
        os << bp;
    }
    os << "]"
       << ",\"console\":" << q(consoleOut_)
       << ",\"regs\":{";
    for (int i = 0; i < 32; ++i) {
        if (i > 0) os << ",";
        os << q(abiName(i)) << ":" << regs_[static_cast<std::size_t>(i)];
    }
    // Report bits, not JSON numbers, to preserve signed zero and NaN payloads.
    os << "},\"freg_bits\":[";
    for (std::size_t i = 0; i < fregs_.size(); ++i) {
        if (i) os << ',';
        os << std::bit_cast<std::uint32_t>(fregs_[i]);
    }
    os << "],\"pipeline\":[";
    const std::size_t start = pipeHistory_.size() > 16 ? (pipeHistory_.size() - 16) : 0;
    for (std::size_t i = start; i < pipeHistory_.size(); ++i) {
        if (i > start) os << ",";
        const auto& p = pipeHistory_[i];
        os << "{\"cycle\":" << p.cycle
           << ",\"IF\":" << q(p.stageIF)
           << ",\"ID\":" << q(p.stageID)
           << ",\"EX\":" << q(p.stageEX)
           << ",\"MEM\":" << q(p.stageMEM)
           << ",\"WB\":" << q(p.stageWB)
           << ",\"hazard\":" << q(p.hazard) << "}";
    }
    os << "]}";
    return os.str();
}

} // namespace lab::mcu
