#pragma once
#include "instruments/gds1202b/GdsMeasurements36.h"
#include "lab_circuit.h"
#include <QString>
#include <QStringList>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace lab3d {

// GDS-1000B User Manual pp. 31-35, 45-58. Full 36-item automatic measurements
// (16 V/I + 11 Time + 9 Delay/Phase), Source 1 & Source 2, Gating (Screen/Cursors),
// High-Low method (Auto/Histogram/MinMax), Reference Levels (90/50/10 vs 80/50/20),
// Display All grid, and live running Statistics (Mean/Min/Max/StdDev/Count).
struct GdsMeasurements {
    // Keep Metric enum aligned with gds1202b::MeasType (0..35) while exposing
    // legacy aliases for existing callers.
    enum Metric : int {
        PkPk = int(gds1202b::MeasType::Pk2Pk),
        Maximum = int(gds1202b::MeasType::Max),
        Minimum = int(gds1202b::MeasType::Min),
        Amplitude = int(gds1202b::MeasType::Amplitude),
        High = int(gds1202b::MeasType::High),
        Low = int(gds1202b::MeasType::Low),
        Mean = int(gds1202b::MeasType::Mean),
        CycleMean = int(gds1202b::MeasType::CMean),
        Rms = int(gds1202b::MeasType::Rms),
        CycleRms = int(gds1202b::MeasType::CRms),
        Area = int(gds1202b::MeasType::Area),
        CycleArea = int(gds1202b::MeasType::CArea),
        ROvShoot = int(gds1202b::MeasType::ROvShoot),
        FOvShoot = int(gds1202b::MeasType::FOvShoot),
        RPreShoot = int(gds1202b::MeasType::RPreShoot),
        FPreShoot = int(gds1202b::MeasType::FPreShoot),
        Period = int(gds1202b::MeasType::Period),
        Frequency = int(gds1202b::MeasType::Frequency),
        RiseTime = int(gds1202b::MeasType::Rise),
        FallTime = int(gds1202b::MeasType::Fall),
        PWidth = int(gds1202b::MeasType::PWidth),
        NWidth = int(gds1202b::MeasType::NWidth),
        DutyCycle = int(gds1202b::MeasType::PDuty),
        PPulse = int(gds1202b::MeasType::PPulse),
        NPulse = int(gds1202b::MeasType::NPulse),
        PEdge = int(gds1202b::MeasType::PEdge),
        NEdge = int(gds1202b::MeasType::NEdge),
        FrrDelay = int(gds1202b::MeasType::FrrDelay),
        FrfDelay = int(gds1202b::MeasType::FrfDelay),
        FfrDelay = int(gds1202b::MeasType::FfrDelay),
        FffDelay = int(gds1202b::MeasType::FffDelay),
        LrrDelay = int(gds1202b::MeasType::LrrDelay),
        LrfDelay = int(gds1202b::MeasType::LrfDelay),
        LfrDelay = int(gds1202b::MeasType::LfrDelay),
        LffDelay = int(gds1202b::MeasType::LffDelay),
        Phase = int(gds1202b::MeasType::Phase),
    };

    enum class Page { None, Add, Remove };
    enum class List { None, Voltage, Time, Delay, Source, Source2, Remove };

    struct Entry {
        int source = 1;  // 1=CH1, 2=CH2, 3=Math
        Metric metric = PkPk;
        int source2 = 2; // Used for Delay / Phase (FRR..Phase)
        bool operator==(const Entry& o) const {
            return source == o.source && metric == o.metric &&
                   (!isDelayMetric(metric) || source2 == o.source2);
        }
    };

    struct StatAccum {
        int count = 0;
        double minVal = 0.0;
        double maxVal = 0.0;
        double mean = 0.0;
        double m2 = 0.0;
        double stdDev() const { return count > 1 ? std::sqrt(m2 / double(count)) : 0.0; }
        void push(double x) {
            if (!std::isfinite(x)) return;
            if (count == 0) { minVal = maxVal = mean = x; m2 = 0.0; count = 1; return; }
            ++count;
            minVal = std::min(minVal, x);
            maxVal = std::max(maxVal, x);
            const double delta = x - mean;
            mean += delta / double(count);
            m2 += delta * (x - mean);
        }
    };

    static constexpr int capacity = 8;

    // Ordered menus: keep PkPk at Voltage[0] and Frequency[0], Period[1] in Time
    // to match official front-panel ergonomics and r8_gds_measure_select.
    static constexpr std::array<Metric, 16> kVoltageMetrics = {
        PkPk, Maximum, Minimum, Amplitude, High, Low, Mean, CycleMean,
        Rms, CycleRms, Area, CycleArea, ROvShoot, FOvShoot, RPreShoot, FPreShoot
    };
    static constexpr std::array<Metric, 11> kTimeMetrics = {
        Frequency, Period, RiseTime, FallTime, PWidth, NWidth,
        DutyCycle, PPulse, NPulse, PEdge, NEdge
    };
    static constexpr std::array<Metric, 9> kDelayMetrics = {
        FrrDelay, FrfDelay, FfrDelay, FffDelay,
        LrrDelay, LrfDelay, LfrDelay, LffDelay, Phase
    };

    std::vector<Entry> readings;
    std::vector<StatAccum> stats;
    Page page = Page::None;
    List list = List::None;
    List resume = List::None;
    int index = 0;
    int source = 1;
    int source2 = 2;
    int voltage = 0;
    int time = 0;
    int delay = 0;
    bool custom = false;

    // Bottom softkey options F3..F7 (User Manual pp. 46-58)
    bool gatingCursors = false;        // F3: Screen vs Cursors
    bool displayAll = false;           // F4: Display All (all 36 items grid)
    int highLowMode = 0;               // F5: 0=Auto, 1=Histogram, 2=MinMax
    bool statisticsOn = false;         // F6: Statistics ON/OFF
    int refLevelPreset = 0;            // F7: 0=90/50/10%, 1=80/50/20%

    static bool isDelayMetric(Metric m) {
        return int(m) >= int(FrrDelay) && int(m) <= int(Phase);
    }

    static QString name(Metric m) {
        if (m == RiseTime) return "Rise";
        if (m == FallTime) return "Fall";
        if (m == DutyCycle) return "Duty";
        if (m == Amplitude) return "Ampl";
        return QString::fromLatin1(gds1202b::measDescriptor(static_cast<gds1202b::MeasType>(m)).uiName);
    }

    static QString unit(Metric m) {
        const auto* u = gds1202b::measDescriptor(static_cast<gds1202b::MeasType>(m)).unit;
        if (m == Phase) return QString::fromUtf8("°");
        return QString::fromLatin1(u);
    }

    static QString channel(int n) { return n == 3 ? "Math" : QString("CH%1").arg(n); }

    QString gatingLabel() const { return gatingCursors ? "Cursors" : "Screen"; }
    QString highLowLabel() const { return highLowMode == 1 ? "Histogram" : (highLowMode == 2 ? "MinMax" : "Auto"); }
    QString refLevelsLabel() const { return refLevelPreset == 1 ? "80/50/20%" : "90/50/10%"; }

    gds1202b::MeasureSettings toMeasureSettings() const {
        gds1202b::MeasureSettings ms;
        ms.gating = gatingCursors ? "CURSORS" : "SCREEN";
        ms.highLowMethod = highLowMode == 1 ? "HISTOGRAM" : (highLowMode == 2 ? "MINMAX" : "AUTO");
        ms.displayAll = displayAll;
        ms.statisticsOn = statisticsOn;
        if (refLevelPreset == 1) {
            ms.refHighPct = 80.0; ms.refMidPct = 50.0; ms.refMid2Pct = 50.0; ms.refLowPct = 20.0;
        } else {
            ms.refHighPct = 90.0; ms.refMidPct = 50.0; ms.refMid2Pct = 50.0; ms.refLowPct = 10.0;
        }
        return ms;
    }

    static std::optional<double> read(Entry entry, const lab::ScopeState& sc, const lab::LabBenchOutput& y,
                                      const GdsMeasurements* cfg = nullptr) {
        auto traceOf = [&](int src, std::span<const double>& outSpan, double& outDt, double& outVdiv) -> bool {
            if (src == 3) {
                if (y.mathSamples.empty()) return false;
                outSpan = y.mathSamples;
                outDt = (y.mathAcq.dt > 0.0) ? y.mathAcq.dt : y.dt;
                outVdiv = sc.mathVdiv;
                return outDt > 0.0;
            }
            if (src == 1) {
                if (!sc.ch1On || !y.ch1Connected || y.ch1Acq.samples.empty() || !(y.ch1Acq.dt > 0.0)) return false;
                outSpan = y.ch1Acq.samples;
                outDt = y.ch1Acq.dt;
                outVdiv = sc.vdiv1;
                return true;
            }
            if (src == 2) {
                if (!sc.ch2On || !y.ch2Connected || y.ch2Acq.samples.empty() || !(y.ch2Acq.dt > 0.0)) return false;
                outSpan = y.ch2Acq.samples;
                outDt = y.ch2Acq.dt;
                outVdiv = sc.vdiv2;
                return true;
            }
            return false;
        };

        std::span<const double> s1, s2;
        double dt1 = 0.0, dt2 = 0.0, vdiv1 = 0.0, vdiv2 = 0.0;
        if (!traceOf(entry.source, s1, dt1, vdiv1)) return {};
        if (isDelayMetric(entry.metric)) {
            if (!traceOf(entry.source2, s2, dt2, vdiv2)) return {};
        }
        if ((entry.metric == Frequency || entry.metric == Period) && entry.source != 3) {
            const auto& acq = (entry.source == 2) ? y.ch2Acq : y.ch1Acq;
            if (!(acq.stats.freq > 0.0)) return {};
        }

        const auto ms = cfg ? cfg->toMeasureSettings() : gds1202b::MeasureSettings{};
        gds1202b::CursorSettings cs;
        cs.mode = sc.cursorsOn ? sc.cursorMode : "OFF";
        cs.h1Div = sc.cx1Div;
        cs.h2Div = sc.cx2Div;
        cs.v1Div = sc.cy1Div;
        cs.v2Div = sc.cy2Div;

        const auto val = gds1202b::computeMeasurement36(
            static_cast<gds1202b::MeasType>(entry.metric), s1, dt1, s2, dt2, ms, cs, vdiv1, vdiv2);
        if (!val || !std::isfinite(*val)) return {};
        if ((entry.metric == Frequency || entry.metric == Period ||
             entry.metric == RiseTime || entry.metric == FallTime) && *val <= 0.0) return {};
        return val;
    }

    void resetStats() {
        stats.assign(readings.size(), StatAccum{});
    }

    void updateStatistics(const lab::ScopeState& sc, const lab::LabBenchOutput& y) {
        if (!statisticsOn) return;
        if (stats.size() != readings.size()) stats.assign(readings.size(), StatAccum{});
        for (size_t i = 0; i < readings.size(); ++i) {
            if (auto v = read(readings[i], sc, y, this)) stats[i].push(*v);
        }
    }

    QStringList choices() const {
        QStringList result;
        switch (list) {
        case List::Voltage:
            for (auto m : kVoltageMetrics) result << name(m);
            break;
        case List::Time:
            for (auto m : kTimeMetrics) result << name(m);
            break;
        case List::Delay:
            for (auto m : kDelayMetrics) result << name(m);
            break;
        case List::Source:
        case List::Source2:
            result << channel(1) << channel(2) << channel(3);
            break;
        case List::Remove:
            for (auto e : readings) {
                QString lbl = channel(e.source);
                if (isDelayMetric(e.metric)) lbl += "->" + channel(e.source2);
                result << lbl + "  " + name(e.metric);
            }
            break;
        case List::None: break;
        }
        return result;
    }

    void closeSide() {
        list = resume = List::None; page = Page::None; index = 0;
    }
    void open(Page next) {
        bool reduce = page == next;
        closeSide();
        if (!reduce) page = next;
    }

    QString side(int key) {
        if (page == Page::None) return "Measure: elija Add o Remove abajo";
        if (page == Page::Remove) {
            if (key == 2) {
                readings.clear(); stats.clear(); custom = true; list = List::None; index = 0;
                return "Measure: se quitaron todas las lecturas";
            }
            if (key != 1) return "Tecla sin función en Remove";
            if (readings.empty()) return "No hay mediciones para quitar";
            list = List::Remove; index = 0;
            return "Gire VARIABLE y confirme con Select";
        }
        if (key == 4) {
            if (list != List::Source && list != List::Source2) resume = list;
            if (list == List::Voltage) voltage = index;
            if (list == List::Time) time = index;
            if (list == List::Delay) delay = index;
            list = List::Source; index = source - 1;
        } else if (key == 5) {
            if (list != List::Source && list != List::Source2) resume = list;
            if (list == List::Voltage) voltage = index;
            if (list == List::Time) time = index;
            if (list == List::Delay) delay = index;
            list = List::Source2; index = source2 - 1;
        } else if (key == 1) {
            list = List::Voltage; index = voltage; resume = List::None;
        } else if (key == 2) {
            list = List::Time; index = time; resume = List::None;
        } else if (key == 3) {
            list = List::Delay; index = delay; resume = List::None;
        } else {
            return "Measure: seleccione V/I, Time, Delay, Source 1 o Source 2";
        }
        return "Gire VARIABLE y confirme con Select";
    }

    QString rotate(int dir) {
        auto labels = choices();
        if (labels.empty()) return "Primero elija una opción lateral";
        index = std::clamp(index + dir, 0, int(labels.size()) - 1);
        return labels.at(index) + " · Select para confirmar";
    }

    QString confirm() {
        if (list == List::None) return "Primero elija una opción lateral";
        if (list == List::Source) {
            source = index + 1; list = resume; resume = List::None;
            index = list == List::Time ? time : list == List::Delay ? delay : list == List::Voltage ? voltage : 0;
            return "Source 1: " + channel(source);
        }
        if (list == List::Source2) {
            source2 = index + 1; list = resume; resume = List::None;
            index = list == List::Time ? time : list == List::Delay ? delay : list == List::Voltage ? voltage : 0;
            return "Source 2: " + channel(source2);
        }
        if (list == List::Remove) {
            if (index >= 0 && index < int(readings.size())) {
                readings.erase(readings.begin() + index);
                if (index < int(stats.size())) stats.erase(stats.begin() + index);
            }
            list = List::None; index = 0;
            return "Se quitó la medición";
        }
        Metric m = PkPk;
        if (list == List::Voltage) {
            voltage = std::clamp(index, 0, int(kVoltageMetrics.size()) - 1);
            m = kVoltageMetrics[size_t(voltage)];
        } else if (list == List::Time) {
            time = std::clamp(index, 0, int(kTimeMetrics.size()) - 1);
            m = kTimeMetrics[size_t(time)];
        } else if (list == List::Delay) {
            delay = std::clamp(index, 0, int(kDelayMetrics.size()) - 1);
            m = kDelayMetrics[size_t(delay)];
        }
        const Entry entry{source, m, source2};
        list = List::None; index = 0;
        if (readings.size() >= capacity) return "Límite de ocho mediciones; quite una primero";
        readings.push_back(entry);
        stats.push_back(StatAccum{});
        custom = true;
        if (isDelayMetric(m)) return channel(source) + "->" + channel(source2) + " · " + name(m);
        return channel(source) + " · " + name(m);
    }
};

} // namespace lab3d
