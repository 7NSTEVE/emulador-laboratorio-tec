"""Banco de ejemplos genéricos, sin sustitución de referencias comerciales.

Uso: py -B tools/tec_v3/electronics_models.py < caso.json
Ejemplo: {"model":"resistor","ohm":1000,"voltage_v":20,"rating_w":0.25,"theta_k_w":180}
Los valores se introducen en las unidades de los nombres de parámetros. No son
lecturas instrumentales, curvas de fabricante ni predicciones de vida útil.
"""
import argparse
import inspect
import json
import math
import sys

K_B = 1.380649e-23  # J/K
Q_E = 1.602176634e-19  # C


def _require(test, message):
    if not test:
        raise ValueError(message)


def resistor(ohm, voltage_v, rating_w, theta_k_w, ambient_c=25.0, tcr_ppm_k=0.0,
             aging_pct=0.0, bandwidth_hz=0.0):
    """R a 25 °C, deriva impuesta, equilibrio electrotérmico en CC y ruido en banda plana."""
    _require(ohm > 0 and rating_w > 0 and theta_k_w >= 0 and ambient_c > -273.15
             and aging_pct > -100 and bandwidth_hz >= 0, "R, potencia, temperatura o deriva inválida")
    # Solve R = R25 * [1 + alpha * (Tamb - 25 + theta * V²/R)] for the stable root.
    base = ohm * (1 + aging_pct / 100)
    alpha = tcr_ppm_k * 1e-6
    cold = base * (1 + alpha * (ambient_c - 25))
    discriminant = cold**2 + 4 * base * alpha * theta_k_w * voltage_v**2
    _require(cold > 0 and discriminant > 0, "No existe equilibrio térmico estable en el modelo lineal")
    hot = (cold + math.sqrt(discriminant)) / 2
    watts = voltage_v**2 / hot
    temp = ambient_c + theta_k_w * watts
    # Johnson-Nyquist: https://www.analog.com/media/en/training-seminars/tutorials/MT-049.pdf
    noise = math.sqrt(4 * K_B * (temp + 273.15) * hot * bandwidth_hz)
    return dict(resistance_ohm=hot, current_a=voltage_v / hot, power_w=watts,
                temperature_c=temp, overload=watts > rating_w, noise_rms_v=noise)


def capacitor(capacitance_f, frequency_hz, rms_v, esr_ohm, leakage_ohm, esl_h=0.0):
    """Impedancia de ESR + ESL + (C || Rfuga) y pérdidas bajo excitación sinusoidal."""
    _require(capacitance_f > 0 and frequency_hz > 0 and rms_v >= 0 and esr_ohm >= 0
             and leakage_ohm > 0 and esl_h >= 0, "Se requieren C, f y Rfuga positivas; RMS, ESR y ESL no negativos")
    omega = math.tau * frequency_hz
    parallel = 1 / complex(1 / leakage_ohm, omega * capacitance_f)
    z = complex(esr_ohm, omega * esl_h) + parallel
    current = rms_v / abs(z)
    conductor = current**2 * esr_ohm
    dielectric = (current * abs(parallel))**2 / leakage_ohm
    return dict(real_ohm=z.real, imag_ohm=z.imag, rms_a=current,
                esr_loss_w=conductor, leakage_loss_w=dielectric, power_w=conductor + dielectric)


def diode(voltage_v, temp_c, is_at_temp_a, ideality, cjo_f, junction_v, grading,
          transit_s, rating_w, breakdown_v, avalanche_ohm):
    """Unión PN a tensión interna fijada; Is a la T dada. Avalancha lineal impuesta."""
    _require(temp_c > -273.15 and is_at_temp_a > 0 and ideality > 0 and cjo_f >= 0
             and junction_v > 0 and 0 <= grading <= 1 and transit_s >= 0 and rating_w > 0
             and breakdown_v > 0 and avalanche_ohm > 0, "Parámetros de unión inválidos")
    nvt = ideality * K_B * (temp_c + 273.15) / Q_E
    forward = is_at_temp_a * math.expm1(voltage_v / nvt)
    g = is_at_temp_a * math.exp(voltage_v / nvt) / nvt
    avalanche = min(0.0, voltage_v + breakdown_v) / avalanche_ohm
    current = forward + avalanche
    # Small-signal junction capacitance with tangent continuation above 0.5*Vj.
    # See https://ngspice.sourceforge.io/docs/ngspice-40-manual.pdf §7 (not a SPICE implementation).
    x = voltage_v / junction_v
    depletion = cjo_f * (1 - min(x, 0.5))**(-grading)
    depletion *= 1 + 2 * grading * max(0.0, x - 0.5)
    watts = voltage_v * current
    return dict(current_a=current, breakdown=avalanche < 0,
                conductance_s=g + (1 / avalanche_ohm if avalanche < 0 else 0),
                depletion_f=depletion, diffusion_f=transit_s * g,
                power_w=watts, overload=watts > rating_w)


def rectifier(rms_v, load_ohm, drop_v=0.0, phases=1, half_wave=0):
    """Seno, carga R sin filtro: media onda, puente monofásico o trifásico. RMS fase-neutro."""
    _require(rms_v >= 0 and load_ohm > 0 and drop_v >= 0 and phases in (1, 3)
             and half_wave in (0, 1) and not (phases == 3 and half_wave),
             "Verifique amplitud/carga; use phases=1 o 3 (puente), half_wave=1 solo en monofásica")
    # Integrate max(Vpk*cos(theta)-Vdrop,0) and its square over each pulse.
    peak = rms_v * math.sqrt(6 if phases == 3 else 2)
    pulses = 6 if phases == 3 else (1 if half_wave else 2)
    drop = drop_v * (1 if half_wave else 2)
    if peak <= drop:
        return dict(mean_v=0.0, rms_v=0.0, power_w=0.0, diode_loss_w=0.0)
    angle = min(math.pi / pulses, math.acos(drop / peak))
    factor = pulses / math.pi
    mean = factor * (peak * math.sin(angle) - drop * angle)
    square = factor * (peak**2 * (angle / 2 + math.sin(2 * angle) / 4)
                       - 2 * peak * drop * math.sin(angle) + drop**2 * angle)
    square = max(0.0, square)  # Roundoff at conduction threshold.
    return dict(mean_v=max(0.0, mean), rms_v=math.sqrt(square), power_w=square / load_ohm,
                diode_loss_w=drop * max(0.0, mean) / load_ohm)


def battery(open_v, resistance_ohm, capacity_ah, soc, discharge_a, duration_s,
            capacity_loss_pct=0.0, resistance_growth_pct=0.0):
    """Descarga CC a tensión en vacío constante. SOC en [0,1]; corte al agotar la carga."""
    _require(open_v > 0 and resistance_ohm >= 0 and capacity_ah > 0 and 0 <= soc <= 1
             and discharge_a >= 0 and duration_s >= 0 and 0 <= capacity_loss_pct < 100
             and resistance_growth_pct >= 0, "Parámetros de descarga o degradación inválidos")
    r = resistance_ohm * (1 + resistance_growth_pct / 100)
    capacity = capacity_ah * (1 - capacity_loss_pct / 100)
    voltage = open_v - discharge_a * r
    _require(voltage >= 0, "Demanda superior a la corriente de cortocircuito del modelo")
    available = capacity * soc
    used = min(available, discharge_a * duration_s / 3600)
    return dict(capacity_ah=capacity, resistance_ohm=r, loaded_v=voltage,
                end_soc=(available - used) / capacity, exhausted=used == available,
                delivered_wh=voltage * used, lost_wh=discharge_a * r * used)


def thermal_switch(current_a, on_ohm, duty, switching_j, frequency_hz, ambient_c,
                   theta_k_w, heat_capacity_j_k, duration_s, limit_c):
    """Interruptor: I en conducción, energía total de pérdidas por ciclo y una red térmica RC."""
    _require(on_ohm >= 0 and 0 <= duty <= 1 and switching_j >= 0 and frequency_hz >= 0
             and ambient_c > -273.15 and theta_k_w > 0 and heat_capacity_j_k > 0
             and duration_s >= 0 and limit_c > -273.15, "Parámetros del interruptor inválidos")
    conduction = current_a**2 * on_ohm * duty
    switching = switching_j * frequency_hz
    tau = theta_k_w * heat_capacity_j_k
    rise = -(conduction + switching) * theta_k_w * math.expm1(-duration_s / tau)
    return dict(conduction_w=conduction, switching_w=switching, tau_s=tau,
                temperature_c=ambient_c + rise, overtemperature=ambient_c + rise >= limit_c)


def inductive_emi(frequency_hz, signal_rms_v, aggressor_rms_a, phase_deg, mutual_h,
                  source_ohm, input_ohm, input_cap_f):
    """Acoplamiento sinusoidal a igual frecuencia: fase de I respecto de V, entrada R || C."""
    _require(frequency_hz > 0 and signal_rms_v >= 0 and aggressor_rms_a >= 0
             and source_ohm >= 0 and input_ohm > 0 and input_cap_f >= 0,
             "Frecuencia, valores RMS o carga de medida inválidos")
    omega = math.tau * frequency_hz
    phase = math.radians(phase_deg)
    current = aggressor_rms_a * complex(math.cos(phase), math.sin(phase))
    # Polarity is given by the sign of M. The induced source is in series with the DUT.
    induced = 1j * omega * mutual_h * current
    loading = 1 / (1 + source_ohm * complex(1 / input_ohm, omega * input_cap_f))
    baseline = abs(signal_rms_v * loading)
    reading = abs((signal_rms_v + induced) * loading)
    return dict(induced_rms_v=abs(induced), baseline_rms_v=baseline, reading_rms_v=reading,
                emi_error_v=reading - baseline, total_error_v=reading - signal_rms_v)


MODELS = {fn.__name__: fn for fn in (resistor, capacitor, diode, rectifier, battery, thermal_switch,
                                     inductive_emi)}


def evaluate(request):
    """Compute one explicitly selected generic model; reject unknown names and non-SI fields."""
    if not isinstance(request, dict) or not isinstance(request.get("model"), str):
        raise ValueError("Se requiere un objeto JSON con 'model'")
    name = request["model"]
    if name not in MODELS:
        raise ValueError(f"Modelo no disponible: {name}")
    kwargs = {key: val for key, val in request.items() if key != "model"}
    try:
        if not all(type(val) in (int, float) and math.isfinite(val) for val in kwargs.values()):
            raise ValueError("Los parámetros deben ser números finitos")
        result = MODELS[name](**kwargs)
        if not all(math.isfinite(val) for val in result.values()):
            raise ValueError("Resultado no finito; revise unidades y rango")
    except (ArithmeticError, TypeError) as exc:
        raise ValueError(f"{name}: {exc}") from exc
    return {"model": name, "fidelity": "generic", **result}


def main():
    help_text = "\n".join(f"{name}{inspect.signature(fn)}\n  {fn.__doc__}" for name, fn in MODELS.items())
    parser = argparse.ArgumentParser(description=__doc__, epilog=help_text,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.parse_args()
    try:
        # Windows PowerShell may prefix UTF-8 stdin with a BOM.
        print(json.dumps(evaluate(json.loads(sys.stdin.buffer.read())), allow_nan=False))
    except ValueError as exc:
        print(json.dumps({"error": str(exc)}), file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
