#pragma once
// IEC 61131-3 Industrial PLC Runtime (Structured Text ST + Ladder Diagram LD)
// Deterministic scan cycle (Read Inputs -> Execute Logic -> Update TON/TOF/TP/CTU/CTD/R_TRIG/F_TRIG/SR/RS -> Write Outputs)
// Pure C++23 STL (zero Qt dependencies).

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lab::control {

struct PlcTimerState {
    bool prevIn = false;
    bool q = false;
    double etMs = 0.0;
    double ptMs = 0.0;
};

struct PlcCounterState {
    bool prevClk = false;
    bool q = false;
    int cv = 0;
    int pv = 0;
};

struct PlcTriggerState {
    bool prevClk = false;
    bool q = false;
};

struct PlcLatchState {
    bool q = false;
};

struct PlcScanSample {
    int scan = 0;
    double timeMs = 0.0;
    std::map<std::string, double> vars;
};

struct PlcRunResult {
    bool ok = false;
    std::string error;
    std::string language; // "ST" | "LD"
    int scansExecuted = 0;
    double cycleTimeMs = 10.0;
    double totalTimeMs = 0.0;
    std::map<std::string, double> finalVars;
    std::map<std::string, PlcTimerState> timers;
    std::map<std::string, PlcCounterState> counters;
    std::vector<PlcScanSample> trace;
};

// Ladder Diagram (LD) structures
struct LadderContact {
    enum class Kind { NO, NC, RisingEdge, FallingEdge };
    Kind kind = Kind::NO;
    std::string tag;
};

struct LadderBranch {
    // Series AND of contacts inside a branch
    std::vector<LadderContact> contacts;
};

struct LadderRung {
    enum class CoilKind {
        Output, Set, Reset, TimerOn, CounterUp,
        TimerOff, Pulse, CounterDown, RisingTrigger, FallingTrigger, Sr, Rs
    };
    // Parallel OR of branches driving the coil / FB
    std::vector<LadderBranch> branches;
    CoilKind coilKind = CoilKind::Output;
    std::string targetTag;      // Output tag or FB name
    // Rung power is IN (timers), CLK (triggers), CU/CD (counters), SET1/SET (SR/RS).
    // All FBs publish targetTag.Q; timers add .ET, counters .CV, latches .Q1.
    double presetMsOrPv = 0.0;  // PT in ms for TON/TOF/TP; PV for CTU/CTD
    std::string resetTag;       // CTU.R, SR.RESET or RS.RESET1; empty means FALSE
    std::string loadTag;        // CTD.LD loads PV before counting; empty means FALSE
};

// Input schedule: at scan index `atScan`, set variable `tag = value`
struct PlcInputEvent {
    int atScan = 0;
    std::string tag;
    double value = 0.0;
};

class PlcRuntime {
public:
    void reset();

    void setVar(const std::string& name, double val);
    double getVar(const std::string& name) const;
    bool getBool(const std::string& name) const;

    // Execute IEC 61131-3 Structured Text program for `numScans` scans at `cycleTimeMs`
    PlcRunResult runStructuredText(const std::string& stProgram,
                                   int numScans,
                                   double cycleTimeMs = 10.0,
                                   const std::vector<PlcInputEvent>& inputSchedule = {});

    // Execute IEC 61131-3 Ladder Diagram rungs for `numScans` scans at `cycleTimeMs`
    PlcRunResult runLadder(const std::vector<LadderRung>& rungs,
                           int numScans,
                           double cycleTimeMs = 10.0,
                           const std::vector<PlcInputEvent>& inputSchedule = {});

    // Scenarios: motor_starter, tank_level, conveyor_counter, ladder_blocks.
    // Zero preserves the preset's native scan count or interval; events are indexed by scan.
    static PlcRunResult runPresetScenario(const std::string& scenarioName, int numScans = 0,
                                          double cycleTimeMs = 0.0);

private:
    std::map<std::string, double> vars_;
    std::map<std::string, PlcTimerState> timers_;
    std::map<std::string, PlcCounterState> counters_;
    std::map<std::string, PlcTriggerState> triggers_;
    std::map<std::string, PlcLatchState> latches_;
    std::map<std::string, bool> ladderEdgeState_;

    void updateTon(const std::string& name, bool inVal, double ptMs, double dtMs);
    void updateTof(const std::string& name, bool inVal, double ptMs, double dtMs);
    void updateTp(const std::string& name, bool inVal, double ptMs, double dtMs);
    void updateCtu(const std::string& name, bool cuVal, bool resetVal, int pv);
    void updateCtd(const std::string& name, bool cdVal, bool loadVal, int pv);
    bool updateRTrig(const std::string& name, bool clk);
    bool updateFTrig(const std::string& name, bool clk);
    bool updateSr(const std::string& name, bool set1, bool reset);
    bool updateRs(const std::string& name, bool set, bool reset1);
};

std::string plcResultToJson(const PlcRunResult& r);

} // namespace lab::control
