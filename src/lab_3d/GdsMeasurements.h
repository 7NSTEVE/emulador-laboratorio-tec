#pragma once
#include "lab_circuit.h"
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace lab3d {

// GDS-1000B User Manual pp. 31-35, 45-51. The list is panel state, not a
// second acquisition. Always read the same displayed ADC record as the traces.
struct GdsMeasurements {
    enum Metric { PkPk, Maximum, Minimum, Mean, Rms, Frequency, Period, RiseTime, FallTime, DutyCycle, Amplitude };
    enum class Page { None, Add, Remove };
    enum class List { None, Voltage, Time, Source, Remove };
    struct Entry {
        int source; // CH1, CH2, Math
        Metric metric;
        bool operator==(const Entry&) const = default;
    };
    static constexpr int capacity = 8;
    std::vector<Entry> readings;
    Page page = Page::None;
    List list = List::None;
    List resume = List::None;
    int index = 0, source = 1, voltage = 0, time = 0;
    bool custom = false;

    static QString name(Metric m) {
        static const char* const names[] = {"Pk-Pk","Max","Min","Mean","RMS","Frequency","Period","Rise","Fall","Duty","Ampl"};
        return names[m];
    }
    static QString unit(Metric m) {
        if (m == Period || m == RiseTime || m == FallTime) return "s";
        if (m == Frequency) return "Hz";
        if (m == DutyCycle) return "%";
        return "V";
    }
    static QString channel(int n) { return n == 3 ? "Math" : QString("CH%1").arg(n); }
    static std::optional<double> read(Entry entry, const lab::ScopeState& sc, const lab::LabBenchOutput& y) {
        // Gating = Screen (manual pp. 46, 52). Legacy acquisition stats
        // discard the first 1% for settling. The LCD plots ALL samples:
        // use that same window, retaining the ADC's DC/noise rejection.
        lab::TraceStats screen;
        if (entry.source == 3) {
            if (y.mathSamples.empty()) return {};
            screen = y.mathStats; // evaluateScopeMath already uses all samples
        } else {
            if (entry.source == 1 && (!sc.ch1On || !y.ch1Connected)) return {};
            if (entry.source == 2 && (!sc.ch2On || !y.ch2Connected)) return {};
            if (entry.source != 1 && entry.source != 2) return {};
            const auto& acq = entry.source == 2 ? y.ch2Acq : y.ch1Acq;
            if (acq.samples.empty() || !(acq.dt > 0.)) return {};
            if ((entry.metric == Frequency || entry.metric == Period) && !(acq.stats.freq > 0.)) return {};
            screen = lab::analyzeTrace(acq.samples, acq.dt);
        }
        double value;
        switch (entry.metric) {
        case PkPk: value = screen.vpp; break;
        case Maximum: value = screen.vmax; break;
        case Minimum: value = screen.vmin; break;
        case Mean: value = screen.mean; break;
        case Rms: value = screen.rms; break;
        case Frequency: value = screen.freq; break;
        case Period: value = screen.period; break;
        case RiseTime: value = screen.riseTime; break;
        case FallTime: value = screen.fallTime; break;
        case DutyCycle: value = screen.duty * 100.0; break;
        case Amplitude: value = screen.amplitude; break;
        default: return {};
        }
        if (!std::isfinite(value) || ((entry.metric == Frequency || entry.metric == Period ||
            entry.metric == RiseTime || entry.metric == FallTime) && value <= 0.)) return {};
        return value;
    }

    // Select is the only commit point for a list. Moving VARIABLE does not
    // affect trigger level, cursors, input coupling or the frozen acquisition.
    QStringList choices() const {
        QStringList result;
        switch (list) {
        case List::Voltage:
            for (int i = PkPk; i <= Rms; ++i) result << name(Metric(i));
            result << name(Amplitude);
            break;
        case List::Time: result << name(Frequency) << name(Period) << name(RiseTime) << name(FallTime) << name(DutyCycle); break;
        case List::Source: result << channel(1) << channel(2) << channel(3); break;
        case List::Remove:
            for (auto e : readings) result << channel(e.source) + "  " + name(e.metric);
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
                readings.clear(); custom = true; list = List::None; index = 0;
                return "Measure: se quitaron todas las lecturas";
            }
            if (key != 1) return "Tecla sin función en Remove";
            if (readings.empty()) return "No hay mediciones para quitar";
            list = List::Remove; index = 0;
        } else if (key == 4) {
            if (list != List::Source) resume = list;
            if (list == List::Voltage) voltage = index;
            if (list == List::Time) time = index;
            list = List::Source; index = source - 1;
        } else if (key == 1 || key == 2) {
            list = key == 1 ? List::Voltage : List::Time;
            index = key == 1 ? voltage : time;
            resume = List::None;
        } else return "Delay y su segunda fuente no están emulados";
        return "Gire VARIABLE y confirme con Select";
    }
    QString rotate(int dir) {
        auto labels = choices();
        if (labels.empty()) return "Primero elija una opción lateral";
        index = std::clamp(index + dir, 0, int(labels.size())-1);
        return labels.at(index) + " · Select para confirmar";
    }
    QString confirm() {
        if (list == List::None) return "Primero elija una opción lateral";
        if (list == List::Source) {
            source = index + 1; list = resume; resume = List::None;
            index = list == List::Time ? time : list == List::Voltage ? voltage : 0;
            return "Source 1: " + channel(source);
        }
        if (list == List::Remove) {
            readings.erase(readings.begin()+index);
            list = List::None; index = 0;
            return "Se quitó la medición";
        }
        if (list == List::Voltage) voltage = index; else time = index;
        const Entry entry{source, Metric((list == List::Time ? Frequency : PkPk) + index)};
        list = List::None; index = 0;
        if (readings.size() >= capacity) return "Límite de ocho mediciones; quite una primero";
        readings.push_back(entry); custom = true;
        return channel(source) + " · " + name(entry.metric);
    }
};

} // namespace lab3d
