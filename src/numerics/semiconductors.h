#pragma once
// Rescatado de Simulador de laboratorio de electrónica/native/include/el2110/numerics/Semiconductors.hpp
// Limitación logarítmica de unión PN (Vcrit / PN-limiting estándar SPICE) sin clamp artificial [-5, 2] V.
#include <algorithm>
#include <cmath>

namespace lab::numerics {

inline constexpr double kPnLimitThermalMultiplier = 2.0;

[[nodiscard]] inline double criticalJunctionVoltage(double saturationCurrent, double nVt) noexcept {
    if (!std::isfinite(saturationCurrent) || saturationCurrent <= 0.0 ||
        !std::isfinite(nVt) || nVt <= 0.0) {
        return 0.6;
    }
    const double arg = nVt / (saturationCurrent * 1.4142135623730951);
    if (!std::isfinite(arg) || arg <= 1.0) return 0.6;
    const double vcrit = nVt * std::log(arg);
    return (std::isfinite(vcrit) && vcrit > 0.0) ? vcrit : 0.6;
}

[[nodiscard]] inline double limitJunctionVoltage(double vNew, double vOld, double nVt, double vCrit) noexcept {
    if (!std::isfinite(vNew)) return std::isfinite(vOld) ? vOld : 0.0;
    if (!std::isfinite(vOld)) vOld = 0.0;
    if (!std::isfinite(nVt) || nVt <= 0.0 || !std::isfinite(vCrit) || vCrit <= 0.0) {
        return std::clamp(vNew, vOld - 0.5, vOld + 0.5);
    }

    const double thermalStepThreshold = kPnLimitThermalMultiplier * nVt;
    if (vNew <= vCrit || std::fabs(vNew - vOld) <= thermalStepThreshold) {
        return vNew;
    }

    if (vOld > 0.0) {
        const double argument = 1.0 + (vNew - vOld) / nVt;
        return argument > 0.0 ? (vOld + nVt * std::log(argument)) : vCrit;
    }

    const double coldStartArg = vNew / nVt;
    if (coldStartArg > 0.0 && std::isfinite(coldStartArg)) {
        return nVt * std::log(coldStartArg);
    }
    return vCrit;
}

} // namespace lab::numerics
