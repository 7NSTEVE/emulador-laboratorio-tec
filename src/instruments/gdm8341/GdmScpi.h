#pragma once
// Native C++23 SCPI interpreter for the GW Instek GDM-8341 50,000-count DMM
// per Manual de usuario GDM-834X.pdf pp. 102-159:
// *IDN?, *RST, *CLS, *OPC?, SYSTem:ERRor?,
// CONFigure:VOLTage:DC|AC, CURRent:DC|AC, RESistance, CAPacitance, FREQuency,
// DIODe, CONTinuity, STATe?,
// SENSe:FUNCtion, SENSe:DETector:RATE S|M|F, SENSe:*:RANGe,
// CALCulate:FUNCtion NULL|DB|DBM|HOLD|COMP|MINMax|NONE, CALCulate:STATe,
// MEASure:*?, READ?, VAL1?, VAL2?, FETCh?
// Coupled to real LabBenchState + solveBench() (10 MOhm, real shunts, mA fuse, 50,000 counts).

#include "../../lab_circuit.h"

#include <deque>
#include <string>
#include <string_view>

namespace lab::gdm8341 {

struct GdmScpiResult {
    bool ok = true;
    std::string reply;
    std::string error;
    bool mutated = false;
    bool measured = false;
};

class GdmScpi {
public:
    explicit GdmScpi(LabBenchState& state);

    // Execute one or more semicolon-separated SCPI commands/queries.
    GdmScpiResult execute(std::string_view commandLine);

    char rate() const { return m_rate; } // 'S', 'M', 'F'
    const std::string& calcFunction() const { return m_calcFunc; }
    bool calcEnabled() const { return m_calcEnabled; }
    void clearErrors() { m_errors.clear(); m_esr = 0; }
    bool hasErrors() const { return !m_errors.empty(); }

private:
    GdmScpiResult executeSingle(std::string_view rawCmd);
    std::string measurePrimary();
    std::string measureSecondary();
    bool applyRangeArg(const std::string& mode, std::string_view arg);
    void pushError(int code, std::string_view msg);

    LabBenchState& m_state;
    char m_rate = 'M'; // Slow / Medium / Fast
    std::string m_calcFunc = "NONE"; // NONE, NULL, DB, DBM, HOLD, COMP, MINMAX, MATH
    bool m_calcEnabled = false;
    double m_dbRefV = 1.0;
    double m_compLow = -1e9;
    double m_compHigh = 1e9;
    std::string m_mathType = "MXB"; // MXB, INV, PERC
    double m_mathM = 1.0;
    double m_mathB = 0.0;
    double m_mathPercRef = 1.0;
    double m_lastVal = 0.0;
    bool m_lastOverload = false;
    bool m_hasMeasurement = false;
    std::deque<std::string> m_errors;
    int m_esr = 0;
};

} // namespace lab::gdm8341
