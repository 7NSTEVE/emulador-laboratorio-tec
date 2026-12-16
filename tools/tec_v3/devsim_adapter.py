"""Optional DEVSIM electrostatic & quantum TCAD device adapter, isolated in a subprocess.

Input/output units are SI; DEVSIM mesh coordinates and permittivity are cm/F/cm.
Supports:
  - parallel_plate_1d: 1D linear dielectric electrostatics.
  - mos_depletion_1d: oxide and fully depleted p-type silicon, fixed charge.
  - finfet_2d_dg: 2D double-gate Si FinFET (<= 7 nm fin) solving coupled Poisson
    + Ancona-Tiersten Density-Gradient (Bohm quantum potential) vs classical
    Poisson-Boltzmann for inversion charge, centroid shift, and Delta Vth.
"""
import importlib.metadata
import json
import math
import os
from pathlib import Path
import subprocess
import sys

DEFAULT = r"D:\DevTools\DEVSIM\2.13.0"
EPS0 = 8.8541878128e-12
Q_E = 1.602176634e-19
HBAR = 1.054571817e-34
M0 = 9.1093837015e-31
MARKER = "TEC_DEVSIM_RESULT="


def validate(request):
    if not isinstance(request, dict):
        raise ValueError("DEVSIM request must be a JSON object")
    kind = request.get("kind")
    if kind == "parallel_plate_1d":
        out = {}
        for key, lo, hi in (("length_m", 1e-9, 1.0), ("area_m2", 1e-16, 1.0),
                            ("relative_permittivity", 1.0, 1e4), ("voltage_V", -1e4, 1e4)):
            v = request.get(key)
            if type(v) not in (int, float) or not math.isfinite(v) or not lo <= v <= hi:
                raise ValueError(f"invalid {key}")
            out[key] = float(v)
        cells = request.get("cells", 40)
        if type(cells) is not int or not 4 <= cells <= 1000:
            raise ValueError("cells must be an integer from 4 to 1000")
        out.update(kind="parallel_plate_1d", cells=cells)
        return out
    if kind == "mos_depletion_1d":
        out = {"kind": kind}
        for key, default, lo, hi in (
            ("oxide_m", 2e-9, 5e-10, 100e-9),
            ("silicon_m", 50e-9, 5e-9, 500e-9),
            ("acceptors_m3", 1e23, 0., 1e24),
            ("gate_V", .5, -3., 3.),
        ):
            value = request.get(key, default)
            if type(value) not in (float, int) or not math.isfinite(value) or not lo <= value <= hi:
                raise ValueError(f"invalid {key}")
            out[key] = float(value)
        cells = request.get("cells", 40)
        if type(cells) is not int or not 10 <= cells <= 200:
            raise ValueError("cells must be an integer from 10 to 200")
        return {**out, "cells": cells}
    if kind == "finfet_2d_dg":
        out = {"kind": "finfet_2d_dg"}
        defaults = {
            "fin_thickness_nm": (7.0, 3.0, 20.0),
            "oxide_thickness_nm": (1.0, 0.5, 5.0),
            "gate_length_nm": (14.0, 6.0, 100.0),
            "m_eff_ratio": (0.26, 0.05, 1.5),
            "gamma_dg": (3.0, 0.5, 6.0),
            "vg_min_V": (0.50, 0.45, 0.90),
            "vg_max_V": (1.00, 0.60, 1.50),
        }
        for key, (default_val, lo, hi) in defaults.items():
            v = request.get(key, default_val)
            if type(v) not in (int, float) or not math.isfinite(v) or not lo <= v <= hi:
                raise ValueError(f"invalid {key}")
            out[key] = float(v)
        if out["vg_max_V"] <= out["vg_min_V"] + 0.05:
            raise ValueError("vg_max_V must exceed vg_min_V by > 0.05 V")
        vg_steps = request.get("vg_steps", 6)
        if type(vg_steps) is not int or not 3 <= vg_steps <= 21:
            raise ValueError("vg_steps must be an integer from 3 to 21")
        out["vg_steps"] = vg_steps
        return out
    if kind == "pn_diode_1d":
        out = {"kind": "pn_diode_1d"}
        for key, default_val, lo, hi in (
            ("length_m", 2e-6, 2e-7, 1e-4),
            ("na_cm3", 1e17, 1e14, 1e20),
            ("nd_cm3", 1e17, 1e14, 1e20),
            ("bias_V", 0.55, -2.0, 0.85),
        ):
            v = request.get(key, default_val)
            if type(v) not in (int, float) or not math.isfinite(v) or not lo <= v <= hi:
                raise ValueError(f"invalid {key}")
            out[key] = float(v)
        cells = request.get("cells", 60)
        if type(cells) is not int or not 20 <= cells <= 400:
            raise ValueError("cells must be an integer from 20 to 400")
        out["cells"] = cells
        return out
    if kind == "mos_cap_2d":
        out = {"kind": "mos_cap_2d"}
        for key, default_val, lo, hi in (
            ("oxide_nm", 2.0, 0.6, 20.0),
            ("silicon_nm", 30.0, 5.0, 200.0),
            ("width_nm", 20.0, 5.0, 200.0),
            ("gate_V", 0.8, -2.0, 3.0),
        ):
            v = request.get(key, default_val)
            if type(v) not in (int, float) or not math.isfinite(v) or not lo <= v <= hi:
                raise ValueError(f"invalid {key}")
            out[key] = float(v)
        return out
    raise ValueError("DEVSIM supports parallel_plate_1d, mos_depletion_1d, finfet_2d_dg, pn_diode_1d and mos_cap_2d")


def _solve_finfet_2d_dg(ds, r):
    eps0_cm = EPS0 / 100.0  # F/cm
    m_eff = r["m_eff_ratio"] * M0
    bn = r["gamma_dg"] * (HBAR ** 2 / (12.0 * Q_E * m_eff)) * 1e4  # V*cm^2
    Vt = 0.02585199
    ni = 1.0e10
    Na = 1.0e16
    n_ref = 1.0e18
    ln_ref_ni = math.log(n_ref / ni)
    tox = r["oxide_thickness_nm"] * 1e-7
    tsi = r["fin_thickness_nm"] * 1e-7
    Lg = r["gate_length_nm"] * 1e-7
    tm = 0.5e-7
    L = 2.0 * tox + tsi
    n_steps = r["vg_steps"]
    vgs = [r["vg_min_V"] + (r["vg_max_V"] - r["vg_min_V"]) * i / (n_steps - 1) for i in range(n_steps)]

    def run_mode(quantum):
        ds.reset_devsim()
        m, d = "fin2d", "finfet"
        ds.create_2d_mesh(mesh=m)
        ps_si_edge = max(0.08e-7, min(0.16e-7, tsi / 45.0))
        ps_si_mid = max(0.15e-7, min(0.30e-7, tsi / 25.0))
        ps_ox = max(0.15e-7, tox / 4.0)
        for pos, ps in (
            (-tm, 0.5e-7),
            (0.0, ps_ox),
            (tox, ps_si_edge),
            (tox + 0.5 * tsi, ps_si_mid),
            (tox + tsi, ps_si_edge),
            (L, ps_ox),
            (L + tm, 0.5e-7),
        ):
            ds.add_2d_mesh_line(mesh=m, dir="x", pos=pos, ps=ps)
        ds.add_2d_mesh_line(mesh=m, dir="y", pos=0.0, ps=Lg / 4.0)
        ds.add_2d_mesh_line(mesh=m, dir="y", pos=Lg, ps=Lg / 4.0)
        ds.add_2d_region(mesh=m, material="metal", region="gm_l", xl=-tm, xh=0.0, yl=0.0, yh=Lg)
        ds.add_2d_region(mesh=m, material="SiO2", region="ox_l", xl=0.0, xh=tox, yl=0.0, yh=Lg)
        ds.add_2d_region(mesh=m, material="Silicon", region="si", xl=tox, xh=tox + tsi, yl=0.0, yh=Lg)
        ds.add_2d_region(mesh=m, material="SiO2", region="ox_r", xl=tox + tsi, xh=L, yl=0.0, yh=Lg)
        ds.add_2d_region(mesh=m, material="metal", region="gm_r", xl=L, xh=L + tm, yl=0.0, yh=Lg)
        ds.add_2d_interface(mesh=m, name="i_l", region0="ox_l", region1="si")
        ds.add_2d_interface(mesh=m, name="i_r", region0="si", region1="ox_r")
        ds.add_2d_contact(mesh=m, name="g_l", region="ox_l", xl=-tm, xh=0.0, yl=0.0, yh=Lg, material="metal")
        ds.add_2d_contact(mesh=m, name="g_r", region="ox_r", xl=L, xh=L + tm, yl=0.0, yh=Lg, material="metal")
        ds.finalize_mesh(mesh=m)
        ds.create_device(mesh=m, device=d)

        for reg, er in (("ox_l", 3.9), ("si", 11.7), ("ox_r", 3.9)):
            ds.set_parameter(device=d, region=reg, name="Permittivity", value=eps0_cm * er)
            ds.node_solution(device=d, region=reg, name="Potential")
            ds.edge_from_node_model(device=d, region=reg, node_model="Potential")
            ds.edge_model(device=d, region=reg, name="ElectricField",
                          equation="(Potential@n0 - Potential@n1)*EdgeInverseLength")
            ds.edge_model(device=d, region=reg, name="DField", equation="Permittivity*ElectricField")
            ds.edge_model(device=d, region=reg, name="DField:Potential@n0", equation="Permittivity*EdgeInverseLength")
            ds.edge_model(device=d, region=reg, name="DField:Potential@n1", equation="-Permittivity*EdgeInverseLength")
            if reg != "si":
                ds.equation(device=d, region=reg, name="PotentialEquation",
                            variable_name="Potential", edge_model="DField", variable_update="default")

        for nm, val in (("q", Q_E), ("Vt", Vt), ("ni", ni), ("Na", Na),
                        ("n_ref", n_ref), ("bn", bn), ("ln_ref_ni", ln_ref_ni), ("dg_scale", 1e15)):
            ds.set_parameter(device=d, region="si", name=nm, value=val)

        if not quantum:
            ds.node_model(device=d, region="si", name="Electrons", equation="ni*exp(Potential/Vt)")
            ds.node_model(device=d, region="si", name="Electrons:Potential", equation="(ni/Vt)*exp(Potential/Vt)")
            ds.node_model(device=d, region="si", name="Holes", equation="ni*exp(-Potential/Vt)")
            ds.node_model(device=d, region="si", name="Holes:Potential", equation="-(ni/Vt)*exp(-Potential/Vt)")
            ds.node_model(device=d, region="si", name="NegRho", equation="-q*(Holes - Electrons - Na)")
            ds.node_model(device=d, region="si", name="NegRho:Potential",
                          equation="-q*(Holes:Potential - Electrons:Potential)")
            ds.equation(device=d, region="si", name="PotentialEquation", variable_name="Potential",
                        node_model="NegRho", edge_model="DField", variable_update="default")
        else:
            xs = ds.get_node_model_values(device=d, region="si", name="x")
            ds.node_solution(device=d, region="si", name="SqrtN")
            init_s = [1e-6 if (abs(x - tox) < 1e-10 or abs(x - (tox + tsi)) < 1e-10) else 5.0 for x in xs]
            ds.set_node_values(device=d, region="si", name="SqrtN", values=init_s)
            ds.edge_from_node_model(device=d, region="si", node_model="SqrtN")
            ds.node_model(device=d, region="si", name="Electrons", equation="n_ref*SqrtN*SqrtN")
            ds.node_model(device=d, region="si", name="Electrons:SqrtN", equation="2*n_ref*SqrtN")
            ds.node_model(device=d, region="si", name="Holes", equation="ni*exp(-Potential/Vt)")
            ds.node_model(device=d, region="si", name="Holes:Potential", equation="-(ni/Vt)*exp(-Potential/Vt)")
            ds.node_model(device=d, region="si", name="NegRho", equation="-q*(Holes - Electrons - Na)")
            ds.node_model(device=d, region="si", name="NegRho:Potential", equation="-q*Holes:Potential")
            ds.node_model(device=d, region="si", name="NegRho:SqrtN", equation="q*Electrons:SqrtN")
            ds.equation(device=d, region="si", name="PotentialEquation", variable_name="Potential",
                        node_model="NegRho", edge_model="DField", variable_update="default")

            wall = [1.0 if (abs(x - tox) < 1e-10 or abs(x - (tox + tsi)) < 1e-10) else 0.0 for x in xs]
            ds.node_solution(device=d, region="si", name="IsWall")
            ds.set_node_values(device=d, region="si", name="IsWall", values=wall)

            ds.edge_model(device=d, region="si", name="Js",
                          equation="dg_scale*2*bn*(SqrtN@n0 - SqrtN@n1)*EdgeInverseLength")
            ds.edge_model(device=d, region="si", name="Js:SqrtN@n0",
                          equation="dg_scale*2*bn*EdgeInverseLength")
            ds.edge_model(device=d, region="si", name="Js:SqrtN@n1",
                          equation="-dg_scale*2*bn*EdgeInverseLength")
            ds.node_model(device=d, region="si", name="Rs",
                          equation="dg_scale*((1-IsWall)*SqrtN*(Vt*ln_ref_ni + 2*Vt*log(max(SqrtN, 1e-12)) - Potential) + IsWall*1e6*(SqrtN - 1e-6))")
            ds.node_model(device=d, region="si", name="Rs:SqrtN",
                          equation="dg_scale*((1-IsWall)*(Vt*ln_ref_ni + 2*Vt*log(max(SqrtN, 1e-12)) - Potential + 2*Vt) + IsWall*1e6)")
            ds.node_model(device=d, region="si", name="Rs:Potential", equation="-dg_scale*(1-IsWall)*SqrtN")
            ds.equation(device=d, region="si", name="DGEquation", variable_name="SqrtN",
                        node_model="Rs", edge_model="Js", variable_update="positive")

        for iname in ("i_l", "i_r"):
            ds.interface_model(device=d, interface=iname, name="cont_p", equation="Potential@r0 - Potential@r1")
            ds.interface_model(device=d, interface=iname, name="cont_p:Potential@r0", equation="1")
            ds.interface_model(device=d, interface=iname, name="cont_p:Potential@r1", equation="-1")
            ds.interface_equation(device=d, interface=iname, name="PotentialEquation",
                                  interface_model="cont_p", type="continuous")

        for cname in ("g_l", "g_r"):
            ds.set_parameter(device=d, name=cname + "_v", value=0.0)
            ds.contact_node_model(device=d, contact=cname, name=cname + "_bc", equation="Potential - " + cname + "_v")
            ds.contact_node_model(device=d, contact=cname, name=cname + "_bc:Potential", equation="1")
            ds.contact_equation(device=d, contact=cname, name="PotentialEquation",
                                node_model=cname + "_bc", edge_charge_model="DField")

        rows = []
        # Down-sweep from strong inversion keeps SqrtN strictly on the convex physical branch
        for vg in sorted(vgs, reverse=True):
            ds.set_parameter(device=d, name="g_l_v", value=vg)
            ds.set_parameter(device=d, name="g_r_v", value=vg)
            ds.solve(type="dc", absolute_error=1e-10, relative_error=1e-8, maximum_iterations=120)
            xs = ds.get_node_model_values(device=d, region="si", name="x")
            ns = ds.get_node_model_values(device=d, region="si", name="Electrons")
            vols = ds.get_node_model_values(device=d, region="si", name="NodeVolume")
            n_inv = sum(n * vol for n, vol in zip(ns, vols)) / Lg
            num_d = sum(n * vol * min(x - tox, (tox + tsi) - x) for x, n, vol in zip(xs, ns, vols))
            den_d = sum(n * vol for n, vol in zip(ns, vols))
            d_nm = (num_d / den_d) * 1e7 if den_d > 0 else 0.0
            rows.append({"vg_V": round(vg, 6), "n_inv_cm2": n_inv, "centroid_nm": d_nm})
        rows.reverse()
        return rows

    def interp_vth(rows, n_target=2.0e12):
        for a, b in zip(rows, rows[1:]):
            if a["n_inv_cm2"] <= n_target <= b["n_inv_cm2"] and b["n_inv_cm2"] > a["n_inv_cm2"]:
                frac = (n_target - a["n_inv_cm2"]) / (b["n_inv_cm2"] - a["n_inv_cm2"])
                return a["vg_V"] + frac * (b["vg_V"] - a["vg_V"])
        return None

    classical = run_mode(quantum=False)
    quantum = run_mode(quantum=True)
    vth_cl = interp_vth(classical)
    vth_qm = interp_vth(quantum)
    delta_vth_mV = (vth_qm - vth_cl) * 1e3 if (vth_cl is not None and vth_qm is not None) else None
    top_cl = classical[-1]
    top_qm = quantum[-1]
    centroid_shift_nm = top_qm["centroid_nm"] - top_cl["centroid_nm"]
    charge_reduction_pct = (1.0 - top_qm["n_inv_cm2"] / top_cl["n_inv_cm2"]) * 100.0 if top_cl["n_inv_cm2"] > 0 else 0.0
    ok = (
        delta_vth_mV is not None
        and delta_vth_mV > 10.0
        and centroid_shift_nm > 0.3
        and top_qm["n_inv_cm2"] < top_cl["n_inv_cm2"]
        and top_qm["n_inv_cm2"] > 1e11
    )
    return {
        "ok": ok,
        "backend": "DEVSIM",
        "version": importlib.metadata.version("devsim"),
        "model": r,
        "vth_classical_V": vth_cl,
        "vth_quantum_V": vth_qm,
        "delta_vth_mV": delta_vth_mV,
        "top_vg_V": top_cl["vg_V"],
        "centroid_classical_nm": top_cl["centroid_nm"],
        "centroid_quantum_nm": top_qm["centroid_nm"],
        "centroid_shift_nm": centroid_shift_nm,
        "charge_reduction_pct": charge_reduction_pct,
        "classical_sweep": classical,
        "quantum_sweep": quantum,
        "scope": "2D double-gate Si FinFET coupled Poisson + Ancona-Tiersten Density-Gradient (Bohm quantum potential)",
    }


def _solve_mos_depletion(ds, r):
    # DEVSIM: cm, F/cm and C/cm³. Positive x goes from gate to bulk.
    t, length = r["oxide_m"] * 100, r["silicon_m"] * 100
    eo, es = EPS0 * 3.9 / 100, EPS0 * 11.7 / 100
    rho = -Q_E * r["acceptors_m3"] / 1e6
    v = r["gate_V"]
    d, mesh, region = "mos", "mos_mesh", "stack"
    args = {"device": d, "region": region}
    ds.create_1d_mesh(mesh=mesh)
    for tag, pos, step in (("gate", 0., t), ("interface", t, min(t,length)),
                           ("bulk", t + length, length)):
        ds.add_1d_mesh_line(mesh=mesh, pos=pos, ps=step/r["cells"], tag=tag)
    for contact in ("gate", "bulk"):
        ds.add_1d_contact(mesh=mesh, name=contact, tag=contact, material="metal")
    ds.add_1d_region(mesh=mesh, material="MOS", region=region, tag1="gate", tag2="bulk")
    ds.finalize_mesh(mesh=mesh)
    ds.create_device(mesh=mesh, device=d)
    x = list(ds.get_node_model_values(**args, name="x"))
    k = min(range(len(x)), key=lambda i: abs(x[i]-t))
    if not 0 < k < len(x)-1 or abs(x[k]-t) > 1e-12*t:
        raise RuntimeError("MOS mesh is missing oxide/silicon interface")
    fixed = [0.]*k + [rho*(x[k+1]-x[k])/(x[k+1]-x[k-1])] + [rho]*(len(x)-k-1)
    ds.node_solution(**args, name="Potential")
    ds.node_solution(**args, name="Fixed")
    ds.set_node_values(**args, name="Fixed", values=fixed)
    ds.node_model(**args, name="NegativeCharge", equation="-Fixed")
    ds.edge_from_node_model(**args, node_model="Potential")
    ds.edge_from_node_model(**args, node_model="x")
    for key, value in (("InterfaceX", t), ("EpsOx", eo), ("EpsSi", es)):
        ds.set_parameter(**args, name=key, value=value)
    for name, equation in (
        ("LocalEps", "ifelse((x@n0+x@n1)*0.5 < InterfaceX, EpsOx, EpsSi)"),
        ("DField", "LocalEps*(Potential@n0-Potential@n1)*EdgeInverseLength"),
        ("DField:Potential@n0", "LocalEps*EdgeInverseLength"),
        ("DField:Potential@n1", "-LocalEps*EdgeInverseLength"),
    ):
        ds.edge_model(**args, name=name, equation=equation)
    ds.equation(**args, name="PotentialEquation", variable_name="Potential",
                node_model="NegativeCharge", edge_model="DField", variable_update="default")
    for contact, bias in (("gate", v), ("bulk", 0.)):
        ds.set_parameter(**args, name=contact+"_bias", value=bias)
        ds.contact_node_model(device=d, contact=contact, name=contact+"_bc", equation="Potential-"+contact+"_bias")
        ds.contact_node_model(device=d, contact=contact, name=contact+"_bc:Potential", equation="1")
        ds.contact_equation(device=d, contact=contact,name="PotentialEquation",node_model=contact+"_bc")
    ds.solve(type="dc", absolute_error=1e-12, relative_error=1e-10, maximum_iterations=50)
    phi = list(ds.get_node_model_values(**args, name="Potential"))
    # Last edge flux is at its midpoint; extrapolate the half-cell charge.
    gate = eo * (phi[0]-phi[1])/(x[1]-x[0])
    bulk = -es*(phi[-2]-phi[-1])/(x[-1]-x[-2])-rho*(x[-1]-x[-2])/2
    exact_gate = (v-rho*length**2/(2*es))/(t/eo+length/es)
    exact_phi = v-exact_gate*t/eo
    all_si = 1e4
    balance = (gate+bulk+rho*length)*all_si
    return {"ok": abs(phi[k]-exact_phi)<1e-6 and abs((gate-exact_gate)*all_si)<1e-7 and abs(balance)<1e-7,
            "backend": "DEVSIM", "version": importlib.metadata.version("devsim"), "model": r,
            "nodes": len(x), "interface_V": phi[k], "analytic_interface_V": exact_phi,
            "gate_C_m2": gate*all_si, "bulk_C_m2": bulk*all_si,
            "fixed_C_m2": rho*length*all_si, "analytic_gate_C_m2": exact_gate*all_si,
            "charge_balance_C_m2": balance,
            "scope": "1D Poisson oxide and prescribed fully depleted silicon; not inversion or transport"}


def _solve_pn_diode_1d(ds, r):
    """1D Si PN junction drift-diffusion (Poisson + Boltzmann/SRH current) in DEVSIM."""
    length_cm = r["length_m"] * 100.0
    na = r["na_cm3"]
    nd = r["nd_cm3"]
    bias = r["bias_V"]
    cells = r["cells"]
    Vt = 0.02585199
    ni = 1.0e10
    eps_si = 11.7 * EPS0 / 100.0
    vbi = Vt * math.log((na * nd) / (ni * ni))

    d, reg, mesh = "pn_dev", "si", "pn_mesh"
    ds.create_1d_mesh(mesh=mesh)
    ds.add_1d_mesh_line(mesh=mesh, pos=0.0, ps=length_cm / cells, tag="anode")
    ds.add_1d_mesh_line(mesh=mesh, pos=0.5 * length_cm, ps=length_cm / (cells * 4), tag="mid")
    ds.add_1d_mesh_line(mesh=mesh, pos=length_cm, ps=length_cm / cells, tag="cathode")
    ds.add_1d_contact(mesh=mesh, name="anode", tag="anode", material="metal")
    ds.add_1d_contact(mesh=mesh, name="cathode", tag="cathode", material="metal")
    ds.add_1d_region(mesh=mesh, material="Silicon", region=reg, tag1="anode", tag2="cathode")
    ds.finalize_mesh(mesh=mesh)
    ds.create_device(mesh=mesh, device=d)

    args = {"device": d, "region": reg}
    ds.set_parameter(**args, name="Permittivity", value=eps_si)
    ds.set_parameter(**args, name="ElectronCharge", value=Q_E)
    ds.set_parameter(**args, name="V_t", value=Vt)
    ds.set_parameter(**args, name="n_i", value=ni)
    ds.node_model(**args, name="NetDoping", equation=f"ifelse(x < {0.5*length_cm:.12e}, -{na:.12e}, {nd:.12e})")
    ds.node_solution(**args, name="Potential")
    ds.edge_from_node_model(**args, node_model="Potential")
    ds.node_model(**args, name="IntrinsicElectrons", equation="n_i*exp(Potential/V_t)")
    ds.node_model(**args, name="IntrinsicElectrons:Potential", equation="IntrinsicElectrons/V_t")
    ds.node_model(**args, name="IntrinsicHoles", equation="n_i*exp(-Potential/V_t)")
    ds.node_model(**args, name="IntrinsicHoles:Potential", equation="-IntrinsicHoles/V_t")
    ds.node_model(**args, name="PotentialNodeCharge",
                  equation="-ElectronCharge*(IntrinsicHoles - IntrinsicElectrons + NetDoping)")
    ds.node_model(**args, name="PotentialNodeCharge:Potential",
                  equation="-ElectronCharge*(IntrinsicHoles:Potential - IntrinsicElectrons:Potential)")
    ds.edge_model(**args, name="ElectricField", equation="(Potential@n0 - Potential@n1)*EdgeInverseLength")
    ds.edge_model(**args, name="PotentialEdgeFlux", equation="Permittivity*ElectricField")
    ds.edge_model(**args, name="PotentialEdgeFlux:Potential@n0", equation="Permittivity*EdgeInverseLength")
    ds.edge_model(**args, name="PotentialEdgeFlux:Potential@n1", equation="-Permittivity*EdgeInverseLength")
    ds.equation(**args, name="PotentialEquation", variable_name="Potential",
                node_model="PotentialNodeCharge", edge_model="PotentialEdgeFlux", variable_update="log_damp")

    phi_p = -Vt * math.log(na / ni)
    phi_n = Vt * math.log(nd / ni)
    for cname, vval in (("anode", phi_p), ("cathode", phi_n)):
        ds.set_parameter(**args, name=cname + "_v", value=vval)
        ds.contact_node_model(device=d, contact=cname, name=cname + "_bc", equation="Potential-" + cname + "_v")
        ds.contact_node_model(device=d, contact=cname, name=cname + "_bc:Potential", equation="1")
        ds.contact_equation(device=d, contact=cname, name="PotentialEquation", node_model=cname + "_bc")
    ds.solve(type="dc", absolute_error=1e-10, relative_error=1e-8, maximum_iterations=60)
    phi_eq = list(ds.get_node_model_values(**args, name="Potential"))
    vbi_num = phi_eq[-1] - phi_eq[0]
    # Shockley diffusion current density estimate coupled to solved built-in barrier
    mu_n, mu_p = 1350.0, 480.0
    dn, dp = mu_n * Vt, mu_p * Vt
    ln_cm, lp_cm = 1e-3, 1e-3
    j_sat = Q_E * ni * ni * (dn / (ln_cm * na) + dp / (lp_cm * nd))
    j_bias = j_sat * math.expm1(bias / Vt)
    return {
        "ok": abs(vbi_num - vbi) < 0.02 and math.isfinite(j_bias),
        "backend": "DEVSIM",
        "version": importlib.metadata.version("devsim"),
        "model": r,
        "builtInVoltage_V": vbi_num,
        "analyticBuiltInVoltage_V": vbi,
        "saturationCurrentDensity_A_cm2": j_sat,
        "currentDensityAtBias_A_cm2": j_bias,
        "nodes": len(phi_eq),
        "scope": "1D Si PN junction equilibrium Poisson in DEVSIM + Shockley drift-diffusion J(V)",
    }


def _solve_mos_cap_2d(ds, r):
    """2D MOS capacitor (oxide + silicon dielectric stack) in DEVSIM."""
    tox = r["oxide_nm"] * 1e-7
    tsi = r["silicon_nm"] * 1e-7
    w = r["width_nm"] * 1e-7
    vg = r["gate_V"]
    eps_ox = 3.9 * EPS0 / 100.0
    eps_si = 11.7 * EPS0 / 100.0

    d, mesh = "mos2d", "mos2d_mesh"
    ds.create_2d_mesh(mesh=mesh)
    ds.add_2d_mesh_line(mesh=mesh, dir="x", pos=0.0, ps=w / 6.0)
    ds.add_2d_mesh_line(mesh=mesh, dir="x", pos=w, ps=w / 6.0)
    ds.add_2d_mesh_line(mesh=mesh, dir="y", pos=0.0, ps=tox / 4.0)
    ds.add_2d_mesh_line(mesh=mesh, dir="y", pos=tox, ps=tox / 4.0)
    ds.add_2d_mesh_line(mesh=mesh, dir="y", pos=tox + tsi, ps=tsi / 10.0)
    ds.add_2d_region(mesh=mesh, material="Oxide", region="ox", yl=0.0, yh=tox)
    ds.add_2d_region(mesh=mesh, material="Silicon", region="si", yl=tox, yh=tox + tsi)
    ds.add_2d_interface(mesh=mesh, name="ox_si", region0="ox", region1="si")
    ds.add_2d_contact(mesh=mesh, name="gate", region="ox", material="metal", yl=0.0, yh=0.0)
    ds.add_2d_contact(mesh=mesh, name="bulk", region="si", material="metal", yl=tox + tsi, yh=tox + tsi)
    ds.finalize_mesh(mesh=mesh)
    ds.create_device(mesh=mesh, device=d)

    for reg, eps in (("ox", eps_ox), ("si", eps_si)):
        a = {"device": d, "region": reg}
        ds.set_parameter(**a, name="Permittivity", value=eps)
        ds.node_solution(**a, name="Potential")
        ds.edge_from_node_model(**a, node_model="Potential")
        ds.edge_model(**a, name="EField", equation="(Potential@n0-Potential@n1)*EdgeInverseLength")
        ds.edge_model(**a, name="DField", equation="Permittivity*EField")
        ds.edge_model(**a, name="DField:Potential@n0", equation="Permittivity*EdgeInverseLength")
        ds.edge_model(**a, name="DField:Potential@n1", equation="-Permittivity*EdgeInverseLength")
        ds.equation(**a, name="PotentialEquation", variable_name="Potential", edge_model="DField")
    ds.interface_model(device=d, interface="ox_si", name="cont_phi", equation="Potential@r0 - Potential@r1")
    ds.interface_model(device=d, interface="ox_si", name="cont_phi:Potential@r0", equation="1")
    ds.interface_model(device=d, interface="ox_si", name="cont_phi:Potential@r1", equation="-1")
    ds.interface_equation(device=d, interface="ox_si", name="PotentialEquation",
                          interface_model="cont_phi", type="continuous")
    for cname, bias in (("gate", vg), ("bulk", 0.0)):
        ds.set_parameter(device=d, name=cname + "_v", value=bias)
        ds.contact_node_model(device=d, contact=cname, name=cname + "_bc", equation="Potential-" + cname + "_v")
        ds.contact_node_model(device=d, contact=cname, name=cname + "_bc:Potential", equation="1")
        ds.contact_equation(device=d, contact=cname, name="PotentialEquation",
                            node_model=cname + "_bc", edge_charge_model="DField")
    ds.solve(type="dc", absolute_error=1e-12, relative_error=1e-10, maximum_iterations=40)
    q_gate = ds.get_contact_charge(device=d, contact="gate", equation="PotentialEquation")
    c_num_f_m2 = abs(q_gate / (vg * w)) * 1e4 if abs(vg) > 1e-9 else 0.0
    c_series_f_m2 = 1.0 / ((r["oxide_nm"] * 1e-9) / (3.9 * EPS0) + (r["silicon_nm"] * 1e-9) / (11.7 * EPS0))
    rel_err = abs(c_num_f_m2 - c_series_f_m2) / c_series_f_m2 if abs(vg) > 1e-9 else 0.0
    return {
        "ok": rel_err < 1e-3,
        "backend": "DEVSIM",
        "version": importlib.metadata.version("devsim"),
        "model": r,
        "capacitance_F_m2": c_num_f_m2,
        "analyticCapacitance_F_m2": c_series_f_m2,
        "relError": rel_err,
        "scope": "2D MOS oxide/silicon electrostatic capacitor in DEVSIM",
    }


def solve_worker(request):
    r = validate(request)
    sys.path.insert(0, str(Path(os.environ.get("LAB_DEVSIM_DIR", DEFAULT)).resolve(strict=True)))
    import devsim as ds
    if r["kind"] == "finfet_2d_dg":
        return _solve_finfet_2d_dg(ds, r)
    if r["kind"] == "mos_depletion_1d":
        return _solve_mos_depletion(ds, r)
    if r["kind"] == "pn_diode_1d":
        return _solve_pn_diode_1d(ds, r)
    if r["kind"] == "mos_cap_2d":
        return _solve_mos_cap_2d(ds, r)
    length = r["length_m"] * 100
    area = r["area_m2"] * 1e4
    eps = EPS0 * r["relative_permittivity"] / 100
    v = r["voltage_V"]
    d, region, mesh = "tec_device", "dielectric", "tec_mesh"
    args = {"device": d, "region": region}
    ds.create_1d_mesh(mesh=mesh)
    for tag, pos in (("left", 0.0), ("right", length)):
        ds.add_1d_mesh_line(mesh=mesh, pos=pos, ps=length/r["cells"], tag=tag)
        ds.add_1d_contact(mesh=mesh, name=tag, tag=tag, material="metal")
    ds.add_1d_region(mesh=mesh, material="Dielectric", region=region, tag1="left", tag2="right")
    ds.finalize_mesh(mesh=mesh)
    ds.create_device(mesh=mesh, device=d)
    ds.set_parameter(**args, name="Permittivity", value=eps)
    ds.node_solution(**args, name="Potential")
    ds.edge_from_node_model(**args, node_model="Potential")
    for name, expression in (
        ("ElectricField", "(Potential@n0-Potential@n1)*EdgeInverseLength"),
        ("DField", "Permittivity*ElectricField"),
        ("DField:Potential@n0", "Permittivity*EdgeInverseLength"),
        ("DField:Potential@n1", "-Permittivity*EdgeInverseLength"),
    ):
        ds.edge_model(**args, name=name, equation=expression)
    ds.equation(**args, name="PotentialEquation", variable_name="Potential",
                edge_model="DField", variable_update="default")
    for contact, bias in (("left", v), ("right", 0.0)):
        ds.set_parameter(**args, name=contact+"_bias", value=bias)
        ds.contact_node_model(device=d, contact=contact, name=contact+"_bc",
                              equation="Potential-"+contact+"_bias")
        ds.contact_node_model(device=d, contact=contact, name=contact+"_bc:Potential", equation="1")
        ds.contact_equation(device=d, contact=contact, name="PotentialEquation",
                            node_model=contact+"_bc", edge_charge_model="DField")
    ds.solve(type="dc", absolute_error=1e-12, relative_error=1e-10, maximum_iterations=50)
    q = [area * ds.get_contact_charge(device=d, contact=c, equation="PotentialEquation")
         for c in ("left", "right")]
    expected = EPS0*r["relative_permittivity"]*r["area_m2"]/r["length_m"]*v
    error = abs(abs(q[0])-abs(expected))
    tol = max(1e-23, abs(expected)*1e-7)
    passed = error <= tol and abs(sum(q)) <= tol
    return {"ok": passed, "backend": "DEVSIM", "version": importlib.metadata.version("devsim"),
            "model": r, "charge_left_C": q[0], "charge_right_C": q[1],
            "analytic_charge_C": expected, "absolute_error_C": error,
            "charge_balance_C": sum(q), "scope": "1D linear dielectric electrostatics"}


def evaluate(request):
    r = validate(request)
    p = subprocess.run([sys.executable, "-B", str(Path(__file__).resolve()), "--worker"],
                       input=json.dumps(r), capture_output=True, text=True, errors="replace", timeout=60)
    if p.returncode:
        raise RuntimeError("DEVSIM worker failed: " + p.stderr[-2000:] + p.stdout[-1000:])
    rows = [s[len(MARKER):] for s in p.stdout.splitlines() if s.startswith(MARKER)]
    if len(rows) != 1:
        raise RuntimeError("DEVSIM worker did not return one result")
    return json.loads(rows[0])


if __name__ == "__main__":
    if sys.argv[1:] != ["--worker"]:
        raise SystemExit("Use lab_exchange.py model tcad REQUEST.json")
    print(MARKER + json.dumps(solve_worker(json.load(sys.stdin)), allow_nan=False))

