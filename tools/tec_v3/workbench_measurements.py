"""Educational workbench calculations from measured or specified inputs, not hardware drivers.

Series-equivalent convention: Keysight Impedance Measurement Handbook, table 1-2
https://www.keysight.com/us/en/assets/7018-06840/application-notes/5950-3000.pdf
Single reflection: Tektronix Understanding and Applying Time Domain Reflectometry
https://map-assets.tek.com/map-assets/emea/pdf-files/Tektronix-Understanding-Applying-TDR-Primer_48W-74128-0.pdf
"""

import math

MAX_EDGES = 256
MAX_NODES = 64
C_M_PER_S = 299_792_458


def _number(obj, key, low, high, *, min_nonzero=0.0):
    value = obj.get(key)
    if (type(value) not in (int, float) or not low <= value <= high
            or 0 < abs(value) < min_nonzero):
        raise ValueError(f"{key}: finite number in [{low}, {high}] required"
                         + (f"; nonzero magnitudes must be >= {min_nonzero}" if min_nonzero else ""))
    return float(value)


def _lcr(request):
    # Series R + jX at one frequency. Cannot uniquely separate both L and C.
    f = _number(request, "frequency_hz", 1e-9, 1e15)
    r = _number(request, "real_ohm", 0, 1e18, min_nonzero=1e-18)
    x = _number(request, "imag_ohm", -1e18, 1e18, min_nonzero=1e-18)
    omega = math.tau * f
    z = math.hypot(r, x)
    return {
        "model": "passive-series-equivalent-single-frequency",
        "kind": ("inductive" if x > 0 else "capacitive" if x < 0 else
                 "resistive" if r else "short"),
        "frequency_hz": f,
        "magnitude_ohm": z,
        "phase_deg": math.degrees(math.atan2(x, r)) if z else None,
        "esr_ohm": r,
        "reactance_ohm": x,
        "inductance_h": x / omega if x > 0 else None,
        "capacitance_f": -1.0 / (omega * x) if x < 0 else None,
        "quality_factor": abs(x) / r if r else None,
        "quality_state": "finite" if r else "unbounded" if x else "undefined",
    }


def _tdr(request):
    # Passive, resistive discontinuity. gamma = Vreflected / Vincident at the step.
    dt = _number(request, "round_trip_s", 0, 1e3, min_nonzero=1e-18)
    vf = _number(request, "velocity_factor", 1e-9, 1)
    z0 = _number(request, "z0_ohm", 1e-9, 1e12)
    gamma = _number(request, "reflection", -1, 1)
    return {
        "model": "lossless-line-single-real-reflection",
        "kind": ("open" if gamma == 1 else "short" if gamma == -1 else
                 "matched" if gamma == 0 else "mismatch"),
        "reflection": gamma,
        "round_trip_s": dt,
        "velocity_m_per_s": C_M_PER_S * vf,
        # No observed echo => no evidence of a location, not a zero-length line.
        "distance_m": C_M_PER_S * vf * dt / 2 if gamma else None,
        "load_ohm": None if gamma == 1 else z0 * (1 + gamma) / (1 - gamma),
    }


def _terminal(value):
    if (not isinstance(value, str) or not 1 <= len(value) <= 64
            or not value.isprintable() or value != value.strip()):
        raise ValueError("terminals must be nonempty, trimmed printable names up to 64 characters")
    return value


def _edge_resistance(edge, time_s):
    """DC snapshot. None is an open circuit; a short bypasses the entire edge.

    A closed edge uses resistance_ohm or a conductor sample from the materials
    model. contact_ohm is the series resistance of both ends combined. Optional
    open_windows_s contains nonoverlapping [start, end) intermittent breaks.
    """
    state = edge.get("state", "closed")
    if state not in ("closed", "open", "short"):
        raise ValueError("edge state must be closed, open or short")
    if "conductor" in edge:
        if "resistance_ohm" in edge:
            raise ValueError("use either conductor or resistance_ohm, not both")
        if __package__:
            from .material_properties import evaluate as sample
        else:
            from material_properties import evaluate as sample
        material = sample(edge["conductor"])
        if "resistanceOhm" not in material:
            raise ValueError("conductor requires a conductive material, lengthM and areaM2")
        r = _number(material, "resistanceOhm", 1e-9, 1e12)
    elif "resistance_ohm" in edge or state == "closed":
        r = _number(edge, "resistance_ohm", 0, 1e12, min_nonzero=1e-9)
    else:
        r = 0.0
    if "contact_ohm" in edge:
        r += _number(edge, "contact_ohm", 0, 1e12, min_nonzero=1e-9)
    if "open_windows_s" in edge:
        windows = edge["open_windows_s"]
        if (time_s is None or state != "closed" or not isinstance(windows, list)
                or not 1 <= len(windows) <= 64):
            raise ValueError("open_windows_s requires time_s, a closed edge and 1 to 64 intervals")
        previous_end = 0.0
        for pair in windows:
            if not isinstance(pair, list) or len(pair) != 2:
                raise ValueError("expected open_windows_s intervals [start, end)")
            interval = {"start_s": pair[0], "end_s": pair[1]}
            start = _number(interval, "start_s", previous_end, 1e12)
            end = _number(interval, "end_s", start, 1e12)
            if start >= end:
                raise ValueError("empty interruption interval")
            if start <= time_s < end:
                state = "open"
            previous_end = end
    return None if state == "open" else 0.0 if state == "short" else r


def _equivalent(source, target, edges, time_s):
    # Contract ideal shorts first; finite edges then form a conductance graph.
    parent = {}

    def root(node):
        while parent[node] != node:
            node = parent[node]
        return node

    resistors = []
    for edge in edges:
        if not isinstance(edge, dict) or edge.keys() - {
                "a", "b", "state", "resistance_ohm", "conductor", "contact_ohm", "open_windows_s"}:
            raise ValueError("invalid edge or unsupported edge parameter")
        a, b = _terminal(edge.get("a")), _terminal(edge.get("b"))
        parent.setdefault(a, a)
        parent.setdefault(b, b)
        if len(parent) > MAX_NODES:
            raise ValueError(f"maximum {MAX_NODES} terminals")
        r = _edge_resistance(edge, time_s)
        if r is None:
            continue
        if not r:
            parent[root(a)] = root(b)
        else:
            resistors.append((a, b, r))
    if source not in parent or target not in parent:
        raise ValueError("both measurement terminals must occur in edges")
    source, target = root(source), root(target)
    if source == target:
        return 0.0

    graph = {root(node): {} for node in parent}

    def connect(a, b, g):
        if a != b and g > 0:
            graph[a][b] = graph[b][a] = graph[a].get(b, 0.0) + g

    for a, b, r in resistors:
        connect(root(a), root(b), 1.0 / r)

    # Eliminate each internal node by KCL (star-mesh); parallel conductances
    # add. This retains bridge paths, unlike summing a shortest path's ohms.
    for node in sorted(graph.keys() - {source, target}):
        row = graph.pop(node)
        total = math.fsum(row.values())
        neighbors = list(row.items())
        for i, (a, ga) in enumerate(neighbors):
            del graph[a][node]
            for b, gb in neighbors[i + 1:]:
                connect(a, b, ga * gb / total)
    g = graph[source].get(target)
    return 1 / g if g else None


def _continuity(request):
    source, target = _terminal(request.get("source")), _terminal(request.get("target"))
    edges = request.get("edges")
    if not isinstance(edges, list) or not 1 <= len(edges) <= MAX_EDGES:
        raise ValueError(f"edges must contain 1 to {MAX_EDGES} connections")
    threshold = (_number(request, "threshold_ohm", 1e-9, 1e12)
                 if "threshold_ohm" in request else 10.0)
    time_s = _number(request, "time_s", 0, 1e12) if "time_s" in request else None
    resistance = _equivalent(source, target, edges, time_s)
    return {
        "model": "passive-dc-resistive-network",
        "kind": "open" if resistance is None else "short" if not resistance else "resistive",
        "resistance_ohm": resistance,
        "time_s": time_s,
        "threshold_ohm": threshold,
        "continuity": resistance is not None and resistance < threshold,
    }


def _gaussmeter(request):
    # Single-axis Hall response: https://www.ti.com/lit/an/slia086a/slia086a.pdf
    def vector(key, bound):
        values = request.get(key)
        if not isinstance(values, list) or len(values) != 3:
            raise ValueError(f"{key}: provide three Cartesian components")
        return [_number({key: x}, key, -bound, bound) for x in values]

    field = vector("field_t", 100)
    axis = vector("axis", 1e6)
    length = math.hypot(*axis)
    if length < 1e-15:
        raise ValueError("axis: zero or unresolved vector")
    axis = [x / length for x in axis]
    sensitivity = _number(request, "sensitivity_v_per_t", 1e-6, 1e6)
    full_scale = _number(request, "full_scale_t", 1e-12, 100)
    # The actual zero-field voltage and the stored zero are independent.
    vq = _number(request, "zero_field_v", -100, 100)
    zero = _number(request, "tare_v", -100, 100)
    projected = math.fsum(b * a for b, a in zip(field, axis))
    clipped = abs(projected) > full_scale
    raw = vq + sensitivity * max(-full_scale, min(full_scale, projected))
    # Avoid subtracting nearly equal voltages in a perfectly tared reading.
    reading = None if clipped else projected + (vq - zero) / sensitivity
    return {"model": "single-axis-linear-hall", "axis": axis, "projected_t": projected,
            "sensor_v": raw, "overrange": clipped, "reading_t": reading,
            "reading_gauss": None if clipped else 1e4 * reading}


def _rf_generator(request):
    # Matched available power refers to the unmodulated carrier, not total AM power.
    # https://web.stanford.edu/class/ee179/lectures/notes06.pdf
    carrier = _number(request, "carrier_hz", 1, 1e11)
    dbm = _number(request, "available_dbm", -200, 60)
    source = _number(request, "source_ohm", 1e-3, 1e9)
    load = _number(request, "load_ohm", 1e-3, 1e9)
    depth = _number(request, "am_depth", 0, 1) if "am_depth" in request else 0.0
    tone = _number(request, "tone_hz", 1e-6, 1e11) if "tone_hz" in request else None
    if bool(depth) != (tone is not None) or (tone and (tone >= carrier or carrier + tone > 1e11
                                                       or carrier + tone == carrier)):
        raise ValueError("single-tone AM requires 0 < fm < fc and fc + fm <= 100 GHz; CW has no tone")
    available = 1e-3 * 10 ** (dbm / 10)
    match = 4 * source * load / (source + load) ** 2
    power = available * match
    spectrum = [{"frequency_hz": carrier, "power_w": power}]
    if tone:
        side = power * (depth / 2) ** 2
        spectrum = [{"frequency_hz": carrier - tone, "power_w": side}, *spectrum,
                    {"frequency_hz": carrier + tone, "power_w": side}]
    total = math.fsum(x["power_w"] for x in spectrum)
    return {"model": "thevenin-cw-or-am-resistive-load", "spectrum": spectrum,
            "available_carrier_w": available, "delivery_ratio": match,
            "load_power_w": total, "load_dbm": 10 * math.log10(1000 * total),
            "load_rms_v": math.sqrt(total * load),
            "peak_envelope_v": math.sqrt(2 * power * load) * (1 + depth)}


def _curve_tracer(request):
    # Generic forward Shockley diode and enhancement MOS, not manufacturer fits.
    # https://eecs311.eecs.umich.edu/exam3/index_review.html
    # https://www.ee.buffalo.edu/faculty/whalen/public_html/ee312/Reports/ReportE5Diodes.PDF
    device = request.get("device")
    if device not in ("diode", "nmos"):
        raise ValueError("device must be diode or nmos")
    start = _number(request, "start_v", 0, 100)
    stop = _number(request, "stop_v", 0, 100)
    count = request.get("samples")
    if start >= stop or type(count) is not int or not 2 <= count <= 512:
        raise ValueError("need a rising forward sweep of 2..512 samples")
    limit = _number(request, "current_limit_a", 1e-12, 100)
    diode_keys = {"saturation_a", "ideality", "temperature_k"}
    mos_keys = {"gate_v", "threshold_v", "beta_a_per_v2"}
    if request.keys() & (mos_keys if device == "diode" else diode_keys):
        raise ValueError("parameters must match the selected device")
    if device == "diode":
        if __package__:
            from .electronics_models import K_B, Q_E
        else:
            from electronics_models import K_B, Q_E
        scale = _number(request, "saturation_a", 1e-30, 1)
        nvt = (_number(request, "ideality", 0.5, 5)
               * _number(request, "temperature_k", 1, 1000) * K_B / Q_E)
        # Determine compliance before evaluating the exponential, even at 100 V.
        ceiling = nvt * math.log1p(limit / scale)
        gates = [None]
    else:
        gates = request.get("gate_v")
        if not isinstance(gates, list) or not 1 <= len(gates) <= 16:
            raise ValueError("gate_v: specify 1..16 gate biases")
        gates = [_number({"v": x}, "v", 0, 100) for x in gates]
        if len(set(gates)) != len(gates):
            raise ValueError("gate biases must be distinct")
        threshold = _number(request, "threshold_v", 0, 100)
        beta = _number(request, "beta_a_per_v2", 1e-12, 1000)
    curves = []
    for gate in gates:
        points = []
        if gate is not None:
            overdrive = max(0.0, gate - threshold)
            # Stable smaller root of Id = beta * (Vov * Vds - Vds**2 / 2).
            ceiling = math.inf
            if limit < beta * overdrive**2 / 2:
                normalized = 2 * limit / beta
                ceiling = normalized / (overdrive + math.sqrt(max(0, overdrive**2 - normalized)))
        for i in range(count):
            command = stop if i == count - 1 else start + (stop - start) * i / (count - 1)
            actual = min(ceiling, command)
            limited = command > ceiling
            if limited:
                current = limit
            elif gate is None:
                current = scale * math.expm1(actual / nvt)
            else:
                v = min(actual, overdrive)
                current = beta * v * (overdrive - 0.5 * v)
            current = min(limit, current)
            points.append({"set_v": command, "voltage_v": actual, "current_a": current,
                           "power_w": current * actual, "limited": limited})
        curves.append({"gate_v": gate, "points": points})
    return {"model": "forward-dc-compliance", "device": device, "curves": curves,
            "current_limit_a": limit}


def _clamp(request):
    """Hall transducer yoke with user-specified flux transfer, not a series shunt."""
    currents = request.get("signed_currents_a")
    if not isinstance(currents, list) or not 1 <= len(currents) <= 64:
        raise ValueError("signed_currents_a: list 1..64, one signed current per pass through the jaws")
    enclosed = math.fsum(_number({"i": x}, "i", -1e5, 1e5) for x in currents)
    transfer = _number(request, "transfer_t_per_a", 1e-9, 1)
    response = _gaussmeter(dict(request, axis=[0, 0, 1], field_t=[0, 0, transfer * enclosed]))
    return {"model": "hall-clamp-signed-sum", "enclosed_a": enclosed,
            "reading_a": None if response["overrange"] else response["reading_t"] / transfer,
            "overrange": response["overrange"], "sensor_v": response["sensor_v"]}


def _lux(request):
    # Candela already includes photopic weighting. The scalar below represents
    # residual sensor mismatch for that source spectrum, not another V(lambda).
    # https://www.nist.gov/publications/photometry-chapter-handbook-visual-optics
    intensity = _number(request, "intensity_cd", 0, 1e12)
    distance = _number(request, "distance_m", 1e-6, 1e9)
    angle = _number(request, "incidence_deg", 0, 180)
    response = (_number(request, "relative_response", 0, 2)
                if "relative_response" in request else 1.0)
    ideal = 0.0 if angle >= 90 else intensity * math.cos(math.radians(angle)) / distance**2
    return {"model": "point-source-cosine", "illuminance_lux": ideal,
            "reading_lux": ideal * response}


def _sound(request):
    # Flat/Z weighting; sample values are acoustic pressure relative to ambient.
    # https://www.osha.gov/otm/section-3-health-hazards/chapter-5
    pressure = request.get("pressure_pa")
    if not isinstance(pressure, list) or not 2 <= len(pressure) <= 65536:
        raise ValueError("pressure_pa: expected 2..65536 equally spaced samples")
    frequency = _number(request, "sample_rate_hz", 1, 1e7)
    values = [_number({"p": x}, "p", -1e6, 1e6) for x in pressure]
    rms = math.hypot(*values) / math.sqrt(len(values))
    return {"model": "sound-level-flat", "weighting": "Z", "duration_s": len(values)/frequency,
            "pressure_rms_pa": rms, "reference_pa": 20e-6, "silence": not rms,
            "lz_eq_db": 20 * math.log10(rms / 20e-6) if rms else None}


def _tach(request):
    times = request.get("pulse_times_s")
    ppr = request.get("pulses_per_rev")
    gate = _number(request, "gate_s", 1e-6, 1e5)
    clock = _number(request, "clock_hz", 1, 1e9)
    if (not isinstance(times, list) or len(times) > 65536 or type(ppr) is not int
            or not 1 <= ppr <= 1_000_000 or gate * clock < 1):
        raise ValueError("need <=65536 pulses, 1..1000000 pulses/rev and >=1 tick per gate")
    ticks = []
    for time in times:
        t = _number({"time": time}, "time", 0, gate)
        tick = math.floor(t * clock)
        if t >= gate or (ticks and tick <= ticks[-1]):
            raise ValueError("pulse times must be strictly ordered and resolvable in the [0, gate) interval")
        ticks.append(tick)
    resolution = 60 / (ppr * gate)
    intervals = [b - a for a, b in zip(ticks, ticks[1:])]
    # A longer interval is an observation, not proof of which pulse was lost.
    return {"model": "pulse-count-and-period", "pulse_count": len(ticks),
            "resolution_rpm": resolution, "gated_rpm": resolution * len(ticks),
            "period_rpm": 60 * clock * len(intervals) / (ppr * sum(intervals)) if intervals else None,
            "longest_interval_s": max(intervals) / clock if intervals else None,
            "below_gate_resolution": not ticks}


def _infrared(request):
    # Bolometric gray bodies, no atmospheric loss. Mix radiances, not temperatures.
    # https://www.flir.com/globalassets/imported-assets/document/flir-ex-series-user-manual.pdf
    background = _number(request, "background_c", -273.14, 5000)
    emissivity = _number(request, "emissivity", 0.01, 1)
    setting = _number(request, "assumed_emissivity", 0.01, 1)
    ambient4 = (background + 273.15)**4

    def radiance(sample):
        temp = _number({"temperature_c": sample}, "temperature_c", -273.14, 5000)
        return emissivity * (temp + 273.15)**4 + (1 - emissivity) * ambient4

    def reading(energy):
        t4 = (energy - (1 - setting) * ambient4) / setting
        return t4**0.25 - 273.15 if t4 >= 0 else None

    if request["mode"] == "ir_spot":
        distance = _number(request, "distance_m", 1e-6, 1e6)
        ratio = _number(request, "distance_to_spot", 0.1, 1e4)
        target = _number(request, "target_diameter_m", 1e-9, 1e6)
        spot = distance / ratio
        fraction = min(1.0, (target / spot)**2)
        temp = reading(fraction * radiance(request.get("temperature_c")) + (1 - fraction) * ambient4)
        return {"model": "centered-gray-disc", "spot_diameter_m": spot, "fill": fraction,
                "reading_c": temp, "invalid_calibration": temp is None}
    grid = request.get("grid_c")
    n = request.get("binning", 1)
    if (not isinstance(grid, list) or not 2 <= len(grid) <= 64 or not isinstance(grid[0], list)
            or not 2 <= len(grid[0]) <= 64 or type(n) is not int or not 1 <= n <= 64
            or any(not isinstance(row, list) or len(row) != len(grid[0]) for row in grid)
            or len(grid) % n or len(grid[0]) % n):
        raise ValueError("thermal camera requires a rectangular 2..64 by 2..64 grid and exact integral binning")
    pixels = [[reading(math.fsum(radiance(v) for row in grid[y:y+n] for v in row[x:x+n]) / n**2)
               for x in range(0, len(grid[0]), n)] for y in range(0, len(grid), n)]
    return {"model": "graybody-grid", "width": len(pixels[0]), "height": len(pixels),
            "image_c": pixels, "invalid_pixels": sum(v is None for row in pixels for v in row)}


def _p8_preview(scope, cycles, sign):
    """Check the displayed, rounded preview, not the complete acquisition buffer."""
    views = [scope.get(name + "_trace") for name in ("ch1", "ch2", "math")]
    if not all(isinstance(v, list) and 32 <= len(v) <= 4096 for v in views):
        return False
    n = len(views[0])
    if (any(len(v) != n for v in views) or n > scope["record_length"]
            or not 1.98 <= cycles <= n / 16
            or any(type(v) not in (int, float) or not -1e4 <= v <= 1e4
                   for view in views for v in view)):
        return False
    # The native preview rounds each trace independently to 4 decimals.
    if any(abs(a + sign * b - m) > 0.000151 for a, b, m in zip(*views)):
        return False

    # Fit constant + cosine + sine at the reported frequency. Center the basis
    # too: the timebase need not span an integer number of cycles.
    def centered(v):
        mean = math.fsum(v) / n
        return [value - mean for value in v]

    def dot(a, b):
        return math.fsum(x * y for x, y in zip(a, b))

    angles = [math.tau * cycles * i / n for i in range(n)]
    c = centered([math.cos(a) for a in angles])
    s = centered([math.sin(a) for a in angles])
    cc, ss, cs = dot(c, c), dot(s, s), dot(c, s)
    det = cc * ss - cs * cs
    if det <= 1e-9:
        return False
    phases = []
    for name, view in zip(("ch1", "ch2", "math"), views):
        v = centered(view)
        vc, vs = dot(v, c), dot(v, s)
        a, b = (ss * vc - cs * vs) / det, (cc * vs - cs * vc) / det
        vpp = scope["math_span" if name == "math" else name + "_vpp"]
        if not math.isclose(2 * math.hypot(a, b), vpp, rel_tol=.025):
            return False
        residual = [value - a * x - b * y for value, x, y in zip(v, c, s)]
        if math.sqrt(dot(residual, residual) / n) > .025 * vpp:
            return False
        phases.append(math.degrees(math.atan2(-b, a)))
    delta = phases[1] - phases[0] - scope["phase_21_deg"]
    return abs(math.remainder(delta, 360)) <= 2.0


def _el2110_scope_math(request):
    """EL2110 P8: assess a native acquisition, not the identity of a physical setup."""
    if __package__:
        from .tec_bom import report
    else:
        from tec_bom import report

    part = request.get("part")
    feedback = request.get("feedback", "learn")
    capture = request.get("capture")
    if part not in ("A", "B") or feedback not in ("learn", "exam"):
        raise ValueError("part A/B and feedback learn/exam required")
    if not isinstance(capture, dict) or not isinstance(capture.get("scope"), dict):
        raise ValueError("native capture object with scope required")
    scope = capture["scope"]
    b = part == "B"
    source = report(course="EL2110", practice=8, details=True)

    def single(term, parameter):
        values = [item.get("parameters", {}).get(parameter)
                  for item in source["items"] if item["term"] == term]
        if len(values) != 1 or type(values[0]) not in (int, float) or not 0 < values[0] < 1e12:
            raise ValueError("invalid P8 bill of materials")
        return values[0]

    r, c = single("resistor", "resistanceOhm"), single("capacitor", "capacitanceF")
    f = 10000.0
    x = math.tau * f * r * c
    gain = 1 / x if b else 1 / math.hypot(1, x)
    phase = -90.0 if b else -math.degrees(math.atan(x))
    target_1 = 10.0 if b else 20.0
    target_math = target_1 * (math.hypot(1, gain) if b else x * gain)

    def finite(*names):
        return all(type(scope.get(k)) in (float, int) and -1e12 <= scope[k] <= 1e12
                   for k in names)

    def matches(**expected):
        return all(type(scope.get(k)) is type(v) and scope[k] == v for k, v in expected.items())

    checks = {}
    checks["acquisition"] = (capture.get("ok") is True and
        matches(ch1_on=True, ch2_on=True, ch1_connected=True, ch2_connected=True,
                aliased=False, xy_mode=False, fft_on=False))
    checks["probes"] = (matches(probe1="10x", probe2="10x", coupling1=1, coupling2=1)
        and finite("screen_attn1", "screen_attn2", "vdiv1", "vdiv2")
        and scope["screen_attn1"] == scope["screen_attn2"] == 10
        and scope["vdiv1"] == scope["vdiv2"] == 5)
    checks["math"] = matches(math_unit="V", math_mode=2 if b else 1,
                             math_a=1, math_b=2, invert1=False, invert2=b, earth_isolated=b)
    timing = (finite("dt", "sdiv", "ch1_freq", "sample_rate_hz")
              and type(scope.get("record_length")) is int and 32 <= scope["record_length"] <= 100_000_000
              and scope["dt"] > 0 and scope["sdiv"] > 0
              and math.isclose(scope["sample_rate_hz"] * scope["dt"], 1.0, rel_tol=.001)
              and math.isclose(scope["record_length"] * scope["dt"], 10 * scope["sdiv"], rel_tol=.001)
              and abs(scope["ch1_freq"] - f) <= .02 * f)
    cycles = scope["ch1_freq"] * scope["record_length"] * scope["dt"] if timing else 0
    checks["timebase"] = timing and cycles >= 1.995
    values = finite("ch1_vpp", "ch2_vpp", "phase_21_deg")
    checks["input"] = finite("ch1_vpp") and abs(scope["ch1_vpp"] - target_1) <= target_1 * (.03 if b else .025)
    checks["transfer"] = (checks["input"] and values and abs(scope["phase_21_deg"] - phase) <= 3
        and (abs(scope["ch2_vpp"] - target_1 * gain) <= .03 * target_1 * gain if b
             else abs(scope["ch2_vpp"] / scope["ch1_vpp"] - gain) <= max(.03, .035 * gain)))
    checks["math_amplitude"] = (checks["math"] and finite("math_span")
        and abs(scope["math_span"] - target_math) <= target_math * (.03 if b else .05))
    checks["preview"] = (checks["math_amplitude"] and values and checks["timebase"]
                         and _p8_preview(scope, cycles, 1 if b else -1))
    cursor = matches(cursors_on=True, cursor_status="valid", cursor_mode="BOTH",
                     cursor_unit="V", cursor_source="MATH")
    checks["cursor_time"] = (checks["timebase"] and cursor
        and finite("cursor_dt", "cursor_freq_hz", "cx1_div", "cx2_div")
        and math.isclose(scope["cursor_freq_hz"] * abs(scope["cursor_dt"]), 1., rel_tol=.001)
        and max(abs(scope["cx1_div"]), abs(scope["cx2_div"])) <= 5
        and abs(abs(scope["cursor_dt"]) * scope["ch1_freq"] - 1) <= .02
        and math.isclose(scope["cursor_dt"],
                         (scope["cx2_div"] - scope["cx1_div"]) * scope["sdiv"],
                         rel_tol=.001, abs_tol=1e-9))
    checks["cursor_math"] = (checks["preview"]
        and cursor and finite("cursor_delta", "cursor_dv", "cy1_div", "cy2_div", "math_vdiv", "math_y")
        and math.isclose(scope["cursor_delta"], scope["cursor_dv"], abs_tol=.00011)
        and max(abs(scope["cy1_div"]), abs(scope["cy2_div"])) <= 4
        and scope["math_vdiv"] > 0
        and math.isclose(scope["cursor_dv"],
                         (scope["cy2_div"] - scope["cy1_div"]) * scope["math_vdiv"],
                         rel_tol=.001, abs_tol=.00011)
        and abs(abs(scope["cursor_dv"]) - scope["math_span"]) <= .03 * scope["math_span"])
    if checks["cursor_math"]:
        # Match each horizontal cursor to the displayed peak, not just the
        # difference. Allow preview decimation and manual positioning error.
        limits = sorted((scope[k] - scope["math_y"]) * scope["math_vdiv"]
                        for k in ("cy1_div", "cy2_div"))
        preview = scope["math_trace"]
        checks["cursor_math"] = all(abs(a - v) <= .03 * scope["math_span"]
                                     for a, v in zip(limits, (min(preview), max(preview))))
    out = {"course": "EL2110", "practice": 8, "part": part, "feedback": feedback,
           "model": "rc-scope-capture-review", "passed": all(checks.values()),
           "passedChecks": sum(checks.values()), "totalChecks": len(checks),
           "emptyBenchVerified": False, "exportsVerified": False,
           "referenceParityVerified": False}
    if feedback == "learn":
        hints = {
            "acquisition": "Compruebe ambos canales, la conexión, el modo temporal y el aliasing.",
            "probes": "Use sondas y atenuación 10x, acoplamiento AC y 5 V/div en ambos canales.",
            "math": ("Active aislamiento virtual, invierta solo CH2 y sume CH1 + CH2."
                     if b else "Mida CH1 − CH2 en voltios sin invertir canales."),
            "timebase": "Muestre dos ciclos de 10 kHz como mínimo; pruebe 20 µs/div.",
            "input": "Mida 10 Vpp en CH1." if b else "Mida 10 V pico en CH1, no 10 Vpp.",
            "transfer": "Revise el desfase y la relación de amplitudes de la red RC.",
            "math_amplitude": "Contraste la excursión de Math con la suma o resta fasorial.",
            "preview": "Confirme que las tres trazas proceden de la misma adquisición senoidal.",
            "cursor_time": "Separe los cursores verticales un período.",
            "cursor_math": "Seleccione MATH como fuente y sitúe los cursores en ambos extremos de la traza.",
        }
        out.update(checks=checks, hints=[hints[k] for k, v in checks.items() if not v],
                   guideSha256=source["documents"]["P08"]["sha256"],
                   nominal={"resistanceOhm": r, "capacitanceF": c, "frequencyHz": f,
                            "ch1Vpp": target_1, "gain": gain, "phaseDeg": phase,
                            "mathVpp": target_math, "periodS": 1/f})
    return out


def _lm3914_connections(state):
    """Recognize the native five-terminal macro by nets, not by component IDs."""
    import re

    psu, dmm = state.get("psu"), state.get("dmm")
    parts, wires = state.get("comps"), state.get("wires")
    if not (isinstance(psu, dict) and isinstance(dmm, dict)
            and isinstance(parts, list) and len(parts) in (5, 6)
            and isinstance(wires, list) and 2 <= len(wires) <= 512):
        raise ValueError("expected native project: PSU, DMM, LM3914, 3 resistors, capacitor and wires")
    if (any(psu.get(k) is not True for k in ("on", "ch2_on"))
            or type(psu.get("mode")) is not int or psu["mode"] != 0
            or dmm.get("mode") != "DCV" or dmm.get("hold") is not False
            or dmm.get("rel") is not False):
        raise ValueError("independent PSU outputs and live DMM in DCV required")

    # Match rawNetOfEndpoint (lab_circuit.cpp) and bounds in breadboard_verify.h.
    occupied, parents = set(), {}
    terminals = {"PSU_CH1_POS", "PSU_CH1_NEG", "PSU_CH2_POS", "PSU_CH2_NEG"}

    connected_sources = set()

    def contact(endpoint, *, terminal=False, probe=False):
        if not isinstance(endpoint, str):
            raise ValueError("missing endpoint")
        if terminal:
            endpoint = {"PSU_POS": "PSU_CH1_POS", "PSU_NEG": "PSU_CH1_NEG"}.get(endpoint, endpoint)
            if endpoint in terminals:
                connected_sources.add(endpoint)
                return endpoint
        match = re.fullmatch(r"(H|RAIL):(0|[1-9][0-9]?):(0|[1-9][0-9]?)", endpoint)
        if not match:
            raise ValueError("unknown or malformed breadboard endpoint")
        kind, col, row = match.groups()
        col, row = int(col), int(row)
        if col >= (20 if kind == "H" else 8) or row >= 63:
            raise ValueError("breadboard endpoint out of range")
        if not probe:
            if endpoint in occupied:
                raise ValueError("two terminals cannot occupy the same physical hole")
            occupied.add(endpoint)
        return (kind, col // 5, row) if kind == "H" else (kind, col, row // 21)

    def root(key):
        while key in parents:
            key = parents[key]
        return key

    ids = set()
    for obj in wires + parts:
        if (not isinstance(obj, dict) or not isinstance(obj.get("id"), str)
                or not obj["id"].strip() or obj["id"] in ids):
            raise ValueError("missing or duplicate component/wire ID")
        ids.add(obj["id"])
    for wire in wires:
        if wire.get("failure") or wire.get("lifted") or any(wire.get(k) for k in ("pin_a_disc", "pin_b_disc")):
            raise ValueError("open wire outside project")
        a, b = (root(contact(wire.get(k), terminal=True)) for k in ("a", "b"))
        if a == b:
            raise ValueError("redundant wire outside project topology")
        parents[a] = b

    def pin(obj, name):
        return root(contact(obj.get(name)))

    signal, ground = (root(k) for k in ("PSU_CH2_POS", "PSU_CH2_NEG"))
    if (dmm.get("low_jack", False) is not False or
            tuple(root(contact(dmm.get(k), probe=True)) for k in ("probe_r", "probe_b")) != (signal, ground)):
        raise ValueError("DMM does not measure CH2")
    resistors, caps, chips, cells = [], [], [], []
    for part in parts:
        if (part.get("pin_a_disc") is not False or part.get("pin_b_disc") is not False
                or part.get("failure") != "" or part.get("lifted") != ""):
            raise ValueError("disconnected, damaged or incomplete part")
        kind = part.get("kind")
        if kind == "R":
            resistors.append(part)
        elif kind == "CP":
            caps.append(part)
        elif kind == "LM3914":
            chips.append(part)
        elif kind == "BATTERY":
            cells.append(part)
        else:
            raise ValueError("unsupported part in optical meter")
    if (len(resistors), len(caps), len(chips)) != (3, 1, 1):
        raise ValueError("expected exactly one LM3914 macro, one polarized capacitor and three resistors")
    if len(cells) > 1 or psu.get("ch1_on") is not (len(cells) == 0):
        raise ValueError("use CH1 or one battery, not both")
    if cells:
        if connected_sources & {"PSU_CH1_POS", "PSU_CH1_NEG"} or pin(cells[0], "b") != ground:
            raise ValueError("battery requires CH1 unplugged and common CH2 return")
        supply = pin(cells[0], "a")
    else:
        if root("PSU_CH1_NEG") != ground:
            raise ValueError("missing common CH1/CH2 return")
        supply = root("PSU_CH1_POS")
    cap, chip = caps[0], chips[0]
    if (pin(cap, "a"), pin(cap, "b")) != (supply, ground):
        raise ValueError("incorrect decoupling capacitor connection or polarity")
    node_in, node_low, node_high, ref, adj = (pin(chip, k) for k in "abcde")
    if (node_low != ground or node_high != supply
            or len({signal, ground, supply, node_in, ref, adj}) != 6):
        raise ValueError("incorrect LM3914 supply, ground, short or merged reference")
    roles = {frozenset((signal, node_in)): "protection",
             frozenset((ref, adj)): "r1", frozenset((adj, ground)): "r2"}
    measured = {}
    for part in resistors:
        role = roles.get(frozenset((pin(part, "a"), pin(part, "b"))))
        if role is None or role in measured:
            raise ValueError("incorrect resistor topology")
        measured[role] = _number(part, "actual", 1, 1e9)
    if any(root(key) not in {signal, ground, supply, node_in, ref, adj} for key in parents):
        raise ValueError("unconnected wire group outside project")
    if _number(chip, "param2", 0, 1) != 1 or _number(chip, "nominal", .01, 100) != 10:
        raise ValueError("project expects the 10 V bar-mode macro")
    return measured, cap, cells[0] if cells else None


def _el2110_lm3914(request):
    """TI SNVS761B pp. 3–4, 9: untrimmed reference and internal ladder loading."""
    state = request.get("state")
    if not isinstance(state, dict):
        raise ValueError("native project state required")
    values, cap, cell = _lm3914_connections(state)
    psu = state["psu"]
    if cell:
        # Open-circuit upper bound only. Connection and a nominal rating do not
        # constitute a working-point measurement of a battery under LED load.
        vs = _number(cell, "nominal", 0, 15)
        current_limit = _number(cell, "rating_a", .050001, 100)
        source = {"kind": "BATTERY", "openCircuitV": vs, "measured": False,
                  "internalOhm": _number(cell, "param2", .001001, 1e6)}
    else:
        vs = _number(psu, "voltage", 3, 20)
        current_limit = _number(psu, "ilimit", 1e-6, 10)
        source = {"kind": "CH1", "setpointV": vs, "measured": False}
    vin = _number(psu, "ch2_voltage", 0, 20)
    _number(psu, "ch2_ilimit", 1e-6, 10)
    capacitance = _number(cap, "actual", 1e-12, 1)
    cap_rating = _number(cap, "rating_v", 1, 1e4)
    r1, r2 = values["r1"], values["r2"]

    def scenario(vbg, iadj, divider):
        vref = vbg * (1 + r2 / r1) + iadj * r2
        load = vbg / r1 + vref / divider
        margin = vs - 1.5 - vref
        valid = cell is None and margin >= 0 and .0001 <= load <= .004 and vin <= vs - 1.5
        # Do not predict output current or LED count outside the reference domain.
        thresholds = [vref * i / 10 for i in range(1, 11)] if valid else []
        current = 10 * load if valid else None
        return {"bandgapV": vbg, "adjustA": iadj, "ladderOhm": divider, "referenceDemandV": vref,
                "headroomV": margin, "referenceLoadA": load, "inReferenceDomain": valid,
                "approxCurrentPerLedA": current, "idealThresholdsV": thresholds,
                "idealLitAtSetpoint": sum(vin >= v for v in thresholds) if valid else None,
                "limitCoversTenLedSinksOnly": current_limit >= 10 * current if valid else None}

    typical = scenario(1.28, 75e-6, 12000)
    high = scenario(1.34, 120e-6, 8000)
    target_r2 = (10 - 1.28) / (1.28 / r1 + 75e-6)
    checks = {"voltageSetpoints": abs(vs - 12) <= .05 and abs(vin - 5.5) <= .05,
              "protection": abs(values["protection"] - 39000) <= 1950,
              "decoupling": abs(capacitance - 10e-6) <= 2e-6 and cap_rating >= max(25., vs),
              "typicalReference": typical["inReferenceDomain"]
                                   and abs(typical["referenceDemandV"] - 10) <= .2,
              "highReferenceDomain": high["inReferenceDomain"]}
    return {"course": "EL2110", "project": 1, "model": "lm3914-native-macro-review",
            "source": "https://www.ti.com/lit/ds/symlink/lm3914.pdf", "pages": [3, 4, 9],
            "macroConnectivityVerified": True, "resistanceOhm": values, "checks": checks,
            "supply": source,
            "nominalWithoutAdjustmentV": 1.25 * (1 + r2 / r1),
            "typical": typical, "highDemandScenario": high,
            "estimatedR2For10VTypicalOhm": target_r2,
            "maxBiasDropV": values["protection"] * 100e-9,
            "discreteLedWiringVerified": False, "thermalVerified": False,
            "emptyBenchVerified": False, "referenceParityVerified": False,
            "scope": "Five aggregated terminals; no individual LED nets or thermal certification. "
                     "Estimates use PSU setpoints or open-circuit battery voltage, not measurements. "
                     "Battery headroom is an upper bound; regulation under load is unverified. "
                     "The high-demand case is a sensitivity check, not a guaranteed operating point."}


_MODES = {
    "el2110_scope_math": (_el2110_scope_math, {"part", "capture", "feedback"}),
    "el2110_lm3914": (_el2110_lm3914, {"state"}),
    "current_clamp": (_clamp, {"signed_currents_a", "transfer_t_per_a", "sensitivity_v_per_t",
                               "full_scale_t", "zero_field_v", "tare_v"}),
    "luxmeter": (_lux, {"intensity_cd", "distance_m", "incidence_deg", "relative_response"}),
    "sound_meter": (_sound, {"pressure_pa", "sample_rate_hz"}),
    "tachometer": (_tach, {"pulse_times_s", "pulses_per_rev", "gate_s", "clock_hz"}),
    "ir_spot": (_infrared, {"temperature_c", "background_c", "emissivity", "assumed_emissivity",
                            "distance_m", "distance_to_spot", "target_diameter_m"}),
    "thermal_camera": (_infrared, {"grid_c", "background_c", "emissivity", "assumed_emissivity", "binning"}),
    "gaussmeter": (_gaussmeter, {"field_t", "axis", "sensitivity_v_per_t", "full_scale_t",
                                 "zero_field_v", "tare_v"}),
    "rf_generator": (_rf_generator, {"carrier_hz", "available_dbm", "source_ohm", "load_ohm",
                                     "am_depth", "tone_hz"}),
    "curve_tracer": (_curve_tracer, {"device", "start_v", "stop_v", "samples", "current_limit_a",
                                     "saturation_a", "ideality", "temperature_k", "gate_v",
                                     "threshold_v", "beta_a_per_v2"}),
    "lcr": (_lcr, {"frequency_hz", "real_ohm", "imag_ohm"}),
    "tdr": (_tdr, {"round_trip_s", "velocity_factor", "z0_ohm", "reflection"}),
    "continuity": (_continuity, {"source", "target", "edges", "threshold_ohm", "time_s"}),
}


def evaluate(request: dict) -> dict:
    """Return strict JSON data; mode selects a single explicit idealization."""
    try:
        if not isinstance(request, dict) or not isinstance(request.get("mode"), str):
            raise ValueError("an object with a mode is required")
        mode = request["mode"]
        if mode not in _MODES:
            raise ValueError("mode must be one of " + ", ".join(sorted(_MODES)))
        run, keys = _MODES[mode]
        if request.keys() - keys - {"mode"}:
            raise ValueError(f"unsupported {mode} parameter")
        return {"ok": True, "mode": mode, **run(request)}
    except ValueError as exc:
        return {"ok": False, "error": str(exc)}
