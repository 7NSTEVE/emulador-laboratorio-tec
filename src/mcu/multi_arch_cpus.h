#pragma once
// Multi-Architecture Microcontroller, Classical CPU, Fixed-Point DSP, Block Storage,
// and L1/L2/L3 + Virtual Memory / Branch Predictor Simulation Engines (Plan v4 + TEC BOM).
// Pure C++23 STL (zero Qt or external dependencies).

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lab::mcu {

// ============================================================================
// 1. Microchip PIC16 Mid-Range 14-Bit ISA Core (PIC16F84A / PIC16F877A)
// ============================================================================
struct Pic16Result {
    bool ok = false;
    bool halted = false;
    bool sleeping = false;
    std::string device = "PIC16F84A";
    std::string error;
    std::uint8_t wReg = 0;
    std::uint8_t status = 0;
    std::uint8_t portA = 0;
    std::uint8_t portB = 0;
    std::uint8_t tmr0 = 0;
    std::uint16_t pc = 0;
    std::uint64_t instructionsExecuted = 0;
    std::uint64_t instructionCycles = 0; // Tcy = 4 / Fosc
    std::uint32_t interruptsTaken = 0;
    std::map<std::uint16_t, std::uint8_t> gprSample;
};

class Pic16Core {
public:
    static constexpr std::size_t kMaxProgramWords = 8192; // PIC16F877A max 8K x 14-bit
    static constexpr std::size_t kRamSize = 512;          // 4 banks x 128 bytes
    static constexpr std::uint8_t REG_INDF   = 0x00;
    static constexpr std::uint8_t REG_TMR0   = 0x01;
    static constexpr std::uint8_t REG_PCL    = 0x02;
    static constexpr std::uint8_t REG_STATUS = 0x03;
    static constexpr std::uint8_t REG_FSR    = 0x04;
    static constexpr std::uint8_t REG_PORTA  = 0x05;
    static constexpr std::uint8_t REG_PORTB  = 0x06;
    static constexpr std::uint8_t REG_PCLATH = 0x0A;
    static constexpr std::uint8_t REG_INTCON = 0x0B;

    static constexpr std::uint8_t ST_C   = 0x01;
    static constexpr std::uint8_t ST_DC  = 0x02;
    static constexpr std::uint8_t ST_Z   = 0x04;
    static constexpr std::uint8_t ST_RP0 = 0x20;
    static constexpr std::uint8_t ST_RP1 = 0x40;

    explicit Pic16Core(std::string device = "PIC16F84A");
    void reset(bool clearProgram = false);
    bool loadWords(const std::vector<std::uint16_t>& words, std::uint16_t baseAddr = 0);
    bool loadIntelHex(const std::string& hexText, std::string& errOut);
    bool step(std::string* errOut = nullptr);
    Pic16Result run(std::uint64_t maxSteps = 50000);

    std::uint8_t readRam(std::uint16_t fullAddr) const;
    void writeRam(std::uint16_t fullAddr, std::uint8_t val);

    static std::vector<std::uint16_t> buildSumAndPortBDemo(std::uint8_t nMax = 10);
    static std::vector<std::uint16_t> buildTmr0InterruptDemo();

private:
    std::string device_;
    std::uint16_t flashLimit_ = 1024; // 1K words for PIC16F84A, 8K for PIC16F877A
    std::array<std::uint16_t, kMaxProgramWords> prog_{};
    std::array<std::uint8_t, kRamSize> ram_{};
    std::array<std::uint16_t, 8> stack_{};
    int sp_ = 0;
    std::uint8_t w_ = 0;
    std::uint16_t pc_ = 0;
    std::uint64_t instCount_ = 0;
    std::uint64_t cycles_ = 0;
    std::uint32_t irqCount_ = 0;
    bool sleeping_ = false;
    bool halted_ = false;
    bool faulted_ = false;
    std::string faultMsg_;

    std::uint16_t mapBankedAddr(std::uint8_t f7) const;
    std::uint8_t readFile(std::uint8_t f7);
    void writeFile(std::uint8_t f7, std::uint8_t val);
    void tickTimer0(int cycles);
};

// ============================================================================
// 2. TI MSP430 16-Bit Von Neumann ISA Core (MSP430G2553)
// ============================================================================
struct Msp430Result {
    bool ok = false;
    bool halted = false;
    bool lowPowerMode = false;
    std::string device = "MSP430G2553";
    std::string error;
    std::array<std::uint16_t, 16> regs{};
    std::uint8_t p1Dir = 0;
    std::uint8_t p1Out = 0;
    std::uint64_t instructionsExecuted = 0;
    std::uint64_t cycles = 0;
};

class Msp430Core {
public:
    static constexpr std::uint16_t kFlashBase = 0xC000u; // 16 KB Flash (MSP430G2553)
    static constexpr std::uint16_t kRamBase   = 0x0200u; // 512 B SRAM
    static constexpr std::uint16_t REG_P1IN   = 0x0020u;
    static constexpr std::uint16_t REG_P1OUT  = 0x0021u;
    static constexpr std::uint16_t REG_P1DIR  = 0x0022u;
    static constexpr std::uint16_t REG_WDTCTL = 0x0120u;

    static constexpr std::uint16_t SR_C      = 0x0001u;
    static constexpr std::uint16_t SR_Z      = 0x0002u;
    static constexpr std::uint16_t SR_N      = 0x0004u;
    static constexpr std::uint16_t SR_GIE    = 0x0008u;
    static constexpr std::uint16_t SR_CPUOFF = 0x0010u;
    static constexpr std::uint16_t SR_V      = 0x0100u;

    Msp430Core();
    void reset(bool clearMem = false);
    bool loadProgramWords(const std::vector<std::uint16_t>& words, std::uint16_t baseAddr = kFlashBase);
    bool step(std::string* errOut = nullptr);
    Msp430Result run(std::uint64_t maxSteps = 50000);

    static std::vector<std::uint16_t> buildSumAndGpioDemo(std::uint16_t nMax = 10);

private:
    std::array<std::uint16_t, 16> r_{}; // R0=PC, R1=SP, R2=SR/CG1, R3=CG2, R4..R15
    std::vector<std::uint8_t> mem_;     // 64 KB unified address space
    std::uint64_t instCount_ = 0;
    std::uint64_t cycles_ = 0;
    bool halted_ = false;
    bool lpm_ = false;
    bool faulted_ = false;
    std::string faultMsg_;

    std::uint8_t rd8(std::uint16_t addr) const;
    std::uint16_t rd16(std::uint16_t addr) const;
    void wr8(std::uint16_t addr, std::uint8_t v);
    void wr16(std::uint16_t addr, std::uint16_t v);
};

// ============================================================================
// 3. Classical 8-Bit CPU Cores: Intel 8051 (MCS-51) & MOS 6502
// ============================================================================
struct ClassicCpuResult {
    bool ok = false;
    bool halted = false;
    std::string arch; // "8051" | "6502"
    std::string error;
    std::uint16_t pc = 0;
    std::uint8_t acc = 0;
    std::uint8_t regBOrX = 0;
    std::uint8_t regY = 0;
    std::uint8_t sp = 0;
    std::uint8_t flags = 0;
    std::uint8_t port1 = 0;
    std::uint64_t instructionsExecuted = 0;
    std::uint64_t cycles = 0;
};

ClassicCpuResult run8051Program(const std::vector<std::uint8_t>& rom, std::uint64_t maxSteps = 20000);
std::vector<std::uint8_t> build8051SumAndMulDemo(std::uint8_t nMax = 10);

ClassicCpuResult run6502Program(const std::vector<std::uint8_t>& code, std::uint16_t loadAddr = 0x8000u,
                                std::uint64_t maxSteps = 20000);
std::vector<std::uint8_t> build6502SumDemo(std::uint8_t nMax = 10);

// ============================================================================
// 4. Unified Multi-Architecture / DSP / Block Storage / L1-L2-L3 + VM Runner
// ============================================================================
struct MultiArchRunResult {
    bool ok = false;
    std::string error;
    std::string arch;
    std::string family;
    bool executedRealIsa = false;
    bool referenceParityVerified = false;
    std::map<std::string, double> metrics;
    std::string summary;
};

// Supported architectures/profiles:
//   pic16f84a, pic16f877a, msp430g2553, 8051, 6502,
//   stm32f103, stm32f401, stm32f407, stm32g0,
//   cortex_m0, cortex_m0plus, cortex_m3, cortex_m4,
//   esp32c3, esp32, esp8266, rp2040, rp2350, rpi4,
//   arduino_nano, arduino_mega2560, arduino_leonardo, arduino_uno_r4,
//   atmega2560, atmega32u4, attiny85,
//   dsp_q15, storage_nvme, storage_sata, storage_usb,
//   mem_l1l2l3_vm, branch_pred
MultiArchRunResult runMultiArchProfile(const std::string& arch, int param = 10);
std::string multiArchResultToJson(const MultiArchRunResult& r);

} // namespace lab::mcu
