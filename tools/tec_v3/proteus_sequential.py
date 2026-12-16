"""Settled, three-valued CD4013B half-flops on explicit Proteus DSN nets.

simulate() takes the overlay returned by circuit_interchange.import_project()
or reload_project(). A frame is {"t_ns": int, "drives": {"instance": 0|1|"X"}}.
Each frame is a snapshot: missing sources revert to the overlay stimulus or X.
No model DLLs, scripts, implicit wiring or guessed supply / control levels.

Reference: TI SCHS023E, Table 1 and sections 6.3, 6.6.
https://www.ti.com/lit/ds/symlink/cd4013b.pdf
"""
from itertools import product
from math import ceil

import circuit_interchange as ci


REFERENCE = "https://www.ti.com/lit/ds/symlink/cd4013b.pdf"
X = "X"
PINS = {"CLK", "D", "S", "R", "Q", "$Q$"}
# VDD: setup, clock width, asynchronous width, guaranteed frequency (MHz),
#      max clock-Q, max async-Q, max output transition. Time units: ns.
PROFILES = {5: (40, 140, 180, 3.5, 300, 400, 200),
            10: (20, 60, 80, 8, 130, 170, 100),
            15: (15, 40, 50, 12, 90, 120, 80)}


def timing(vdd):
    """Stricter than a pulse-width check: wait for settled output + next setup.

    Not a continuous-time waveform model. Do not interpolate unspecified rails
    or treat typical speeds as guaranteed. Guard applies to every frame, even
    if it contains only a data change. No external gate delays are modeled.
    """
    ci.require(type(vdd) in (int, float) and vdd in PROFILES, "VDD profile must be 5, 10 or 15 V")
    setup, clk, async_width, mhz, clock_q, async_q, transition = PROFILES[vdd]
    hold = 5
    minimum = max(clk, async_width, hold, ceil(500 / mhz), max(clock_q, async_q) + transition + setup)
    return {"vdd_V": vdd, "setup_ns": setup, "hold_ns": hold, "clock_width_ns": clk,
            "set_reset_width_ns": async_width, "clock_limit_MHz": mhz,
            "max_clock_q_ns": clock_q, "max_async_q_ns": async_q,
            "max_output_transition_ns": transition, "minimum_frame_ns": minimum,
            "dynamic_reference": "TI SCHS023E 6.6, 25 C, 50 pF, 20 kOhm"}


def _alternatives(value):
    return (0, 1) if value == X else (value,)


def _step(previous, old_clock, inputs):
    """Meet all possible Table 1 results independently for Q and /Q.

    X in a *signal* represents both possible values; X in a *table row*
    means the row ignores that input. A simultaneous S+R release cannot
    establish a retained bit. An uncertain edge must not clock in a sure bit
    unless the possible hold and capture cases actually agree.
    """
    outcomes = set()
    for s, r, clk0, clk1 in product(*map(_alternatives,
                                         (inputs["S"], inputs["R"], old_clock, inputs["CLK"]))):
        if s or r:
            outcomes.add((s, r))  # while S=R=1 both outputs are high
        elif clk0 == 0 and clk1 == 1:
            d = inputs["D"]
            outcomes.add((d, 1-d) if d != X else (X, X))
        else:
            # A partial pair (1,X) or (X,1) can include the forbidden
            # double-high state. Its uncontrolled release is also uncertain.
            outcomes.add(previous if previous in ((1, 0), (0, 1)) else (X, X))
    return tuple(col[0] if len(set(col)) == 1 else X for col in zip(*outcomes))


def _partition(pin_map):
    """Replace only exact, directly clocked 4013 halves by two state sources.

    A clock or asynchronous pin derived from combinational feedback would
    require an event scheduler. Leave such devices opaque rather than silently
    sampling an edge triggered by another output in the same frame.
    """
    sources = {key: part["nets"]["Q0"] for key, part in pin_map.items()
               if part["model"] == "LOGICSTATE" and set(part["nets"]) == {"Q0"}}
    direct = set(sources.values()) | {None}
    logic, ff, blocked = {}, {}, {}
    for key, part in pin_map.items():
        pins = part["nets"]
        if part["model"] == "4013":
            if set(pins) != PINS:
                blocked[key] = "unrecognized_pin_set"
            elif any(pins[p] not in direct for p in ("S", "R", "CLK")):
                blocked[key] = "derived_or_undriven_control"
            else:
                ff[key] = pins
                for idx, out in enumerate(("Q", "$Q$")):
                    # Tuple IDs cannot collide with string DSN instance IDs.
                    logic[key, idx] = {"model": "LOGICSTATE", "nets": {"Q0": pins[out]}}
                continue
        logic[key] = part
    return sources, logic, ff, blocked


def _settle(logic, state, drives):
    external = {key: bit for key, bit in drives.items() if bit != X}
    for key, pair in state.items():
        for i, bit in enumerate(pair):
            if bit != X:
                external[key, i] = bit
    return ci.propagate(logic, external)


def _inputs(nets, pins):
    return {name: nets.get(pins[name], X) for name in ("CLK", "D", "S", "R")}


def simulate(overlay, frames, *, vdd=5):
    """Sample all halves from the same pre-edge state, then settle together.

    Only the measured explicit graph from the existing neutral importer is
    used. To verify against the original bytes first, use ci.reload_project().
    Result states are internal Q and /Q; external probes respect contention.
    """
    profile = timing(vdd)
    ci.require(overlay.get("schema") == ci.SCHEMA and overlay["source"]["format"] == "pdsprj",
               "expected a Proteus circuit overlay")
    # Re-derive any edits rather than trusting a cached result or pin map.
    view = ci.edit(overlay, [])["view"]
    pins = view["pin_map"]
    ci.require(isinstance(frames, list) and 0 < len(frames) <= 4096 and
               len(frames) * len(pins) <= 250000, "invalid frame count or workload")
    sources, logic, ff, blocked = _partition(pins)
    ci.require(ff, "no supported directly-clocked 4013 halves")
    state = {key: (X, X) for key in ff}
    prior = {key: dict.fromkeys(("CLK", "D", "S", "R"), X) for key in ff}
    trace = []
    for frame in frames:
        ci.require(isinstance(frame, dict) and set(frame) == {"t_ns", "drives"}, "frame fields")
        t, drives = frame["t_ns"], frame["drives"]
        ci.require(type(t) is int and 0 <= t <= 10**15, "non-negative integer nanoseconds required")
        ci.require(not trace or t - trace[-1]["t_ns"] >= profile["minimum_frame_ns"],
                   "frame interval violates conservative settlement guard")
        ci.require(isinstance(drives, dict) and all(
            key in sources and (bit == X or (type(bit) is int and bit in (0, 1)))
            for key, bit in drives.items()), "expected LOGICSTATE IDs with 0/1/X")
        actual = {**view["drives"], **drives}
        before = _settle(logic, state, actual)["known_nets"]
        next_state, sampled = {}, {}
        for key, device in ff.items():
            data = sampled[key] = _inputs(before, device)
            previous = prior[key]
            # Stable data in the preceding frame satisfies the setup guard.
            # Simultaneous changes cannot be ordered from a snapshot.
            if trace and previous["CLK"] == 0 and data["CLK"] == 1 and 1 not in (data["S"], data["R"]):
                ci.require(data["D"] == previous["D"], "data setup violation on rising edge")
                ci.require(all(previous[p] == data[p] for p in ("S", "R")),
                           "ambiguous asynchronous release on rising edge")
            next_state[key] = _step(state[key], previous["CLK"], data)
        state = next_state
        after = _settle(logic, state, actual)
        prior = {key: _inputs(after["known_nets"], device) for key, device in ff.items()}
        trace.append({"t_ns": t, "drives": actual, "sampled_inputs": sampled,
                      "settled_outputs": {key: {"Q": q, "$Q$": nq} for key, (q, nq) in state.items()},
                      "settled_probes": after["probes"]})
    return {"schema": "tec.proteus-cd4013/1", "source": dict(overlay["source"]),
            "overlay_sha256": ci.digest(ci.encoded(overlay)),
            "scope": "explicit_nets_settled_cd4013_halves_only",
            "reference": REFERENCE, "reference_sections": ["Table 1", "6.3", "6.6"],
            "timing": profile, "half_count": len(ff), "unsupported_4013": blocked,
            "unconnected_inputs": {key: [pin for pin in ("CLK", "D", "S", "R") if device[pin] is None]
                                   for key, device in ff.items()},
            "opaque_devices": after["unresolved_devices"], "ambiguous_nets": after["ambiguous_nets"],
            "limits": ["unpowered_or_floating_inputs_not_inferred", "digital_snapshots_not_analog",
                       "no_slew_or_external_gate_delays", "no_generated_clock_events", "no_source_tool_parity"],
            "trace": trace}
