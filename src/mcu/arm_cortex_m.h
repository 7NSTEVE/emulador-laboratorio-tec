#pragma once
// Native ARM Cortex-M0/M3 Thumb-16/32 CPU Core + STM32-style Peripherals (GPIO/USART1/SysTick)
// + Memory Hierarchy Simulator (SRAM 62256, N-Way Set-Associative LRU L1/L2 Cache, SDRAM Row-Buffer Timing).
// Pure C++23 STL (zero Qt or external dependencies).

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace lab::mcu {

struct ArmCortexMResult {
    bool ok = false;
    bool halted = false;
    bool faulted = false;
    std::string error;
    std::uint64_t instructionsExecuted = 0;
    std::uint64_t cycles = 0;
    std::uint32_t pc = 0;
    std::uint32_t gpioA = 0;
    std::uint32_t gpioC = 0;
    std::uint32_t sysTickCount = 0;
    std::array<std::uint32_t, 16> regs{};
    std::string uartTx;
};

class ArmCortexMCore {
public:
    enum class PeripheralProfile { Stm32F1Subset, Rp2040SioSubset };

    static constexpr std::uint32_t kFlashBase = 0x08000000u;
    static constexpr std::size_t   kFlashSize = 65536u;       // 64 KB Flash
    static constexpr std::uint32_t kSramBase  = 0x20000000u;
    static constexpr std::size_t   kSramSize  = 20480u;       // 20 KB SRAM (STM32F103C8)

    // STM32F1-compatible MMIO peripheral registers
    static constexpr std::uint32_t REG_GPIOA_ODR  = 0x4001080Cu;
    static constexpr std::uint32_t REG_GPIOA_IDR  = 0x40010808u;
    static constexpr std::uint32_t REG_GPIOC_ODR  = 0x4001100Cu;
    static constexpr std::uint32_t REG_USART1_SR  = 0x40013800u;
    static constexpr std::uint32_t REG_USART1_DR  = 0x40013804u;
    static constexpr std::uint32_t REG_SYST_CSR   = 0xE000E010u;
    static constexpr std::uint32_t REG_SYST_RVR   = 0xE000E014u;
    static constexpr std::uint32_t REG_SYST_CVR   = 0xE000E018u;

    // RP2040 SIO GPIO0..29 only (single-core word accesses). IN is read-only,
    // OUT/OE are readable; SET/CLR/XOR are write-only. No pad mux or boot ROM.
    static constexpr std::uint32_t kRp2040SioBase = 0xD0000000u;
    static constexpr std::uint32_t REG_SIO_GPIO_IN      = kRp2040SioBase + 0x004u;
    static constexpr std::uint32_t REG_SIO_GPIO_OUT     = kRp2040SioBase + 0x010u;
    static constexpr std::uint32_t REG_SIO_GPIO_OUT_SET = kRp2040SioBase + 0x014u;
    static constexpr std::uint32_t REG_SIO_GPIO_OUT_CLR = kRp2040SioBase + 0x018u;
    static constexpr std::uint32_t REG_SIO_GPIO_OUT_XOR = kRp2040SioBase + 0x01Cu;
    static constexpr std::uint32_t REG_SIO_GPIO_OE      = kRp2040SioBase + 0x020u;
    static constexpr std::uint32_t REG_SIO_GPIO_OE_SET  = kRp2040SioBase + 0x024u;
    static constexpr std::uint32_t REG_SIO_GPIO_OE_CLR  = kRp2040SioBase + 0x028u;
    static constexpr std::uint32_t REG_SIO_GPIO_OE_XOR  = kRp2040SioBase + 0x02Cu;

    // Cortex-M0 size profile: 32 external IRQs, four programmable priorities, MSP.
    static constexpr std::uint32_t REG_NVIC_ISER = 0xE000E100u;
    static constexpr std::uint32_t REG_NVIC_ICER = 0xE000E180u;
    static constexpr std::uint32_t REG_NVIC_ISPR = 0xE000E200u;
    static constexpr std::uint32_t REG_NVIC_ICPR = 0xE000E280u;
    static constexpr std::uint32_t REG_NVIC_IPR  = 0xE000E400u;
    static constexpr std::uint32_t REG_SCB_ICSR  = 0xE000ED04u;
    static constexpr std::uint32_t REG_SCB_SHPR3 = 0xE000ED20u;

    static constexpr std::uint32_t XPSR_N = 1u << 31;
    static constexpr std::uint32_t XPSR_Z = 1u << 30;
    static constexpr std::uint32_t XPSR_C = 1u << 29;
    static constexpr std::uint32_t XPSR_V = 1u << 28;

    ArmCortexMCore();
    explicit ArmCortexMCore(PeripheralProfile profile);

    void reset(bool clearFlash = false);
    bool loadRawBinary(const std::vector<std::uint8_t>& image, std::uint32_t baseAddr = kFlashBase);
    bool loadThumbWords(const std::vector<std::uint16_t>& code, std::uint32_t initialSp = kSramBase + kSramSize);
    bool loadIntelHex(const std::string& hexText, std::string& errOut);

    // Built-in authentic Thumb machine-code programs for STM32F1/Cortex-M verification
    static std::vector<std::uint16_t> buildSumAndUartDemoThumb(std::uint8_t nMax = 10);
    // Built-in instruction fixture, not a Pico SDK or UF2 image.
    static std::vector<std::uint16_t> buildRp2040SioDemoThumb();

    bool step(std::string* errOut = nullptr);
    ArmCortexMResult run(std::uint64_t maxSteps = 100000);

    std::uint32_t reg(int idx) const { return (idx >= 0 && idx < 16) ? regs_[static_cast<std::size_t>(idx)] : 0u; }
    std::uint32_t xpsr() const { return xpsr_; }
    std::uint32_t gpioA() const { return gpioA_; }
    std::uint32_t gpioC() const { return gpioC_; }
    const std::string& uartTx() const { return uartTx_; }
    std::uint32_t readWord(std::uint32_t addr, bool* okOut = nullptr) const;
    bool writeWord(std::uint32_t addr, std::uint32_t val);
    // Feed already sampled logical levels at the SIO input boundary. This
    // is not pad mux, voltage, timing, or automatic physical loopback.
    bool setRp2040SioInputSample(std::uint32_t levels);

    std::string toJson() const;

private:
    std::array<std::uint32_t, 16> regs_{}; // R0..R12, SP(13), LR(14), PC(15)
    std::uint32_t xpsr_ = 0x01000000u;     // T-bit = 1 (Thumb state)
    std::vector<std::uint8_t> flash_;
    std::vector<std::uint8_t> sram_;
    PeripheralProfile peripheralProfile_ = PeripheralProfile::Stm32F1Subset;
    static constexpr std::uint32_t kSioGpioMask = 0x3FFFFFFFu;
    std::uint32_t sioGpioIn_ = 0;
    std::uint32_t sioGpioOut_ = 0;
    std::uint32_t sioGpioOe_ = 0;
    std::uint32_t gpioA_ = 0;
    std::uint32_t gpioC_ = 0;
    mutable std::uint32_t systCsr_ = 0; // COUNTFLAG clears on MMIO read
    unsigned systDivider_ = 0;
    bool systPending_ = false;
    bool primask_ = false;
    std::uint32_t irqEnable_ = 0, irqPending_ = 0;
    std::array<std::uint8_t, 48> priorities_{};
    std::uint32_t exceptionsTaken_ = 0;
    std::uint32_t systRvr_ = 0;
    std::uint32_t systCvr_ = 0;
    std::uint32_t sysTickCount_ = 0;
    std::string uartTx_;
    std::uint64_t instCount_ = 0;
    std::uint64_t cycleCount_ = 0;
    bool halted_ = false;
    bool faulted_ = false;
    std::string faultMsg_;

    bool readByte(std::uint32_t addr, std::uint8_t& out) const;
    bool writeByte(std::uint32_t addr, std::uint8_t val);
    bool readHalf(std::uint32_t addr, std::uint16_t& out) const;
    bool writeHalf(std::uint32_t addr, std::uint16_t val);
    void setNZ(std::uint32_t val);
    std::uint32_t addWithFlags(std::uint32_t a, std::uint32_t b, std::uint32_t carryIn);
    bool evalCond(std::uint8_t cond) const;
    void tickSysTick(int cycles);
    unsigned pendingException() const;
    bool enterException(unsigned number);
    bool leaveException(std::uint32_t token);
};

// ============================================================================
// Memory Hierarchy Simulator (SRAM 62256 + N-Way LRU L1/L2 Cache + SDRAM Timing)
// ============================================================================
struct MemoryHierarchyConfig {
    std::size_t l1SizeBytes = 4096;
    std::size_t l1LineBytes = 32;
    std::size_t l1Ways = 2;
    std::size_t l2SizeBytes = 32768;
    std::size_t l2LineBytes = 32;
    std::size_t l2Ways = 4;
    int l1HitCycles = 1;
    int l2HitCycles = 10;
    int sdramRowHitCycles = 18;   // tCL + burst (row buffer hit)
    int sdramRowMissCycles = 52;  // tRP + tRCD + tCL (row buffer conflict/miss)
    std::size_t sdramRowBytes = 2048;
};

struct MemoryHierarchyResult {
    bool ok = false;
    std::string error;
    std::uint64_t totalAccesses = 0;
    std::uint64_t l1Hits = 0, l1Misses = 0;
    std::uint64_t l2Hits = 0, l2Misses = 0;
    std::uint64_t sdramRowHits = 0, sdramRowMisses = 0;
    double l1HitRatePct = 0.0;
    double l2HitRatePct = 0.0;
    double sdramRowHitRatePct = 0.0;
    double amatCycles = 0.0;
    std::uint64_t totalCycles = 0;
};

MemoryHierarchyResult simulateMemoryHierarchy(const MemoryHierarchyConfig& cfg,
                                              const std::vector<std::uint32_t>& addressTrace);
std::string memoryHierarchyToJson(const MemoryHierarchyResult& r);

} // namespace lab::mcu
