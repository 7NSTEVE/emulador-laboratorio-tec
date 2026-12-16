#include "physics/multidomain_engines.h"
#include "curriculum/json_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <limits>
#include <numbers>
#include <random>
#include <sstream>
#include <vector>

namespace lab::physics {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kC0 = 299792458.0;
constexpr double kMu0 = 4.0 * kPi * 1e-7;
constexpr double kEps0 = 8.8541878128e-12;
constexpr double kKb = 1.380649e-23;
constexpr double kQ = 1.602176634e-19;

bool isValidPos(double v) { return std::isfinite(v) && v > 0.0; }

} // namespace

// ============================================================================
// 12A. Monte Carlo Passive Tolerance Engine (0.01%..20%, prose [82])
// ============================================================================

MonteCarloToleranceResult runMonteCarloPassiveTolerance(const std::string& topology,
                                                        double nom1,
                                                        double tolPct1,
                                                        double nom2,
                                                        double tolPct2,
                                                        int trials,
                                                        std::uint32_t seed) {
    MonteCarloToleranceResult res;
    res.topology = topology;
    res.seed = seed;
    res.tolPct1 = tolPct1;
    res.tolPct2 = tolPct2;
    if (!isValidPos(nom1) || !isValidPos(nom2) ||
        !std::isfinite(tolPct1) || !std::isfinite(tolPct2) ||
        tolPct1 < 0.01 || tolPct1 > 20.0 || tolPct2 < 0.01 || tolPct2 > 20.0) {
        res.error = "Parametros o tolerancias fuera de rango [0.01%, 20%]";
        return res;
    }
    const int nTrials = std::clamp(trials, 200, 50000);
    res.trials = nTrials;

    const int mode = (topology == "divider") ? 0
                   : (topology == "rc_cutoff") ? 1
                   : (topology == "rlc_resonance") ? 2 : -1;
    if (mode < 0) {
        res.error = "Topologia Monte Carlo desconocida (use divider, rc_cutoff o rlc_resonance)";
        return res;
    }

    auto eval = [&](double a, double b) -> double {
        if (mode == 0) return b / (a + b);                            // Vout/Vin = R2/(R1+R2)
        if (mode == 1) return 1.0 / (2.0 * kPi * a * b);              // fc = 1/(2*pi*R*C)
        return 1.0 / (2.0 * kPi * std::sqrt(a * b));                  // f0 = 1/(2*pi*sqrt(L*C))
    };

    res.nominalValue = eval(nom1, nom2);
    // Uniform distribution on [-tol, +tol] has sigma = tol / sqrt(3)
    const double s1 = (tolPct1 * 0.01) / std::sqrt(3.0);
    const double s2 = (tolPct2 * 0.01) / std::sqrt(3.0);
    // Exact first-order analytical RSS sensitivity
    if (mode == 0) {
        const double sens = (nom1 * nom2) / ((nom1 + nom2) * (nom1 + nom2));
        res.stdDevAnalyticalRss = sens * std::hypot(s1, s2);
    } else if (mode == 1) {
        res.stdDevAnalyticalRss = res.nominalValue * std::hypot(s1, s2);
    } else {
        res.stdDevAnalyticalRss = res.nominalValue * 0.5 * std::hypot(s1, s2);
    }

    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u1(1.0 - tolPct1 * 0.01, 1.0 + tolPct1 * 0.01);
    std::uniform_real_distribution<double> u2(1.0 - tolPct2 * 0.01, 1.0 + tolPct2 * 0.01);

    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(nTrials));
    double sum = 0.0;
    for (int i = 0; i < nTrials; ++i) {
        const double v = eval(nom1 * u1(rng), nom2 * u2(rng));
        samples.push_back(v);
        sum += v;
    }
    const double mean = sum / static_cast<double>(nTrials);
    double varSum = 0.0;
    for (double v : samples) {
        const double d = v - mean;
        varSum += d * d;
    }
    res.meanValue = mean;
    res.stdDevMonteCarlo = std::sqrt(varSum / static_cast<double>(nTrials - 1));
    res.rssAgreementPct = (res.stdDevAnalyticalRss > 1e-30)
        ? (std::fabs(res.stdDevMonteCarlo - res.stdDevAnalyticalRss) / res.stdDevAnalyticalRss * 100.0)
        : 0.0;

    std::sort(samples.begin(), samples.end());
    res.minValue = samples.front();
    res.maxValue = samples.back();
    res.p05Value = samples[static_cast<std::size_t>(0.05 * static_cast<double>(nTrials - 1))];
    res.p95Value = samples[static_cast<std::size_t>(0.95 * static_cast<double>(nTrials - 1))];
    const double maxDev = std::max(std::fabs(res.maxValue - res.nominalValue),
                                   std::fabs(res.nominalValue - res.minValue));
    res.worstCasePct = (res.nominalValue > 1e-30) ? (maxDev / res.nominalValue * 100.0) : 0.0;
    res.ok = std::isfinite(res.meanValue) && std::isfinite(res.stdDevMonteCarlo);
    return res;
}

std::string monteCarloToleranceToJson(const MonteCarloToleranceResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.monte-carlo-tolerance/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"topology\":" << q(r.topology)
       << ",\"trials\":" << r.trials
       << ",\"seed\":" << r.seed
       << ",\"tolPct1\":" << num(r.tolPct1)
       << ",\"tolPct2\":" << num(r.tolPct2)
       << ",\"nominalValue\":" << num(r.nominalValue)
       << ",\"meanValue\":" << num(r.meanValue)
       << ",\"stdDevMonteCarlo\":" << num(r.stdDevMonteCarlo)
       << ",\"stdDevAnalyticalRss\":" << num(r.stdDevAnalyticalRss)
       << ",\"rssAgreementPct\":" << num(r.rssAgreementPct)
       << ",\"minValue\":" << num(r.minValue)
       << ",\"maxValue\":" << num(r.maxValue)
       << ",\"p05Value\":" << num(r.p05Value)
       << ",\"p95Value\":" << num(r.p95Value)
       << ",\"worstCasePct\":" << num(r.worstCasePct) << "}";
    return os.str();
}

// ============================================================================
// 12B. Full-Range Passives (pF..F, nH..H, saturation & parasitics, [84]/[85])
// ============================================================================

PassiveScaleResult analyzePassiveFullRange(const std::string& kind,
                                           double valueSI,
                                           double freqHz,
                                           double currentA,
                                           double tempC) {
    PassiveScaleResult res;
    res.kind = kind;
    res.nominalValueSI = valueSI;
    res.freqHz = freqHz;
    res.currentA = currentA;
    res.tempC = tempC;
    if (!isValidPos(valueSI) || !isValidPos(freqHz) || !std::isfinite(currentA) || !std::isfinite(tempC) ||
        freqHz > 1e12 || std::fabs(currentA) > 1e6 || tempC < -273.15 || tempC > 1000.0) {
        res.error = "Parametros fisicos no validos o fuera de rango para pasivo de rango completo";
        return res;
    }
    const double w = 2.0 * kPi * freqHz;

    if (kind == "capacitor") {
        // Full 13-decade range: 1 pF (1e-12 F) to 100 F (supercapacitor)
        if (valueSI < 1e-13 || valueSI > 500.0) {
            res.error = "Capacitancia fuera de rango soportado [0.1 pF .. 500 F]";
            return res;
        }
        // Regime-appropriate parasitic ESR, ESL, leakage resistance and tempco
        double esr = 0.05, esl = 1.5e-9, rLeak = 1e10, tcPpmC = 30.0;
        const char* dielectric = "NP0/C0G ceramic";
        if (valueSI < 10e-9) {
            dielectric = "NP0/C0G ceramic (pF-nF)";
            esr = 0.08 + 0.02 / std::sqrt(valueSI * 1e9);
            esl = 0.8e-9;
            rLeak = 1e11;
            tcPpmC = 30.0;
        } else if (valueSI < 10e-6) {
            dielectric = "X7R/Film (nF-uF)";
            esr = 0.025 + 0.015 / std::sqrt(valueSI * 1e6);
            esl = 2.0e-9;
            rLeak = 5e9;
            tcPpmC = -1500.0;
        } else if (valueSI < 0.05) {
            dielectric = "Aluminum Electrolytic (uF-mF)";
            esr = 0.04 + 0.00012 / valueSI;
            esl = 8.0e-9;
            rLeak = 1e6 / std::max(1.0, valueSI * 1e3);
            tcPpmC = 1200.0;
        } else {
            dielectric = "EDLC Supercapacitor (mF-F)";
            esr = 0.015 + 0.06 / std::sqrt(valueSI);
            esl = 25.0e-9;
            rLeak = 2e4 / std::max(1.0, valueSI);
            tcPpmC = 800.0;
        }
        const double cEff = valueSI * std::clamp(1.0 + tcPpmC * 1e-6 * (tempC - 25.0), 0.5, 1.5);
        const double srf = 1.0 / (2.0 * kPi * std::sqrt(cEff * esl));
        const double xNet = w * esl - 1.0 / (w * cEff);
        const double zMag = std::hypot(esr, xNet);
        const double q = std::fabs(xNet) / std::max(1e-9, esr);
        res.effectiveValueSI = cEff;
        res.esrOrDcrOhm = esr;
        res.parasiticLOrC = esl;
        res.srfHz = srf;
        res.impedanceMagOhm = zMag;
        res.qualityFactorQ = q;
        res.metrics["esrOhm"] = esr;
        res.metrics["eslHenries"] = esl;
        res.metrics["rLeakOhm"] = rLeak;
        res.metrics["srfHz"] = srf;
        res.metrics["reactanceOhm"] = xNet;
        res.metrics["energyAt5VJ"] = 0.5 * cEff * 25.0;
        res.summary = std::string("Full-range capacitor model: ") + dielectric;
        res.ok = true;
        return res;
    }

    if (kind == "inductor" || kind == "cm_choke") {
        // Full 10-decade range: 1 nH (1e-9 H) to 50 H with nonlinear roll-off saturation L(I) = L0/(1+(I/Isat)^4)
        if (valueSI < 1e-10 || valueSI > 100.0) {
            res.error = "Inductancia fuera de rango soportado [0.1 nH .. 100 H]";
            return res;
        }
        const bool isChoke = (kind == "cm_choke");
        // Scale saturation current, DCR and inter-winding capacitance realistically with L
        const double iSat = isChoke ? 2.5 : std::clamp(12.0 * std::pow(valueSI / 1e-6, -0.35), 0.15, 40.0);
        const double dcr25 = std::max(0.003, 0.012 * std::pow(valueSI / 1e-6, 0.52));
        // Physical positive copper resistance floor at cryogenic temperatures
        const double dcrT = std::max(0.05 * dcr25, dcr25 * (1.0 + 0.00393 * (tempC - 25.0)));
        const double cp = std::clamp(2.5e-12 * std::pow(valueSI / 1e-6, 0.22), 0.3e-12, 250e-12);
        const double iRatio = std::min(std::fabs(currentA) / iSat, 100.0);
        const double lEff = std::max(valueSI * 1e-6, valueSI / (1.0 + std::pow(iRatio, 4.0)));
        const double srf = 1.0 / (2.0 * kPi * std::sqrt(lEff * cp));
        // Parallel Cp across (DCR + j*w*L_eff)
        const std::complex<double> zSer(dcrT, w * lEff);
        const std::complex<double> yTot = (1.0 / zSer) + std::complex<double>(0.0, w * cp);
        const std::complex<double> zTot = 1.0 / yTot;
        const double pCopper = currentA * currentA * dcrT;
        // Steinmetz approximate core loss density proxy (ferrite f^1.4 * B^2.4)
        const double bNorm = std::min(1.5, iRatio * 0.35);
        const double pCore = 0.02 * std::pow(freqHz / 1e5, 1.4) * std::pow(std::max(1e-4, bNorm), 2.4);
        res.effectiveValueSI = lEff;
        res.esrOrDcrOhm = dcrT;
        res.parasiticLOrC = cp;
        res.srfHz = srf;
        res.impedanceMagOhm = std::abs(zTot);
        res.qualityFactorQ = (zTot.real() > 1e-9) ? (std::fabs(zTot.imag()) / zTot.real()) : 0.0;
        res.saturationRatio = lEff / valueSI;
        res.metrics["iSatA"] = iSat;
        res.metrics["dcrTempOhm"] = dcrT;
        res.metrics["cpFarads"] = cp;
        res.metrics["lDropPct"] = (1.0 - res.saturationRatio) * 100.0;
        res.metrics["pCopperW"] = pCopper;
        res.metrics["pCoreW"] = pCore;
        if (isChoke) {
            const double kCoupling = 0.992;
            const double lDiff = 2.0 * lEff * (1.0 - kCoupling);
            res.metrics["kCoupling"] = kCoupling;
            res.metrics["zCommonModeOhm"] = std::abs(zTot);
            res.metrics["zDiffModeOhm"] = std::hypot(2.0 * dcrT, w * lDiff);
        }
        res.summary = isChoke ? "Common-mode choke coupled saturation model"
                              : "Full-range saturated inductor with DCR/Cp/SRF/Steinmetz";
        res.ok = true;
        return res;
    }

    if (kind == "piezo_xtal") {
        // Butterworth-Van Dyke (BVD) quartz crystal model: valueSI = f_series (Hz)
        const double fs = std::clamp(valueSI, 32768.0, 200e6);
        const double cm = 20e-15; // 20 fF typical AT-cut motional capacitance
        const double lm = 1.0 / (4.0 * kPi * kPi * fs * fs * cm);
        const double rm = (fs < 1e6) ? 35000.0 : 25.0;
        const double c0 = 4.5e-12; // 4.5 pF shunt holder capacitance
        const double fp = fs * std::sqrt(1.0 + cm / c0);
        const double q = (2.0 * kPi * fs * lm) / rm;
        const std::complex<double> zMot(rm, w * lm - 1.0 / (w * cm));
        const std::complex<double> yTot = (1.0 / zMot) + std::complex<double>(0.0, w * c0);
        const std::complex<double> zTot = 1.0 / yTot;
        res.effectiveValueSI = fs;
        res.esrOrDcrOhm = rm;
        res.parasiticLOrC = c0;
        res.srfHz = fp;
        res.impedanceMagOhm = std::abs(zTot);
        res.qualityFactorQ = q;
        res.saturationRatio = 1.0;
        res.metrics["fsHz"] = fs;
        res.metrics["fpHz"] = fp;
        res.metrics["lmHenries"] = lm;
        res.metrics["cmFarads"] = cm;
        res.metrics["c0Farads"] = c0;
        res.metrics["pullabilityPpm"] = (fp - fs) / fs * 1e6;
        res.summary = "Butterworth-Van Dyke quartz/piezo resonator";
        res.ok = true;
        return res;
    }

    if (kind == "delay_line") {
        // Lumped N-section LC delay line: valueSI = total delay td (s), currentA = Z0 (Ohm)
        const double td = std::clamp(valueSI, 1e-10, 1e-2);
        const double z0 = std::clamp(currentA > 1.0 ? currentA : 50.0, 5.0, 1000.0);
        constexpr int nSec = 10;
        const double lSec = (td * z0) / nSec;
        const double cSec = (td / z0) / nSec;
        const double fc = 1.0 / (kPi * std::sqrt(lSec * cSec));
        const double phaseShiftDeg = -360.0 * freqHz * td;
        const double attenDb = (freqHz < fc) ? (0.15 * (freqHz / fc) * (freqHz / fc))
                                             : (20.0 * nSec * std::log10(freqHz / fc));
        res.effectiveValueSI = td;
        res.esrOrDcrOhm = z0;
        res.parasiticLOrC = cSec;
        res.srfHz = fc;
        res.impedanceMagOhm = z0;
        res.qualityFactorQ = fc / std::max(1.0, freqHz);
        res.saturationRatio = 1.0;
        res.metrics["delayS"] = td;
        res.metrics["z0Ohm"] = z0;
        res.metrics["sections"] = static_cast<double>(nSec);
        res.metrics["lPerSectionH"] = lSec;
        res.metrics["cPerSectionF"] = cSec;
        res.metrics["cutoffHz"] = fc;
        res.metrics["phaseShiftDeg"] = phaseShiftDeg;
        res.metrics["attenuationDb"] = attenDb;
        res.summary = "10-section lumped LC electrical delay line";
        res.ok = true;
        return res;
    }

    res.error = "Tipo de pasivo desconocido (use capacitor, inductor, cm_choke, piezo_xtal o delay_line)";
    return res;
}

std::string passiveScaleToJson(const PassiveScaleResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.passive-scale/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"kind\":" << q(r.kind)
       << ",\"nominalValueSI\":" << num(r.nominalValueSI)
       << ",\"effectiveValueSI\":" << num(r.effectiveValueSI)
       << ",\"freqHz\":" << num(r.freqHz)
       << ",\"currentA\":" << num(r.currentA)
       << ",\"tempC\":" << num(r.tempC)
       << ",\"esrOrDcrOhm\":" << num(r.esrOrDcrOhm)
       << ",\"parasiticLOrC\":" << num(r.parasiticLOrC)
       << ",\"srfHz\":" << num(r.srfHz)
       << ",\"impedanceMagOhm\":" << num(r.impedanceMagOhm)
       << ",\"qualityFactorQ\":" << num(r.qualityFactorQ)
       << ",\"saturationRatio\":" << num(r.saturationRatio)
       << ",\"summary\":" << q(r.summary)
       << ",\"metrics\":{";
    bool first = true;
    for (const auto& [k, v] : r.metrics) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ':' << num(v);
    }
    os << "}}";
    return os.str();
}

// ============================================================================
// 12C. Multi-Domain Subsystem Physics Models (Plan 809 S03..S26)
// ============================================================================

SubsystemModelResult simulateSubsystemModel(const std::string& domain,
                                            const std::string& model,
                                            double p1,
                                            double p2,
                                            double p3) {
    SubsystemModelResult r;
    r.domain = domain;
    r.model = model;
    r.referenceParityVerified = false;
    if (!std::isfinite(p1) || !std::isfinite(p2) || !std::isfinite(p3)) {
        r.error = "Parametro no finito";
        return r;
    }
    auto ok = [&](const std::string& summary, bool eduOnly = false) {
        for (const auto& [k, v] : r.metrics) {
            if (!std::isfinite(v)) {
                r.ok = false;
                r.error = "Resultado numerico no finito fuera de rango fisico (" + k + ")";
                return r;
            }
        }
        r.summary = summary;
        r.educationalOnly = eduOnly;
        r.ok = true;
        return r;
    };

    // --- S03: Semiconductors ---
    if (domain == "semiconductors") {
        if (model == "tvs_diode") {
            const double vBr = p1 > 0.0 ? p1 : 15.0;
            const double iPeakA = p2 > 0.0 ? p2 : 20.0;
            const double rDyn = p3 > 0.0 ? p3 : 0.25;
            const double vClamp = vBr + iPeakA * rDyn;
            const double pPeakW = vClamp * iPeakA;
            const double ePulseJ = pPeakW * 20e-6; // 8/20 us IEC 61000-4-5 surge energy
            r.metrics = {{"vBreakdownV", vBr}, {"vClampV", vClamp}, {"peakPowerW", pPeakW}, {"surgeEnergyJ", ePulseJ}};
            return ok("TVS avalanche clamping diode (8/20 us surge)");
        }
        if (model == "special_diodes") {
            // Varicap C(V), PIN RF Rs(If), Tunnel Esaki peak/valley current
            const double vRev = std::max(0.0, p1 > 0.0 ? p1 : 4.0);
            const double iPinMa = std::max(0.01, p2 > 0.0 ? p2 : 10.0);
            const double cj0Pf = 30.0, vj = 0.7, m = 0.5;
            const double cVaricapPf = cj0Pf / std::pow(1.0 + vRev / vj, m);
            const double rPinRfOhm = 25.0 / std::pow(iPinMa, 0.85);
            const double tunnelPeakToValley = 6.5;
            r.metrics = {{"varicapCapPf", cVaricapPf}, {"pinRfResOhm", rPinRfOhm}, {"tunnelPvRatio", tunnelPeakToValley}};
            return ok("Varicap / PIN RF / Esaki tunnel diode physics");
        }
        if (model == "photodiode") {
            const double pOptMw = std::max(0.0, p1 > 0.0 ? p1 : 1.0);
            const double respAW = p2 > 0.0 ? p2 : 0.62; // Silicon 850 nm
            const double apdM = std::max(1.0, p3 > 0.0 ? p3 : 1.0);
            const double iPhUa = pOptMw * 1e-3 * respAW * apdM * 1e6;
            const double iShotNa = std::sqrt(2.0 * kQ * (iPhUa * 1e-6) * 1e6) * 1e9;
            r.metrics = {{"photocurrentUa", iPhUa}, {"apdGainM", apdM}, {"shotNoise1MHzNa", iShotNa}};
            return ok("PIN/APD photodiode responsivity & shot noise");
        }
        if (model == "laser_diode") {
            const double iMa = std::max(0.0, p1 > 0.0 ? p1 : 45.0);
            const double iThMa = p2 > 0.0 ? p2 : 20.0;
            const double etaWPerA = p3 > 0.0 ? p3 : 0.65;
            const double pOptMw = (iMa > iThMa) ? ((iMa - iThMa) * etaWPerA) : 0.02;
            const double vF = 2.15 + 0.004 * iMa;
            const double wpe = (iMa * vF > 1e-6) ? (pOptMw / (iMa * vF) * 100.0) : 0.0;
            r.metrics = {{"lasingActive", iMa > iThMa ? 1.0 : 0.0}, {"opticalPowerMw", pOptMw}, {"wallPlugEffPct", wpe}};
            return ok("Semiconductor laser diode L-I threshold curve");
        }
        if (model == "darlington") {
            const double b1 = p1 > 0.0 ? p1 : 100.0;
            const double b2 = p2 > 0.0 ? p2 : 50.0;
            const double iBaseMa = p3 > 0.0 ? p3 : 0.5;
            const double bEff = b1 * b2 + b1 + b2;
            const double iCollA = std::min(5.0, (iBaseMa * 1e-3) * bEff);
            r.metrics = {{"betaEffective", bEff}, {"vbeOnV", 1.35}, {"vceSatV", 0.95}, {"icA", iCollA}};
            return ok("TIP120-class Darlington BJT pair");
        }
        if (model == "diac_db3") {
            const double vApp = std::fabs(p1 != 0.0 ? p1 : 35.0);
            const double vBo = p2 > 0.0 ? p2 : 32.0;
            const bool fired = vApp >= vBo;
            const double vDrop = fired ? (vBo - 6.0) : vApp; // ~6 V foldback
            r.metrics = {{"breakoverV", vBo}, {"triggered", fired ? 1.0 : 0.0}, {"vTerminalV", vDrop}};
            return ok("Symmetrical DB3 DIAC breakover foldback");
        }
        if (model == "ujt_put") {
            const double vBb = p1 > 0.0 ? p1 : 12.0;
            const double eta = std::clamp(p2 > 0.0 ? p2 : 0.65, 0.2, 0.9);
            const double rcMs = p3 > 0.0 ? p3 : 10.0;
            const double vPeak = eta * vBb + 0.65;
            const double periodMs = rcMs * std::log(1.0 / (1.0 - eta));
            r.metrics = {{"eta", eta}, {"vPeakV", vPeak}, {"oscPeriodMs", periodMs}, {"oscFreqHz", 1000.0 / periodMs}};
            return ok("UJT/PUT relaxation oscillator physics");
        }
    }

    // --- S04: Analog ICs ---
    if (domain == "analog_ic") {
        if (model == "precision_opamp") {
            const double gain = std::max(1.0, p1 > 0.0 ? p1 : 100.0);
            const double dTempC = p2 != 0.0 ? p2 : 30.0;
            const double bwHz = p3 > 0.0 ? p3 : 1000.0;
            constexpr double vosUv = 25.0, tcVosUvC = 0.3, enNvRtHz = 3.2;
            const double vOutOffsetMv = gain * (vosUv + tcVosUvC * std::fabs(dTempC)) * 1e-3;
            const double vOutNoiseUvRms = gain * enNvRtHz * std::sqrt(1.57 * bwHz) * 1e-3;
            r.metrics = {{"vOutOffsetMv", vOutOffsetMv}, {"vOutNoiseUvRms", vOutNoiseUvRms}, {"cmrrDb", 120.0}};
            return ok("Precision low-offset low-noise op-amp error budget");
        }
        if (model == "special_opamp") {
            const double gbwMHz = p1 > 0.0 ? p1 : 50.0;
            const double slewVUs = p2 > 0.0 ? p2 : 20.0;
            const double vPeakV = p3 > 0.0 ? p3 : 2.0;
            const double fpbwKHz = (slewVUs * 1e6) / (2.0 * kPi * vPeakV) * 1e-3;
            r.metrics = {{"gbwMHz", gbwMHz}, {"slewRateVUs", slewVUs}, {"fullPowerBwKHz", fpbwKHz}, {"railHeadroomMv", 25.0}};
            return ok("Rail-to-rail high-speed op-amp slew & FPBW");
        }
        if (model == "comparator_hyst") {
            const double vRef = p1 > 0.0 ? p1 : 2.5;
            const double rIn = p2 > 0.0 ? p2 : 10000.0;
            const double rFb = p3 > 0.0 ? p3 : 100000.0;
            const double vcc = 5.0;
            const double vHi = vRef + (vcc - vRef) * (rIn / (rIn + rFb));
            const double vLo = vRef * (rFb / (rIn + rFb));
            r.metrics = {{"vThreshHighV", vHi}, {"vThreshLowV", vLo}, {"hysteresisV", vHi - vLo}};
            return ok("Comparator with positive feedback hysteresis");
        }
        if (model == "audio_amp_ab") {
            const double vRail = p1 > 0.0 ? p1 : 15.0;
            const double rLoad = p2 > 0.0 ? p2 : 8.0;
            const double vPeak = std::max(0.0, std::min(std::max(0.0, vRail - 1.5), p3 > 0.0 ? p3 : 12.0));
            const double pOutW = (vPeak * vPeak) / (2.0 * rLoad);
            const double eff = (vPeak > 0.0) ? ((kPi / 4.0) * (vPeak / vRail)) : 0.0;
            const double pDissW = (eff > 0.0) ? (pOutW * (1.0 / std::max(0.05, eff) - 1.0)) : 0.0;
            r.metrics = {{"pOutRmsW", pOutW}, {"efficiencyPct", eff * 100.0}, {"pDissipatedW", pDissW}};
            return ok("Class-AB audio power amplifier (LM386/TDA2030 class)");
        }
        if (model == "neg_regulator" || model == "ldo_regulator") {
            const bool isLdo = (model == "ldo_regulator");
            const double vIn = std::fabs(p1 != 0.0 ? p1 : (isLdo ? 5.0 : 12.0));
            const double vNom = std::fabs(p2 != 0.0 ? p2 : (isLdo ? 3.3 : 5.0));
            const double iLoadA = std::max(0.001, p3 > 0.0 ? p3 : 0.5);
            const double vDrop = isLdo ? 0.35 : 2.0;
            const bool inReg = (vIn >= vNom + vDrop);
            const double vOutAbs = inReg ? vNom : std::max(0.0, vIn - vDrop);
            const double vOut = isLdo ? vOutAbs : -vOutAbs;
            const double pDiss = (vIn - vOutAbs) * iLoadA;
            r.metrics = {{"vOutV", vOut}, {"inRegulation", inReg ? 1.0 : 0.0},
                         {"dropoutV", vDrop}, {"pDissipatedW", pDiss}, {"efficiencyPct", vOutAbs / vIn * 100.0}};
            return ok(isLdo ? "Low-dropout linear regulator (AMS1117/MCP1700)" : "Negative linear regulator (LM79xx)");
        }
        if (model == "adc_converter" || model == "dac_converter") {
            const int bits = std::clamp(static_cast<int>(std::lround(p1 > 0.0 ? p1 : 10.0)), 4, 24);
            const double vRef = p2 > 0.0 ? p2 : 5.0;
            const double val = p3 > 0.0 ? p3 : (model == "adc_converter" ? 2.5 : static_cast<double>(1 << (bits - 1)));
            const double levels = static_cast<double>(1u << bits);
            const double lsbV = vRef / levels;
            const double sqnrDb = 6.02 * bits + 1.76;
            if (model == "adc_converter") {
                const double code = std::clamp(std::floor(val / lsbV), 0.0, levels - 1.0);
                r.metrics = {{"bits", static_cast<double>(bits)}, {"lsbMv", lsbV * 1e3},
                             {"code", code}, {"quantErrorMv", (val - code * lsbV) * 1e3}, {"sqnrDb", sqnrDb}};
                return ok("SAR/quantizing ADC converter");
            }
            const double code = std::clamp(std::round(val), 0.0, levels - 1.0);
            r.metrics = {{"bits", static_cast<double>(bits)}, {"lsbMv", lsbV * 1e3},
                         {"vOutV", code * lsbV}, {"sqnrDb", sqnrDb}};
            return ok("R-2R/string DAC converter");
        }
        if (model == "analog_switch") {
            const double vdd = std::clamp(p1 > 0.0 ? p1 : 5.0, 2.0, 15.0);
            const double fMHz = p2 > 0.0 ? p2 : 1.0;
            const double rOn = 450.0 / (vdd - 1.2);
            constexpr double cOffPf = 8.0, rLoad = 1000.0;
            const double xOff = 1.0 / (2.0 * kPi * fMHz * 1e6 * cOffPf * 1e-12);
            const double offIsoDb = 20.0 * std::log10(std::hypot(rLoad, xOff) / rLoad);
            r.metrics = {{"rOnOhm", rOn}, {"cOffPf", cOffPf}, {"offIsolationDb", offIsoDb}};
            return ok("CD4066/CD4051 CMOS bilateral analog switch");
        }
        if (model == "scf_filter") {
            const double fClkHz = p1 > 0.0 ? p1 : 100000.0;
            const double cSwPf = p2 > 0.0 ? p2 : 10.0;
            const double ratio = p3 > 0.0 ? p3 : 100.0;
            const double rEqOhm = 1.0 / (fClkHz * cSwPf * 1e-12);
            const double fcHz = fClkHz / ratio;
            r.metrics = {{"rEquivalentOhm", rEqOhm}, {"cutoffHz", fcHz}, {"clockToCutoffRatio", ratio}};
            return ok("Switched-capacitor active filter (MF10/LTC1060)");
        }
        if (model == "special_amp") {
            // Transimpedance + OTA + Log amp
            const double iInUa = std::max(1e-3, p1 > 0.0 ? p1 : 50.0);
            const double rFbOhm = p2 > 0.0 ? p2 : 20000.0;
            const double iAbcUa = p3 > 0.0 ? p3 : 100.0;
            const double vTia = -(iInUa * 1e-6) * rFbOhm;
            const double gmOtaMS = (iAbcUa * 1e-6) / (2.0 * 0.02585) * 1e3;
            const double vLog = -0.02585 * std::log((iInUa * 1e-6) / 1e-9);
            r.metrics = {{"vTiaOutV", vTia}, {"otaGmMS", gmOtaMS}, {"vLogOutV", vLog}};
            return ok("Transimpedance / OTA / logarithmic amplifier suite");
        }
        if (model == "rms_peak_detector") {
            const double vDc = p1;
            const double vAcPeak = p2 > 0.0 ? p2 : 3.0;
            const double cHoldUf = p3 > 0.0 ? p3 : 1.0;
            const double vRms = std::hypot(vDc, vAcPeak / std::sqrt(2.0));
            const double vPeakHold = std::fabs(vDc) + vAcPeak - 0.35; // Schottky drop
            const double droopMvMs = (50e-9 / (cHoldUf * 1e-6)); // 50 nA bias droop
            r.metrics = {{"trueRmsV", vRms}, {"peakHoldV", vPeakHold}, {"droopMvPerMs", droopMvMs},
                         {"crestFactor", (std::fabs(vDc) + vAcPeak) / std::max(1e-9, vRms)}};
            return ok("True-RMS / peak / envelope detector");
        }
    }

    // --- S05 / S06: Digital MSI, Serial Bus & JTAG/SWD ---
    if (domain == "digital_msi") {
        if (model == "schmitt_trigger") {
            const double rOhm = p1 > 0.0 ? p1 : 10000.0;
            const double cF = p2 > 0.0 ? p2 : 100e-9;
            const double vcc = p3 > 0.0 ? p3 : 5.0;
            const double vtPos = 0.62 * vcc, vtNeg = 0.36 * vcc;
            const double fOsc = 1.0 / (rOhm * cF * std::log((vtPos * (vcc - vtNeg)) / (vtNeg * (vcc - vtPos))));
            r.metrics = {{"vtPosV", vtPos}, {"vtNegV", vtNeg}, {"hysteresisV", vtPos - vtNeg}, {"rcOscFreqHz", fOsc}};
            return ok("7414/CD4093 Schmitt trigger hysteresis oscillator");
        }
        if (model == "latch_transparent") {
            const int d = static_cast<int>(std::lround(p1)) & 0xFF;
            const bool le = (p2 >= 0.5);
            const bool oeActive = (p3 < 0.5);
            const int q = le ? d : 0x5A;
            r.metrics = {{"qValue", static_cast<double>(q)}, {"triStateHiZ", oeActive ? 0.0 : 1.0}, {"tSetupNs", 5.0}};
            return ok("74373/74573 8-bit transparent latch");
        }
        if (model == "priority_encoder") {
            const int mask = static_cast<int>(std::lround(p1 > 0.0 ? p1 : 40.0)) & 0xFF;
            int highest = -1;
            for (int b = 7; b >= 0; --b) if ((mask >> b) & 1) { highest = b; break; }
            r.metrics = {{"inputMask", static_cast<double>(mask)}, {"encodedCode", static_cast<double>(highest >= 0 ? highest : 0)},
                         {"groupSignalValid", highest >= 0 ? 1.0 : 0.0}};
            return ok("74148 8-to-3 priority encoder");
        }
        if (model == "bcd_7seg_decoder") {
            static constexpr std::array<int, 10> kSeg = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
            const int bcd = std::clamp(static_cast<int>(std::lround(p1)), 0, 15);
            const int mask = (bcd < 10) ? kSeg[static_cast<std::size_t>(bcd)] : 0;
            r.metrics = {{"bcdInput", static_cast<double>(bcd)}, {"segMaskGfedcba", static_cast<double>(mask)},
                         {"blanked", bcd >= 10 ? 1.0 : 0.0}};
            return ok("7448/CD4511 BCD-to-7-segment decoder");
        }
        if (model == "mag_comparator") {
            const int a = static_cast<int>(std::lround(p1)) & 0xF;
            const int b = static_cast<int>(std::lround(p2)) & 0xF;
            r.metrics = {{"aGtB", a > b ? 1.0 : 0.0}, {"aEqB", a == b ? 1.0 : 0.0}, {"aLtB", a < b ? 1.0 : 0.0}};
            return ok("7485 4-bit cascading magnitude comparator");
        }
        if (model == "alu_74181") {
            const int a = static_cast<int>(std::lround(p1)) & 0xF;
            const int b = static_cast<int>(std::lround(p2)) & 0xF;
            const int op = std::clamp(static_cast<int>(std::lround(p3)), 0, 3); // 0=ADD,1=SUB,2=AND,3=XOR
            int f = 0, cout = 0;
            if (op == 0) { const int s = a + b; f = s & 0xF; cout = (s >> 4) & 1; }
            else if (op == 1) { const int s = a - b; f = s & 0xF; cout = (a >= b) ? 1 : 0; }
            else if (op == 2) { f = a & b; }
            else { f = a ^ b; }
            r.metrics = {{"fOut", static_cast<double>(f)}, {"carryOut", static_cast<double>(cout)}, {"aEqB", a == b ? 1.0 : 0.0}};
            return ok("74181 4-bit arithmetic/logic unit");
        }
        if (model == "bus_transceiver") {
            const int busVal = static_cast<int>(std::lround(p1)) & 0xFF;
            const bool dirAtoB = (p2 >= 0.5);
            const bool oeActive = (p3 < 0.5);
            r.metrics = {{"transferredByte", oeActive ? static_cast<double>(busVal) : 0.0},
                         {"dirAtoB", dirAtoB ? 1.0 : 0.0}, {"isolatedHiZ", oeActive ? 0.0 : 1.0}};
            return ok("74245 octal bidirectional bus transceiver");
        }
        if (model == "level_shifter") {
            const double vcca = std::clamp(p1 > 0.0 ? p1 : 1.8, 1.2, 3.6);
            const double vccb = std::clamp(p2 > 0.0 ? p2 : 5.0, vcca, 5.5);
            const double cLoadPf = std::clamp(p3 > 0.0 ? p3 : 20.0, 5.0, 200.0);
            const double tRiseNs = 2.2 * 10000.0 * (cLoadPf * 1e-12) * 1e9 * 0.15; // one-shot accelerated edge
            r.metrics = {{"vccaV", vcca}, {"vccbV", vccb}, {"vOutHighV", vccb * 0.98}, {"riseTimeNs", tRiseNs}};
            return ok("TXS0108E bidirectional auto-sensing level shifter");
        }
        if (model == "freq_divider") {
            const double fInHz = p1 > 0.0 ? p1 : 1000000.0;
            const int divN = std::max(1, static_cast<int>(std::lround(p2 > 0.0 ? p2 : 10.0)));
            const double duty = (divN % 2 == 0) ? 50.0 : (100.0 * static_cast<double>((divN + 1) / 2) / divN);
            r.metrics = {{"fOutHz", fInHz / divN}, {"divN", static_cast<double>(divN)}, {"dutyPct", duty}};
            return ok("Programmable /N digital frequency divider");
        }
        if (model == "binary_divider") {
            const int dividend = std::max(0, static_cast<int>(std::lround(p1 > 0.0 ? p1 : 137.0)));
            const int divisor = std::max(1, static_cast<int>(std::lround(p2 > 0.0 ? p2 : 11.0)));
            r.metrics = {{"quotient", static_cast<double>(dividend / divisor)},
                         {"remainder", static_cast<double>(dividend % divisor)}, {"cycles", 8.0}};
            return ok("8-bit restoring binary integer divider");
        }
        if (model == "uart_spi_can_bus") {
            // CAN 2.0A CRC-15 + UART/SPI throughput analyzer
            const double baud = p1 > 0.0 ? p1 : 500000.0;
            const std::uint16_t canId = static_cast<std::uint16_t>(static_cast<int>(std::lround(p2 > 0.0 ? p2 : 0x123)) & 0x7FF);
            const int dataBytes = std::clamp(static_cast<int>(std::lround(p3 > 0.0 ? p3 : 8.0)), 0, 8);
            // Compute genuine CAN 2.0A polynomial 0x4599 CRC-15 over SOF + 11-bit ID + DLC + payload
            std::uint16_t crc = 0;
            auto feedBit = [&](int b) {
                const int nxt = ((crc >> 14) & 1) ^ (b & 1);
                crc = static_cast<std::uint16_t>((crc << 1) & 0x7FFFu);
                if (nxt) crc ^= 0x4599u;
            };
            feedBit(0); // SOF
            for (int i = 10; i >= 0; --i) feedBit((canId >> i) & 1);
            for (int i = 3; i >= 0; --i) feedBit((dataBytes >> i) & 1);
            for (int b = 0; b < dataBytes; ++b) for (int i = 7; i >= 0; --i) feedBit(((0xA5 ^ b) >> i) & 1);
            const int totalBits = 47 + dataBytes * 8;
            r.metrics = {{"canId", static_cast<double>(canId)}, {"canCrc15", static_cast<double>(crc)},
                         {"frameUs", (totalBits / baud) * 1e6}, {"uartByteUs", (10.0 / baud) * 1e6}};
            return ok("USART / SPI / CAN 2.0A CRC-15 protocol analyzer");
        }
        if (model == "jtag_swd_tap") {
            // IEEE 1149.1 16-state JTAG TAP FSM traversal & SWD DP-IDR parity check
            // Walk TMS sequence: 1,1,1,1,1 (TLR) -> 0 (RTI) -> 1 (SelDR) -> 0 (CapDR) -> 0 (ShiftDR)
            enum TapState { TLR=0, RTI=1, SelDR=2, CapDR=3, ShiftDR=4, Exit1DR=5, PauseDR=6, Exit2DR=7, UpdDR=8 };
            int st = TLR;
            const std::array<int, 9> tmsSeq = {1, 1, 1, 1, 1, 0, 1, 0, 0};
            for (int tms : tmsSeq) {
                if (st == TLR) st = tms ? TLR : RTI;
                else if (st == RTI) st = tms ? SelDR : RTI;
                else if (st == SelDR) st = tms ? TLR : CapDR;
                else if (st == CapDR) st = tms ? Exit1DR : ShiftDR;
                else if (st == ShiftDR) st = tms ? Exit1DR : ShiftDR;
            }
            const std::uint32_t idcode = 0x1BA01477u; // Standard Cortex-M SW-DP/JTAG IDCODE LSB=1
            // SWD request header parity over APnDP=0, RnW=1, A[3:2]=0
            const int swdParity = (0 ^ 1 ^ 0 ^ 0) & 1;
            r.metrics = {{"tapFinalState", static_cast<double>(st)}, {"inShiftDr", st == ShiftDR ? 1.0 : 0.0},
                         {"idcodeLsbValid", (idcode & 1u) ? 1.0 : 0.0}, {"swdHeaderParity", static_cast<double>(swdParity)}};
            return ok("IEEE 1149.1 JTAG TAP FSM & ARM SWD parity model");
        }
    }

    // --- S07: Memories ---
    if (domain == "memory") {
        if (model == "rom_eprom") {
            const int addrBits = std::clamp(static_cast<int>(std::lround(p1 > 0.0 ? p1 : 13.0)), 8, 20);
            const double capacityKB = static_cast<double>(1u << addrBits) / 1024.0;
            r.metrics = {{"capacityKB", capacityKB}, {"tAccessNs", 150.0}, {"nonVolatile", 1.0}};
            return ok("Parallel ROM/EPROM (27C64 class) timing & capacity");
        }
        if (model == "eeprom_i2c") {
            const int bytes = std::clamp(static_cast<int>(std::lround(p1 > 0.0 ? p1 : 64.0)), 1, 32768);
            const int pageSize = 32;
            const int pages = (bytes + pageSize - 1) / pageSize;
            const double writeTimeMs = pages * 5.0 + (bytes * 9.0 / 400000.0) * 1e3; // 400 kHz I2C + 5ms tWR/page
            r.metrics = {{"pagesWritten", static_cast<double>(pages)}, {"totalWriteMs", writeTimeMs}, {"enduranceCycles", 1e6}};
            return ok("24Cxx I2C serial EEPROM page-write timing");
        }
        if (model == "sram_6t") {
            const double tRcNs = p1 > 0.0 ? p1 : 55.0;
            const double capacityKB = p2 > 0.0 ? p2 : 32.0;
            r.metrics = {{"capacityKB", capacityKB}, {"maxBandwidthMBs", 1000.0 / tRcNs}, {"standbyCurrentUa", 2.0}};
            return ok("62256 6T static RAM timing & standby model");
        }
        if (model == "dram_refresh") {
            const int rows = std::max(512, static_cast<int>(std::lround(p1 > 0.0 ? p1 : 8192.0)));
            const double tRetMs = p2 > 0.0 ? p2 : 64.0;
            const double tRfcNs = p3 > 0.0 ? p3 : 160.0;
            const double tRefiUs = (tRetMs * 1000.0) / rows;
            const double overheadPct = (tRfcNs / (tRefiUs * 1000.0)) * 100.0;
            r.metrics = {{"tRefiUs", tRefiUs}, {"refreshOverheadPct", overheadPct}, {"casLatencyClk", 14.0}};
            return ok("SDRAM/DDR 1T1C refresh interval & overhead");
        }
        if (model == "flash_nor_nand") {
            const double clkMHz = p1 > 0.0 ? p1 : 50.0;
            const int sectors4KB = std::max(1, static_cast<int>(std::lround(p2 > 0.0 ? p2 : 4.0)));
            const double eraseMs = sectors4KB * 45.0;
            const double progMs = sectors4KB * 16.0 * 0.7; // 16 pages/sector * 0.7 ms
            const double readMBs = clkMHz / 8.0;
            r.metrics = {{"eraseTimeMs", eraseMs}, {"programTimeMs", progMs}, {"spiReadMBs", readMBs}};
            return ok("W25Q32 SPI NOR Flash sector erase/program model");
        }
        if (model == "fram_mram") {
            const double freqMHz = p1 > 0.0 ? p1 : 20.0;
            r.metrics = {{"writeDelayMs", 0.0}, {"enduranceCycles", 1e14}, {"throughputMBs", freqMHz / 8.0}};
            return ok("FRAM/MRAM zero-delay non-volatile memory");
        }
        if (model == "sdcard_spi") {
            const double spiMHz = std::clamp(p1 > 0.0 ? p1 : 12.0, 0.4, 25.0);
            const int blocks = std::max(1, static_cast<int>(std::lround(p2 > 0.0 ? p2 : 16.0)));
            // Compute genuine SD CMD0 CRC-7 = 0x95 (polynomial x^7+x^3+1)
            const std::array<std::uint8_t, 5> cmd0 = {0x40, 0x00, 0x00, 0x00, 0x00};
            std::uint8_t crc7 = 0;
            for (std::uint8_t byte : cmd0) {
                for (int b = 7; b >= 0; --b) {
                    crc7 <<= 1;
                    if (((byte >> b) ^ (crc7 >> 7)) & 1) crc7 ^= 0x09u;
                }
            }
            const std::uint8_t cmd0CrcByte = static_cast<std::uint8_t>((crc7 << 1) | 1u);
            r.metrics = {{"cmd0CrcByte", static_cast<double>(cmd0CrcByte)},
                         {"blockTransferMs", (blocks * 516.0 * 8.0) / (spiMHz * 1e6) * 1e3},
                         {"throughputKBs", (spiMHz * 1e6 / 8.0) / 1024.0 * 0.92}};
            return ok("microSD SPI 512-byte block & CRC-7 protocol");
        }
    }

    // --- S08: Sensors ---
    if (domain == "sensors") {
        if (model == "humidity_rh") {
            const double tC = std::clamp(p1 != 0.0 ? p1 : 25.0, -80.0, 150.0);
            const double rh = std::clamp(p2 > 0.0 ? p2 : 65.0, 1.0, 100.0);
            const double gamma = std::log(rh / 100.0) + (17.625 * tC) / (243.04 + tC);
            const double dewPointC = (243.04 * gamma) / std::max(1e-6, 17.625 - gamma);
            r.metrics = {{"tempC", tC}, {"rhPct", rh}, {"dewPointC", dewPointC}};
            return ok("DHT22/SHT31 capacitive humidity & Magnus dew point");
        }
        if (model == "baro_pressure") {
            const double pHpa = std::clamp(p1 > 0.0 ? p1 : 880.0, 300.0, 1100.0);
            const double p0Hpa = p2 > 0.0 ? p2 : 1013.25;
            const double altM = 44330.0 * (1.0 - std::pow(pHpa / p0Hpa, 1.0 / 5.255));
            r.metrics = {{"pressureHpa", pHpa}, {"altitudeM", altM}};
            return ok("BMP280/BME280 hypsometric barometric altimeter");
        }
        if (model == "color_rgb") {
            const double R = std::clamp(p1 > 0.0 ? p1 : 200.0, 1.0, 65535.0);
            const double G = std::clamp(p2 > 0.0 ? p2 : 180.0, 1.0, 65535.0);
            const double B = std::clamp(p3 > 0.0 ? p3 : 140.0, 1.0, 65535.0);
            const double X = 0.4124 * R + 0.3576 * G + 0.1805 * B;
            const double Y = 0.2126 * R + 0.7152 * G + 0.0722 * B;
            const double Z = 0.0193 * R + 0.1192 * G + 0.9505 * B;
            const double x = X / (X + Y + Z), y = Y / (X + Y + Z);
            double dy = 0.1858 - y;
            if (std::fabs(dy) < 1e-4) dy = (dy >= 0.0) ? 1e-4 : -1e-4;
            const double n = (x - 0.3320) / dy;
            const double cctK = std::clamp(449.0 * n * n * n + 3525.0 * n * n + 6823.3 * n + 5520.33, 1000.0, 40000.0);
            r.metrics = {{"luminanceY", Y}, {"cieX", x}, {"cieY", y}, {"cctKelvin", cctK}};
            return ok("TCS34725 RGB colorimeter & McCamy CCT");
        }
        if (model == "motion_pir") {
            const double dTempK = p1 > 0.0 ? p1 : 4.5;
            const double axG = p2, ayG = p3;
            const double vPirMv = dTempK * 1.2;
            const double aMagG = std::sqrt(axG * axG + ayG * ayG + 1.0);
            r.metrics = {{"pirSignalMv", vPirMv}, {"motionTriggered", vPirMv > 1.5 ? 1.0 : 0.0}, {"accelMagG", aMagG}};
            return ok("Pyroelectric PIR & 3-axis motion detector");
        }
        if (model == "imu_6dof") {
            // Complementary filter fusing accelerometer pitch + gyroscope rate
            const double axG = p1, azG = p2 != 0.0 ? p2 : 1.0, gyroDegS = p3;
            const double accPitch = std::atan2(axG, azG) * 180.0 / kPi;
            const double dt = 0.01;
            const double fusedPitch = 0.98 * (accPitch + gyroDegS * dt) + 0.02 * accPitch;
            r.metrics = {{"accelPitchDeg", accPitch}, {"fusedPitchDeg", fusedPitch}, {"dtS", dt}};
            return ok("MPU6050/BNO055 6-DOF complementary attitude fusion");
        }
        if (model == "current_hall") {
            const double iA = p1 != 0.0 ? p1 : 5.0;
            const double sensMvA = p2 > 0.0 ? p2 : 185.0; // ACS712-05B
            const double rShunt = p3 > 0.0 ? p3 : 0.1;    // INA219
            r.metrics = {{"acs712OutV", 2.5 + iA * sensMvA * 1e-3},
                         {"ina219ShuntMv", iA * rShunt * 1e3}, {"shuntPowerW", iA * iA * rShunt}};
            return ok("ACS712 Hall-effect & INA219 shunt current sensor");
        }
        if (model == "proximity_ind_cap") {
            const double distMm = std::max(0.1, p1 > 0.0 ? p1 : 4.0);
            const double erTarget = p2 > 0.0 ? p2 : 5.0;
            const double cPf = kEps0 * erTarget * (1e-4) / (distMm * 1e-3) * 1e12;
            r.metrics = {{"distanceMm", distMm}, {"capPf", cPf}, {"inductiveTriggered", distMm <= 4.0 ? 1.0 : 0.0}};
            return ok("Inductive/capacitive proximity sensor threshold");
        }
        if (model == "acoustic_mic") {
            const double splDb = std::clamp(p1 > 0.0 ? p1 : 94.0, 20.0, 140.0);
            const double sensDbv = p2 != 0.0 ? p2 : -38.0; // -38 dBV/Pa MEMS mic
            const double pPa = 20e-6 * std::pow(10.0, splDb / 20.0);
            const double vRmsMv = pPa * std::pow(10.0, sensDbv / 20.0) * 1e3;
            r.metrics = {{"splDb", splDb}, {"pressurePa", pPa}, {"vOutRmsMv", vRmsMv}};
            return ok("MEMS/electret microphone SPL-to-voltage model");
        }
        if (model == "tachometer_hall") {
            const double freqHz = std::max(0.0, p1 > 0.0 ? p1 : 120.0);
            const double pulsesPerRev = std::max(1.0, p2 > 0.0 ? p2 : 4.0);
            const double rpm = (freqHz / pulsesPerRev) * 60.0;
            r.metrics = {{"rpm", rpm}, {"omegaRadS", rpm * 2.0 * kPi / 60.0}};
            return ok("Hall-effect optical/magnetic tachometer");
        }
        if (model == "vibration_piezo") {
            const double accelG = p1 > 0.0 ? p1 : 2.5;
            const double freqHz = p2 > 0.0 ? p2 : 100.0;
            const double sensPcG = p3 > 0.0 ? p3 : 10.0;
            const double vMmS = (accelG * 9.80665) / (2.0 * kPi * freqHz) * 1000.0;
            r.metrics = {{"chargePc", accelG * sensPcG}, {"velRmsMmS", vMmS / std::sqrt(2.0)}};
            return ok("Piezoelectric industrial vibration accelerometer");
        }
        if (model == "thermal_camera") {
            const double tObjC = p1 > 0.0 ? p1 : 85.0;
            const double emis = std::clamp(p2 > 0.0 ? p2 : 0.92, 0.05, 1.0);
            const double tK = tObjC + 273.15;
            constexpr double sigmaSb = 5.670374419e-8;
            const double radWm2 = emis * sigmaSb * std::pow(tK, 4.0);
            r.metrics = {{"radianceWm2", radWm2}, {"wienPeakUm", 2897.77 / tK}, {"nedtMk", 50.0}};
            return ok("LWIR microbolometer Stefan-Boltzmann thermal camera");
        }
        if (model == "env_uv_pm") {
            const double uvMwCm2 = std::max(0.0, p1 > 0.0 ? p1 : 1.5);
            const double pm25UgM3 = std::max(0.0, p2 > 0.0 ? p2 : 18.0);
            r.metrics = {{"uvIndex", uvMwCm2 * 4.0}, {"pm25UgM3", pm25UgM3},
                         {"opticalDustOutV", 0.6 + 0.005 * pm25UgM3}};
            return ok("UV irradiance & PM2.5 optical particle sensor");
        }
    }

    // --- S09: Actuators & Machines ---
    if (domain == "actuators") {
        if (model == "ac_induction_motor") {
            const double fHz = p1 > 0.0 ? p1 : 60.0;
            const int poles = std::max(2, static_cast<int>(std::lround(p2 > 0.0 ? p2 : 4.0)));
            const double slip = std::clamp(p3 > 0.0 ? p3 : 0.04, 0.001, 0.5);
            const double nSync = 120.0 * fHz / poles;
            const double nRotor = nSync * (1.0 - slip);
            const double eff = (1.0 - slip) * 0.92;
            r.metrics = {{"nSyncRpm", nSync}, {"nRotorRpm", nRotor}, {"slip", slip}, {"estEffPct", eff * 100.0}};
            return ok("3-phase AC induction motor slip & synchronous speed");
        }
        if (model == "stepper_motor") {
            const double stepHz = p1 > 0.0 ? p1 : 800.0;
            const double stepAngleDeg = p2 > 0.0 ? p2 : 1.8;
            const double microstep = std::max(1.0, p3 > 0.0 ? p3 : 4.0);
            const double stepsPerRev = (360.0 / stepAngleDeg) * microstep;
            const double rpm = (stepHz / stepsPerRev) * 60.0;
            r.metrics = {{"stepsPerRev", stepsPerRev}, {"rpm", rpm}, {"degPerPulse", 360.0 / stepsPerRev}};
            return ok("Bipolar/unipolar microstepping stepper motor");
        }
        if (model == "linear_actuator") {
            const double torqueNm = p1 > 0.0 ? p1 : 0.5;
            const double leadMm = p2 > 0.0 ? p2 : 8.0;
            const double eta = std::clamp(p3 > 0.0 ? p3 : 0.75, 0.1, 0.98);
            const double forceN = (2.0 * kPi * eta * torqueNm) / (leadMm * 1e-3);
            r.metrics = {{"axialForceN", forceN}, {"leadMm", leadMm}, {"efficiency", eta}};
            return ok("Leadscrew electromechanical linear actuator");
        }
        if (model == "solenoid_valve") {
            const double ni = p1 > 0.0 ? p1 : 600.0; // ampere-turns
            const double gapMm = std::max(0.2, p2 > 0.0 ? p2 : 2.0);
            const double areaCm2 = p3 > 0.0 ? p3 : 1.5;
            const double g = gapMm * 1e-3, A = areaCm2 * 1e-4;
            const double forceN = (ni * ni * kMu0 * A) / (2.0 * g * g);
            r.metrics = {{"pullForceN", forceN}, {"fluxDensityT", kMu0 * ni / g}};
            return ok("Electromagnetic solenoid Maxwell pull-force model");
        }
        if (model == "ac_dc_generator") {
            const double rpm = p1 > 0.0 ? p1 : 1800.0;
            const double kPhiVsRad = p2 > 0.0 ? p2 : 0.65;
            const double vPhaseRms = kPhiVsRad * (rpm * 2.0 * kPi / 60.0);
            r.metrics = {{"vPhaseRmsV", vPhaseRms}, {"vLineToLineRmsV", vPhaseRms * std::sqrt(3.0)}};
            return ok("Synchronous 3-phase / DC generator EMF model");
        }
        if (model == "active_cooling") {
            const double pDissW = p1 > 0.0 ? p1 : 40.0;
            const double rThBase = p2 > 0.0 ? p2 : 3.5;
            const double airVelMs = std::max(0.0, p3 > 0.0 ? p3 : 2.5);
            const double rThEff = rThBase / (1.0 + 0.65 * std::sqrt(airVelMs));
            r.metrics = {{"rThEffectiveKPerW", rThEff}, {"tempRiseK", pDissW * rThEff}, {"tJunctionC", 25.0 + pDissW * rThEff}};
            return ok("Forced-convection active fan/heatsink cooling");
        }
        if (model == "led_lighting") {
            const double powerW = p1 > 0.0 ? p1 : 10.0;
            const double efficacyLmW = p2 > 0.0 ? p2 : 120.0;
            const double distM = std::max(0.1, p3 > 0.0 ? p3 : 2.0);
            const double lumens = powerW * efficacyLmW;
            const double lux = (lumens / (2.0 * kPi)) / (distM * distM); // hemispherical beam
            r.metrics = {{"luminousFluxLm", lumens}, {"illuminanceLux", lux}};
            return ok("LED photometric flux & inverse-square illuminance");
        }
        if (model == "robot_gripper") {
            const double servoTorqueNm = p1 > 0.0 ? p1 : 1.2;
            const double fingerLenMm = p2 > 0.0 ? p2 : 45.0;
            const double mu = std::clamp(p3 > 0.0 ? p3 : 0.5, 0.1, 1.5);
            const double gripForceN = servoTorqueNm / (fingerLenMm * 1e-3);
            const double maxPayloadKg = (2.0 * mu * gripForceN) / 9.80665;
            r.metrics = {{"pinchForceN", gripForceN}, {"maxPayloadKg", maxPayloadKg}};
            return ok("Robotic parallel jaw gripper pinch & payload model");
        }
    }

    // --- S10: Power Electronics & Renewables ---
    if (domain == "power_electronics") {
        if (model == "flyback_isolated") {
            const double vIn = p1 > 0.0 ? p1 : 48.0;
            const double duty = std::clamp(p2 > 0.0 ? p2 : 0.4, 0.05, 0.85);
            const double nRatio = p3 > 0.0 ? p3 : 0.375; // Ns/Np
            const double vOut = vIn * nRatio * (duty / (1.0 - duty));
            const double vDrainPk = vIn + vOut / nRatio;
            r.metrics = {{"vOutV", vOut}, {"vMosfetPeakV", vDrainPk}, {"duty", duty}};
            return ok("Isolated CCM Flyback DC-DC converter");
        }
        if (model == "inverter_spwm") {
            const double vDc = p1 > 0.0 ? p1 : 380.0;
            const double ma = std::clamp(p2 > 0.0 ? p2 : 0.85, 0.05, 1.0);
            const double v1Rms = ma * (vDc / 2.0) / std::sqrt(2.0);
            const double v3phLLRms = ma * vDc * std::sqrt(3.0) / (2.0 * std::sqrt(2.0));
            r.metrics = {{"v1PhaseRmsV", v1Rms}, {"v3PhaseLLRmsV", v3phLLRms}, {"modIndex", ma}};
            return ok("Single/3-phase SPWM voltage-source inverter");
        }
        if (model == "pwm_controller_ic") {
            const double rTimingOhm = p1 > 0.0 ? p1 : 10000.0;
            const double cTimingNf = p2 > 0.0 ? p2 : 1.0;
            const double fOscHz = 1.1 / (rTimingOhm * cTimingNf * 1e-9); // TL494 empirical formula
            r.metrics = {{"fOscHz", fOscHz}, {"periodUs", 1e6 / fOscHz}, {"deadTimePct", 5.0}};
            return ok("TL494/UC3842 PWM controller oscillator & deadtime");
        }
        if (model == "gate_driver") {
            const double qGateNc = p1 > 0.0 ? p1 : 60.0;
            const double vDrv = p2 > 0.0 ? p2 : 12.0;
            const double fSwKHz = p3 > 0.0 ? p3 : 100.0;
            const double pGateW = (qGateNc * 1e-9) * vDrv * (fSwKHz * 1e3);
            const double cBootNf = (qGateNc * 1e-9) / 0.2 * 1e9 * 10.0; // <=0.2V droop, 10x margin
            r.metrics = {{"gateDrivePowerW", pGateW}, {"minBootstrapCapNf", cBootNf}, {"peakGateCurrentA", vDrv / 6.0}};
            return ok("IR2110/TC4420 half-bridge gate driver sizing");
        }
        if (model == "vfd_drive") {
            const double fCmdHz = std::clamp(p1 > 0.0 ? p1 : 30.0, 1.0, 120.0);
            const double vRated = p2 > 0.0 ? p2 : 230.0;
            const double fRated = p3 > 0.0 ? p3 : 60.0;
            const double vOut = std::min(vRated, vRated * (fCmdHz / fRated));
            r.metrics = {{"vOutRmsV", vOut}, {"vfRatioVPerHz", vOut / fCmdHz}, {"speedPct", fCmdHz / fRated * 100.0}};
            return ok("Scalar V/f variable-frequency motor drive");
        }
        if (model == "bms_liion") {
            const int seriesS = std::max(1, static_cast<int>(std::lround(p1 > 0.0 ? p1 : 4.0)));
            const double soc = std::clamp(p2 > 0.0 ? p2 : 0.8, 0.0, 1.0);
            const double iLoadA = p3 > 0.0 ? p3 : 5.0;
            const double cellOcv = 3.2 + 0.98 * soc;
            const double packV = seriesS * (cellOcv - iLoadA * 0.025);
            r.metrics = {{"packVoltageV", packV}, {"cellOcvV", cellOcv}, {"balanceCurrentMa", 50.0}};
            return ok("Li-ion series pack BMS OCV/sag & passive balancing");
        }
        if (model == "wind_turbine") {
            const double windMs = std::max(0.1, p1 > 0.0 ? p1 : 10.0);
            const double radiusM = p2 > 0.0 ? p2 : 1.5;
            const double cp = std::clamp(p3 > 0.0 ? p3 : 0.42, 0.05, 16.0 / 27.0); // Betz limit 0.5926
            const double area = kPi * radiusM * radiusM;
            const double pAeroW = 0.5 * 1.225 * area * cp * windMs * windMs * windMs;
            r.metrics = {{"sweptAreaM2", area}, {"aeroPowerW", pAeroW}, {"betzFraction", cp / (16.0 / 27.0)}};
            return ok("Wind turbine aerodynamic Betz power curve");
        }
        if (model == "solar_mppt") {
            const double vMpp = p1 > 0.0 ? p1 : 34.0;
            const double iMpp = p2 > 0.0 ? p2 : 8.5;
            const double vBatt = p3 > 0.0 ? p3 : 24.0;
            const double pIn = vMpp * iMpp;
            const double duty = std::clamp(vBatt / vMpp, 0.1, 0.95);
            const double iOut = (pIn * 0.96) / vBatt;
            r.metrics = {{"pMppW", pIn}, {"buckDuty", duty}, {"iChargeA", iOut}, {"trackingEffPct", 96.0}};
            return ok("Solar MPPT P&O buck charge controller");
        }
        if (model == "pfc_ups") {
            const double pRealW = p1 > 0.0 ? p1 : 1000.0;
            const double pfInit = std::clamp(p2 > 0.0 ? p2 : 0.72, 0.2, 0.99);
            const double pfTarget = std::clamp(p3 > 0.0 ? p3 : 0.98, pfInit, 0.999);
            const double qInit = pRealW * std::tan(std::acos(pfInit));
            const double qTgt = pRealW * std::tan(std::acos(pfTarget));
            const double qCompVar = qInit - qTgt;
            const double cBankUf = (qCompVar / (2.0 * kPi * 60.0 * 230.0 * 230.0)) * 1e6;
            r.metrics = {{"qCompVar", qCompVar}, {"capBankUf", cBankUf}, {"pfFinal", pfTarget}};
            return ok("Power factor correction & reactive capacitor bank");
        }
    }

    // --- S12: Interconnects & Connectors ---
    if (domain == "interconnect") {
        // Unified physics for all 13 connector/interconnect classes (contact R, ampacity, Z0, temp rise)
        const double currentA = std::max(0.0, p1 > 0.0 ? p1 : 2.0);
        const double freqMHz = std::max(1e-6, p2 > 0.0 ? p2 : 100.0);
        double rContactMOhm = 10.0, iMaxA = 5.0, z0 = 50.0, bwMHz = 100.0;
        const char* desc = "Generic electrical interconnect";
        if (model == "perfboard") { rContactMOhm = 15.0; iMaxA = 3.0; z0 = 120.0; bwMHz = 20.0; desc = "Perfboard/stripboard copper pad"; }
        else if (model == "banana") { rContactMOhm = 3.0; iMaxA = 15.0; z0 = 100.0; bwMHz = 10.0; desc = "2mm/4mm stackable banana plug"; }
        else if (model == "clips") { rContactMOhm = 25.0; iMaxA = 5.0; z0 = 150.0; bwMHz = 5.0; desc = "Alligator/microhook test clip"; }
        else if (model == "pcb_header") { rContactMOhm = 20.0; iMaxA = 3.0; z0 = 100.0; bwMHz = 50.0; desc = "Dupont/JST/Molex PCB connector"; }
        else if (model == "power_xt") { rContactMOhm = 0.6; iMaxA = 60.0; z0 = 50.0; bwMHz = 1.0; desc = "DC barrel/XT30/XT60 high-current connector"; }
        else if (model == "terminal_block") { rContactMOhm = 2.0; iMaxA = 20.0; z0 = 100.0; bwMHz = 5.0; desc = "Screw/spring terminal block"; }
        else if (model == "usb_diff") { rContactMOhm = 30.0; iMaxA = 3.0; z0 = 90.0; bwMHz = 5000.0; desc = "USB 90-ohm differential pair"; }
        else if (model == "network_rj45") { rContactMOhm = 20.0; iMaxA = 1.5; z0 = 100.0; bwMHz = 500.0; desc = "RJ45 Cat6 100-ohm / LC optical"; }
        else if (model == "audio_jack") { rContactMOhm = 30.0; iMaxA = 1.0; z0 = 75.0; bwMHz = 1.0; desc = "3.5mm/6.35mm/RCA audio connector"; }
        else if (model == "video_tmds") { rContactMOhm = 25.0; iMaxA = 0.5; z0 = 100.0; bwMHz = 6000.0; desc = "HDMI/DisplayPort 100-ohm TMDS"; }
        else if (model == "industrial_db") { rContactMOhm = 10.0; iMaxA = 5.0; z0 = 120.0; bwMHz = 20.0; desc = "DB9/DB25/M8 RS-485 industrial"; }
        else if (model == "rf_ufl_sma") { rContactMOhm = 4.0; iMaxA = 2.0; z0 = 50.0; bwMHz = 6000.0; desc = "U.FL/IPEX/SMA 50-ohm RF launch"; }
        else if (model == "ic_socket") { rContactMOhm = 20.0; iMaxA = 1.0; z0 = 90.0; bwMHz = 100.0; desc = "DIP/ZIF/PGA IC socket"; }
        else { r.error = "Conector desconocido en dominio interconnect"; return r; }
        const double pLossMw = currentA * currentA * rContactMOhm;
        const double dTempC = pLossMw * 0.04;
        const double ilDb = 0.05 + 0.35 * std::sqrt(freqMHz / bwMHz);
        r.metrics = {{"rContactMOhm", rContactMOhm}, {"maxCurrentA", iMaxA}, {"z0Ohm", z0},
                     {"powerLossMw", pLossMw}, {"tempRiseC", dTempC}, {"insertionLossDb", ilDb},
                     {"withinRating", currentA <= iMaxA ? 1.0 : 0.0}};
        return ok(desc);
    }

    // --- S13: Switching, Protection & Isolation ---
    if (domain == "protection") {
        if (model == "pushbutton_switch") {
            const double rPull = p1 > 0.0 ? p1 : 10000.0;
            const double cDebNf = p2 > 0.0 ? p2 : 100.0;
            const double tauMs = rPull * cDebNf * 1e-9 * 1e3;
            r.metrics = {{"debounceTauMs", tauMs}, {"typicalBounceMs", 5.0}, {"debouncedClean", tauMs >= 1.0 ? 1.0 : 0.0}};
            return ok("NO/NC pushbutton RC debounce filter");
        }
        if (model == "selector_encoder") {
            const int pos = std::clamp(static_cast<int>(std::lround(p1)), 0, 15);
            const int gray = pos ^ (pos >> 1);
            r.metrics = {{"binaryPos", static_cast<double>(pos)}, {"grayCode", static_cast<double>(gray)}};
            return ok("DIP switch & quadrature rotary Gray selector");
        }
        if (model == "relay_electromech") {
            const double vCoil = p1 > 0.0 ? p1 : 5.0;
            const double rCoil = p2 > 0.0 ? p2 : 70.0;
            const double lCoilMh = p3 > 0.0 ? p3 : 120.0;
            const double iCoil = vCoil / rCoil;
            const double eFlybackMj = 0.5 * (lCoilMh * 1e-3) * iCoil * iCoil * 1e3;
            r.metrics = {{"coilCurrentMa", iCoil * 1e3}, {"flybackEnergyMj", eFlybackMj},
                         {"actuated", vCoil >= 3.75 ? 1.0 : 0.0}, {"contactBounceMs", 4.0}};
            return ok("Electromechanical / reed / SSR relay coil & flyback");
        }
        if (model == "contactor_ac") {
            const double pMotorKw = p1 > 0.0 ? p1 : 7.5;
            const double vLineV = p2 > 0.0 ? p2 : 400.0;
            const double iAc3 = (pMotorKw * 1000.0) / (std::sqrt(3.0) * vLineV * 0.85 * 0.90);
            r.metrics = {{"iAc3A", iAc3}, {"inrushCoilVa", 75.0}, {"holdCoilVa", 8.5}};
            return ok("AC-3 single/3-phase industrial contactor");
        }
        if (model == "limit_switch") {
            const double travelMm = p1;
            const double tripMm = p2 > 0.0 ? p2 : 2.0;
            const double hystMm = 0.35;
            r.metrics = {{"tripped", travelMm >= tripMm ? 1.0 : 0.0}, {"resetMm", tripMm - hystMm}, {"hysteresisMm", hystMm}};
            return ok("Mechanical/optical/inductive limit switch hysteresis");
        }
        if (model == "ptc_fuse") {
            const double iFault = std::max(0.01, p1 > 0.0 ? p1 : 3.0);
            const double iHold = p2 > 0.0 ? p2 : 0.5;
            const double iTrip = 2.0 * iHold;
            const bool trips = iFault >= iTrip;
            const double tTripS = trips ? (2.5 / std::max(0.1, (iFault / iHold) * (iFault / iHold) - 1.0)) : 1e6;
            r.metrics = {{"iHoldA", iHold}, {"iTripA", iTrip}, {"willTrip", trips ? 1.0 : 0.0}, {"timeToTripS", tTripS}};
            return ok("Polymeric PTC resettable fuse I^2*t trip curve");
        }
        if (model == "circuit_breaker") {
            const double iLoadA = p1 > 0.0 ? p1 : 100.0;
            const double iRatedA = p2 > 0.0 ? p2 : 16.0;
            const double iDiffMa = p3;
            const double mult = iLoadA / iRatedA;
            const bool magTrip = mult >= 5.0; // Type C magnetic 5-10x In
            const bool rcdTrip = iDiffMa >= 30.0;
            r.metrics = {{"multipleIn", mult}, {"magneticInstantTrip", magTrip ? 1.0 : 0.0},
                         {"rcd30mATrip", rcdTrip ? 1.0 : 0.0}};
            return ok("IEC 60898 thermomagnetic breaker & 30 mA RCD");
        }
        if (model == "surge_mov_gdt") {
            const double vSurge = p1 > 0.0 ? p1 : 400.0;
            const double vMovRef = p2 > 0.0 ? p2 : 275.0;
            const double iMovA = 1e-3 * std::pow(std::max(0.01, vSurge / (vMovRef * 1.414)), 25.0);
            r.metrics = {{"movClampCurrentA", std::min(1e4, iMovA)}, {"gdtSparkover", vSurge >= 600.0 ? 1.0 : 0.0}};
            return ok("MOV power-law varistor & GDT gas discharge tube");
        }
        if (model == "optocoupler_iso") {
            const double iLedMa = p1 > 0.0 ? p1 : 10.0;
            const double ctrPct = p2 > 0.0 ? p2 : 120.0;
            const double iCollMa = iLedMa * (ctrPct * 0.01);
            r.metrics = {{"iCollectorMa", iCollMa}, {"ctrPct", ctrPct}, {"isolationVrms", 5000.0}};
            return ok("PC817/4N25/6N137 optocoupler CTR & galvanic barrier");
        }
        if (model == "optotriac_moc") {
            const double vMainsInst = p1;
            const double iFtMa = p2 > 0.0 ? p2 : 15.0;
            const bool inZeroWin = std::fabs(vMainsInst) <= 20.0;
            r.metrics = {{"zeroCrossInhibit", inZeroWin ? 0.0 : 1.0}, {"triggerAllowed", inZeroWin && iFtMa >= 10.0 ? 1.0 : 0.0}};
            return ok("MOC3021/MOC3063 zero-crossing optotriac driver");
        }
        if (model == "safety_estop") {
            const bool ch1Closed = (p1 >= 0.5), ch2Closed = (p2 >= 0.5);
            const double speedMs = p3 > 0.0 ? p3 : 1.2;
            const bool safeRun = ch1Closed && ch2Closed;
            r.metrics = {{"outputEnergized", safeRun ? 1.0 : 0.0}, {"faultDetected", (ch1Closed != ch2Closed) ? 1.0 : 0.0},
                         {"stopDistanceMm", speedMs * 0.035 * 1000.0}};
            return ok("Category-4 dual-channel safety relay & E-stop");
        }
    }

    // --- S14: HMI & Displays ---
    if (domain == "hmi_displays") {
        if (model == "lcd_graphic" || model == "oled_ssd1306") {
            const bool isOled = (model == "oled_ssd1306");
            const int w = isOled ? 128 : 84, h = isOled ? 64 : 48;
            const double activePct = std::clamp(p1 > 0.0 ? p1 : 35.0, 0.0, 100.0);
            const int fbBytes = (w * h) / 8;
            const double iMa = isOled ? (2.0 + 18.0 * (activePct * 0.01)) : 0.45;
            r.metrics = {{"framebufferBytes", static_cast<double>(fbBytes)}, {"currentDrawMa", iMa}, {"pages", static_cast<double>(h / 8)}};
            return ok(isOled ? "SSD1306 128x64 OLED I2C page framebuffer" : "PCD8544/ST7920 graphic LCD framebuffer");
        }
        if (model == "seven_seg_mux") {
            const int digits = std::clamp(static_cast<int>(std::lround(p1 > 0.0 ? p1 : 4.0)), 1, 8);
            const double vSupply = p2 > 0.0 ? p2 : 5.0;
            const double iSegMa = p3 > 0.0 ? p3 : 15.0;
            const double rLim = std::max(0.0, vSupply - 2.0) / (iSegMa * 1e-3);
            r.metrics = {{"dutyCyclePct", 100.0 / digits}, {"rLimitOhm", rLim}, {"avgCurrentPerSegMa", iSegMa / digits}};
            return ok("Multiplexed 7/14-segment LED display sizing");
        }
        if (model == "led_matrix_max7219") {
            const int litLeds = std::clamp(static_cast<int>(std::lround(p1 > 0.0 ? p1 : 24.0)), 0, 64);
            const double iSegMa = p2 > 0.0 ? p2 : 20.0;
            const double avgTotalMa = (static_cast<double>(litLeds) / 8.0) * iSegMa;
            r.metrics = {{"litLeds", static_cast<double>(litLeds)}, {"avgCurrentMa", avgTotalMa}, {"rSetKOhm", 28.0}};
            return ok("MAX7219 8x8 SPI LED matrix scan-limit power");
        }
        if (model == "epaper_touch") {
            const double refreshS = p1 > 0.0 ? p1 : 2.0;
            const double xAdc = std::clamp(p2 > 0.0 ? p2 : 512.0, 0.0, 1023.0);
            r.metrics = {{"staticHoldPowerUw", 0.0}, {"refreshEnergyMj", 25.0 * refreshS}, {"touchCoordNorm", xAdc / 1023.0}};
            return ok("Bistable E-paper display & resistive touch ADC");
        }
        if (model == "matrix_keypad") {
            const int row = std::clamp(static_cast<int>(std::lround(p1)), 0, 3);
            const int col = std::clamp(static_cast<int>(std::lround(p2)), 0, 3);
            r.metrics = {{"keyIndex", static_cast<double>(row * 4 + col)}, {"scanPeriodMs", 16.0}, {"pinsRequired", 8.0}};
            return ok("4x4 row-column scanned matrix keypad");
        }
        if (model == "joystick_encoder") {
            const double vx = std::clamp(p1, -1.0, 1.0), vy = std::clamp(p2, -1.0, 1.0);
            const double mag = std::hypot(vx, vy);
            const double angleDeg = std::atan2(vy, vx) * 180.0 / kPi;
            r.metrics = {{"magnitude", mag < 0.08 ? 0.0 : mag}, {"angleDeg", angleDeg}};
            return ok("2-axis analog joystick deadzone & polar vector");
        }
    }

    // --- S15: RF & Telecommunications ---
    if (domain == "rf_telecom") {
        if (model == "antenna_dipole_yagi") {
            const double fMHz = p1 > 0.0 ? p1 : 433.0;
            const int elements = std::max(1, static_cast<int>(std::lround(p2 > 0.0 ? p2 : 5.0)));
            const double lambdaM = kC0 / (fMHz * 1e6);
            const double dipoleM = 0.475 * lambdaM;
            const double gainDbi = (elements == 1) ? 2.15 : (2.15 + 1.8 * std::log2(static_cast<double>(elements)));
            r.metrics = {{"wavelengthM", lambdaM}, {"halfWaveDipoleM", dipoleM}, {"radResOhm", 73.1}, {"gainDbi", gainDbi}};
            return ok("Half-wave dipole & Yagi-Uda antenna geometry");
        }
        if (model == "phased_array_mimo") {
            const int nElem = std::max(2, static_cast<int>(std::lround(p1 > 0.0 ? p1 : 8.0)));
            const double steerDeg = std::clamp(p2, -60.0, 60.0);
            const double snrDb = p3 > 0.0 ? p3 : 20.0;
            const double hpbwDeg = 50.8 / (0.5 * nElem * std::cos(steerDeg * kPi / 180.0));
            const double arrayGainDb = 10.0 * std::log10(static_cast<double>(nElem));
            const double mimoCapBpsHz = std::min(4, nElem) * std::log2(1.0 + std::pow(10.0, snrDb / 10.0));
            r.metrics = {{"hpbwDeg", hpbwDeg}, {"arrayGainDb", arrayGainDb}, {"mimoCapacityBpsHz", mimoCapBpsHz}};
            return ok("ULA phased array steering & MIMO Shannon capacity");
        }
        if (model == "waveguide_rect_circ") {
            const double aMm = p1 > 0.0 ? p1 : 22.86; // WR-90 X-band
            const double fGHz = p2 > 0.0 ? p2 : 10.0;
            const double fcGHz = (kC0 / (2.0 * aMm * 1e-3)) * 1e-9;
            const bool prop = fGHz > fcGHz;
            const double ratio = fcGHz / fGHz;
            const double rad = std::sqrt(std::max(1e-12, 1.0 - ratio * ratio));
            const double zTe = prop ? (376.73 / rad) : 0.0;
            const double lambdaGmm = prop ? ((kC0 / (fGHz * 1e9)) / rad * 1e3) : 0.0;
            r.metrics = {{"fcTe10GHz", fcGHz}, {"propagating", prop ? 1.0 : 0.0}, {"zTeOhm", zTe}, {"guideWavelengthMm", lambdaGmm}};
            return ok("Rectangular WR-xx waveguide TE10 mode solver");
        }
        if (model == "rf_filter_lc_saw") {
            const double f0MHz = p1 > 0.0 ? p1 : 433.92;
            const double bwMHz = p2 > 0.0 ? p2 : 1.5;
            const int order = std::clamp(static_cast<int>(std::lround(p3 > 0.0 ? p3 : 4.0)), 2, 9);
            const double qLoaded = f0MHz / bwMHz;
            const double rejAt2BwDb = 20.0 * order * std::log10(2.0);
            r.metrics = {{"qLoaded", qLoaded}, {"insertionLossDb", 1.8}, {"stopband2BwDb", rejAt2BwDb}};
            return ok("RF LC/SAW bandpass selectivity & insertion loss");
        }
        if (model == "rf_lna_pa") {
            // Friis 2-stage cascade noise figure + PA PAE
            const double nf1Db = std::clamp(p1 > 0.0 ? p1 : 1.2, 0.0, 60.0);
            const double g1Db = std::clamp(p2 > 0.0 ? p2 : 18.0, -40.0, 80.0);
            const double nf2Db = std::clamp(p3 > 0.0 ? p3 : 6.0, 0.0, 60.0);
            const double f1 = std::pow(10.0, nf1Db / 10.0);
            const double g1 = std::pow(10.0, g1Db / 10.0);
            const double f2 = std::pow(10.0, nf2Db / 10.0);
            const double nfTotDb = 10.0 * std::log10(f1 + (f2 - 1.0) / g1);
            r.metrics = {{"cascadedNfDb", nfTotDb}, {"paeTypicalPct", 48.0}, {"p1dBDbm", 22.0}};
            return ok("Friis cascaded LNA noise figure & PA efficiency");
        }
        if (model == "rf_mixer") {
            const double fRfMHz = p1 > 0.0 ? p1 : 915.0;
            const double fLoMHz = p2 > 0.0 ? p2 : 904.3;
            const double iip3Dbm = p3 > 0.0 ? p3 : 15.0;
            const double fIf = std::fabs(fRfMHz - fLoMHz);
            const double fImg = (fLoMHz > fRfMHz) ? (fLoMHz + fIf) : (fLoMHz - fIf);
            r.metrics = {{"fIfMHz", fIf}, {"fImageMHz", fImg}, {"conversionLossDb", 6.5}, {"iip3Dbm", iip3Dbm}};
            return ok("Double-balanced RF mixer IF/image & IIP3");
        }
        if (model == "rf_oscillator_vco") {
            const double f0MHz = std::clamp(p1 > 0.0 ? p1 : 100.0, 0.01, 1e6);
            const double qTank = std::clamp(p2 > 0.0 ? p2 : 80.0, 1.0, 1e6);
            const double offsetKHz = std::clamp(p3 > 0.0 ? p3 : 100.0, 1e-3, 1e6);
            // Leeson simplified phase noise at offset df (thermal floor -174 dBm, P_sig=0 dBm, F=3 dB)
            const double dfHz = offsetKHz * 1e3;
            const double f0Hz = f0MHz * 1e6;
            const double lDbchz = 10.0 * std::log10(2.0 * 2.0 * 4e-21 / 1e-3 * (1.0 + std::pow(f0Hz / (2.0 * qTank * dfHz), 2.0)));
            r.metrics = {{"leesonPhaseNoiseDbcHz", lDbchz}, {"kvcoMHzPerV", 12.0}};
            return ok("LC/crystal VCO Leeson phase noise model");
        }
        if (model == "rf_balun_diplexer") {
            const double zUnbal = p1 > 0.0 ? p1 : 50.0;
            const double ratio = p2 > 0.0 ? p2 : 4.0;
            r.metrics = {{"zBalancedOhm", zUnbal * ratio}, {"turnsRatio", std::sqrt(ratio)}, {"isolationDb", 28.0}};
            return ok("RF balun impedance transformer & diplexer");
        }
        if (model == "rf_attenuator_coupler") {
            // Exact matched 50-ohm Pi attenuator resistor synthesis
            const double attenDb = std::clamp(p1 > 0.0 ? p1 : 10.0, 1.0, 40.0);
            const double z0 = p2 > 0.0 ? p2 : 50.0;
            const double k = std::pow(10.0, attenDb / 20.0);
            const double rShunt = z0 * (k + 1.0) / (k - 1.0);
            const double rSeries = z0 * (k * k - 1.0) / (2.0 * k);
            r.metrics = {{"piRShuntOhm", rShunt}, {"piRSeriesOhm", rSeries}, {"couplerDirectivityDb", 22.0}};
            return ok("Matched 50-ohm Pi attenuator & directional coupler");
        }
        if (model == "rf_circulator_isolator") {
            const double pFwdDbm = p1 != 0.0 ? p1 : 20.0;
            r.metrics = {{"port2FwdDbm", pFwdDbm - 0.5}, {"port3IsolationDbm", pFwdDbm - 22.0}, {"s21Db", -0.5}, {"s12Db", -22.0}};
            return ok("Non-reciprocal 3-port ferrite circulator/isolator");
        }
        if (model == "sdr_iq_chain") {
            const double fsMSps = p1 > 0.0 ? p1 : 2.4;
            const int decim = std::max(1, static_cast<int>(std::lround(p2 > 0.0 ? p2 : 16.0)));
            const int adcBits = std::clamp(static_cast<int>(std::lround(p3 > 0.0 ? p3 : 8.0)), 8, 16);
            const double procGainDb = 10.0 * std::log10(static_cast<double>(decim));
            r.metrics = {{"iqNyquistBwMHz", fsMSps}, {"decimatedBwKHz", fsMSps * 1e3 / decim},
                         {"processingGainDb", procGainDb}, {"effDynamicRangeDb", 6.02 * adcBits + 1.76 + procGainDb}};
            return ok("RTL-SDR/HackRF complex IQ decimation & dynamic range");
        }
        if (model == "wireless_link_budget" || model == "rf_module_lora_nrf") {
            const bool isLora = (model == "rf_module_lora_nrf");
            const double fMHz = p1 > 0.0 ? p1 : (isLora ? 915.0 : 2450.0);
            const double distKm = std::max(0.001, p2 > 0.0 ? p2 : (isLora ? 5.0 : 0.1));
            const double txDbm = p3 != 0.0 ? p3 : (isLora ? 14.0 : 10.0);
            const double fsplDb = 32.44 + 20.0 * std::log10(fMHz) + 20.0 * std::log10(distKm);
            const double rxDbm = txDbm + 2.0 + 2.0 - fsplDb;
            const double sensDbm = isLora ? -130.0 : -85.0;
            r.metrics = {{"fsplDb", fsplDb}, {"rxPowerDbm", rxDbm}, {"fadeMarginDb", rxDbm - sensDbm},
                         {"linkClosed", rxDbm > sensDbm ? 1.0 : 0.0}};
            return ok(isLora ? "SX1276 LoRa / NRF24L01 wireless link budget" : "Friis Wi-Fi/BLE/Zigbee wireless link budget");
        }
        if (model == "fiber_optic_link") {
            const double distKm = p1 > 0.0 ? p1 : 25.0;
            const double txDbm = p2 != 0.0 ? p2 : 0.0;
            const double lossDb = distKm * 0.22 + 1.5; // 0.22 dB/km @ 1550nm + connectors
            const double rxDbm = txDbm - lossDb;
            r.metrics = {{"linkLossDb", lossDb}, {"rxPowerDbm", rxDbm}, {"marginDb", rxDbm - (-26.0)}};
            return ok("1550 nm single-mode optical fiber power budget");
        }
    }

    // --- S16: Electromagnetics ---
    if (domain == "electromagnetics") {
        if (model == "point_charges_coulomb") {
            if (p3 <= 0.0) {
                r.error = "La distancia entre cargas debe ser positiva (m)";
                return r;
            }
            constexpr double ke = 1.0 / (4.0 * kPi * kEps0);
            // Positions -d/2 and +d/2; +x points from source 1 to source 2. V(infinity)=0.
            // Scale powers of two separately so d*d and q1*q2 do not overflow or
            // underflow before cancellation. Charge inputs are in microcoulombs.
            const auto scaledSum = [](double a, double b, int& exponent) {
                constexpr double halfMax = (std::numeric_limits<double>::max)() / 2.0;
                if (std::fabs(a) > halfMax || std::fabs(b) > halfMax) {
                    const double m = std::frexp(a / 2.0 + b / 2.0, &exponent);
                    ++exponent;
                    return m;
                }
                return std::frexp(a + b, &exponent);
            };
            int e1, e2, ed, eDiff, eSum;
            const double m1 = std::frexp(p1, &e1);
            const double m2 = std::frexp(p2, &e2);
            const double md = std::frexp(p3, &ed);
            const double diff = scaledSum(p1, -p2, eDiff);
            const double sum = scaledSum(p1, p2, eSum);
            const double forceN = std::scalbn(1e-12 * ke * std::fabs(m1 * m2) / (md * md), e1 + e2 - 2 * ed);
            const double exVm = std::scalbn(4e-6 * ke * diff / (md * md), eDiff - 2 * ed);
            const double potentialV = std::scalbn(2e-6 * ke * sum / md, eSum - ed);
            if (!std::isfinite(forceN) || !std::isfinite(exVm) || !std::isfinite(potentialV)) {
                r.error = "Cargas o distancia fuera de rango numerico";
                return r;
            }
            r.metrics = {{"coulombForceN", forceN}, {"midpointEFieldVm", std::fabs(exVm)},
                         {"midpointExVm", exVm}, {"midpointPotentialV", potentialV}};
            return ok("Coulomb: q1,q2 (uC) at -d/2,+d/2 (m); +x from 1 to 2; V(infinity)=0");
        }
        if (model == "toroid_inductance") {
            const double turns = p1 > 0.0 ? p1 : 50.0;
            const double muR = p2 > 0.0 ? p2 : 800.0;
            const double rMeanMm = p3 > 0.0 ? p3 : 12.0;
            const double areaM2 = 50e-6; // 50 mm^2 core cross section
            const double lUh = (kMu0 * muR * turns * turns * areaM2) / (2.0 * kPi * rMeanMm * 1e-3) * 1e6;
            const double bAt1AT = (kMu0 * muR * turns * 1.0) / (2.0 * kPi * rMeanMm * 1e-3);
            r.metrics = {{"inductanceUh", lUh}, {"bFieldAt1ATesla", bAt1AT}};
            return ok("Toroidal inductor Ampere flux & inductance");
        }
        if (model == "permanent_magnet") {
            const double brT = p1 > 0.0 ? p1 : 1.25; // N35 NdFeB
            const double radiusMm = p2 > 0.0 ? p2 : 10.0;
            const double zMm = std::max(0.1, p3 > 0.0 ? p3 : 5.0);
            const double R = radiusMm * 1e-3, L = 0.010, z = zMm * 1e-3;
            const double bAxial = 0.5 * brT * ((z + L) / std::hypot(R, z + L) - z / std::hypot(R, z));
            const double pullForceN = (brT * brT * kPi * R * R) / (2.0 * kMu0);
            r.metrics = {{"bAxialTesla", bAxial}, {"surfacePullForceN", pullForceN}};
            return ok("Cylindrical NdFeB permanent magnet axial field & pull");
        }
        if (model == "magnetic_hysteresis") {
            const double hAm = p1 != 0.0 ? p1 : 200.0;
            const double bSatT = p2 > 0.0 ? p2 : 0.45;
            const double hC = p3 > 0.0 ? p3 : 25.0;
            const double bUpper = bSatT * std::tanh((hAm + hC) / 80.0);
            const double bLower = bSatT * std::tanh((hAm - hC) / 80.0);
            r.metrics = {{"bUpperT", bUpper}, {"bLowerT", bLower}, {"remanenceBrT", bSatT * std::tanh(hC / 80.0)},
                         {"coercivityAm", hC}};
            return ok("Ferromagnetic B-H hysteresis loop & saturation");
        }
        if (model == "antenna_radiation_pattern") {
            const double thetaDeg = std::clamp(p1 > 0.0 ? p1 : 60.0, 1.0, 179.0);
            const double fMHz = p2 > 0.0 ? p2 : 1000.0;
            const double th = thetaDeg * kPi / 180.0;
            const double normE = std::fabs(std::cos(0.5 * kPi * std::cos(th)) / std::sin(th));
            const double lambda = kC0 / (fMHz * 1e6);
            const double aeM2 = (1.64 * lambda * lambda) / (4.0 * kPi);
            r.metrics = {{"normPatternE", normE}, {"directivityLin", 1.64}, {"effectiveApertureM2", aeM2}};
            return ok("Half-wave dipole E-plane radiation pattern & aperture");
        }
        if (model == "em_shielding") {
            const double fMHz = p1 > 0.0 ? p1 : 100.0;
            const double thickMm = p2 > 0.0 ? p2 : 1.0;
            const double sigmaSm = p3 > 0.0 ? p3 : 3.5e7; // Aluminum
            const double fHz = fMHz * 1e6;
            const double skinM = 1.0 / std::sqrt(kPi * fHz * kMu0 * sigmaSm);
            const double aDb = 8.686 * (thickMm * 1e-3) / skinM;
            const double rDb = 168.0 - 10.0 * std::log10((fHz * 1.0) / (sigmaSm / 5.8e7));
            r.metrics = {{"skinDepthUm", skinM * 1e6}, {"absorptionDb", aDb}, {"reflectionDb", rDb}, {"totalSeDb", aDb + rDb}};
            return ok("Schelkunoff EMC shielding effectiveness & skin depth");
        }
    }

    // --- S17: Control, Industrial Automation & Robotics ---
    if (domain == "control_robotics") {
        if (model == "position_servo_xy") {
            const double wn = p1 > 0.0 ? p1 : 15.0;
            const double zeta = std::clamp(p2 > 0.0 ? p2 : 0.7, 0.05, 2.0);
            const double mpPct = (zeta < 1.0) ? (100.0 * std::exp(-kPi * zeta / std::sqrt(1.0 - zeta * zeta))) : 0.0;
            const double ts2PctS = 4.0 / (zeta * wn);
            r.metrics = {{"overshootPct", mpPct}, {"settlingTime2PctS", ts2PctS}, {"dampedFreqRadS", zeta < 1.0 ? wn * std::sqrt(1.0 - zeta * zeta) : 0.0}};
            return ok("2nd-order DC servo/XY gantry closed-loop dynamics");
        }
        if (model == "ball_beam_maglev") {
            const double gapMm = std::max(1.0, p1 > 0.0 ? p1 : 10.0);
            const double poleRadS = std::sqrt(2.0 * 9.80665 / (gapMm * 1e-3));
            r.metrics = {{"unstableOpenLoopPoleRadS", poleRadS}, {"minPdZeroRadS", 0.5 * poleRadS}, {"requiresFeedback", 1.0}};
            return ok("Maglev / ball-and-beam unstable plant linearization");
        }
        if (model == "thermal_oven_pid") {
            // FOPDT Ziegler-Nichols tuning: G(s) = K * exp(-L*s) / (tau*s + 1)
            const double K = p1 > 0.0 ? p1 : 2.5, tau = p2 > 0.0 ? p2 : 120.0, L = p3 > 0.0 ? p3 : 10.0;
            const double kp = 1.2 * tau / (K * L), ti = 2.0 * L, td = 0.5 * L;
            r.metrics = {{"znKp", kp}, {"znTiS", ti}, {"znTdS", td}};
            return ok("FOPDT thermal chamber Ziegler-Nichols PID tuning");
        }
        if (model == "conveyor_sorter") {
            const double speedMs = p1 > 0.0 ? p1 : 0.8;
            const double distM = p2 > 0.0 ? p2 : 1.6;
            const double massKg = p3 > 0.0 ? p3 : 12.0;
            r.metrics = {{"triggerDelayS", distM / speedMs}, {"frictionPowerW", 0.35 * massKg * 9.80665 * speedMs}};
            return ok("Conveyor belt photoeye sorting delay & drive power");
        }
        if (model == "plc_scan_cycle") {
            const int rungs = std::max(1, static_cast<int>(std::lround(p1 > 0.0 ? p1 : 400.0)));
            const double scanMs = 0.4 + rungs * 0.002 + 0.35; // input latch + logic + output update
            r.metrics = {{"scanCycleMs", scanMs}, {"maxFreqHz", 500.0 / scanMs}, {"watchdogMarginMs", 100.0 - scanMs}};
            return ok("IEC 61131-3 PLC deterministic scan cycle model");
        }
        if (model == "hmi_operator_panel" || model == "scada_telemetry") {
            const int tags = std::max(1, static_cast<int>(std::lround(p1 > 0.0 ? p1 : 250.0)));
            const double pollHz = p2 > 0.0 ? p2 : 5.0;
            const double kbps = tags * 16.0 * pollHz / 1000.0;
            r.metrics = {{"tags", static_cast<double>(tags)}, {"bandwidthKbps", kbps}, {"historianMBPerDay", kbps * 10.8}};
            return ok(model == "hmi_operator_panel" ? "Industrial HMI tag polling & trend buffer" : "SCADA Modbus/OPC-UA telemetry & historian");
        }
        if (model == "pneumatic_cylinder") {
            const double pressureBar = p1 > 0.0 ? p1 : 6.0;
            const double boreMm = p2 > 0.0 ? p2 : 40.0;
            const double strokeMm = p3 > 0.0 ? p3 : 150.0;
            const double areaM2 = kPi * std::pow(boreMm * 0.5e-3, 2.0);
            const double forceN = (pressureBar * 1e5) * areaM2;
            const double airNormL = (areaM2 * strokeMm * 1e-3 * 1000.0) * (pressureBar + 1.013);
            r.metrics = {{"extendForceN", forceN}, {"airConsumptionNormL", airNormL}};
            return ok("Pneumatic cylinder force & free-air consumption");
        }
        if (model == "hydraulic_press") {
            const double pBar = p1 > 0.0 ? p1 : 150.0;
            const double boreMm = p2 > 0.0 ? p2 : 80.0;
            const double flowLpm = p3 > 0.0 ? p3 : 12.0;
            const double areaM2 = kPi * std::pow(boreMm * 0.5e-3, 2.0);
            const double forceKn = (pBar * 1e5 * areaM2) * 1e-3;
            const double velMs = (flowLpm / 60000.0) / areaM2;
            const double powerKw = (pBar * flowLpm) / 600.0;
            r.metrics = {{"forceKn", forceKn}, {"velocityMs", velMs}, {"hydraulicPowerKw", powerKw}};
            return ok("Pascal hydraulic actuator force, speed & power");
        }
        if (model == "mobile_robot_agv") {
            const double vL = p1 != 0.0 ? p1 : 0.6, vR = p2 != 0.0 ? p2 : 0.4;
            const double wheelBaseM = p3 > 0.0 ? p3 : 0.30;
            const double vLin = 0.5 * (vR + vL);
            const double omega = (vR - vL) / wheelBaseM;
            r.metrics = {{"vLinearMs", vLin}, {"omegaRadS", omega}, {"turnRadiusM", std::fabs(omega) > 1e-6 ? vLin / omega : 1e6}};
            return ok("Differential-drive AGV unicycle odometry");
        }
        if (model == "machine_vision") {
            const double focalMm = p1 > 0.0 ? p1 : 12.0;
            const double workDistMm = p2 > 0.0 ? p2 : 300.0;
            const double sensorWidthMm = 6.4;
            const double fovMm = sensorWidthMm * (workDistMm / focalMm);
            r.metrics = {{"fovWidthMm", fovMm}, {"mmPerPixel1280", fovMm / 1280.0}};
            return ok("Pinhole industrial machine-vision FOV & resolution");
        }
    }

    // --- S19: PCB Fabrication, Assembly & Test ---
    if (domain == "pcb_mfg") {
        if (model == "pcb_via_si") {
            const double drillMm = p1 > 0.0 ? p1 : 0.3;
            const double boardThickMm = p2 > 0.0 ? p2 : 1.6;
            const double h = boardThickMm * 1e-3, d = drillMm * 1e-3;
            // Goldfarb/Pucel via inductance & parallel-plate pad capacitance
            const double lNh = std::max(0.05, 0.2 * boardThickMm * (std::log(4.0 * h / d) + 1.0));
            const double cPf = 1.41 * 4.4 * boardThickMm * (drillMm + 0.3) / std::max(0.1, 0.5);
            const double rThKW = boardThickMm / (385.0 * kPi * (drillMm + 0.025) * 0.025 * 1e-3);
            r.metrics = {{"viaInductanceNh", lNh}, {"viaCapPf", cPf}, {"viaThermalResKPerW", rThKW}};
            return ok("IPC-2152 PCB via inductance, capacitance & thermal R");
        }
        if (model == "pcb_solder_mask") {
            const double apWmm = p1 > 0.0 ? p1 : 0.30, apLmm = p2 > 0.0 ? p2 : 0.60, thickMm = p3 > 0.0 ? p3 : 0.12;
            const double areaRatio = (apWmm * apLmm) / (2.0 * (apWmm + apLmm) * thickMm);
            r.metrics = {{"ipc7525AreaRatio", areaRatio}, {"pasteVolumeNl", apWmm * apLmm * thickMm * 1000.0},
                         {"transferPass", areaRatio >= 0.66 ? 1.0 : 0.0}};
            return ok("IPC-7525 solder paste stencil area ratio & mask dam");
        }
        if (model == "pcb_cnc_fab") {
            const double rpm = p1 > 0.0 ? p1 : 18000.0, feedMmMin = p2 > 0.0 ? p2 : 300.0;
            const double chiploadMm = feedMmMin / (rpm * 2.0);
            r.metrics = {{"chiploadMm", chiploadMm}, {"minTraceWidthMm", 0.20}};
            return ok("CNC PCB isolation milling chipload & drill model");
        }
        if (model == "pcb_smt_assembly") {
            const int parts = std::max(1, static_cast<int>(std::lround(p1 > 0.0 ? p1 : 120.0)));
            const double cph = p2 > 0.0 ? p2 : 12000.0;
            r.metrics = {{"placementCycleS", parts * 3600.0 / cph}, {"partsCount", static_cast<double>(parts)}};
            return ok("SMT pick-and-place CPH cycle time model");
        }
        if (model == "pcb_reflow_profile") {
            const double tPeakC = p1 > 0.0 ? p1 : 245.0;
            const double talS = p2 > 0.0 ? p2 : 70.0;
            const double rampCPerS = p3 > 0.0 ? p3 : 1.8;
            const bool jedecOk = (tPeakC >= 235.0 && tPeakC <= 255.0 && talS >= 45.0 && talS <= 90.0 && rampCPerS <= 3.0);
            r.metrics = {{"tPeakC", tPeakC}, {"timeAboveLiquidusS", talS}, {"jedecSac305Pass", jedecOk ? 1.0 : 0.0}};
            return ok("IPC/JEDEC J-STD-020 SAC305 reflow thermal profile");
        }
        if (model == "pcb_aoi_xray") {
            const double voidPct = std::clamp(p1 > 0.0 ? p1 : 12.0, 0.0, 100.0);
            r.metrics = {{"bgaVoidPct", voidPct}, {"ipcA610Pass", voidPct < 25.0 ? 1.0 : 0.0}, {"aoiResUmPx", 15.0}};
            return ok("AOI optical & X-ray BGA void IPC-A-610 inspection");
        }
        if (model == "pcb_ict_flying_probe") {
            const int nets = std::max(1, static_cast<int>(std::lround(p1 > 0.0 ? p1 : 80.0)));
            const int accessible = std::clamp(static_cast<int>(std::lround(p2 > 0.0 ? p2 : 74.0)), 0, nets);
            r.metrics = {{"testCoveragePct", 100.0 * accessible / nets}, {"flyingProbeTimeS", accessible * 0.18}};
            return ok("Flying-probe / bed-of-nails ICT net coverage");
        }
    }

    // --- S21: VLSI Blocks, Scaling, Metrology, ATE & Packaging ---
    if (domain == "vlsi") {
        if (model == "vlsi_sram_rom_alu") {
            const double vdd = p1 > 0.0 ? p1 : 1.0;
            const double cLoadFf = p2 > 0.0 ? p2 : 12.0;
            const double fGHz = p3 > 0.0 ? p3 : 1.5;
            const double pDynUw = 0.25 * (cLoadFf * 1e-15) * vdd * vdd * (fGHz * 1e9) * 1e6;
            const double snmMv = 0.24 * vdd * 1000.0;
            r.metrics = {{"sramSnmMv", snmMv}, {"dynamicPowerUw", pDynUw}, {"cellAreaF2", 140.0}};
            return ok("6T SRAM SNM & CMOS block dynamic power");
        }
        if (model == "vlsi_pdk_scaling") {
            const double nodeNm = std::clamp(p1 > 0.0 ? p1 : 28.0, 3.0, 180.0);
            const double vdd = std::clamp(0.65 + 0.006 * nodeNm, 0.70, 1.80);
            const double toxNm = std::max(0.8, nodeNm * 0.035);
            const double fo4Ps = 0.35 * nodeNm;
            r.metrics = {{"nodeNm", nodeNm}, {"nominalVddV", vdd}, {"toxNm", toxNm}, {"fo4DelayPs", fo4Ps}};
            return ok("Planar/FinFET PDK node scaling estimator");
        }
        if (model == "vlsi_metrology") {
            const double lambdaNm = p1 > 0.0 ? p1 : 450.0, na = std::clamp(p2 > 0.0 ? p2 : 0.9, 0.1, 1.4);
            r.metrics = {{"opticalRayleighNm", 0.61 * lambdaNm / na}, {"semResNm", 1.2}, {"profilometerStepResNm", 0.5}};
            return ok("Optical / SEM / profilometer wafer metrology limits");
        }
        if (model == "vlsi_ate_wafer_test") {
            const double waferMm = p1 > 0.0 ? p1 : 300.0;
            const double dieAreaCm2 = p2 > 0.0 ? p2 : 0.50;
            const double defectCm2 = p3 > 0.0 ? p3 : 0.25;
            const double rCm = (waferMm * 0.1) * 0.5;
            const double dpw = (kPi * rCm * rCm) / dieAreaCm2 - (kPi * 2.0 * rCm) / std::sqrt(2.0 * dieAreaCm2);
            const double dpwNonNeg = std::max(0.0, std::floor(dpw));
            const double yieldPct = 100.0 * std::exp(-defectCm2 * dieAreaCm2); // Poisson yield
            r.metrics = {{"diesPerWafer", dpwNonNeg}, {"poissonYieldPct", yieldPct},
                         {"goodDies", std::floor(dpwNonNeg * yieldPct * 0.01)}};
            return ok("Wafer DPW & Poisson defect yield ATE model");
        }
        if (model == "vlsi_packaging") {
            const double bondLenMm = p1 > 0.0 ? p1 : 2.5;
            r.metrics = {{"wirebondInductanceNh", bondLenMm * 0.95}, {"flipChipBumpNh", 0.08}, {"thetaJaKPerW", 32.0}};
            return ok("Wire-bond vs flip-chip bump parasitic inductance");
        }
    }

    // --- S22: Biomedical Educational Models (explicitly educationalOnly = true, NOT clinical) ---
    if (domain == "biomedical_edu") {
        if (model == "emg_envelope") {
            const double mvcPct = std::clamp(p1 > 0.0 ? p1 : 45.0, 0.0, 100.0);
            const double rmsUv = 15.0 + 8.5 * mvcPct;
            r.metrics = {{"emgRmsUv", rmsUv}, {"bandLowHz", 20.0}, {"bandHighHz", 450.0}, {"mvcPct", mvcPct}};
            return ok("Educational surface EMG bandpass/RMS envelope", true);
        }
        if (model == "eeg_bands") {
            const double alphaUv = p1 > 0.0 ? p1 : 35.0;
            const double betaUv = p2 > 0.0 ? p2 : 12.0;
            r.metrics = {{"alphaPowerUv2", alphaUv * alphaUv}, {"betaPowerUv2", betaUv * betaUv},
                         {"alphaBetaRatio", (alphaUv * alphaUv) / std::max(1.0, betaUv * betaUv)}};
            return ok("Educational EEG alpha/beta spectral ratio", true);
        }
        if (model == "nibp_oscillometric") {
            const double mapMmHg = p1 > 0.0 ? p1 : 93.0;
            const double sys = mapMmHg * 1.29, dia = mapMmHg * 0.86;
            r.metrics = {{"mapMmHg", mapMmHg}, {"estSystolicMmHg", sys}, {"estDiastolicMmHg", dia}};
            return ok("Educational oscillometric NIBP MAP estimator", true);
        }
        if (model == "respiration_flow") {
            const double tidalMl = p1 > 0.0 ? p1 : 500.0;
            const double rrBpm = p2 > 0.0 ? p2 : 14.0;
            r.metrics = {{"tidalVolumeMl", tidalMl}, {"respRateBpm", rrBpm}, {"minuteVentLMin", tidalMl * rrBpm / 1000.0}};
            return ok("Educational spirometry / impedance respiration model", true);
        }
        if (model == "body_temp_probe") {
            const double rNtcOhm = std::clamp(p1 > 0.0 ? p1 : 6020.0, 100.0, 500000.0); // 10k @ 25C, B=3950 -> ~37C at ~6020 Ohm
            const double tK = 1.0 / ((1.0 / 298.15) + (1.0 / 3950.0) * std::log(rNtcOhm / 10000.0));
            r.metrics = {{"tempC", tK - 273.15}, {"rNtcOhm", rNtcOhm}};
            return ok("Educational clinical NTC Steinhart-Hart probe", true);
        }
        if (model == "patient_sim_monitor") {
            const double hrBpm = p1 > 0.0 ? p1 : 72.0;
            const double spo2Pct = p2 > 0.0 ? p2 : 98.0;
            const bool alarm = (hrBpm < 50.0 || hrBpm > 120.0 || spo2Pct < 92.0);
            r.metrics = {{"hrBpm", hrBpm}, {"spo2Pct", spo2Pct}, {"alarmTriggered", alarm ? 1.0 : 0.0}};
            return ok("Educational synthetic multi-parameter vital signs simulator", true);
        }
        if (model == "iec60601_isolation") {
            const double vMainsV = p1 > 0.0 ? p1 : 240.0;
            const double cIsoPf = p2 > 0.0 ? p2 : 20.0;
            const double iLeakUa = vMainsV * (2.0 * kPi * 60.0 * cIsoPf * 1e-12) * 1e6;
            r.metrics = {{"patientLeakageUa", iLeakUa}, {"cfLimit10uAPass", iLeakUa <= 10.0 ? 1.0 : 0.0},
                         {"reinforcedCreepageMm", 8.0}};
            return ok("Educational IEC 60601-1 Type-CF barrier leakage check", true);
        }
    }

    // --- S23: Physics Applied Waves ---
    if (domain == "physics_waves" && model == "standing_waves") {
        const double lenM = p1 > 0.0 ? p1 : 0.65;
        const double tensionN = p2 > 0.0 ? p2 : 70.0;
        const double muKgM = p3 > 0.0 ? p3 : 0.0008;
        const double vWave = std::sqrt(tensionN / muKgM);
        const double f1String = vWave / (2.0 * lenM);
        const double f1ClosedTube = 343.0 / (4.0 * lenM);
        r.metrics = {{"waveSpeedMs", vWave}, {"stringF1Hz", f1String}, {"stringF3Hz", 3.0 * f1String},
                     {"closedTubeF1Hz", f1ClosedTube}};
        return ok("Standing waves on tensioned string & acoustic tube");
    }

    // --- S26: Advanced Physical Faults ---
    if (domain == "faults_advanced") {
        if (model == "damaged_transformer") {
            const double shortedFrac = std::clamp(p1 > 0.0 ? p1 : 0.15, 0.01, 0.8);
            const double vPri = p2 > 0.0 ? p2 : 120.0;
            const double iShortedLoopA = (vPri * shortedFrac) / std::max(0.2, 2.0 * shortedFrac);
            const double pFaultW = iShortedLoopA * iShortedLoopA * (2.0 * shortedFrac);
            r.metrics = {{"shortedFraction", shortedFrac}, {"circulatingCurrentA", iShortedLoopA},
                         {"faultHeatingW", pFaultW}, {"thermalRunaway", pFaultW > 50.0 ? 1.0 : 0.0}};
            return ok("Shorted-turn transformer saturation & thermal fault");
        }
        if (model == "esd_hbm_damage") {
            // JEDEC JS-001 Human Body Model: C_hbm = 100 pF, R_hbm = 1.5 kOhm
            const double vEsdV = p1 > 0.0 ? p1 : 2000.0;
            const double ratingV = p2 > 0.0 ? p2 : 1500.0;
            const double iPeakA = vEsdV / 1500.0;
            const double eJ = 0.5 * 100e-12 * vEsdV * vEsdV;
            r.metrics = {{"hbmPeakCurrentA", iPeakA}, {"dischargeEnergyUj", eJ * 1e6},
                         {"junctionDamaged", vEsdV > ratingV ? 1.0 : 0.0}};
            return ok("JEDEC HBM 100 pF / 1.5 kOhm ESD damage model");
        }
    }

    // --- S18: Advanced Materials (Chemicals, Adhesives, Optics, Liquid/Solid Electrolytes) ---
    if (domain == "materials_advanced") {
        if (model == "pcb_chemistry") {
            // p1 = board/solvent temp C (default 25), p2 = wash cycles (default 2), p3 = cleaner type (0=IPA 99%, 1=saponifier)
            const double tC = std::clamp(p1 > 0.0 ? p1 : 25.0, 5.0, 260.0);
            const double washes = std::clamp(p2 > 0.0 ? p2 : 2.0, 0.0, 10.0);
            const bool isSaponifier = (p3 >= 0.5);
            // IPA Antoine equation (log10(P_mmHg) = A - B/(C + T))
            const double pVapMmHg = std::pow(10.0, 8.11778 - 1580.92 / (219.61 + std::min(tC, 82.0)));
            // Rosin RMA flux activates around 150..180 C
            const bool fluxActive = (tC >= 150.0);
            // Ionic contamination decay from 8.0 ug NaCl eq/cm2 vs IPC-J-STD-001 limit (1.56 ug/cm2)
            const double effFactor = isSaponifier ? 0.30 : 0.42;
            const double residueUgCm2 = 8.0 * std::pow(effFactor, washes);
            r.metrics = {
                {"tempC", tC},
                {"ipaVaporPressureMmHg", pVapMmHg},
                {"rosinFluxActivated", fluxActive ? 1.0 : 0.0},
                {"ionicResidueUgNaClCm2", residueUgCm2},
                {"ipcCleanLimitPass", residueUgCm2 <= 1.56 ? 1.0 : 0.0}
            };
            return ok("PCB flux activation, IPA vapor pressure and IPC-J-STD-001 cleaner residue model");
        }
        if (model == "adhesives_cure") {
            // Separate formulations: p1 = type (0=Epoxy, 1=RTV Silicone, 2=Cyanoacrylate), p2 = tempC, p3 = cureTimeMin
            const int kind = std::clamp(static_cast<int>(std::llround(p1)), 0, 2);
            const double tC = std::clamp(p2 > 0.0 ? p2 : 25.0, 5.0, 150.0);
            const double tMin = std::max(0.1, p3 > 0.0 ? p3 : 30.0);
            double tau25Min = 60.0, maxShearMpa = 18.0, tgC = 85.0, dielecKvMm = 16.0;
            if (kind == 1) { tau25Min = 240.0; maxShearMpa = 2.5; tgC = -45.0; dielecKvMm = 20.0; }
            else if (kind == 2) { tau25Min = 0.5; maxShearMpa = 22.0; tgC = 115.0; dielecKvMm = 14.0; }
            // Arrhenius acceleration: rate doubles roughly per +10 C above 25 C for epoxy
            const double accel = (kind == 0) ? std::pow(2.0, (tC - 25.0) / 10.0) : 1.0;
            const double cureFrac = 1.0 - std::exp(-(tMin * accel) / tau25Min);
            r.metrics = {
                {"formulationId", static_cast<double>(kind)},
                {"cureFraction", cureFrac},
                {"lapShearMpa", maxShearMpa * cureFrac},
                {"glassTransitionC", tgC},
                {"dielectricStrengthKvMm", dielecKvMm}
            };
            return ok("Separated Epoxy / RTV Silicone / Cyanoacrylate cure and bond shear model");
        }
        if (model == "optical_materials") {
            // Sellmeier dispersion for N-BK7 (p1=0) or Fused Silica (p1=1), p2=wavelength_nm (default 587.6 nm d-line), p3=thickness_mm
            const bool fusedSilica = (p1 >= 0.5);
            const double wlNm = std::clamp(p2 > 0.0 ? p2 : 587.56, 350.0, 1600.0);
            const double thickMm = std::max(0.1, p3 > 0.0 ? p3 : 5.0);
            auto sellmeier = [&](double nm) -> double {
                const double l2 = (nm * 1e-3) * (nm * 1e-3); // um^2
                if (!fusedSilica) {
                    // Schott N-BK7 exact Sellmeier coefficients
                    const double n2 = 1.0 + (1.03961212 * l2) / (l2 - 0.00600069867)
                                          + (0.231792344 * l2) / (l2 - 0.0200179144)
                                          + (1.01046945 * l2) / (l2 - 103.560653);
                    return std::sqrt(std::max(1.0, n2));
                }
                // Malitson Fused Silica exact Sellmeier coefficients
                const double n2 = 1.0 + (0.6961663 * l2) / (l2 - 0.0684043 * 0.0684043)
                                      + (0.4079426 * l2) / (l2 - 0.1162414 * 0.1162414)
                                      + (0.8974794 * l2) / (l2 - 9.896161 * 9.896161);
                return std::sqrt(std::max(1.0, n2));
            };
            const double nWl = sellmeier(wlNm);
            const double nD = sellmeier(587.56);
            const double nF = sellmeier(486.13);
            const double nC = sellmeier(656.27);
            const double abbeVd = (nD - 1.0) / std::max(1e-9, nF - nC);
            const double fresnelR = std::pow((nWl - 1.0) / (nWl + 1.0), 2.0);
            const double alphaPerMm = fusedSilica ? 0.0002 : 0.0015;
            const double transTotal = (1.0 - fresnelR) * (1.0 - fresnelR) * std::exp(-alphaPerMm * thickMm);
            // Step-index silica fiber NA (core nWl, cladding 0.99 * nWl)
            const double nClad = nWl * 0.99;
            const double fiberNa = std::sqrt(std::max(0.0, nWl * nWl - nClad * nClad));
            const double mirrorAlReflectance = 0.91;
            r.metrics = {
                {"wavelengthNm", wlNm},
                {"refractiveIndex", nWl},
                {"abbeNumberVd", abbeVd},
                {"fresnelReflectance", fresnelR},
                {"bulkTransmission", transTotal},
                {"fiberNA", fiberNa},
                {"fiberAcceptanceHalfDeg", std::asin(std::min(1.0, fiberNa)) * 180.0 / kPi},
                {"mirrorAlReflectance", mirrorAlReflectance}
            };
            return ok("Sellmeier dispersion, Fresnel reflection, Beer-Lambert absorption and fiber NA model");
        }
        if (model == "electrolytes_transport") {
            // p1 = type (0 = Liquid 1M LiPF6 EC:DMC, 1 = Solid LLZO ceramic garnet), p2 = tempC (0 -> default 25 C), p3 = molarity (mol/L)
            const bool isSolid = (p1 >= 0.5);
            const double tC = (p2 == 0.0) ? 25.0 : std::clamp(p2, -30.0, 120.0);
            const double tK = tC + 273.15;
            const double concM = std::clamp(p3 > 0.0 ? p3 : 1.0, 0.1, 3.0);
            double sigmaMSCm = 0.0;
            double transferencePlus = 0.0;
            if (!isSolid) {
                // Liquid 1M LiPF6: peak ~10.5 mS/cm at 25 C, concentration dome peaking near 1.0 M
                const double concFactor = concM * std::exp(1.0 - concM);
                const double vft = std::exp(-3.2 * (298.15 - tK) / std::max(80.0, tK - 180.0));
                sigmaMSCm = 10.5 * concFactor * std::clamp(vft, 0.02, 5.0);
                transferencePlus = 0.38;
            } else {
                // Solid LLZO garnet: Arrhenius sigma(T) = (sigma0/T)*exp(-Ea/(kB*T)), Ea ~ 0.32 eV -> ~0.5 mS/cm @ 25 C
                constexpr double eaEv = 0.32;
                constexpr double kbEv = 8.617333262e-5;
                const double refFactor = std::exp(-eaEv / (kbEv * 298.15)) / 298.15;
                const double curFactor = std::exp(-eaEv / (kbEv * tK)) / tK;
                sigmaMSCm = 0.50 * (curFactor / refFactor);
                transferencePlus = 0.99; // single-ion Li+ conductor
            }
            const double sigmaSM = sigmaMSCm * 0.1; // 1 mS/cm = 0.1 S/m
            // 25 um separator, 10 cm^2 cell area -> ionic ESR
            const double cellEsrOhm = 25e-6 / (std::max(1e-6, sigmaSM) * 10e-4);
            r.metrics = {
                {"isSolidElectrolyte", isSolid ? 1.0 : 0.0},
                {"tempC", tC},
                {"ionicConductivityMSCm", sigmaMSCm},
                {"transferenceNumberLiPlus", transferencePlus},
                {"separatorEsrOhm", cellEsrOhm}
            };
            return ok("Liquid LiPF6 vs Solid LLZO ceramic electrolyte ionic transport model");
        }
    }

    // --- S08: Configurable 3D Environment Physical Stimulus (Noise, Calibration, Resolution, Saturation) ---
    if (domain == "sensor_environment" && model == "configurable_3d_stimulus") {
        // p1 = physical input (0..100), p2 = noiseSigma (default 0.25), p3 = adcBits (default 12)
        const double physVal = p1;
        const double sigma = std::max(0.0, p2);
        const int bits = std::clamp(p3 > 0.0 ? static_cast<int>(std::llround(p3)) : 12, 4, 24);
        constexpr double fullScale = 100.0;
        const double gainCal = 1.005;   // +0.5% gain error
        const double offsetCal = 0.20;  // +0.20 unit zero offset
        std::mt19937 rng(2110u);
        std::normal_distribution<double> nd(0.0, sigma);
        const double noisy = physVal * gainCal + offsetCal + (sigma > 0.0 ? nd(rng) : 0.0);
        const bool saturated = (noisy < 0.0 || noisy > fullScale);
        const double clamped = std::clamp(noisy, 0.0, fullScale);
        const double levels = std::ldexp(1.0, bits) - 1.0;
        const double code = std::round((clamped / fullScale) * levels);
        const double quantized = (code / levels) * fullScale;
        r.metrics = {
            {"physicalInput", physVal},
            {"noiseSigma", sigma},
            {"adcBits", static_cast<double>(bits)},
            {"quantizationStep", fullScale / levels},
            {"adcCode", code},
            {"measuredOutput", quantized},
            {"saturated", saturated ? 1.0 : 0.0}
        };
        return ok("Configurable physical stimulus with calibration, noise, quantization and saturation");
    }

    // --- S20: Quantitative Workbench & Repair Tool Physics (complements 16/16 verified 3D Qt checks) ---
    if (domain == "workbench_tools") {
        if (model == "soldering_thermal") {
            // p1 = iron tip temp C (default 350), p2 = pad thermal mass mJ/K (default 120), p3 = tipType (0=chisel, 1=conical)
            const double tTip = std::clamp(p1 > 0.0 ? p1 : 350.0, 180.0, 480.0);
            const double cPad = std::max(10.0, p2 > 0.0 ? p2 : 120.0) * 1e-3; // J/K
            const double rContact = (p3 >= 0.5) ? 18.0 : 9.0; // chisel transfers 2x faster than conical
            const double tauS = rContact * cPad;
            constexpr double tLiquidus = 217.0; // SAC305
            const double tMeltS = (tTip > tLiquidus + 5.0)
                ? (-tauS * std::log((tTip - tLiquidus) / (tTip - 25.0))) : 999.0;
            r.metrics = {{"tipTempC", tTip}, {"contactRthKW", rContact}, {"timeToLiquidusS", tMeltS},
                         {"wettingAchieved", tMeltS < 8.0 ? 1.0 : 0.0}, {"jointResistanceOhm", 0.012}};
            return ok("Soldering station tip thermal transfer and SAC305 wetting model");
        }
        if (model == "hot_air_rework") {
            // p1 = setTempC (380), p2 = nozzleDistMm (15), p3 = airflowLpm (40)
            const double tSet = std::clamp(p1 > 0.0 ? p1 : 380.0, 100.0, 500.0);
            const double distMm = std::clamp(p2 > 0.0 ? p2 : 15.0, 3.0, 60.0);
            const double flowLpm = std::clamp(p3 > 0.0 ? p3 : 40.0, 5.0, 120.0);
            const double tTarget = 25.0 + (tSet - 25.0) * std::exp(-distMm / 55.0) * std::min(1.0, flowLpm / 30.0);
            const double tNeighbor = 25.0 + (tTarget - 25.0) * 0.62;
            r.metrics = {{"targetTempC", tTarget}, {"neighborTempC", tNeighbor},
                         {"reflowReached", tTarget >= 230.0 ? 1.0 : 0.0}, {"neighborSafe", tNeighbor < 200.0 ? 1.0 : 0.0}};
            return ok("Hot-air nozzle distance/airflow convective target and neighbor temperature model");
        }
        if (model == "desolder_removal") {
            // p1 = tool (0=pump, 1=copper wick, 2=vacuum gun), p2 = jointSolderMg (default 25)
            const int tool = std::clamp(static_cast<int>(std::llround(p1)), 0, 2);
            const double massMg = std::max(1.0, p2 > 0.0 ? p2 : 25.0);
            const double remFrac = (tool == 2) ? 0.96 : (tool == 1 ? 0.90 : 0.82);
            r.metrics = {{"toolKind", static_cast<double>(tool)}, {"removedPct", remFrac * 100.0},
                         {"residualMg", massMg * (1.0 - remFrac)}, {"padCleared", remFrac >= 0.80 ? 1.0 : 0.0}};
            return ok("Desoldering pump / wick / vacuum gun residual solder removal model");
        }
        if (model == "bga_ir_preheat") {
            // p1 = bottomPreheatC (150), p2 = topIrPeakC (245), p3 = rampRateCs (2.0)
            const double tBot = std::clamp(p1 > 0.0 ? p1 : 150.0, 25.0, 220.0);
            const double tTop = std::clamp(p2 > 0.0 ? p2 : 245.0, 100.0, 280.0);
            const double ramp = std::clamp(p3 > 0.0 ? p3 : 2.0, 0.2, 6.0);
            const double deltaT = std::fabs(tTop - tBot);
            r.metrics = {{"bottomPreheatC", tBot}, {"topIrPeakC", tTop}, {"boardDeltaTC", deltaT},
                         {"rampRateCs", ramp}, {"ipcProfileSafe", (ramp <= 3.0 && deltaT <= 110.0 && tTop <= 255.0) ? 1.0 : 0.0}};
            return ok("IR/BGA rework station + bottom preheater IPC thermal gradient model");
        }
        if (model == "bga_reballing") {
            // p1 = ballDiaMm (0.45), p2 = pitchMm (0.80), p3 = stencilThickMm (0.12)
            const double ball = std::clamp(p1 > 0.0 ? p1 : 0.45, 0.15, 1.0);
            const double pitch = std::clamp(p2 > 0.0 ? p2 : 0.80, 0.30, 2.0);
            const double thick = std::clamp(p3 > 0.0 ? p3 : 0.12, 0.05, 0.30);
            const double areaRatio = ball / (4.0 * thick); // circular aperture D / (4*t), IPC-7525 >= 0.66
            const double bridgeGapMm = pitch - ball;
            const double volMm3 = (kPi / 6.0) * ball * ball * ball;
            r.metrics = {{"ballDiameterMm", ball}, {"areaRatioIpc7525", areaRatio},
                         {"releasePass", areaRatio >= 0.66 ? 1.0 : 0.0},
                         {"bridgeClearanceMm", bridgeGapMm}, {"ballVolumeMm3", volMm3}};
            return ok("BGA reballing stencil IPC-7525 area ratio and solder ball bridge margin model");
        }
        if (model == "wire_cut_strip_crimp") {
            // p1 = AWG (22), p2 = connectorKind (0=JST, 1=Dupont, 2=Ferrule, 3=Coax), p3 = nickDepthPct (0..40)
            const double awg = std::clamp(p1 > 0.0 ? p1 : 22.0, 12.0, 30.0);
            const int conn = std::clamp(static_cast<int>(std::llround(p2)), 0, 3);
            const double nickPct = std::clamp(p3, 0.0, 60.0);
            const double diaMm = 0.127 * std::pow(92.0, (36.0 - awg) / 39.0);
            const double areaMm2 = 0.25 * kPi * diaMm * diaMm * (1.0 - nickPct * 0.01);
            // UL 486A approximate tensile pull-out force scales with copper cross-section (~150 N/mm2 * 0.6)
            const double pullForceN = areaMm2 * (conn == 0 ? 75.0 : conn == 1 ? 80.0 : conn == 2 ? 95.0 : 110.0);
            r.metrics = {{"awg", awg}, {"wireDiaMm", diaMm}, {"effectiveAreaMm2", areaMm2},
                         {"crimpPullForceN", pullForceN}, {"conductorNickOk", nickPct <= 10.0 ? 1.0 : 0.0}};
            return ok("Wire cutting, stripping nick-loss and UL 486A JST/Dupont/coax crimp pull-force model");
        }
        if (model == "optical_inspection") {
            // p1 = magnification (20x), p2 = numericalAperture (0.12), p3 = wavelengthNm (550)
            const double mag = std::clamp(p1 > 0.0 ? p1 : 20.0, 3.0, 100.0);
            const double na = std::clamp(p2 > 0.0 ? p2 : 0.12, 0.02, 0.65);
            const double wlUm = std::clamp(p3 > 0.0 ? p3 : 550.0, 400.0, 700.0) * 1e-3;
            const double rayleighUm = 0.61 * wlUm / na;
            const double dofUm = wlUm / (na * na);
            r.metrics = {{"magnification", mag}, {"rayleighResolutionUm", rayleighUm},
                         {"depthOfFieldUm", dofUm}, {"resolves0402Pad", rayleighUm < 20.0 ? 1.0 : 0.0}};
            return ok("Binocular/trinocular/digital inspection microscope Rayleigh resolution and DoF model");
        }
        if (model == "mech_metrology") {
            // p1 = trueMm (12.70), p2 = tool (0=Vernier 0.02mm, 1=Micrometer 0.01mm, 2=Ruler 0.5mm), p3 = zeroOffsetMm
            const double trueMm = std::max(0.0, p1 > 0.0 ? p1 : 12.70);
            const int tool = std::clamp(static_cast<int>(std::llround(p2)), 0, 2);
            const double resMm = (tool == 1) ? 0.01 : (tool == 0 ? 0.02 : 0.50);
            const double measMm = std::round((trueMm + p3) / resMm) * resMm;
            r.metrics = {{"trueMm", trueMm}, {"leastCountMm", resMm}, {"readingMm", measMm},
                         {"absErrorMm", std::fabs(measMm - trueMm)}};
            return ok("Vernier caliper / micrometer / ruler resolution and zero-offset metrology model");
        }
        if (model == "torque_fasteners") {
            // p1 = drive (0=Phillips, 1=Torx, 2=Pentalobe, 3=Tri-point), p2 = appliedTorqueNm (0.6)
            const int drv = std::clamp(static_cast<int>(std::llround(p1)), 0, 3);
            const double torque = std::max(0.0, p2 > 0.0 ? p2 : 0.6);
            const double camOutLimit = (drv == 0) ? 0.85 : (drv == 1 ? 2.40 : (drv == 2 ? 0.55 : 0.70));
            r.metrics = {{"driveType", static_cast<double>(drv)}, {"appliedTorqueNm", torque},
                         {"camOutLimitNm", camOutLimit}, {"camOutOccurred", torque > camOutLimit ? 1.0 : 0.0}};
            return ok("Phillips / Torx / Pentalobe / Tri-point driver torque and cam-out model");
        }
        if (model == "ultrasonic_fume") {
            // p1 = tankWatts (60), p2 = tankLiters (2.0), p3 = extractorCfm (120)
            const double watts = std::max(5.0, p1 > 0.0 ? p1 : 60.0);
            const double liters = std::max(0.2, p2 > 0.0 ? p2 : 2.0);
            const double cfm = std::max(5.0, p3 > 0.0 ? p3 : 120.0);
            const double powerDensityWL = watts / liters;
            const double captureMs = (cfm * 0.000471947) / 0.018; // velocity across 150 mm hood
            r.metrics = {{"cavitationDensityWL", powerDensityWL}, {"fluxRemovalPass", powerDensityWL >= 20.0 ? 1.0 : 0.0},
                         {"fumeCaptureVelocityMs", captureMs}, {"fumeSafePass", captureMs >= 0.5 ? 1.0 : 0.0}};
            return ok("40 kHz ultrasonic cavitation density and fume extractor capture velocity model");
        }
        if (model == "programmer_protocol") {
            // p1 = tool (0=PICkit ICSP, 1=ST-Link SWD, 2=J-Link SWD, 3=USBasp SPI, 4=EEPROM I2C), p2 = imageKB (32)
            const int tool = std::clamp(static_cast<int>(std::llround(p1)), 0, 4);
            const double kb = std::max(0.25, p2 > 0.0 ? p2 : 32.0);
            const double clkKHz = (tool == 2) ? 4000.0 : (tool == 1 ? 1800.0 : (tool == 0 ? 500.0 : (tool == 3 ? 375.0 : 400.0)));
            const double timeS = (kb * 8192.0 * 1.45) / (clkKHz * 1000.0);
            r.metrics = {{"programmerKind", static_cast<double>(tool)}, {"clockKHz", clkKHz},
                         {"imageKB", kb}, {"programVerifyTimeS", timeS}};
            return ok("PICkit / ST-Link / J-Link / USBasp / EEPROM programmer timing model");
        }
        if (model == "bench_diagnostics") {
            // USB-C VBUS/I/W power meter + signal injector impedance check: p1=vbusV(5), p2=iLoadA(1.5), p3=rInjectOhm(50)
            const double vbus = std::max(0.0, p1 > 0.0 ? p1 : 5.0);
            const double iload = std::max(0.0, p2 > 0.0 ? p2 : 1.5);
            const double rInj = std::max(1.0, p3 > 0.0 ? p3 : 50.0);
            const double vDropShunt = iload * 0.025; // 25 mOhm USB meter shunt
            const double powerW = (vbus - vDropShunt) * iload;
            r.metrics = {{"usbBusV", vbus - vDropShunt}, {"usbCurrentA", iload}, {"usbPowerW", powerW},
                         {"injectorSourceOhm", rInj}, {"shuntDropMv", vDropShunt * 1e3}};
            return ok("USB power meter, consumption monitor and signal injector diagnostic model");
        }
        if (model == "esd_protection") {
            // ESD mat (1e6..1e9 Ohm) + wrist strap (1 MOhm) RC decay to <100 V (ANSI/ESD S20.20): p1=vInitV(2000), p2=rStrapMOhm(1.0), p3=cBodyPf(100)
            const double v0 = std::max(10.0, p1 > 0.0 ? p1 : 2000.0);
            const double rOhm = std::max(1e5, (p2 > 0.0 ? p2 : 1.0) * 1e6);
            const double cF = std::max(10e-12, (p3 > 0.0 ? p3 : 100.0) * 1e-12);
            const double tauUs = rOhm * cF * 1e6;
            const double tTo100VUs = (v0 > 100.0) ? (tauUs * std::log(v0 / 100.0)) : 0.0;
            r.metrics = {{"initialStaticV", v0}, {"strapResistanceOhm", rOhm}, {"tauUs", tauUs},
                         {"decayTo100VUs", tTo100VUs}, {"ansiS2020Compliant", (rOhm >= 7.5e5 && rOhm <= 3.5e7) ? 1.0 : 0.0}};
            return ok("ANSI/ESD S20.20 mat/wrist-strap RC static discharge safety model");
        }
    }

    // --- BOM Parametric Deepeners (Kelvin 4-wire shunt, Pierce XTAL margin, Logic Families) ---
    if (domain == "bom_parametric") {
        if (model == "kelvin_4wire_shunt") {
            // p1 = rShuntOhm (0.01 Ohm manganin), p2 = currentA (10 A), p3 = rLeadOhm (0.05 Ohm per lead)
            const double rShunt = std::max(1e-4, p1 > 0.0 ? p1 : 0.01);
            const double iA = p2 > 0.0 ? p2 : 10.0;
            const double rLead = std::max(0.0, p3 > 0.0 ? p3 : 0.05);
            const double vKelvin = iA * rShunt;
            const double vTwoWire = iA * (rShunt + 2.0 * rLead);
            const double err2WirePct = (vTwoWire - vKelvin) / std::max(1e-12, vKelvin) * 100.0;
            const double pShuntW = iA * iA * rShunt;
            r.metrics = {{"rShuntOhm", rShunt}, {"vKelvinSenseV", vKelvin}, {"vTwoWireV", vTwoWire},
                         {"twoWireErrorPct", err2WirePct}, {"shuntPowerW", pShuntW}, {"manganinTcrPpmC", 15.0}};
            return ok("4-wire Kelvin manganin shunt vs 2-wire lead error model");
        }
        if (model == "pierce_xtal_margin") {
            // p1 = fHz (16 MHz), p2 = cLoadPf (18 pF), p3 = gmMs (12 mS)
            const double fHz = std::clamp(p1 > 0.0 ? p1 : 16e6, 32768.0, 100e6);
            const double cLoadF = std::clamp(p2 > 0.0 ? p2 : 18.0, 4.0, 100.0) * 1e-12;
            const double gmS = std::max(1e-4, (p3 > 0.0 ? p3 : 12.0) * 1e-3);
            const double c0F = 4.5e-12;
            const double rm = (fHz < 1e6) ? 35000.0 : 40.0;
            const double rEff = rm * std::pow(1.0 + c0F / cLoadF, 2.0);
            const double w = 2.0 * kPi * fHz;
            const double c1 = 2.0 * cLoadF;
            const double negR = gmS / (w * w * c1 * c1);
            const double gainMargin = negR / std::max(1e-6, rEff);
            r.metrics = {{"freqHz", fHz}, {"rEffectiveOhm", rEff}, {"negativeResistanceOhm", negR},
                         {"gainMargin", gainMargin}, {"oscillationStartsPass", gainMargin >= 5.0 ? 1.0 : 0.0}};
            return ok("Pierce quartz crystal oscillator negative-resistance gain margin model");
        }
        if (model == "sn74hct00_nand" || (model == "logic_family_profile" && p1 == 5.0)) {
            // TI SCLS062F, pp. 4–5, §§5.2–5.5. Use the two specified CL=50 pF
            // corners, not the CMOS 0.3/0.7 VCC thresholds of the HC series.
            const bool gate = model == "sn74hct00_nand";
            const double requested = gate ? p3 : p2;
            const double vcc = requested == 0.0 ? 5.0 : requested; // CLI default
            if (vcc < 4.5 || vcc > 5.5) {
                r.error = "SN74HCT00: VCC debe estar entre 4.5 y 5.5 V";
                return r;
            }
            if (gate && (std::min(p1, p2) < 0.0 || std::max(p1, p2) > vcc)) {
                r.error = "SN74HCT00: entradas fuera de [0, VCC]";
                return r;
            }
            constexpr double vih = 2.0, vil = 0.8;
            // Worst output levels at the two datasheet test rails and |IO|=4 mA.
            // They are limits for margin analysis, not a simulated output voltage.
            constexpr double voh = 3.84, vol = 0.33;
            const double tpd = 11.0 - (vcc - 4.5); // linear estimate between 25 C corners
            r.metrics = {{"familyId", 5.0}, {"vccV", vcc}, {"vihV", vih}, {"vilV", vil},
                         {"vohV", voh}, {"volV", vol}, {"nmHighV", voh - vih}, {"nmLowV", vil - vol},
                         {"vohTestVccV", 4.5}, {"volTestVccV", 5.5}, {"testDriveMa", 4.0},
                         {"fanOut", 10.0}, {"inputCapTypicalPf", 3.0}, {"inputCapMaxPf", 10.0},
                         {"tpdNs", tpd}, {"tpdTestLoadPf", 50.0}, {"tpdTypicalTempC", 25.0},
                         {"tpdInterpolated", vcc != 4.5 && vcc != 5.5 ? 1.0 : 0.0},
                         {"tpdMaxAt4V5Ns", 25.0}, {"tpdMaxAt5V5Ns", 22.0}};
            if (gate) {
                // Never present a sharp decision threshold in the undefined input band.
                // A LOW dominates NAND; an indeterminate output has no numeric level.
                const bool anyLow = p1 <= vil || p2 <= vil;
                const bool bothHigh = p1 >= vih && p2 >= vih;
                r.metrics["aInputGuaranteed"] = (p1 <= vil || p1 >= vih) ? 1.0 : 0.0;
                r.metrics["bInputGuaranteed"] = (p2 <= vil || p2 >= vih) ? 1.0 : 0.0;
                r.metrics["logicKnown"] = (anyLow || bothHigh) ? 1.0 : 0.0;
                if (anyLow || bothHigh) r.metrics["logicY"] = anyLow ? 1.0 : 0.0;
            }
            return ok("SN74HCT00 SCLS062F: TTL input bounds, corner margins, 10 LSTTL loads; "
                      "tpd typical at 50 pF (linear estimate between rails), 3-state reasoning 0/1/X", true);
        }
        if (model == "logic_family_profile") {
            // p1: 0=74LS, 1=74HC, 2=CD4000, 3=74AC, 4=74LVC, 5=74HCT above.
            // An invalid selector must not silently resolve to the nearest profile.
            if (p1 < 0.0 || p1 > 4.0 || std::trunc(p1) != p1) {
                r.error = "Perfil de familia logica: identificador entero entre 0 y 5";
                return r;
            }
            const int fam = static_cast<int>(p1);
            const double vcc = (p2 > 0.0) ? p2 : (fam == 4 ? 3.3 : 5.0);
            double vih = 2.0, vil = 0.8, voh = 3.4, vol = 0.35, tpdNs = 9.0, fanOut = 20.0;
            if (fam == 1) { vih = 0.7 * vcc; vil = 0.3 * vcc; voh = vcc - 0.1; vol = 0.1; tpdNs = 8.0; fanOut = 50.0; }
            else if (fam == 2) { vih = 0.7 * vcc; vil = 0.3 * vcc; voh = vcc - 0.05; vol = 0.05; tpdNs = 90.0; fanOut = 50.0; }
            else if (fam == 3) { vih = 0.7 * vcc; vil = 0.3 * vcc; voh = vcc - 0.1; vol = 0.1; tpdNs = 4.5; fanOut = 50.0; }
            else if (fam == 4) { vih = 2.0; vil = 0.8; voh = vcc - 0.15; vol = 0.15; tpdNs = 3.2; fanOut = 50.0; }
            r.metrics = {{"familyId", static_cast<double>(fam)}, {"vccV", vcc}, {"vihV", vih}, {"vilV", vil},
                         {"vohV", voh}, {"volV", vol}, {"nmHighV", voh - vih}, {"nmLowV", vil - vol},
                         {"tpdNs", tpdNs}, {"fanOut", fanOut}};
            return ok("Distinct 74LS / 74HC / CD4000 / 74AC / 74LVC threshold, noise margin and delay profile");
        }
    }

    r.error = "Dominio o modelo de subsistema desconocido: " + domain + "/" + model;
    return r;
}

std::string subsystemModelToJson(const SubsystemModelResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.subsystem-model/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"domain\":" << q(r.domain)
       << ",\"model\":" << q(r.model)
       << ",\"educationalOnly\":" << boolean(r.educationalOnly)
       << ",\"referenceParityVerified\":" << boolean(r.referenceParityVerified)
       << ",\"summary\":" << q(r.summary)
       << ",\"metrics\":{";
    bool first = true;
    for (const auto& [k, v] : r.metrics) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ':' << num(v);
    }
    os << "}}";
    return os.str();
}

} // namespace lab::physics
