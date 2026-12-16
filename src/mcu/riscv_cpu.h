#pragma once
// riscv_cpu — ensamblador y simulador didáctico RISC-V RV32IMF en C++23 STL puro
// con 32 registros, llamadas ecall educativas (subconjuntos RARS y Venus), breakpoints y
// trazado de pipeline de 5 etapas (IF/ID/EX/MEM/WB) con riesgos RAW/Load-Use/Branch.
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace lab::mcu {

struct RiscvInstruction {
    std::uint32_t pc = 0;
    int sourceLine = 0;
    std::string rawText;
    std::string op;
    int rd = 0;
    int rs1 = 0;
    int rs2 = 0;
    int rs3 = 0; // third floating-point source of a fused instruction
    std::uint8_t rounding = 0xff; // 0..4 static, 7 dynamic, 0xff not rounded
    std::uint32_t fpReads = 0; // bit n denotes fn, including writable f0
    bool fpWrites = false;
    std::int32_t imm = 0;
    std::uint16_t csrAddr = 0;
    std::string targetLabel;
    bool writesRd = false;
    bool readsRs1 = false;
    bool readsRs2 = false;
    bool isLoad = false;
    bool isStore = false;
    bool isBranchOrJump = false;
    std::uint8_t instSizeBytes = 4; // 2 for RVC 16-bit compressed instructions, 4 for standard RV32
};

enum class RiscvPrivilege : std::uint8_t {
    User = 0,
    Supervisor = 1,
    Machine = 3
};

enum class RiscvEcallAbi : std::uint8_t { Rars, Venus };

struct PipelineSnapshot {
    std::uint64_t cycle = 0;
    std::string stageIF;
    std::string stageID;
    std::string stageEX;
    std::string stageMEM;
    std::string stageWB;
    std::string hazard = "NONE"; // "NONE" | "RAW_FORWARD" | "LOAD_USE_STALL" | "BRANCH_FLUSH"
};

struct RiscvRunResult {
    bool ok = false;
    bool halted = false;
    bool hitBreakpoint = false;
    bool faulted = false;
    std::string error;
    std::uint64_t instructionsExecuted = 0;
    std::uint64_t cycles = 0;
    std::uint64_t rawForwardCount = 0;
    std::uint64_t loadUseStallCount = 0;
    std::uint64_t branchFlushCount = 0;
    std::uint64_t divByZeroCount = 0;
    std::uint64_t trapCount = 0;
    std::uint64_t pageFaultCount = 0;
    std::uint64_t tlbHits = 0;
    std::uint64_t tlbMisses = 0;
    std::uint64_t bhtPredictions = 0;
    std::uint64_t bhtCorrect = 0;
    std::uint64_t l1iHits = 0;
    std::uint64_t l1iMisses = 0;
    std::uint64_t l1dHits = 0;
    std::uint64_t l1dMisses = 0;
    std::int32_t exitCode = 0;
    std::string consoleOut;
};

class RiscvCpu {
public:
    static constexpr std::uint32_t kTextBase    = 0x00400000u;
    static constexpr std::uint32_t kDataBase    = 0x10010000u;
    static constexpr std::uint32_t kDataSize    = 65536u;      // 64 KB .data
    static constexpr std::uint32_t kBitmapBase  = 0x10040000u; // RARS Bitmap Display MMIO (32x32 RGB32)
    static constexpr std::uint32_t kBitmapW     = 32u;
    static constexpr std::uint32_t kBitmapH     = 32u;
    static constexpr std::uint32_t kBitmapSize  = kBitmapW * kBitmapH * 4u;
    static constexpr std::uint32_t kStackBase   = 0x7FFF0000u;
    static constexpr std::uint32_t kStackSize   = 65536u;      // 64 KB stack
    static constexpr std::uint32_t kStackInit   = 0x7FFFEFFCu;

    RiscvCpu();

    void reset();
    bool assemble(const std::string& source, std::string& errOut);
    bool loadFile(const std::filesystem::path& path, std::string& errOut);
    static bool decodeRvc16(std::uint16_t hw, std::uint32_t pc, RiscvInstruction& out);
    bool loadRvcBinary(const std::vector<std::uint16_t>& halfwords, std::string& errOut);

    // Ejecución paso a paso y corrida acotada
    bool step(std::string* errOut = nullptr);
    RiscvRunResult run(std::uint64_t maxSteps = 200000);

    // Direcciones de instrucciones. run() se detiene antes de ejecutar el PC,
    // y una reanudación deja pasar una sola instrucción en el punto detenido.
    void addBreakpoint(std::uint32_t pc);
    void removeBreakpoint(std::uint32_t pc);
    void clearBreakpoints();
    const std::set<std::uint32_t>& breakpoints() const { return breakpoints_; }

    // RARS Bitmap Display MMIO inspection (0x10040000, 32x32 RGB32)
    std::uint32_t bitmapPixel(std::uint32_t x, std::uint32_t y) const;
    std::size_t bitmapNonZeroPixels() const;
    std::uint64_t rvcInstructionCount() const { return rvcInstCount_; }

    // Configuración de trampa opcional por división entre cero (útil para pruebas negativas)
    void setTrapOnDivByZero(bool enable) { trapOnDivByZero_ = enable; }

    // RARS por defecto. La convención elegida se conserva al resetear o cargar código.
    void setEcallAbi(RiscvEcallAbi abi) { ecallAbi_ = abi; }
    RiscvEcallAbi ecallAbi() const { return ecallAbi_; }
    void setStdin(std::string input) { stdinBuf_ = std::move(input); stdinPos_ = 0; }

    // Inspección de estado
    std::uint32_t pc() const { return pc_; }
    RiscvPrivilege privilege() const { return priv_; }
    std::int32_t reg(int index) const;
    std::int32_t regByName(const std::string& name) const;
    void setReg(int index, std::int32_t val);
    float freg(int index) const;
    float fregByName(const std::string& name) const;
    void setFreg(int index, float val);
    const std::array<std::int32_t, 32>& regs() const { return regs_; }
    const std::array<float, 32>& fregs() const { return fregs_; }
    static const char* abiName(int index);
    static int parseRegName(const std::string& name);
    static int parseFregName(const std::string& name);
    static int parseCsrName(const std::string& name);

    // CSRs & Sv32 Virtual Memory MMU inspection
    std::uint32_t readCsr(std::uint16_t addr) const;
    void writeCsr(std::uint16_t addr, std::uint32_t val);
    bool translateSv32(std::uint32_t vaddr, int accessType, std::uint32_t& paddrOut, std::uint32_t& faultCauseOut);
    void flushTlb() { tlb_.clear(); }

    bool readMem32(std::uint32_t addr, std::int32_t& out) const;
    bool writeMem32(std::uint32_t addr, std::int32_t val);

    bool isHalted() const { return halted_; }
    bool isFaulted() const { return faulted_; }
    const std::string& faultMessage() const { return faultMsg_; }
    const std::string& consoleOutput() const { return consoleOut_; }
    std::uint64_t instructionCount() const { return instCount_; }
    std::uint64_t cycleCount() const { return cycleCount_; }
    std::uint64_t rawForwardCount() const { return rawForwards_; }
    std::uint64_t loadUseStallCount() const { return loadUseStalls_; }
    std::uint64_t branchFlushCount() const { return branchFlushes_; }
    std::uint64_t divByZeroCount() const { return divByZeroCount_; }
    std::uint64_t trapCount() const { return trapCount_; }
    std::uint64_t pageFaultCount() const { return pageFaultCount_; }
    std::uint64_t tlbHits() const { return tlbHits_; }
    std::uint64_t tlbMisses() const { return tlbMisses_; }
    std::uint64_t bhtPredictions() const { return bhtPredictions_; }
    std::uint64_t bhtCorrect() const { return bhtCorrect_; }
    std::uint64_t l1iHits() const { return l1iHits_; }
    std::uint64_t l1iMisses() const { return l1iMisses_; }
    std::uint64_t l1dHits() const { return l1dHits_; }
    std::uint64_t l1dMisses() const { return l1dMisses_; }
    const std::vector<RiscvInstruction>& program() const { return program_; }
    const std::vector<PipelineSnapshot>& pipelineHistory() const { return pipeHistory_; }
    const std::map<std::string, std::uint32_t>& symbols() const { return symbols_; }

    std::string toJson() const;

private:
    std::array<std::int32_t, 32> regs_{};
    std::array<float, 32> fregs_{};
    std::uint32_t pc_ = kTextBase;
    RiscvPrivilege priv_ = RiscvPrivilege::Machine;
    std::map<std::uint16_t, std::uint32_t> csrs_;
    struct TlbEntry { std::uint32_t ppn = 0; std::uint8_t flags = 0; bool superpage = false; };
    std::map<std::uint32_t, TlbEntry> tlb_;
    std::array<std::uint8_t, 64> bht_{}; // 2-bit saturating counters (init 1 = weakly not taken)
    std::array<std::uint32_t, 64> l1iTags_{};
    std::array<bool, 64> l1iValid_{};
    std::array<std::uint32_t, 64> l1dTags_{};
    std::array<bool, 64> l1dValid_{};
    std::vector<std::uint8_t> dataMem_;
    std::vector<std::uint8_t> bitmapMem_;
    std::vector<std::uint8_t> stackMem_;
    std::uint32_t rngState_ = 0x12345678u;
    std::uint64_t rvcInstCount_ = 0;
    std::vector<RiscvInstruction> program_;
    std::map<std::uint32_t, std::size_t> pcToIndex_;
    std::map<std::string, std::uint32_t> symbols_;
    std::set<std::uint32_t> breakpoints_;
    std::optional<std::uint32_t> pausedAtBreakpoint_;

    bool halted_ = false;
    bool faulted_ = false;
    bool trapOnDivByZero_ = false;
    RiscvEcallAbi ecallAbi_ = RiscvEcallAbi::Rars;
    std::int32_t exitCode_ = 0;
    std::string faultMsg_;
    std::string consoleOut_;
    std::string stdinBuf_;
    std::size_t stdinPos_ = 0;
    std::uint32_t heapPtr_ = kDataBase + 32768u;

    std::uint64_t instCount_ = 0;
    std::uint64_t cycleCount_ = 0;
    std::uint64_t rawForwards_ = 0;
    std::uint64_t loadUseStalls_ = 0;
    std::uint64_t branchFlushes_ = 0;
    std::uint64_t divByZeroCount_ = 0;
    std::uint64_t trapCount_ = 0;
    std::uint64_t pageFaultCount_ = 0;
    std::uint64_t tlbHits_ = 0;
    std::uint64_t tlbMisses_ = 0;
    std::uint64_t bhtPredictions_ = 0;
    std::uint64_t bhtCorrect_ = 0;
    std::uint64_t l1iHits_ = 0;
    std::uint64_t l1iMisses_ = 0;
    std::uint64_t l1dHits_ = 0;
    std::uint64_t l1dMisses_ = 0;

    // Estado interno del pipeline de 5 etapas
    std::array<std::string, 5> pipeStages_{"NOP", "NOP", "NOP", "NOP", "NOP"};
    bool prevHasInst_ = false;
    int prevRd_ = 0;
    bool prevWritesRd_ = false;
    bool prevIsLoad_ = false;
    std::vector<PipelineSnapshot> pipeHistory_;

    bool readBytePhys(std::uint32_t addr, std::uint8_t& out) const;
    bool writeBytePhys(std::uint32_t addr, std::uint8_t val);
    bool readWordPhys(std::uint32_t addr, std::uint32_t& out) const;
    bool readByte(std::uint32_t addr, std::uint8_t& out) const;
    bool writeByte(std::uint32_t addr, std::uint8_t val);
    bool readHalf(std::uint32_t addr, std::uint16_t& out) const;
    bool writeHalf(std::uint32_t addr, std::uint16_t val);
    bool readWord(std::uint32_t addr, std::uint32_t& out) const;
    bool writeWord(std::uint32_t addr, std::uint32_t val);
    bool raiseTrap(std::uint32_t cause, std::uint32_t tval, std::uint32_t& nextPcOut);
    void accessL1I(std::uint32_t addr);
    void accessL1D(std::uint32_t addr);
    void updateBht(std::uint32_t pc, bool taken);
    void advancePipeline(const RiscvInstruction& cur, bool branchTaken);
    bool executeVenusEcall(std::string* errOut);
    void setFault(const std::string& msg);
};

} // namespace lab::mcu
