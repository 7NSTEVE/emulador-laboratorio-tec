#pragma once
#include "vcd_parser.h"
#include <map>
#include <optional>
#include <array>
namespace lab::digital {
enum class Logic { Zero, One, X, Z };
enum class Gate { And, Nand, Or, Nor, Xor, Xnor, Not, Buffer, TriState, Mux, Resolve };
enum class Sequence { D, JK, T, Shift, Binary, Gray, Fsm };
using Bits = std::vector<Logic>; // LSB FIRST
Logic logic(bool value);
Logic gate(Gate kind, const Bits &in);
Bits demux(Logic data, const Bits &select);
Bits decode(const Bits &select);
Bits ls283(const Bits &a, const Bits &b, Logic carry = Logic::Zero); // sum plus carry
Bits ls47(const Bits &bcd);                                          // a..g active low
Bits rom(const std::vector<std::uint64_t> &table, const Bits &address, unsigned width);

// Synchronous 4-bit binary up/down counter 74LS193 (TI SDLS074):
// CPU (UP), CPD (DOWN), MR (active-high async clear), PL_n (active-low async parallel load),
// D0..D3 (parallel inputs), Q0..Q3 (counter outputs), TCU (carry, active-low), TCD (borrow, active-low).
struct Ls193Outputs {
    Bits q;    // Q0..Q3 LSB first
    Logic tcu{Logic::One};
    Logic tcd{Logic::One};
};
struct Ls193Counter {
    Bits state{Logic::Zero, Logic::Zero, Logic::Zero, Logic::Zero};
    Logic prevCpu{Logic::One};
    Logic prevCpd{Logic::One};
    Ls193Outputs sample(Logic cpu, Logic cpd, Logic mr, Logic pl_n, const Bits &d = {});
};
struct Sequential {
    Sequence kind{Sequence::D};
    unsigned width{1};
    bool asyncReset{true};
    // Fsm: two transitions per state, selected by data[0], state * 2 + bit.
    std::vector<std::uint64_t> table;
    Bits state;
    Logic previous{Logic::Zero};
    Bits sample(Logic clock, Logic reset, const Bits &data = {}, Logic load = Logic::Zero);
};
// EL-3307 P2, figure 1: 6 Moore states on three flip-flops; reserved codes raise alarm.
// One pulse per controller clock; second selects the timer clock enable.
struct MixerInputs {
    bool start{}, stop{}, threeIngredients{}, l0{}, l1{}, l2{}, l3{};
    unsigned seconds{};
};
struct MixerP2 {
    enum State : unsigned { Init, Fill1, Fill2, Fill3, Mix, Empty };
    unsigned state{Init}, remaining{};
    bool pst{}, tm{}, alarm{};
    void tick(const MixerInputs &input, bool second = true);
    // V1 V2 V3 VE MX, mapped to the sketch's D8, D11, D12, D13 and D4.
    std::array<bool, 5> outputs() const;
    std::map<std::string, double> unoInputs() const;
};
// EL-3307 P3, figure 3: five-bit B / Q and C:A:Q datapath. Two controllers
// share the same registers and ALU, but not the next-state implementation.
struct MultiplierP3 {
    enum State : unsigned { Idle, Init, Mul0, Add, Mul1 };
    enum class Control { Hardwired, Microcode };
    Control control{Control::Hardwired};
    State state{Idle};
    unsigned a{}, b{}, q{}, p{}, carry{}, cycles{};
    bool done{};
    void tick(bool go = false, unsigned opB = 0, unsigned opQ = 0);
    unsigned product() const { return (a << 5) | q; }
    VcdTrace trace;
};
struct ShiftMultiplier {
    std::uint64_t accumulator{}, shifted{};
    std::uint32_t remaining{};
    unsigned count{};
    enum class State { Idle, AddShift, Done } state{State::Idle};
    void start(std::uint32_t a, std::uint32_t b);
    void tick();
};
class DigitalCircuit {
  public:
    using Names = std::vector<std::string>;
    static DigitalCircuit grayCounter(unsigned width = 3);
    static DigitalCircuit minimumFsm(); // Moore 101, overlapping, 2 FF
    static DigitalCircuit timer(unsigned ticks);
    void addGate(const std::string &output, Gate kind, Names inputs, std::uint64_t delay = 0);
    void addRegister(const std::string &prefix, Sequential device, Names data = {}, std::string clock = "clk",
                     std::string reset = "reset", std::string load = "");
    void addLs193(const std::string &prefix, std::string cpu, std::string cpd, std::string mr,
                  std::string pl_n, Names data = {}, std::string tcuOut = "", std::string tcdOut = "");
    void addRom(const std::string &prefix, unsigned width, Names address, std::vector<std::uint64_t> table);
    void drive(const std::string &name, Logic level, std::uint64_t time);
    void run(std::uint64_t until);
    Logic read(const std::string &name) const;
    std::uint64_t bus(const std::string &prefix, unsigned width) const;
    std::string vcd() const;

  private:
    struct Element {
        std::string output;
        Gate op{};
        Names inputs;
        std::uint64_t delay{};
        std::optional<Sequential> seq;
        std::optional<Ls193Counter> ls193;
        std::string clk, rst, load, cpd, tcuOut, tcdOut;
        std::vector<std::uint64_t> table;
        unsigned width{};
    };
    std::vector<Element> elements;
    std::map<std::string, Logic> nets;
    std::map<std::uint64_t, std::map<std::string, Logic>> queue;
    std::map<std::string, VcdSignal> waves;
    std::uint64_t now{};
};
} // namespace lab::digital
