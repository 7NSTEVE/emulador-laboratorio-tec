#pragma once
// Native C++23 SCPI interpreter for the Hantek HDG3000B series dual-channel AWG
// per Manual de programacion HDG3000B.pdf (IEEE 488.2 + SOURce[1|2] + OUTPut[1|2]
// + AM/FM/PM/FSKey/PWM + SWEep + BURSt + TRIGger + SYSTem:ERRor?).

#include "../../lab_circuit.h"

#include <deque>
#include <string>
#include <string_view>

namespace lab::hdg3000b {

struct HdgScpiResult {
    bool ok = true;
    std::string reply;
    std::string error;
    bool mutated = false;
    bool triggered = false;
};

class HdgScpi {
public:
    explicit HdgScpi(LabBenchState& state, std::string modelName = "HDG3000B");

    // Execute one or more semicolon-separated SCPI commands/queries.
    HdgScpiResult execute(std::string_view commandLine);

    void clearErrors() { m_errors.clear(); m_esr = 0; }
    bool hasErrors() const { return !m_errors.empty(); }

private:
    HdgScpiResult executeSingle(std::string_view rawCmd);
    void pushError(int code, std::string_view msg);

    LabBenchState& m_state;
    std::string m_model;
    std::deque<std::string> m_errors;
    int m_esr = 0;
};

} // namespace lab::hdg3000b
