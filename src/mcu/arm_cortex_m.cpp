#include "mcu/arm_cortex_m.h"
#include "curriculum/json_text.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdio>
#include <sstream>

namespace lab::mcu {

namespace {

int hexNib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool hexByte(const std::string& s, std::size_t i, std::uint8_t& out) {
    if (i + 2 > s.size()) return false;
    int hi = hexNib(s[i]), lo = hexNib(s[i + 1]);
    if (hi < 0 || lo < 0) return false;
    out = static_cast<std::uint8_t>((hi << 4) | lo);
    return true;
}

} // namespace

ArmCortexMCore::ArmCortexMCore() : ArmCortexMCore(PeripheralProfile::Stm32F1Subset) {}

ArmCortexMCore::ArmCortexMCore(PeripheralProfile profile)
    : flash_(kFlashSize, 0xFFu), sram_(kSramSize, 0u), peripheralProfile_(profile) {
    reset(true);
}

void ArmCortexMCore::reset(bool clearFlash) {
    regs_.fill(0);
    xpsr_ = 0x01000000u;
    std::fill(sram_.begin(), sram_.end(), 0u);
    if (clearFlash) {
        std::fill(flash_.begin(), flash_.end(), 0xFFu);
    }
    gpioA_ = 0;
    gpioC_ = 0;
    sioGpioIn_ = sioGpioOut_ = sioGpioOe_ = 0;
    systCsr_ = 0;
    systDivider_ = irqEnable_ = irqPending_ = exceptionsTaken_ = 0;
    primask_ = systPending_ = false;
    priorities_.fill(0);
    systRvr_ = 0;
    systCvr_ = 0;
    sysTickCount_ = 0;
    uartTx_.clear();
    instCount_ = 0;
    cycleCount_ = 0;
    halted_ = false;
    faulted_ = false;
    faultMsg_.clear();

    // Load vector table SP (0x00) and Reset_Handler PC (0x04) from Flash if present
    bool ok0 = false, ok1 = false;
    const std::uint32_t initSp = readWord(kFlashBase, &ok0);
    const std::uint32_t resetVec = readWord(kFlashBase + 4u, &ok1);
    if (ok0 && ok1 && initSp != 0xFFFFFFFFu && resetVec != 0xFFFFFFFFu) {
        regs_[13] = initSp;
        regs_[14] = 0xFFFFFFFFu;
        regs_[15] = resetVec & ~1u;
    } else {
        regs_[13] = kSramBase + static_cast<std::uint32_t>(kSramSize);
        regs_[14] = 0xFFFFFFFFu;
        regs_[15] = kFlashBase;
    }
}

bool ArmCortexMCore::loadRawBinary(const std::vector<std::uint8_t>& image, std::uint32_t baseAddr) {
    if (baseAddr < kFlashBase || baseAddr + image.size() > kFlashBase + kFlashSize) return false;
    reset(true);
    std::copy(image.begin(), image.end(), flash_.begin() + (baseAddr - kFlashBase));
    reset(false);
    return true;
}

bool ArmCortexMCore::loadThumbWords(const std::vector<std::uint16_t>& code, std::uint32_t initialSp) {
    constexpr std::uint32_t kCodeOffset = 0x40u;
    if (kCodeOffset + code.size() * 2u > kFlashSize) return false;
    reset(true);
    // Write Cortex-M Vector Table: [0]=Initial SP, [1]=Reset Handler (Thumb bit set)
    const std::uint32_t resetPc = (kFlashBase + kCodeOffset) | 1u;
    for (int i = 0; i < 4; ++i) {
        flash_[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((initialSp >> (i * 8)) & 0xFFu);
        flash_[static_cast<std::size_t>(4 + i)] = static_cast<std::uint8_t>((resetPc >> (i * 8)) & 0xFFu);
    }
    for (std::size_t i = 0; i < code.size(); ++i) {
        flash_[kCodeOffset + i * 2u] = static_cast<std::uint8_t>(code[i] & 0xFFu);
        flash_[kCodeOffset + i * 2u + 1u] = static_cast<std::uint8_t>((code[i] >> 8) & 0xFFu);
    }
    reset(false);
    return true;
}

bool ArmCortexMCore::loadIntelHex(const std::string& hexText, std::string& errOut) {
    errOut.clear();
    std::vector<std::uint8_t> img(kFlashSize, 0xFFu);
    std::istringstream iss(hexText);
    std::string line;
    std::uint32_t upper = 0;
    bool sawEof = false;
    int lineNo = 0;
    while (std::getline(iss, line)) {
        ++lineNo;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        if (line[0] != ':' || line.size() < 11) {
            errOut = "Intel HEX linea " + std::to_string(lineNo) + " invalida";
            return false;
        }
        std::uint8_t len = 0, ah = 0, al = 0, type = 0;
        if (!hexByte(line, 1, len) || !hexByte(line, 3, ah) || !hexByte(line, 5, al) || !hexByte(line, 7, type)) {
            errOut = "Intel HEX linea " + std::to_string(lineNo) + " cabecera corrupta";
            return false;
        }
        std::uint8_t sum = static_cast<std::uint8_t>(len + ah + al + type);
        std::vector<std::uint8_t> data(len);
        for (std::size_t i = 0; i < len; ++i) {
            if (!hexByte(line, 9 + i * 2, data[i])) { errOut = "Intel HEX datos invalidos"; return false; }
            sum = static_cast<std::uint8_t>(sum + data[i]);
        }
        std::uint8_t cks = 0;
        if (!hexByte(line, 9 + static_cast<std::size_t>(len) * 2, cks) ||
            static_cast<std::uint8_t>(sum + cks) != 0) {
            errOut = "Intel HEX checksum invalido en linea " + std::to_string(lineNo);
            return false;
        }
        if (type == 0x01u) { sawEof = true; break; }
        if (type == 0x04u && len == 2) {
            upper = (static_cast<std::uint32_t>(data[0]) << 24) | (static_cast<std::uint32_t>(data[1]) << 16);
        } else if (type == 0x00u) {
            const std::uint32_t base = upper | (static_cast<std::uint32_t>(ah) << 8) | al;
            for (std::size_t i = 0; i < len; ++i) {
                const std::uint32_t addr = base + static_cast<std::uint32_t>(i);
                if (addr >= kFlashBase && addr < kFlashBase + kFlashSize) {
                    img[addr - kFlashBase] = data[i];
                } else if (addr < kFlashSize) {
                    img[addr] = data[i];
                }
            }
        }
    }
    if (!sawEof) { errOut = "Intel HEX sin registro EOF"; return false; }
    flash_ = std::move(img);
    reset(false);
    return true;
}

std::vector<std::uint16_t> ArmCortexMCore::buildSumAndUartDemoThumb(std::uint8_t nMax) {
    // Authentic ARMv6-M Thumb machine code:
    //   R0 = sum(1..nMax), writes 0x0020 to GPIOA_ODR, transmits "OK\n" to USART1_DR, executes BKPT #0.
    //   Uses literal pool placed right after BKPT (4-byte aligned).
    std::vector<std::uint16_t> w;
    w.push_back(0x2000u);                                           // 0x00: MOVS R0, #0        (sum = 0)
    w.push_back(static_cast<std::uint16_t>(0x2100u | nMax));        // 0x02: MOVS R1, #nMax     (i = nMax)
    // loop (offset 0x04):
    w.push_back(0x1840u);                                           // 0x04: ADDS R0, R0, R1    (sum += i)
    w.push_back(0x3901u);                                           // 0x06: SUBS R1, #1        (i--)
    w.push_back(0xD1FCu);                                           // 0x08: BNE loop           (pc+4 - 8 = 0x04 -> imm8=-4 = 0xFC)
    // Store R0 -> SRAM[0x20000000]
    w.push_back(0x4A06u);                                           // 0x0A: LDR R2, [PC, #24]  -> literal pool @ 0x24 (0x20000000)
    w.push_back(0x6010u);                                           // 0x0C: STR R0, [R2, #0]
    // Toggle GPIOA_ODR bit 5 (LED PA5 = 1<<5 = 0x20)
    w.push_back(0x4B06u);                                           // 0x0E: LDR R3, [PC, #24]  -> literal pool @ 0x28 (GPIOA_ODR)
    w.push_back(0x2420u);                                           // 0x10: MOVS R4, #0x20
    w.push_back(0x601Cu);                                           // 0x12: STR R4, [R3, #0]
    // Send "OK\n" to USART1_DR
    w.push_back(0x4B05u);                                           // 0x14: LDR R3, [PC, #20]  -> literal pool @ 0x2C (USART1_DR)
    w.push_back(0x244Fu);                                           // 0x16: MOVS R4, #'O'
    w.push_back(0x601Cu);                                           // 0x18: STR R4, [R3, #0]
    w.push_back(0x244Bu);                                           // 0x1A: MOVS R4, #'K'
    w.push_back(0x601Cu);                                           // 0x1C: STR R4, [R3, #0]
    w.push_back(0x240Au);                                           // 0x1E: MOVS R4, #'\n'
    w.push_back(0x601Cu);                                           // 0x20: STR R4, [R3, #0]
    w.push_back(0xBE00u);                                           // 0x22: BKPT #0            (halt)
    // Literal pool (aligned at offset 0x24):
    auto pushLit = [&](std::uint32_t v) {
        w.push_back(static_cast<std::uint16_t>(v & 0xFFFFu));
        w.push_back(static_cast<std::uint16_t>((v >> 16) & 0xFFFFu));
    };
    pushLit(kSramBase);      // 0x24
    pushLit(REG_GPIOA_ODR);  // 0x28
    pushLit(REG_USART1_DR);  // 0x2C
    return w;
}

std::vector<std::uint16_t> ArmCortexMCore::buildRp2040SioDemoThumb() {
    // Thumb-16, R1 holds SIO base; R2 holds GPIO25 mask; R3 holds GPIO2.
    const auto str = [](std::uint32_t reg, unsigned r) {
        return static_cast<std::uint16_t>(0x6008u | (((reg - kRp2040SioBase) / 4u) << 6) | r);
    };
    const auto ldr = [](std::uint32_t reg, unsigned r) {
        return static_cast<std::uint16_t>(0x6808u | (((reg - kRp2040SioBase) / 4u) << 6) | r);
    };
    return {
        0x4908u,                                  // LDR R1, literal at +0x24
        0x4A09u,                                  // LDR R2, literal at +0x28
        0x2304u,                                  // MOVS R3, #4
        str(REG_SIO_GPIO_OE, 3),
        str(REG_SIO_GPIO_OUT, 3),
        str(REG_SIO_GPIO_OUT_SET, 2),
        ldr(REG_SIO_GPIO_OUT, 4),                  // GPIO25 latched high
        ldr(REG_SIO_GPIO_OE, 5),                   // but GPIO25 not enabled
        str(REG_SIO_GPIO_OE_SET, 2),
        ldr(REG_SIO_GPIO_OE, 6),                   // both pins now enabled
        str(REG_SIO_GPIO_OUT_XOR, 2),
        ldr(REG_SIO_GPIO_OUT, 7),                  // GPIO25 toggled low
        str(REG_SIO_GPIO_OUT_SET, 2),
        str(REG_SIO_GPIO_OUT_CLR, 2),
        str(REG_SIO_GPIO_OE_CLR, 2),
        ldr(REG_SIO_GPIO_IN, 0),                   // first injected input sample
        ldr(REG_SIO_GPIO_IN, 3),                   // second sample; OUT/OE unchanged
        0xBE00u,                                  // BKPT (fixture stop)
        static_cast<std::uint16_t>(kRp2040SioBase), static_cast<std::uint16_t>(kRp2040SioBase >> 16),
        0x0000u, 0x0200u                          // GPIO25 mask = 0x02000000
    };
}

bool ArmCortexMCore::readByte(std::uint32_t addr, std::uint8_t& out) const {
    if (addr >= kFlashBase && addr < kFlashBase + kFlashSize) {
        out = flash_[addr - kFlashBase];
        return true;
    }
    if (addr >= kSramBase && addr < kSramBase + kSramSize) {
        out = sram_[addr - kSramBase];
        return true;
    }
    return false;
}

bool ArmCortexMCore::writeByte(std::uint32_t addr, std::uint8_t val) {
    if (addr >= kSramBase && addr < kSramBase + kSramSize) {
        sram_[addr - kSramBase] = val;
        return true;
    }
    if (peripheralProfile_ == PeripheralProfile::Stm32F1Subset && addr == REG_USART1_DR) {
        uartTx_.push_back(static_cast<char>(val));
        return true;
    }
    return false;
}

bool ArmCortexMCore::readHalf(std::uint32_t addr, std::uint16_t& out) const {
    std::uint8_t b0 = 0, b1 = 0;
    if (!readByte(addr, b0) || !readByte(addr + 1, b1)) return false;
    out = static_cast<std::uint16_t>(b0 | (static_cast<std::uint16_t>(b1) << 8));
    return true;
}

bool ArmCortexMCore::writeHalf(std::uint32_t addr, std::uint16_t val) {
    return writeByte(addr, static_cast<std::uint8_t>(val & 0xFFu)) &&
           writeByte(addr + 1, static_cast<std::uint8_t>((val >> 8) & 0xFFu));
}

bool ArmCortexMCore::setRp2040SioInputSample(std::uint32_t levels) {
    if (peripheralProfile_ != PeripheralProfile::Rp2040SioSubset) return false;
    sioGpioIn_ = levels & kSioGpioMask;
    return true;
}

std::uint32_t ArmCortexMCore::readWord(std::uint32_t addr, bool* okOut) const {
    if (peripheralProfile_ == PeripheralProfile::Rp2040SioSubset) {
        if (addr == REG_SIO_GPIO_IN) { if (okOut) *okOut = true; return sioGpioIn_; }
        if (addr == REG_SIO_GPIO_OUT) { if (okOut) *okOut = true; return sioGpioOut_; }
        if (addr == REG_SIO_GPIO_OE) { if (okOut) *okOut = true; return sioGpioOe_; }
        // SET/CLR/XOR aliases are write-only; unmapped reads follow the
        // existing failure path instead of pretending to read a real pin.
    } else {
        if (addr == REG_GPIOA_ODR || addr == REG_GPIOA_IDR) { if (okOut) *okOut = true; return gpioA_; }
        if (addr == REG_GPIOC_ODR) { if (okOut) *okOut = true; return gpioC_; }
        if (addr == REG_USART1_SR) { if (okOut) *okOut = true; return 0xC0u; } // TXE | TC ready
    }
    if (addr == REG_SYST_CSR) {
        if (okOut) *okOut = true;
        const auto csr = systCsr_;
        systCsr_ &= ~(1u << 16);
        return csr;
    }
    if (okOut) *okOut = true;
    if (addr == REG_NVIC_ISER || addr == REG_NVIC_ICER) return irqEnable_;
    if (addr == REG_NVIC_ISPR || addr == REG_NVIC_ICPR) return irqPending_;
    if (addr == REG_SCB_ICSR) return (xpsr_ & 0x1FFu) | (pendingException() << 12) |
        (irqPending_ ? 1u << 22 : 0u) | (systPending_ ? 1u << 26 : 0u);
    if (addr == REG_SCB_SHPR3) return std::uint32_t(priorities_[15]) << 24;
    if (addr >= REG_NVIC_IPR && addr < REG_NVIC_IPR + 32u && !(addr & 3u)) {
        std::uint32_t packed = 0;
        for (unsigned i = 0; i < 4; ++i)
            packed |= std::uint32_t(priorities_[16 + (addr - REG_NVIC_IPR) + i]) << (8 * i);
        return packed;
    }
    if (addr == REG_SYST_RVR)  { if (okOut) *okOut = true; return systRvr_; }
    if (addr == REG_SYST_CVR)  { if (okOut) *okOut = true; return systCvr_; }
    std::uint8_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
    const bool ok = readByte(addr, b0) && readByte(addr + 1, b1) && readByte(addr + 2, b2) && readByte(addr + 3, b3);
    if (okOut) *okOut = ok;
    return ok ? (static_cast<std::uint32_t>(b0) | (static_cast<std::uint32_t>(b1) << 8) |
                 (static_cast<std::uint32_t>(b2) << 16) | (static_cast<std::uint32_t>(b3) << 24)) : 0u;
}

bool ArmCortexMCore::writeWord(std::uint32_t addr, std::uint32_t val) {
    if (peripheralProfile_ == PeripheralProfile::Rp2040SioSubset) {
        // RP2040 datasheet §2.3: GPIO_IN is read-only; GPIO_OUT/OE are
        // independent latches with atomic aliases. No pad mux is modeled.
        const auto gpioBits = val & kSioGpioMask;
        switch (addr) {
            case REG_SIO_GPIO_IN:      return false;
            case REG_SIO_GPIO_OUT:     sioGpioOut_ = gpioBits; return true;
            case REG_SIO_GPIO_OUT_SET: sioGpioOut_ |= gpioBits; return true;
            case REG_SIO_GPIO_OUT_CLR: sioGpioOut_ &= ~gpioBits; return true;
            case REG_SIO_GPIO_OUT_XOR: sioGpioOut_ ^= gpioBits; return true;
            case REG_SIO_GPIO_OE:      sioGpioOe_ = gpioBits; return true;
            case REG_SIO_GPIO_OE_SET:  sioGpioOe_ |= gpioBits; return true;
            case REG_SIO_GPIO_OE_CLR:  sioGpioOe_ &= ~gpioBits; return true;
            case REG_SIO_GPIO_OE_XOR:  sioGpioOe_ ^= gpioBits; return true;
            default: break;
        }
    } else {
        if (addr == REG_GPIOA_ODR) { gpioA_ = val; return true; }
        if (addr == REG_GPIOC_ODR) { gpioC_ = val; return true; }
        if (addr == REG_USART1_DR) {
            if (uartTx_.size() < 8192) uartTx_.push_back(static_cast<char>(val & 0xFFu));
            return true;
        }
    }
    if (addr == REG_NVIC_ISER) { irqEnable_ |= val; return true; }
    if (addr == REG_NVIC_ICER) { irqEnable_ &= ~val; return true; }
    if (addr == REG_NVIC_ISPR) { irqPending_ |= val; return true; }
    if (addr == REG_NVIC_ICPR) { irqPending_ &= ~val; return true; }
    if (addr == REG_SCB_ICSR) {
        if (val & (1u << 25)) systPending_ = false;
        if (val & (1u << 26)) systPending_ = true;
        return true;
    }
    if (addr == REG_SCB_SHPR3) { priorities_[15] = static_cast<std::uint8_t>((val >> 24) & 0xC0u); return true; }
    if (addr >= REG_NVIC_IPR && addr < REG_NVIC_IPR + 32u && !(addr & 3u)) {
        for (unsigned i = 0; i < 4; ++i)
            priorities_[16 + (addr - REG_NVIC_IPR) + i] = static_cast<std::uint8_t>((val >> (8 * i)) & 0xC0u);
        return true;
    }
    if (addr == REG_SYST_CSR) {
        if ((val ^ systCsr_) & 5u) systDivider_ = 0;
        systCsr_ = (systCsr_ & (1u << 16)) | (val & 7u);
        return true;
    }
    if (addr == REG_SYST_RVR) { systRvr_ = val & 0x00FFFFFFu; return true; }
    if (addr == REG_SYST_CVR) { systDivider_ = 0; systCvr_ = 0u; systCsr_ &= ~(1u << 16); return true; }
    if (addr < kSramBase || addr > kSramBase + kSramSize - 4) return false;
    return writeByte(addr, static_cast<std::uint8_t>(val & 0xFFu)) &&
           writeByte(addr + 1, static_cast<std::uint8_t>((val >> 8) & 0xFFu)) &&
           writeByte(addr + 2, static_cast<std::uint8_t>((val >> 16) & 0xFFu)) &&
           writeByte(addr + 3, static_cast<std::uint8_t>((val >> 24) & 0xFFu));
}

void ArmCortexMCore::setNZ(std::uint32_t val) {
    xpsr_ = (xpsr_ & ~(XPSR_N | XPSR_Z)) |
            ((val & 0x80000000u) ? XPSR_N : 0u) |
            (val == 0u ? XPSR_Z : 0u);
}

std::uint32_t ArmCortexMCore::addWithFlags(std::uint32_t a, std::uint32_t b, std::uint32_t carryIn) {
    const std::uint64_t uSum = static_cast<std::uint64_t>(a) + b + carryIn;
    const std::uint32_t r = static_cast<std::uint32_t>(uSum & 0xFFFFFFFFu);
    const bool c = (uSum >> 32) != 0;
    const bool v = (((a ^ r) & (b ^ r)) & 0x80000000u) != 0;
    setNZ(r);
    xpsr_ = (xpsr_ & ~(XPSR_C | XPSR_V)) | (c ? XPSR_C : 0u) | (v ? XPSR_V : 0u);
    return r;
}

bool ArmCortexMCore::evalCond(std::uint8_t cond) const {
    const bool N = (xpsr_ & XPSR_N) != 0;
    const bool Z = (xpsr_ & XPSR_Z) != 0;
    const bool C = (xpsr_ & XPSR_C) != 0;
    const bool V = (xpsr_ & XPSR_V) != 0;
    switch (cond & 0x0Fu) {
        case 0x0: return Z;             // EQ
        case 0x1: return !Z;            // NE
        case 0x2: return C;             // CS/HS
        case 0x3: return !C;            // CC/LO
        case 0x4: return N;             // MI
        case 0x5: return !N;            // PL
        case 0x6: return V;             // VS
        case 0x7: return !V;            // VC
        case 0x8: return C && !Z;       // HI
        case 0x9: return !C || Z;       // LS
        case 0xA: return N == V;        // GE
        case 0xB: return N != V;        // LT
        case 0xC: return !Z && (N == V);// GT
        case 0xD: return Z || (N != V); // LE
        default:  return true;
    }
}

void ArmCortexMCore::tickSysTick(int cycles) {
    if (!(systCsr_ & 1u)) return;
    // STM32F1 profile: HCLK or HCLK/8. Count only 1 -> 0, not the reload edge.
    for (int i = 0; i < cycles; ++i) {
        if (!(systCsr_ & 4u) && ++systDivider_ < 8) continue;
        systDivider_ = 0;
        if (!systCvr_) { systCvr_ = systRvr_; continue; }
        if (--systCvr_ == 0) {
            ++sysTickCount_;
            systCsr_ |= 1u << 16;
            if (systCsr_ & 2u) systPending_ = true;
        }
    }
}

unsigned ArmCortexMCore::pendingException() const {
    const auto eligible = irqPending_ & irqEnable_;
    unsigned best = systPending_ ? 15u : 0u;
    if (eligible) for (unsigned i = 0; i < 32; ++i) {
        if ((eligible & (1u << i)) && (!best || priorities_[16 + i] < priorities_[best]))
            best = 16 + i;
    }
    return best;
}

bool ArmCortexMCore::enterException(unsigned number) {
    const auto active = xpsr_ & 0x1FFu;
    if (active && priorities_[number] >= priorities_[active]) return true;
    const auto handler = readWord(kFlashBase + 4u * number);
    if (!(handler & 1u) || handler < kFlashBase || handler >= kFlashBase + kFlashSize) return false;
    const auto sp = regs_[13];
    if ((sp & 3u) || sp < kSramBase + 32u || sp > kSramBase + kSramSize) return false;
    const auto base = (sp - 32u) & ~7u;
    const std::uint32_t frame[] = {regs_[0], regs_[1], regs_[2], regs_[3], regs_[12],
        regs_[14], regs_[15], xpsr_ | ((sp & 4u) ? (1u << 9) : 0u)};
    for (unsigned i = 0; i < 8; ++i) if (!writeWord(base + i * 4, frame[i])) return false;
    regs_[13] = base;
    regs_[14] = active ? 0xFFFFFFF1u : 0xFFFFFFF9u;
    regs_[15] = handler & ~1u;
    xpsr_ = (xpsr_ & ~0x1FFu) | number;
    if (number == 15) systPending_ = false;
    else irqPending_ &= ~(1u << (number - 16));
    ++exceptionsTaken_;
    return true;
}

bool ArmCortexMCore::leaveException(std::uint32_t token) {
    const auto base = regs_[13];
    if (!(xpsr_ & 0x1FFu) || (base & 3u) || base < kSramBase || base > kSramBase + kSramSize - 32u) return false;
    const auto psr = readWord(base + 28);
    const auto prior = psr & 0x1FFu;
    const auto sp = base + 32u + ((psr & (1u << 9)) ? 4u : 0u);
    if (!(psr & (1u << 24)) || (prior && (prior < 15 || prior >= priorities_.size())) ||
        token != (prior ? 0xFFFFFFF1u : 0xFFFFFFF9u) || sp > kSramBase + kSramSize) return false;
    constexpr unsigned frameRegs[] = {0, 1, 2, 3, 12, 14, 15};
    for (unsigned i = 0; i < 7; ++i) regs_[frameRegs[i]] = readWord(base + 4 * i);
    regs_[13] = sp;
    xpsr_ = psr & ~(1u << 9);
    return true;
}

bool ArmCortexMCore::step(std::string* errOut) {
    if (halted_ || faulted_) return false;
    auto fault = [&](const char* msg) {
        halted_ = faulted_ = true;
        faultMsg_ = msg;
        if (errOut) *errOut = faultMsg_;
        return false;
    };
    const auto pending = pendingException();
    if (!primask_ && pending && !enterException(pending)) return fault("HardFault: vector o pila de excepcion invalidos");
    auto branchExchange = [&](std::uint32_t target) {
        if (target == 0xFFFFFFF1u || target == 0xFFFFFFF9u) return leaveException(target);
        if (target == 0xFFFFFFFFu && !(xpsr_ & 0x1FFu)) { halted_ = true; return true; }
        if (!(target & 1u)) return false;
        regs_[15] = target & ~1u;
        return true;
    };
    const std::uint32_t curPc = regs_[15];
    std::uint16_t op = 0;
    if (!readHalf(curPc, op)) {
        faulted_ = true; halted_ = true;
        faultMsg_ = "HardFault: fetch fuera de Flash en PC";
        if (errOut) *errOut = faultMsg_;
        return false;
    }
    regs_[15] = curPc + 2u;
    int cycles = 1;

    // 32-bit Thumb-2 BL (11110 S imm10 | 11 J1 1 J2 imm11)
    if ((op & 0xF800u) == 0xF000u) {
        std::uint16_t op2 = 0;
        if (!readHalf(curPc + 2u, op2)) return fault("HardFault: Thumb-32 incompleto");
        regs_[15] = curPc + 4u;
        if ((op & 0xFB70u) == 0xF240u && !(op2 & 0x8000u)) { // Thumb-2 MOVW / MOVT (M3)
            const auto d = (op2 >> 8) & 0xFu;
            if (d == 13 || d == 15) return fault("UsageFault: registro MOVW/MOVT invalido");
            const std::uint32_t imm = ((op & 0xFu) << 12) | ((op & 0x0400u) << 1) |
                                      ((op2 & 0x7000u) >> 4) | (op2 & 0xFFu);
            regs_[d] = (op & 0x80u) ? ((regs_[d] & 0xFFFFu) | (imm << 16)) : imm;
        } else if ((op2 & 0xD000u) == 0xD000u) {
            const std::uint32_t S = (op >> 10) & 1u;
            const std::uint32_t J1 = (op2 >> 13) & 1u;
            const std::uint32_t J2 = (op2 >> 11) & 1u;
            const std::uint32_t I1 = (~(J1 ^ S)) & 1u;
            const std::uint32_t I2 = (~(J2 ^ S)) & 1u;
            std::int32_t imm = static_cast<std::int32_t>(
                (S << 24) | (I1 << 23) | (I2 << 22) |
                ((static_cast<std::uint32_t>(op & 0x03FFu)) << 12) |
                ((static_cast<std::uint32_t>(op2 & 0x07FFu)) << 1));
            if (S) imm |= static_cast<std::int32_t>(0xFE000000u);
            regs_[14] = (curPc + 4u) | 1u;
            regs_[15] = static_cast<std::uint32_t>(static_cast<std::int32_t>(curPc + 4u) + imm);
            cycles = 3;
        } else return fault("UsageFault: instruccion Thumb-32 no soportada");
    } else if (op == 0xB662u || op == 0xB672u) { // CPSIE i / CPSID i
        primask_ = (op & 0x10u) != 0;
    } else if ((op & 0xFF00u) == 0xBE00u) { // BKPT #imm8 -> clean halt
        halted_ = true;
    } else if (op == 0xBF00u) { // NOP
        cycles = 1;
    } else if ((op & 0xF800u) == 0x0000u) { // LSLS Rd, Rm, #imm5
        const int d = op & 7, m = (op >> 3) & 7, imm5 = (op >> 6) & 31;
        const std::uint32_t v = regs_[m];
        const std::uint32_t r = (imm5 == 0) ? v : (v << imm5);
        if (imm5 > 0) xpsr_ = (xpsr_ & ~XPSR_C) | (((v >> (32 - imm5)) & 1u) ? XPSR_C : 0u);
        regs_[d] = r; setNZ(r);
    } else if ((op & 0xF800u) == 0x0800u) { // LSRS Rd, Rm, #imm5
        const int d = op & 7, m = (op >> 3) & 7, imm5 = (op >> 6) & 31;
        const std::uint32_t v = regs_[m];
        const std::uint32_t r = (imm5 == 0) ? 0u : (v >> imm5);
        xpsr_ = (xpsr_ & ~XPSR_C) | (((imm5 == 0 ? (v >> 31) : (v >> (imm5 - 1))) & 1u) ? XPSR_C : 0u);
        regs_[d] = r; setNZ(r);
    } else if ((op & 0xF800u) == 0x1000u) { // ASRS Rd, Rm, #imm5
        const int d = op & 7, m = (op >> 3) & 7, imm5 = (op >> 6) & 31;
        const std::int32_t sv = static_cast<std::int32_t>(regs_[m]);
        xpsr_ = (xpsr_ & ~XPSR_C) | (((regs_[m] >> (imm5 ? imm5 - 1 : 31)) & 1u) ? XPSR_C : 0u);
        const std::uint32_t r = static_cast<std::uint32_t>(imm5 == 0 ? (sv >> 31) : (sv >> imm5));
        regs_[d] = r; setNZ(r);
    } else if ((op & 0xF800u) == 0x1800u) { // ADDS/SUBS Rd, Rn, Rm/imm3
        const int d = op & 7, n = (op >> 3) & 7, m = (op >> 6) & 7;
        const bool isSub = (op & 0x0200u) != 0;
        const bool isImm = (op & 0x0400u) != 0;
        const std::uint32_t b = isImm ? static_cast<std::uint32_t>(m) : regs_[m];
        regs_[d] = isSub ? addWithFlags(regs_[n], ~b, 1u) : addWithFlags(regs_[n], b, 0u);
    } else if ((op & 0xE000u) == 0x2000u) { // MOVS / CMP / ADDS / SUBS imm8
        const int subOp = (op >> 11) & 3;
        const int r = (op >> 8) & 7;
        const std::uint32_t imm8 = op & 0xFFu;
        if (subOp == 0) { regs_[r] = imm8; setNZ(imm8); }
        else if (subOp == 1) { (void)addWithFlags(regs_[r], ~imm8, 1u); }
        else if (subOp == 2) { regs_[r] = addWithFlags(regs_[r], imm8, 0u); }
        else { regs_[r] = addWithFlags(regs_[r], ~imm8, 1u); }
    } else if ((op & 0xFC00u) == 0x4000u) { // ALU register ops (ANDS/EORS/ORRS/MULS/MVNS/CMP/etc.)
        const int alu = (op >> 6) & 0x0F;
        const int d = op & 7, m = (op >> 3) & 7;
        switch (alu) {
            case 0x0: regs_[d] &= regs_[m]; setNZ(regs_[d]); break;
            case 0x1: regs_[d] ^= regs_[m]; setNZ(regs_[d]); break;
            case 0x2: case 0x3: case 0x4: case 0x7: { // LSL, LSR, ASR, ROR by register
                const auto amount = regs_[m] & 0xFFu;
                const auto v = regs_[d];
                if (amount) {
                    unsigned carry = 0;
                    if (alu == 2) {
                        carry = amount <= 32 ? ((v >> (32 - amount)) & 1u) : 0u;
                        regs_[d] = amount < 32 ? (v << amount) : 0u;
                    } else if (alu == 3) {
                        carry = amount <= 32 ? ((v >> (amount - 1)) & 1u) : 0u;
                        regs_[d] = amount < 32 ? (v >> amount) : 0u;
                    } else if (alu == 4) {
                        carry = (v >> std::min(31u, amount - 1)) & 1u;
                        regs_[d] = static_cast<std::uint32_t>(static_cast<std::int32_t>(v) >> std::min(31u, amount));
                    } else {
                        regs_[d] = std::rotr(v, static_cast<int>(amount));
                        carry = regs_[d] >> 31;
                    }
                    xpsr_ = (xpsr_ & ~XPSR_C) | (carry ? XPSR_C : 0u);
                }
                setNZ(regs_[d]);
                break;
            }
            case 0x5: regs_[d] = addWithFlags(regs_[d], regs_[m], (xpsr_ & XPSR_C) != 0); break;
            case 0x6: regs_[d] = addWithFlags(regs_[d], ~regs_[m], (xpsr_ & XPSR_C) != 0); break;
            case 0x8: setNZ(regs_[d] & regs_[m]); break;
            case 0x9: regs_[d] = addWithFlags(0u, ~regs_[m], 1u); break;
            case 0xA: (void)addWithFlags(regs_[d], ~regs_[m], 1u); break;
            case 0xB: (void)addWithFlags(regs_[d], regs_[m], 0u); break;
            case 0xC: regs_[d] |= regs_[m]; setNZ(regs_[d]); break;
            case 0xD: regs_[d] *= regs_[m]; setNZ(regs_[d]); break;
            case 0xE: regs_[d] &= ~regs_[m]; setNZ(regs_[d]); break;
            case 0xF: regs_[d] = ~regs_[m]; setNZ(regs_[d]); break;
            default: break;
        }
    } else if ((op & 0xFC00u) == 0x4400u) { // Special data & BX/BLX
        const int sub = (op >> 8) & 3;
        const int m = (op >> 3) & 0x0F;
        const int d = ((op >> 4) & 8) | (op & 7);
        if (sub == 0) { regs_[d] += regs_[m]; }
        else if (sub == 1) { (void)addWithFlags(regs_[d], ~regs_[m], 1u); }
        else if (sub == 2) { regs_[d] = regs_[m]; }
        else if (sub == 3) { // BX / BLX
            const bool link = (op & 0x0080u) != 0;
            const auto target = regs_[m];
            if (link) regs_[14] = (curPc + 2u) | 1u;
            if (!branchExchange(target)) return fault("UsageFault: BX/BLX invalido");
            cycles = 2;
        }
    } else if ((op & 0xF800u) == 0x4800u) { // LDR Rt, [PC, #imm8*4]
        const int t = (op >> 8) & 7;
        const std::uint32_t addr = ((curPc + 4u) & ~3u) + ((op & 0xFFu) << 2);
        bool ok = false;
        regs_[t] = readWord(addr, &ok);
        if (!ok) { faulted_ = true; halted_ = true; faultMsg_ = "HardFault LDR PC-rel"; if (errOut) *errOut = faultMsg_; return false; }
        cycles = 2;
    } else if ((op & 0xE000u) == 0x6000u) { // STR/LDR imm5*4, STRB/LDRB imm5
        const bool isByte = (op & 0x1000u) != 0;
        const bool isLoad = (op & 0x0800u) != 0;
        const int imm5 = (op >> 6) & 31, n = (op >> 3) & 7, t = op & 7;
        const std::uint32_t addr = regs_[n] + static_cast<std::uint32_t>(isByte ? imm5 : (imm5 << 2));
        bool ok = false;
        if (isLoad) {
            if (isByte) { std::uint8_t b = 0; ok = readByte(addr, b); if (ok) regs_[t] = b; }
            else { regs_[t] = readWord(addr, &ok); }
        } else {
            ok = isByte ? writeByte(addr, static_cast<std::uint8_t>(regs_[t] & 0xFFu))
                        : writeWord(addr, regs_[t]);
        }
        if (!ok) { faulted_ = true; halted_ = true; faultMsg_ = "HardFault mem access"; if (errOut) *errOut = faultMsg_; return false; }
        cycles = 2;
    } else if ((op & 0xF000u) == 0x9000u) { // STR/LDR Rt, [SP, #imm8*4]
        const bool isLoad = (op & 0x0800u) != 0;
        const int t = (op >> 8) & 7;
        const std::uint32_t addr = regs_[13] + ((op & 0xFFu) << 2);
        bool ok = false;
        if (isLoad) regs_[t] = readWord(addr, &ok);
        else ok = writeWord(addr, regs_[t]);
        if (!ok) { faulted_ = true; halted_ = true; return false; }
        cycles = 2;
    } else if ((op & 0xF600u) == 0xB400u) { // PUSH / POP
        const bool isPop = (op & 0x0800u) != 0;
        const bool extra = (op & 0x0100u) != 0;
        const std::uint8_t mask = static_cast<std::uint8_t>(op & 0xFFu);
        if (!isPop) {
            if (extra) { regs_[13] -= 4u; writeWord(regs_[13], regs_[14]); }
            for (int r = 7; r >= 0; --r) if (mask & (1u << r)) { regs_[13] -= 4u; writeWord(regs_[13], regs_[r]); }
        } else {
            for (int r = 0; r < 8; ++r) if (mask & (1u << r)) { regs_[r] = readWord(regs_[13]); regs_[13] += 4u; }
            if (extra) {
                const auto target = readWord(regs_[13]);
                regs_[13] += 4u;
                if (!branchExchange(target)) return fault("UsageFault: POP PC invalido");
            }
        }
        cycles = 3;
    } else if ((op & 0xF000u) == 0xD000u) { // B<cond> imm8*2
        const std::uint8_t cond = static_cast<std::uint8_t>((op >> 8) & 0x0F);
        if (cond == 0x0Eu) return fault("UsageFault: UDF");
        if (cond == 0x0Fu) { // SVC #imm8
            halted_ = true;
        } else if (evalCond(cond)) {
            const std::int8_t off = static_cast<std::int8_t>(op & 0xFFu);
            regs_[15] = static_cast<std::uint32_t>(static_cast<std::int32_t>(curPc + 4u) + static_cast<std::int32_t>(off) * 2);
            cycles = 2;
        }
    } else if ((op & 0xF800u) == 0xE000u) { // B imm11*2
        std::int32_t imm = static_cast<std::int32_t>(op & 0x07FFu);
        if (imm & 0x0400) imm |= static_cast<std::int32_t>(0xFFFFF800u);
        regs_[15] = static_cast<std::uint32_t>(static_cast<std::int32_t>(curPc + 4u) + imm * 2);
        cycles = 2;
    } else {
        faulted_ = true; halted_ = true;
        char buf[64]; std::snprintf(buf, sizeof(buf), "UsageFault: opcode Thumb 0x%04X no soportado", op);
        faultMsg_ = buf;
        if (errOut) *errOut = faultMsg_;
        return false;
    }

    ++instCount_;
    cycleCount_ += static_cast<std::uint64_t>(cycles);
    tickSysTick(cycles);
    return true;
}

ArmCortexMResult ArmCortexMCore::run(std::uint64_t maxSteps) {
    ArmCortexMResult r;
    std::string err;
    for (std::uint64_t s = 0; s < maxSteps && !halted_ && !faulted_; ++s) {
        if (!step(&err)) break;
    }
    r.ok = !faulted_;
    r.halted = halted_;
    r.faulted = faulted_;
    r.error = faulted_ ? faultMsg_ : err;
    r.instructionsExecuted = instCount_;
    r.cycles = cycleCount_;
    r.pc = regs_[15];
    r.gpioA = gpioA_;
    r.gpioC = gpioC_;
    r.sysTickCount = sysTickCount_;
    r.regs = regs_;
    r.uartTx = uartTx_;
    return r;
}

std::string ArmCortexMCore::toJson() const {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.arm-cortex-m/1.0\",\"arch\":\"ARMv6-M/Thumb\""
       << ",\"pc\":" << regs_[15]
       << ",\"sp\":" << regs_[13]
       << ",\"lr\":" << regs_[14]
       << ",\"xpsr\":" << xpsr_
       << ",\"halted\":" << boolean(halted_)
       << ",\"faulted\":" << boolean(faulted_)
       << ",\"fault\":" << q(faultMsg_)
       << ",\"instructions\":" << instCount_
       << ",\"cycles\":" << cycleCount_
       << ",\"gpioA\":" << gpioA_
       << ",\"gpioC\":" << gpioC_
       << ",\"sysTickCount\":" << sysTickCount_
       << ",\"exceptionsTaken\":" << exceptionsTaken_
       << ",\"activeException\":" << (xpsr_ & 0x1FFu)
       << ",\"irqPending\":" << irqPending_
       << ",\"ok\":" << boolean(!faulted_)
       << ",\"irqEnable\":" << irqEnable_
       << ",\"r0\":" << regs_[0]
       << ",\"uartTx\":" << q(uartTx_) << "}";
    return os.str();
}

// ============================================================================
// Memory Hierarchy Simulator (L1 + L2 Set-Associative LRU Cache + SDRAM)
// ============================================================================

MemoryHierarchyResult simulateMemoryHierarchy(const MemoryHierarchyConfig& cfg,
                                              const std::vector<std::uint32_t>& addressTrace) {
    MemoryHierarchyResult res;
    auto validCache = [](std::size_t bytes, std::size_t line, std::size_t ways) {
        return line && ways && line <= UINT32_MAX && bytes % line == 0 && bytes / line >= ways &&
               bytes / line <= (1u << 20) && (bytes / line) % ways == 0;
    };
    if (!validCache(cfg.l1SizeBytes, cfg.l1LineBytes, cfg.l1Ways) ||
        !validCache(cfg.l2SizeBytes, cfg.l2LineBytes, cfg.l2Ways) ||
        cfg.l2LineBytes % cfg.l1LineBytes != 0 || cfg.sdramRowBytes == 0 ||
        cfg.sdramRowBytes > UINT32_MAX || cfg.sdramRowBytes % cfg.l2LineBytes != 0 ||
        cfg.l1HitCycles < 0 || cfg.l2HitCycles < 0 || cfg.sdramRowHitCycles < 0 || cfg.sdramRowMissCycles < 0) {
        res.error = "Configuracion de cache L1/L2 invalida";
        return res;
    }
    if (addressTrace.empty()) {
        res.error = "Traza de direcciones vacia";
        return res;
    }

    struct Line { bool valid = false; std::uint32_t tag = 0; std::uint64_t lru = 0; };
    const std::size_t l1Sets = cfg.l1SizeBytes / (cfg.l1LineBytes * cfg.l1Ways);
    const std::size_t l2Sets = cfg.l2SizeBytes / (cfg.l2LineBytes * cfg.l2Ways);
    std::vector<std::vector<Line>> l1(l1Sets, std::vector<Line>(cfg.l1Ways));
    std::vector<std::vector<Line>> l2(l2Sets, std::vector<Line>(cfg.l2Ways));

    auto probeCache = [](std::vector<std::vector<Line>>& cache, std::size_t lineBytes,
                         std::uint32_t addr, std::uint64_t stamp) -> bool {
        const std::uint32_t block = addr / static_cast<std::uint32_t>(lineBytes);
        const std::size_t setIdx = block % cache.size();
        const std::uint32_t tag = block / static_cast<std::uint32_t>(cache.size());
        auto& ways = cache[setIdx];
        for (auto& w : ways) {
            if (w.valid && w.tag == tag) { w.lru = stamp; return true; }
        }
        auto victim = std::min_element(ways.begin(), ways.end(), [](const Line& a, const Line& b) {
            if (a.valid != b.valid) return !a.valid;
            return a.lru < b.lru;
        });
        victim->valid = true;
        victim->tag = tag;
        victim->lru = stamp;
        return false;
    };

    bool sdramRowOpen = false;
    std::uint32_t openRow = 0;
    std::uint64_t stamp = 0;
    for (std::uint32_t addr : addressTrace) {
        ++stamp;
        ++res.totalAccesses;
        if (probeCache(l1, cfg.l1LineBytes, addr, stamp)) {
            ++res.l1Hits;
            res.totalCycles += static_cast<std::uint64_t>(cfg.l1HitCycles);
            continue;
        }
        ++res.l1Misses;
        if (probeCache(l2, cfg.l2LineBytes, addr, stamp)) {
            ++res.l2Hits;
            res.totalCycles += static_cast<std::uint64_t>(cfg.l1HitCycles) + cfg.l2HitCycles;
            continue;
        }
        ++res.l2Misses;
        const std::uint32_t row = addr / static_cast<std::uint32_t>(cfg.sdramRowBytes);
        if (sdramRowOpen && row == openRow) {
            ++res.sdramRowHits;
            res.totalCycles += static_cast<std::uint64_t>(cfg.l1HitCycles) + cfg.l2HitCycles + cfg.sdramRowHitCycles;
        } else {
            ++res.sdramRowMisses;
            sdramRowOpen = true;
            openRow = row;
            res.totalCycles += static_cast<std::uint64_t>(cfg.l1HitCycles) + cfg.l2HitCycles + cfg.sdramRowMissCycles;
        }
    }

    res.l1HitRatePct = 100.0 * static_cast<double>(res.l1Hits) / static_cast<double>(res.totalAccesses);
    res.l2HitRatePct = (res.l1Misses > 0) ? (100.0 * static_cast<double>(res.l2Hits) / static_cast<double>(res.l1Misses)) : 100.0;
    res.sdramRowHitRatePct = (res.l2Misses > 0) ? (100.0 * static_cast<double>(res.sdramRowHits) / static_cast<double>(res.l2Misses)) : 100.0;
    res.amatCycles = static_cast<double>(res.totalCycles) / static_cast<double>(res.totalAccesses);
    res.ok = true;
    return res;
}

std::string memoryHierarchyToJson(const MemoryHierarchyResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.memory-hierarchy/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"totalAccesses\":" << r.totalAccesses
       << ",\"l1Hits\":" << r.l1Hits << ",\"l1Misses\":" << r.l1Misses
       << ",\"l1HitRatePct\":" << num(r.l1HitRatePct)
       << ",\"l2Hits\":" << r.l2Hits << ",\"l2Misses\":" << r.l2Misses
       << ",\"l2HitRatePct\":" << num(r.l2HitRatePct)
       << ",\"sdramRowHits\":" << r.sdramRowHits << ",\"sdramRowMisses\":" << r.sdramRowMisses
       << ",\"sdramRowHitRatePct\":" << num(r.sdramRowHitRatePct)
       << ",\"amatCycles\":" << num(r.amatCycles)
       << ",\"totalCycles\":" << r.totalCycles << "}";
    return os.str();
}

} // namespace lab::mcu
