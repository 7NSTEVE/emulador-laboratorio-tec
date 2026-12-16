"""Analytic teaching models for the shared 'lab_exchange model systems' route.

The parameter names include the physical unit. Ranges bound the exercises,
not the ratings of a particular instrument. Times are elapsed seconds.
"""
import math


def _decay_integral(x):
    """Integral of exp(-x*u) over u in [0, 1], including the lossless limit."""
    return -math.expm1(-x) / x if x else 1.0


def _calorimeter(p):
    # Lumped thermal node C dT/dt = V²/R - G (T - Ta), constant properties.
    current = p["voltage_V"] / p["resistance_ohm"]
    power = p["voltage_V"] * current
    capacity = p["mass_kg"] * p["specific_heat_J_kg_K"]
    t, g = p["time_s"], p["loss_W_K"]
    initial = p["initial_C"]
    net = power - g * (initial - p["ambient_C"])
    delta = net * t / capacity * _decay_integral(g * t / capacity)
    temperature = initial + delta
    if not -100 <= temperature <= 500:
        raise ValueError("temperature outside the constant-property exercise (-100..500 C)")

    # Virtual linear probe, deterministic injected sample error, unipolar ADC.
    gain, offset = p["probe_V_K"], p["offset_V"]
    sensor = gain * temperature + offset + p["noise_sample_V"]
    clipped = min(max(sensor, 0.0), p["adc_ref_V"])
    last = (1 << p["adc_bits"]) - 1
    step = p["adc_ref_V"] / last
    code = math.floor(clipped / step + 0.5)
    indicated = (code * step - offset) / gain
    return {
        "current_A": current, "power_W": power, "capacity_J_K": capacity,
        "electric_J": power * t, "stored_delta_J": capacity * delta,
        "to_ambient_J": power * t - capacity * delta,
        "temperature_C": temperature, "probe_V": sensor, "adc_code": code,
        "adc_saturated": sensor != clipped, "adc_step_V": step,
        "indicated_C": indicated, "error_K": indicated - temperature,
        "assumptions": "Constant DC, mixed lumped mass, no phase change. Linear probe; "
                       "one injected noise sample; nearest ADC code includes both rails.",
    }


def _tandem_tanks(p):
    # Linear non-interacting cascade. Vi = tau_i * qi, hi = Vi / Ai.
    # dV1/dt = inflow - q1; dV2/dt = q1 - q2. No backpressure or overflow.
    t, supply = p["time_s"], p["inflow_m3_s"]
    tau1, tau2 = p["tau1_s"], p["tau2_s"]
    area1, area2 = p["area1_m2"], p["area2_m2"]
    q10 = area1 * p["initial1_m"] / tau1
    q20 = area2 * p["initial2_m"] / tau2
    a, b = t / tau1, t / tau2
    q1 = math.exp(-a) * q10 - math.expm1(-a) * supply
    # Divided difference of the exponentials, well-conditioned also for tau1=tau2.
    link = b * math.exp(-min(a, b)) * _decay_integral(abs(a - b))
    step = max(0.0, -math.expm1(-b) - link)
    q2 = math.exp(-b) * q20 + link * q10 + step * supply
    return {
        "level1_m": q1 * tau1 / area1, "level2_m": q2 * tau2 / area2,
        "volume1_m3": q1 * tau1, "volume2_m3": q2 * tau2,
        "transfer_m3_s": q1, "outflow_m3_s": q2,
        "rate1_m_s": (supply - q1) / area1, "rate2_m_s": (q1 - q2) / area2,
        "assumptions": "Linear outlets, constant sections and inlet flow, no backpressure "
                       "or overflow limit. Not a nonlinear or closed-loop plant.",
    }


def _solenoid(p):
    # Air core with a continuous sheet of turns; integrate the on-axis field
    # of a circular loop from -L/2 to +L/2. The origin is the cylinder center.
    radius, length, z = p["radius_m"], p["length_m"], abs(p["z_m"])
    a, b = z + length / 2, z - length / 2
    da, db = math.hypot(a, radius), math.hypot(b, radius)
    if b < 0:
        factor = a / da - b / db
    else:
        # Rationalize the difference for points far outside the winding.
        factor = 2 * z * length * radius**2 / (da * db * (a * db + b * da))
    mu0 = 4e-7 * math.pi  # classroom approximation, H/m
    gain = mu0 * p["turns"] * factor / (2 * length)
    derivative = gain * p["current_slope_A_s"]
    return {
        "axial_T": gain * p["current_A"], "transfer_T_A": gain,
        "axial_rate_T_s": derivative, "emf_density_V_m2": -derivative,
        "assumptions": "Quasistatic air-core axis; thin continuous winding. Faraday EMF "
                       "per area is for an infinitesimal stationary single turn normal to +z.",
    }


# Default, minimum, maximum. Units in key names; integer types checked separately.
_MODELS = {
    "calorimeter": (_calorimeter, {
        "voltage_V": (12, -250, 250), "resistance_ohm": (6, 0.01, 1e8),
        "mass_kg": (0.25, 1e-5, 1e4), "specific_heat_J_kg_K": (4180, 1, 1e5),
        "loss_W_K": (0.4, 0, 1e6), "time_s": (60, 0, 1e7),
        "initial_C": (20, -100, 500), "ambient_C": (20, -100, 500),
        "probe_V_K": (0.01, 1e-6, 1), "offset_V": (0.5, -10, 10),
        "noise_sample_V": (0, -10, 10), "adc_ref_V": (3.3, 0.1, 24),
        "adc_bits": (12, 1, 24),
    }),
    "tandem_tanks": (_tandem_tanks, {
        "inflow_m3_s": (0.001, 0, 1), "time_s": (60, 0, 1e7),
        "area1_m2": (0.1, 1e-4, 1e4), "area2_m2": (0.1, 1e-4, 1e4),
        "tau1_s": (20, 1e-4, 1e6), "tau2_s": (40, 1e-4, 1e6),
        "initial1_m": (0, 0, 100), "initial2_m": (0, 0, 100),
    }),
    "solenoid": (_solenoid, {
        "radius_m": (0.025, 1e-5, 10), "length_m": (0.2, 1e-5, 100),
        "z_m": (0, -1e4, 1e4), "turns": (200, 1, 100000),
        "current_A": (1, -100, 100), "current_slope_A_s": (0, -1e4, 1e4),
    }),
}


def evaluate(request):
    if not isinstance(request, dict) or request.keys() - {"model", "parameters"}:
        raise ValueError("expected an object with model and optional parameters")
    name = request.get("model")
    if not isinstance(name, str) or name not in _MODELS:
        raise ValueError("model must be one of: " + ", ".join(_MODELS))
    compute, spec = _MODELS[name]
    inputs = request.get("parameters", {})
    if not isinstance(inputs, dict) or inputs.keys() - spec.keys():
        raise ValueError(f"{name}: expected parameters from: " + ", ".join(spec))
    p = {}
    for key, (default, low, high) in spec.items():
        value = inputs.get(key, default)
        if type(value) not in (int, float) or not low <= value <= high:
            raise ValueError(f"{key} must be a finite number in [{low}, {high}]")
        if key in ("adc_bits", "turns") and type(value) is not int:
            raise ValueError(f"{key} must be an integer")
        p[key] = value
    return {"schema": "tec.education-systems/1", "ok": True, "model": name,
            "parameters": p, "educational_only": True, **compute(p)}
