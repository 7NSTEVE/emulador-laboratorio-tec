#pragma once
// Native C++23 SCPI interpreter matching GW Instek GDS-1000B / GDS-1202B V1.32 grammar
// (short and long forms, queries '?', compound ';' statements, exact 142-field *LRN? dump,
// and all 36 :MEASure:*? items).

#include "GdsMeasurements36.h"
#include "GdsSettings.h"
#include "GdsTriggerCounter.h"

#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gds1202b {

// Six significant digits with the correct SI prefix and no stale number.
std::string formatTriggerCounter(TriggerCounterReading value);

struct ScpiTraceView {
    std::span<const double> ch1;
    double dt1 = 0.0;
    std::span<const double> ch2;
    double dt2 = 0.0;
    std::span<const double> math;
    double dtMath = 0.0;
    // An explicitly unavailable observation must not fall back to an old
    // display buffer. Providers without an independent gate may omit it.
    std::optional<TriggerCounterReading> triggerCounter=std::nullopt;
};

struct ScpiResult {
    bool ok = true;
    std::string reply;
    std::string error;
    bool mutated = false;
    bool requestedAutoset = false;
    bool requestedForceTrig = false;
};

class GdsScpi {
public:
    using TraceProvider = std::function<ScpiTraceView()>;

    explicit GdsScpi(GdsSettings& settings, TraceProvider traces = {});

    void setTraceProvider(TraceProvider traces) { m_traces = std::move(traces); }

    // Execute one or more semicolon-separated SCPI commands/queries.
    ScpiResult execute(std::string_view commandLine);

    // Emit the exact GW Instek GDS-1202B *LRN? configuration string (142 fields).
    std::string formatLrn() const;

    // Shared, live F Counter for the lower status bar, :TRIG:FREQ? and *LRN?.
    TriggerCounterReading triggerCounter() const;

    // Apply a single key/value from atlas scpi_changes (e.g. ":CHANnel1:COUPling" -> "AC")
    bool applyAtlasKeyValue(std::string_view key, std::string_view value);

    // Saved setup slots (*SAV 1..20 / *RCL 1..20)
    bool saveSetup(int slot);
    bool recallSetup(int slot);

private:
    ScpiResult executeSingle(std::string_view rawCmd);
    std::span<const double> selectSourceSamples(std::string_view src, double& outDt) const;

    GdsSettings& m_s;
    TraceProvider m_traces;
    std::map<int, GdsSettings> m_savedSetups;
    int m_esr = 0;
};

} // namespace gds1202b
