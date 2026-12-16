#!/usr/bin/env python3
"""Pruebas de protocolo e integración para tools/lab_mcp_server.py."""
import json
import math
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SERVER = os.path.join(ROOT, "tools", "lab_mcp_server.py")


class McpClient:
    def __init__(self):
        # This suite mutates presets and wiring; never route it to a user's GUI.
        env = os.environ.copy()
        env["LAB_LIVE_URL"] = "unused-by-headless"
        env.setdefault("LAB_TEST_EVIDENCE_DIR", os.path.join(ROOT, "build", "test-results", "mcp_screens"))
        self.proc = subprocess.Popen(
            [sys.executable, SERVER, "--headless"],
            env=env,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self._id = 0

    def request(self, method, params=None):
        self._id += 1
        req = {"jsonrpc": "2.0", "id": self._id, "method": method, "params": params or {}}
        self.proc.stdin.write((json.dumps(req) + "\n").encode("utf-8"))
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError(f"MCP EOF: {self.proc.stderr.read().decode('utf-8', 'replace')}")
        return json.loads(line.decode("utf-8"))

    def call_tool(self, name, arguments=None):
        r = self.request("tools/call", {"name": name, "arguments": arguments or {}})
        res = r["result"]
        if res.get("isError"):
            raise AssertionError(f"Tool {name} error: {res}")
        return json.loads(res["content"][0]["text"])

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=10)


def check_v4_routes(client, tools, check, *, compare_headless=False):
    """Exercise all core inputs; on live runs also compare with an isolated CLI bridge."""
    reference = McpClient() if compare_headless else None
    try:
        if reference:
            reference.request("initialize")
        _exercise_v4_routes(client, tools, check, reference)
    finally:
        if reference:
            reference.close()


def check_em_smith_headless(client, tools, check):
    name = "em_analyze_line_smith"
    schema = next(t for t in tools if t["name"] == name)["inputSchema"]
    fields = set(schema["properties"])
    check(not schema["additionalProperties"] and fields == {
        "mode", "z0", "r_load", "x_load", "length_m", "freq_hz", "vf", "alpha_np_m",
        "solve_stub", "er1", "er2", "sigma2", "incidence_deg"},
        "MCP EM: esquema explicito de linea y onda plana")
    default = client.call_tool(name)
    check(default["ok"] and default["mode"] == "smith" and default["freqHz"] == 3e8
          and abs(default["gammaIn"]["re"] + .40043402950497886) < 1e-8,
          "MCP EM: defaults de linea siguen representando el mismo puerto")
    matched = client.call_tool(name, {"mode": "line", "r_load": 50, "x_load": 0, "length_m": 0, "solve_stub": False})
    check(matched["ok"] and matched["lengthM"] == 0 and matched["xLoad"] == 0
          and matched["gammaIn"] == {"re": 0, "im": 0} and matched["zIn"] == {"re": 50, "im": 0}
          and matched["vswr"] == 1 and "singleStub" not in matched and "quarterWave" not in matched,
          "MCP EM: los ceros y el booleano falso no se sustituyen por defaults")
    lossy = client.call_tool(name, {"mode": "line", "z0": 50, "r_load": 100, "x_load": 0,
                                  "length_m": .5, "freq_hz": 149896229, "vf": 1, "alpha_np_m": .4,
                                  "solve_stub": False})
    check(lossy["ok"] and lossy["alphaNpM"] == .4 and abs(lossy["zIn"]["re"] - 31.736741275) < 1e-6
          and abs(lossy["gammaIn"]["re"] + .22344001535) < 2e-8 and "singleStub" not in lossy,
          "MCP EM: alpha de linea llega al motor, no se calcula el stub si se desactiva")
    stub = client.call_tool(name, {"r_load": 50, "x_load": 50, "solve_stub": True})
    check(stub["singleStub"]["ok"] and stub["stubAssumesLosslessLine"]
          and abs(stub["singleStub"]["d1Lambda"] - .25) < 1e-8,
          "MCP EM: stub explicito y etiquetado como linea sin perdidas")
    dielectric = client.call_tool(name, {"mode": "plane_wave", "freq_hz": 3e8, "er1": 1, "er2": 4,
                                       "sigma2": 0, "incidence_deg": 63.43494882292201})
    copper = client.call_tool(name, {"mode": "plane_wave", "freq_hz": 1e6, "er1": 1, "er2": 1,
                                   "sigma2": 5.8e7, "incidence_deg": 0})
    check(dielectric["ok"] and dielectric["mode"] == "plane_wave" and dielectric["freqHz"] == 3e8
          and dielectric["skinDepthM"] is None and abs(dielectric["fresnelPar"]["re"]) < 1e-8
          and copper["ok"] and copper["skinDepthM"] > 0 and copper["incidenceDeg"] == 0
          and abs(copper["skinDepthM"] - 66.0854931e-6) < 1e-8 and "gammaIn" not in copper,
          "MCP EM: onda plana de dielectrico y conductor no regresa la carta por defecto")
    negative = [
        {"mode": "not_an_em_mode"}, {"mode": None}, {"mode": "plane_wave", "r_load": 50},
        {"mode": "line", "er2": 4}, {"a": 0}, {"solve_stub": 0}, {"solve_stub": None},
        {"r_load": "50"}, {"x_load": True}, {"freq_hz": 0}, {"length_m": -1},
        {"vf": 0}, {"alpha_np_m": -.01}, {"mode": "plane_wave", "sigma2": -1},
        {"mode": "plane_wave", "incidence_deg": 90}, {"mode": "plane_wave", "er2": 0},
    ]
    for args in negative:
        reply = client.request("tools/call", {"name": name, "arguments": args})["result"]
        check(reply.get("isError") is True, f"MCP EM: rechaza {args} sin reemplazar entradas")
    overflow = client.request("tools/call", {"name": name, "arguments": {"length_m": 1e308, "freq_hz": 1e308}})["result"]
    check(overflow.get("isError") is True, "MCP EM: desborde del motor es error, no un puerto adaptado")


def check_three_phase_route(client, run, check):
    """Shared live/headless probe, independent of the C++ neutral-admittance solution."""
    from test_v4_physical_reference import CASES, MODES, compare, mesh_reference, net_factor_cases

    name = "v4_three_phase_analyze"
    before = client.call_tool("lab_state")["state"]
    base = dict(connection="Y_floating", v_line_rms_v=208,
                ra_ohm=10, xa_ohm=0, rb_ohm=20, xb_ohm=0, rc_ohm=30, xc_ohm=0)
    reject = [{k: v for k, v in base.items() if k != missing} for missing in base]
    reject.extend(dict(base, **bad) for bad in (
        {"connection": "delta_floating"}, {"connection": "delta", "floating": True},
        {"connection": ""}, {"v_line_rms_v": "208"}, {"xa_ohm": False}, {"xb_ohm": None},
        {"v_line_rms_v": 0}, {"ra_ohm": -1}, {"rc_ohm": 0},
        {"ra_ohm": 0, "xa_ohm": 10, "rb_ohm": 0, "xb_ohm": 10, "rc_ohm": 0, "xc_ohm": -5},
    ))
    for args in reject:
        result = client.request("tools/call", {"name": name, "arguments": args})["result"]
        check(result.get("isError") is True, f"Trifasico: rechazar {args}")
    for label, line, impedance in CASES:
        za, zb, zc = impedance
        for mode in MODES:
            actual = run(name, dict(connection=mode, v_line_rms_v=line,
                                    ra_ohm=za.real, xa_ohm=za.imag, rb_ohm=zb.real,
                                    xb_ohm=zb.imag, rc_ohm=zc.real, xc_ohm=zc.imag))
            errors = compare(mesh_reference(line, impedance, mode), actual)
            check(actual.get("ok") is True and not errors, f"Trifasico: {label}/{mode} {errors}")
    for label, line, (za, zb, zc), mode, expected in net_factor_cases():
        actual = run(name, dict(connection=mode, v_line_rms_v=line,
                                ra_ohm=za.real, xa_ohm=za.imag, rb_ohm=zb.real,
                                xb_ohm=zb.imag, rc_ohm=zc.real, xc_ohm=zc.imag))
        errors = compare(expected, actual)
        check(actual.get("ok") is True and not errors, f"FP neto: {label}/{mode} {errors}")
    after = client.call_tool("lab_state")["state"]
    check(all(before[k] == after[k] for k in ("comps", "wires")),
          "Trifasico: el calculo no cambia componentes ni cables del banco")


def _exercise_v4_routes(client, tools, check, reference):
    props = {t["name"]: t["inputSchema"]["properties"] for t in tools}
    expected = {
        "v4_catalog_query": ["course_code", "lab_id", "status"],
        "v4_synthesize_passive": ["rated_power_w"], "v4_plan809_traceability": [],
        "v4_em2d_solve": ["p1", "p2", "rho_c_m3"], "v4_electromechanical_sim": ["locked_rotor"],
        "v4_three_phase_analyze": ["connection", "v_line_rms_v", "ra_ohm", "xa_ohm",
                                   "rb_ohm", "xb_ohm", "rc_ohm", "xc_ohm"],
        "v4_fault_and_repair_tool": ["repair_actions"], "v4_em3d_solve": ["er"],
        "v4_plc_run": ["num_scans", "cycle_time_ms"],
        "v4_vlsi_tcad_gdsii": ["ox_temp_c", "ox_time_min", "wavelength_nm", "na"],
        "v4_rf_ic_sim": ["p1", "p2"], "v4_cad_parametric_step": ["width_mm", "depth_mm", "height_mm", "fin_count", "power_w"],
        "arm_cortex_m_run": ["n_max"], "memory_hierarchy_sim": ["pattern"],
        "v4_advanced_device": ["kind", "p1", "p2"],
        "v4_sensor_sim": ["kind", "p1", "p2", "payload"],
        "v4_virtual_instrument": ["kind", "p1", "p2", "p3"],
        "v4_mcu_multiarch_run": ["arch", "param"],
        "v4_vhdl_fpga_run": ["mode", "p1", "p2", "payload"],
    }
    check(all(name in props and set(keys) <= props[name].keys() for name, keys in expected.items()),
          f"{len(expected)} rutas v4 y parametros anunciados")
    by_name = {t["name"]: t["inputSchema"] for t in tools}
    check(all(by_name[name].get("additionalProperties") is False for name in expected)
          and props["v4_em2d_solve"]["rho_c_m3"]["type"] == "number", "contratos v4 cerrados y rho numerica")
    if reference:
        cli_tools = reference.request("tools/list")["result"]["tools"]
        cli_schemas = {t["name"]: t["inputSchema"] for t in cli_tools}
        for name in expected:
            check(by_name[name] == cli_schemas[name], f"{name}: esquema live = headless")
    # Exercise both implementations, not a shared client-side coercion shim.
    invalid = [
        ("v4_catalog_query", {"query": False}),
        ("v4_synthesize_passive", {"kind": "R"}),
        ("v4_synthesize_passive", {"value": 1000, "e_series": ""}),
        ("v4_plan809_traceability", {"course_code": "EL2110"}),
        ("v4_em2d_solve", {"mode": "parallel_plate", "rho_c_m3": "1e-10"}),
        ("v4_em2d_solve", {"mode": "coax", "rho_c_m3": 0}),
        ("v4_em2d_solve", {"mode": "loop", "rho_c_m3": 1e-10}),
        ("v4_em2d_solve", {"mode": "coax", "p2": .5}),
        ("v4_em2d_solve", {"mode": "parallel_plate", "p2": 0}),
        ("v4_em2d_solve", {"mode": "loop", "p2": 0}),
        ("v4_em2d_solve", {"mode": "helmholtz", "p2": -.01}),
        ("v4_em2d_solve", {"mode": "parallel_plate", "p2": .5, "rho_c_m3": 1e-10}),
        ("v4_electromechanical_sim", {"kind": "dc_motor", "locked_rotor": "false"}),
        ("v4_three_phase_analyze", {"connection": "Y"}),
        ("v4_fault_and_repair_tool", {"repair_actions": None}),
        ("v4_fault_and_repair_tool", {"repair_actions": ["apply_flux,solder_joint"]}),
        ("v4_fault_and_repair_tool", {"expand_ic": "LM741", "fault_id": "fault_cold_solder"}),
        ("v4_em3d_solve", {"mode": "sphere", "er": True}),
        ("v4_em3d_solve", {"mode": "sphere", "er": .5}),
        ("v4_em3d_solve", {"mode": "fdtd", "er": 0}),
        ("v4_em3d_solve", {"mode": "waveguide", "er": -1}),
        ("v4_em3d_solve", {"mode": "fem_coax", "er": 0}),
        ("v4_em3d_solve", {"mode": "fem_coax_p2", "er": 0.5}),
        ("v4_em3d_solve", {"mode": "fem_coax_p2", "er": "4.4"}),
        ("v4_em3d_solve", {"mode": "fem_coax_p2", "er": True}),
        ("v4_em3d_solve", {"mode": "pml", "er": .75}),
        ("v4_plc_run", {"program_or_scenario": "motor_starter", "num_scans": 4.5}),
        ("v4_vlsi_tcad_gdsii", {"mode": "tcad_wet", "na": "1.4"}),
        ("v4_vlsi_tcad_gdsii", {"mode": "gdsii", "cell_name": ""}),
        ("v4_vlsi_tcad_gdsii", {"mode": "gdsii", "path": "not-used.gds"}),
        ("v4_rf_ic_sim", {"kind": "not_a_mode"}),
        ("v4_rf_ic_sim", {"kind": "dds", "p1": -1, "p2": 0}),
        ("v4_rf_ic_sim", {"kind": "pll", "p1": 0}),
        ("v4_rf_ic_sim", {"kind": "ad633_am", "p2": -.2}),
        ("v4_cad_parametric_step", {"mode": "heatsink", "fin_count": 10.1}),
        ("v4_cad_parametric_step", {"mode": "enclosure", "material": ""}),
        ("arm_cortex_m_run", {"n_max": True}),
        ("memory_hierarchy_sim", {"pattern": "unknown"}),
        ("v4_advanced_device", {"p1": 500, "p2": 0}),
        ("v4_advanced_device", {"kind": "unknown"}),
        ("v4_advanced_device", {"kind": "ina128", "p1": "500"}),
        ("v4_advanced_device", {"kind": "ina128", "p2": "0"}),
        ("v4_advanced_device", {"kind": "ina128", "p2": None}),
        ("v4_advanced_device", {"kind": "ina128", "p2": False}),
        ("v4_advanced_device", {"kind": "ina128", "p2": 0, "p3": 1}),
        ("v4_sensor_sim", {"kind": "unknown_sensor"}),
        ("v4_sensor_sim", {"kind": "mpx5050dp", "p1": -5}),
        ("v4_sensor_sim", {"kind": "mpx5050dp", "p1": 16, "p2": 10.67}),
        ("v4_sensor_sim", {"kind": "mpx5050dp", "p1": "16"}),
        ("v4_sensor_sim", {"kind": "gps_nmea", "payload": "$GPGGA,180000.00,BADLAT,N,08430.5100,W,1,08,0.9,650.4,M,0.0,M,,*5C"}),
        ("v4_virtual_instrument", {"kind": "unknown_inst"}),
        ("v4_virtual_instrument", {"kind": "galvanometer", "p1": -10}),
        ("v4_virtual_instrument", {"kind": "aneng_sz02", "p1": True}),
        ("v4_mcu_multiarch_run", {"param": 10}),
        ("v4_mcu_multiarch_run", {"arch": ""}),
        ("v4_mcu_multiarch_run", {"arch": "pic16f84a", "param": None}),
        ("v4_mcu_multiarch_run", {"arch": "pic16f84a", "param": True}),
        ("v4_mcu_multiarch_run", {"arch": "pic16f84a", "param": 10.5}),
        ("v4_mcu_multiarch_run", {"arch": "pic16f84a", "extra": 1}),
        ("v4_mcu_multiarch_run", {"arch": "storage_nvme", "param": -5}),
        ("v4_vhdl_fpga_run", {"p1": 10}),
        ("v4_vhdl_fpga_run", {"mode": ""}),
        ("v4_vhdl_fpga_run", {"mode": "nexys4ddr", "p1": "48"}),
        ("v4_vhdl_fpga_run", {"mode": "nexys4ddr", "p1": None}),
        ("v4_vhdl_fpga_run", {"mode": "nexys4ddr", "p1": True}),
        ("v4_vhdl_fpga_run", {"mode": "nexys4ddr", "payload": 123}),
        ("v4_vhdl_fpga_run", {"mode": "nexys4ddr", "extra": 1}),
        ("v4_vhdl_fpga_run", {"mode": "74ls384n", "p1": 1e20, "p2": 2}),
        ("v4_vhdl_fpga_run", {"mode": "cd40192b", "p1": 5, "p2": -2147483648}),
    ]
    check({name for name, _ in invalid} == set(expected), f"las {len(expected)} rutas tienen caso negativo")
    for name, arguments in invalid:
        res = client.request("tools/call", {"name": name, "arguments": arguments})["result"]
        check(res.get("isError") is True, f"{name}: rechaza {arguments}")
        if name == "v4_vlsi_tcad_gdsii" and arguments.get("cell_name") == "":
            text = res["content"][0]["text"]
            actual = json.loads(text).get("error", "") if text.lstrip().startswith("{") else text.removeprefix("ERROR: ")
            check(actual == "Indique el nombre de la celda.", "GDSII: mismo rechazo explícito de nombre vacío")
        if name == "v4_advanced_device":
            field = next((k for k in ("p3", "p2", "p1") if k in arguments), "kind")
            message = "Falta el argumento: kind" if "kind" not in arguments else f"Argumento no válido: {field}"
            text = res["content"][0]["text"]
            actual = json.loads(text).get("error", "") if text.lstrip().startswith("{") else text.removeprefix("ERROR: ")
            check(actual == message, f"{name}: mensaje de validacion {message}")
    def run(name, arguments=None):
        result = client.call_tool(name, arguments)
        if reference:
            other = reference.call_tool(name, arguments)
            differing = [key for key in sorted(result.keys() | other.keys())
                         if key not in result or key not in other or result[key] != other[key]]
            check(not differing, f"{name}: respuesta live = headless, diferencias: {differing}")
        return result

    summary = run("v4_catalog_query")
    plan = run("v4_plan809_traceability")
    check(summary["ok"] and len(plan["courses"]) == summary["plan809CourseCount"] == 32
          and len(plan["laboratories"]) == summary["laboratoryCount"] == 19, "Plan 809 vs inventario")
    catalog = run("v4_catalog_query", {"query": "*"})["entries"]
    entry = next(e for e in catalog if "EL2110" in e["plan809Courses"] and "lab_dc_ac_circuits" in e["labIds"])
    status = entry["implementationStatus"]
    found = run("v4_catalog_query", {"course_code": "el2110", "lab_id": "lab_dc_ac_circuits", "status": status})
    check(found["entries"] == [e for e in catalog if e["implementationStatus"] == status
                               and "EL2110" in e["plan809Courses"] and "lab_dc_ac_circuits" in e["labIds"]]
          and 0 < found["matchCount"] < summary["entryCount"], "interseccion curso + laboratorio + estado")
    unrelated = run("v4_catalog_query", {"course_code": "EL2110", "lab_id": "lab_analog_electronics"})
    check(unrelated["ok"] and unrelated["matchCount"] == 0 and unrelated["entries"] == [],
          "Sin relacion en Plan 809 aunque una ficha comparta las dos etiquetas")
    for power, failed in ((.25, True), (10, False)):
        r = run("v4_synthesize_passive", {"value": 1000, "applied_voltage_v": 20, "rated_power_w": power})
        check(r["failedOpen"] is failed, f"resistencia 1k, 20 V / {power} W")
    em = run("v4_em2d_solve", {"mode": "parallel_plate", "p1": 7, "p2": 2})
    em2 = run("v4_em2d_solve", {"mode": "parallel_plate", "p1": 14, "p2": 3})
    check(abs(em2["storedEnergyJm"] / em["storedEnergyJm"] - 6) < .01, "EM2D: energia proporcional a er V^2")
    plates = {"mode": "parallel_plate", "p1": 2, "p2": 2}
    laplace = run("v4_em2d_solve", plates)
    check(laplace == run("v4_em2d_solve", dict(plates, rho_c_m3=0)) and abs(laplace["maxEFieldVm"] - 2) < 1e-5,
          "EM2D: carga omitida y cero conservan Laplace")
    for rho in (1.416670050048e-10, -1.416670050048e-10):
        charged = run("v4_em2d_solve", dict(plates, rho_c_m3=rho))
        check(charged["ok"] and abs(charged["maxEFieldVm"] - 6) < 1e-5
              and 2.33 < charged["storedEnergyJm"] / laplace["storedEnergyJm"] < 2.34
              and abs(charged["capacitanceNumericalFm"] / laplace["capacitanceNumericalFm"] - 1) < 1e-6,
              f"EM2D: Poisson en placas con rho={rho} C/m^3, campo, energia y capacitancia diferencial")
    for mode in ("wire", "loop", "helmholtz"):
        nominal = run("v4_em2d_solve", {"mode": mode})
        direct = run("v4_em2d_solve", {"mode": mode, "p1": 2, "p2": .1})
        reverse = run("v4_em2d_solve", {"mode": mode, "p1": -2, "p2": .1})
        off = run("v4_em2d_solve", {"mode": mode, "p1": 0})
        check(nominal == direct and direct["bCenterT"] > 0 and off["bCenterT"] == 0
              and abs(reverse["bCenterT"] + direct["bCenterT"]) < 1e-13,
              f"EM2D {mode}: I por defecto 2 A, inversion y desconexion")
    micro = run("v4_em2d_solve", {"mode": "wire", "p1": -2, "p2": 5e-5})
    check(abs(micro["bAnalyticalT"] + .008) < 1e-10 and micro["bCenterT"] < 0 and micro["relErrorPct"] < .1,
          "EM2D: hilo a 50 micrometros y -2 A")
    check_three_phase_route(client, run, check)
    er1, er3 = (run("v4_em3d_solve", {"mode": "parallel_plate_3d", "er": er}) for er in (1, 3))
    check(abs(er3["capacitanceNumericalF"] / er1["capacitanceNumericalF"] - 3) < .01, "EM3D: C proporcional a er")
    vacuum, dielectric = (run("v4_em3d_solve", {"mode": "pml", "er": er}) for er in (1, 4))
    check(dielectric["cflStable"] and abs(dielectric["dtPs"] / vacuum["dtPs"] - 2) < 1e-8
          and abs(vacuum["courantNumber"] - dielectric["courantNumber"]) < 1e-10,
          "EM3D PML: er=4 duplica el paso temporal sin modificar Courant")
    for shape, nodes, tets in (("fem_parallel_plate", 216, 625), ("fem_coax", 672, 2160)):
        fem = run("v4_em3d_solve", {"mode": shape, "er": 2.25})
        check(fem["nodeCount"] == nodes and fem["tetCount"] == tets and fem["relErrorPct"] < 2,
              f"EM3D {shape}: misma malla en CLI y Qt, {nodes} nodos, {tets} tetraedros")
    p2_mode = {"mode": "fem_coax_p2"}
    check(p2_mode["mode"] in props["v4_em3d_solve"]["mode"]["enum"], "EM3D anuncia coaxial P2 por MCP")
    p2_vac = run("v4_em3d_solve", p2_mode)
    p2_die = run("v4_em3d_solve", {**p2_mode, "er": 4.4})
    analytical = 2 * math.pi * 8.8541878128e-12 * 4.4 * .02 / math.log(3)
    check(all(p.get("ok") is True and p["mode"] == "coax_3d_tet_p2"
              and p["nodeCount"] == 1312 and p["tetCount"] == 640
              and p["pcgIterations"] > 0 and 0 <= p["residualNorm"] < 1e-10 for p in (p2_vac, p2_die))
          and math.isclose(p2_die["capacitanceAnalyticalF"], analytical, rel_tol=1e-9)
          and math.isclose(p2_die["capacitanceNumericalF"], analytical, rel_tol=.0025)
          and math.isclose(p2_die["capacitanceNumericalF"], 4.4 * p2_vac["capacitanceNumericalF"], rel_tol=1e-8),
          "EM3D P2 coaxial: malla T10, residuo final, referencia exacta y C proporcional a εr")
    motor = run("v4_electromechanical_sim", {"kind": "dc_motor", "locked_rotor": True, "param": .01})
    check(motor["thermalTrip"] and motor["steadyOmegaRadS"] == 0, "motor bloqueado")
    boost = run("v4_electromechanical_sim", {"kind": "boost", "v_in": 16, "param": .35, "r_load": 22})
    check(boost["topology"] == "boost" and abs(boost["voutIdealV"] - 16 / .65) < 1e-8
          and boost["pInW"] > boost["pOutW"] > 0, "convertidor boost a 16 V, 35%, 22 ohm")
    fix = run("v4_fault_and_repair_tool", {"fault_id": "fault_cold_solder"})
    check(fix["appliedActions"] == fix["requiredActions"] and fix["repairRestoredNominal"],
          "reparacion omitida aplica la receta de la averia")
    repaired = run("v4_fault_and_repair_tool", {"fault_id": "fault_cold_solder", "repair_actions": fix["requiredActions"]})
    check(fix["requiredActions"] and repaired["repairRestoredNominal"], "reparacion por secuencia explicita")
    wrong = client.request("tools/call", {"name": "v4_fault_and_repair_tool",
                                         "arguments": {"fault_id": "fault_cold_solder", "repair_actions": []}})["result"]
    check(wrong.get("isError") and not json.loads(wrong["content"][0]["text"])["repairRestoredNominal"],
          "reparacion vacia no ejecuta receta por defecto")
    plc = run("v4_plc_run", {"program_or_scenario": "motor_starter", "num_scans": 11, "cycle_time_ms": 5})
    check(plc["scansExecuted"] == 11 and plc["totalTimeMs"] == 55 and not plc["finalVars"]["MOTOR_DELTA"],
          "PLC: ventana corta previa a transicion")
    ladder = run("v4_plc_run", {"program_or_scenario": "ladder_blocks", "num_scans": 3, "cycle_time_ms": 5})
    check(ladder["ok"] and ladder["language"] == "LD" and ladder["scansExecuted"] == 3
          and ladder["totalTimeMs"] == 15 and ladder["counters"]["Started"]["cv"] == 1
          and ladder["counters"]["Parts"]["cv"] == 1 and not ladder["finalVars"]["BatchDone"]
          and ladder["timers"]["Pulse"]["q"] and ladder["timers"]["OffTimer"]["q"]
          and not ladder["timers"]["OnTimer"]["q"], "PLC Ladder: lote en curso a 15 ms")
    default_masks = run("v4_vlsi_tcad_gdsii", {"mode": "gdsii"})
    custom_masks = run("v4_vlsi_tcad_gdsii", {"mode": "gdsii", "cell_name": "INV_TEC_TEST"})
    check(default_masks["cellName"] == "CMOS_INV_X1" and custom_masks["cellName"] == "INV_TEC_TEST"
          and all(item["ok"] and item["parsedBoundaryCount"] == 11 and "exportRevision" not in item
                  and "maskPreview" not in item for item in (default_masks, custom_masks)),
          "GDSII: omisión usa ejemplo y análisis remoto no entrega ticket de exportación")
    tcad = run("v4_vlsi_tcad_gdsii", {"mode": "tcad_dry", "wavelength_nm": 248, "na": 1})
    check(abs(tcad["rayleighResolutionNm"] - 86.8) < .001, "litografia: 0.35 x 248 nm / NA")
    implant = tcad["implantProfile"]
    check(tcad["peakSurfaceConcCm3"] == implant["peakConcentrationCm3"]
          and abs(implant["peakConcentrationCm3"] / 4.475698396486317e18 - 1) <= .002
          and abs(implant["surfaceConcentrationCm3"] / 2.1870504695959455e18 - 1) <= .002
          and abs(implant["peakDepthUm"] - .148872504774516) <= implant["meshPitchUm"] <= .006277,
          "TCAD dry: el pico subsuperficial no representa C(0)")
    for diff_mv, expected_v in ((None, 1.01), (0, 0), (-0.0, 0), (-.001, -.000101), (.001, .000101)):
        args = {"kind": "ina128", "p1": 500}
        if diff_mv is not None:
            args["p2"] = diff_mv
        ina = run("v4_advanced_device", args)
        check(ina["ok"] and ina["metrics"]["gain"] == 101 and abs(ina["metrics"]["vOutV"] - expected_v) < 1e-12,
              f"INA128: entrada diferencial {diff_mv} mV con Rg=500 ohm")
    dds = run("v4_rf_ic_sim", {"kind": "dds"})
    check(abs(dds["actualFreqHz"] - 100000) < .05, "DDS: frecuencia omitida conserva 100 kHz")
    for vin in (-4, 0, 4):
        dc = run("v4_rf_ic_sim", {"kind": "ad633_dc", "p1": vin})
        check(abs(dc["outputDcV"] - .2 * vin) < 1e-12, f"AD633: salida con Y1={vin} V")
    off = run("v4_rf_ic_sim", {"kind": "ad633_dsb_sc", "p1": -4, "p2": 0})
    check(off["outputVrms"] == off["lowerSidebandV"] == off["sidebandOrSecondHarmonicV"] == 0,
          "AD633: indice cero suprime ambas bandas en DSB-SC")
    rf = run("v4_rf_ic_sim", {"kind": "ad633_dsb_sc", "p1": 4, "p2": .5})
    check(rf["mode"] == "dsb_sc" and rf["primaryHarmonicV"] < .01
          and abs(rf["lowerSidebandV"] - 1) < .01 and abs(rf["sidebandOrSecondHarmonicV"] - 1) < .01,
          "AD633 DSB-SC: portadora suprimida, USB y LSB de 1 V")
    model = run("v4_cad_parametric_step", {"mode": "heatsink", "material": "Aluminum_6061",
                                             "width_mm": 80, "depth_mm": 60, "height_mm": 30, "fin_count": 12, "power_w": 9})
    check(model["stepCheck"]["eulerValid"] and abs(model["heatsinkTempC"] - (25 + 9 * model["rThetaSaCW"])) < .01,
          "disipador STEP y potencia de 9 W")
    arm = run("arm_cortex_m_run", {"n_max": 7.0})
    check(arm["ok"] and arm["r0"] == 28, "ARM suma hasta 7")
    mem = run("memory_hierarchy_sim", {"pattern": "strided"})
    check(mem["totalAccesses"] == 512, "traza de memoria strided")
    pic = run("v4_mcu_multiarch_run", {"arch": "pic16f84a", "param": 10})
    check(pic["ok"] and pic["metrics"]["wReg"] == 55, "live=headless v4_mcu_multiarch_run PIC16F84A")
    mem3 = run("v4_mcu_multiarch_run", {"arch": "mem_l1l2l3_vm", "param": 16})
    check(mem3["ok"] and mem3["metrics"]["l3Hits"] > 0 and mem3["metrics"]["roWriteFaultCaught"] == 1,
          "live=headless v4_mcu_multiarch_run L1/L2/L3 + TLB write fault")
    nx = run("v4_vhdl_fpga_run", {"mode": "nexys4ddr", "p1": 65535, "p2": 5, "payload": "E3,J15,H17"})
    check(nx["ok"] and nx["metrics"]["switches16"] == 65535 and nx["metrics"]["leds16Sum"] == 510,
          "live=headless v4_vhdl_fpga_run Nexys 4 DDR 0xFFFF")
    vh = run("v4_vhdl_fpga_run", {"mode": "vhdl_eval", "p1": 1, "p2": 1,
                                  "payload": "entity e is port(a, b : in std_logic; end_flag : out std_logic); end e; architecture rtl of e is begin end_flag <= '1' when a = '1' and b = '1' else '0'; end rtl;"})
    check(vh["ok"] and vh["metrics"]["sig_end_flag"] == 1,
          "live=headless v4_vhdl_fpga_run VHDL end_flag + compound when..else")
    gal = run("v4_virtual_instrument", {"kind": "galvanometer", "p1": 1010, "p2": 100, "p3": 50})
    check(gal["ok"] and abs(gal["measurements"]["galvCurrentMicroA"] + 11.281588) < 1e-3,
          "live=headless v4_virtual_instrument galvanometer MNA")
    mpx = run("v4_sensor_sim", {"kind": "mpx5050dp", "p1": 16, "p2": 5})
    check(mpx["ok"] and mpx["metrics"]["educationalOnly"] == 1 and mpx["metrics"]["clinicallyValidated"] == 0,
          "live=headless v4_sensor_sim MPX5050DP")


def check_v4_cli(check):
    exe = os.path.join(ROOT, "build", "lab_cli.exe")

    def run(*args):
        result = subprocess.run([exe, *args], capture_output=True, encoding="utf-8", timeout=20, check=True)
        return json.loads(result.stdout)

    trace = run("--v4-trace", "0.1:3:35:1.6:25:1000000:10:2:mat_copper:mat_fr4")
    check(46 < trace["microstripZ0Ohms"] < 54 and trace["acLossW"] >= trace["dcLossW"] > .06,
          "CLI pista 2 A RMS")
    wire = run("--v4-wire", "1:1:20:1e6:2:mat_copper")
    check(wire["ok"] and wire["schema"] == "tec.wire-physics/4.0"
          and abs(wire["dcResistanceOhms"] - .021390424351550735) < 1e-10
          and abs(wire["acResistanceOhms"] - .08758099107576052) < 1e-10
          and abs(wire["internalReactanceOhms"] - .08167677552765197) < 1e-10
          and abs(wire["acLossW"] - 4 * wire["acResistanceOhms"]) < 1e-10,
          "CLI conductor redondo: cobre 1 m x 1 mm a 1 MHz, 2 A RMS")
    check(run("--v4-synth-passive", "C:1.21e-9:E96")["smdCode"] == ""
          and run("--v4-synth-passive", "C:4.7e-13:E24")["smdCode"] == "R47",
          "CLI capacitor: no perder cifras ni redondear 0.47 pF a cero")
    plates = ("--v4-em2d", "parallel_plate", "--v4-p1", "2", "--v4-p2", "2")
    laplace = run(*plates)
    check(laplace == run(*plates, "--v4-rho-c-m3", "0") and abs(laplace["maxEFieldVm"] - 2) < 1e-5,
          "CLI placas: carga cero conserva la respuesta de Laplace")
    for rho in ("1.416670050048e-10", "-1.416670050048e-10"):
        field = run(*plates, "--v4-rho-c-m3", rho)
        check(field["ok"] and abs(field["maxEFieldVm"] - 6) < 1e-5
              and 2.33 < field["storedEnergyJm"] / laplace["storedEnergyJm"] < 2.34
              and abs(field["capacitanceNumericalFm"] / laplace["capacitanceNumericalFm"] - 1) < 1e-6,
              f"CLI Poisson uniforme: campo, energia y C diferencial a rho={rho} C/m^3")
    micro = run("--v4-em2d", "wire", "--v4-p1", "-2", "--v4-p2", "5e-5")
    check(abs(micro["bAnalyticalT"] + .008) < 1e-10 and micro["bCenterT"] < 0
          and run("--v4-em2d", "loop", "--v4-p1", "0")["bCenterT"] == 0,
          "CLI EM2D: corriente con signo y cero, sin sustituir por el valor por defecto")
    check(abs(run("--v4-rf-ic", "ad633_dc", "--v4-p1", "-4")["outputDcV"] + .8) < 1e-12
          and run("--v4-rf-ic", "ad633_dsb_sc", "--v4-p1", "-4", "--v4-p2", "0")["outputVrms"] == 0,
          "CLI AD633: entrada negativa e indice cero no equivalen a parametros omitidos")
    phase = run("--v4-three-phase", "208:10:0:10:0:10:0:Y")
    check(abs(phase["activePowerW"] - 4326.4) < .01 and phase["neutralCurrentA"] < .001,
          "CLI trifasica Y equilibrada")
    timing = run("--v4-digital-timing", "74LS:10:5:01:1")
    check(timing["setupViolation"] and timing["resolvedBus"] == "X" and timing["staticHazardGlitch"],
          "CLI temporizacion, contencion y glitch")
    ecg = run("--v4-ecg", "75:0.08:250")
    check(ecg["educationalOnly"] and not ecg["clinicallyValidated"] and ecg["bpmError"] < 1.5
          and ecg["snrImprovementDb"] > 6, "CLI AD8232: senal sintetica educativa y rechazo de 60 Hz")
    ladder = run("--v4-plc", "ladder_blocks")
    check(ladder["ok"] and ladder["language"] == "LD" and ladder["scansExecuted"] == 7
          and ladder["totalTimeMs"] == 70 and ladder["counters"]["Started"]["cv"] == 2
          and ladder["counters"]["Parts"]["cv"] == 0 and ladder["counters"]["Parts"]["q"]
          and ladder["finalVars"]["BatchDone"] and ladder["finalVars"]["SetWins.Q1"]
          and not ladder["finalVars"]["ResetWins.Q1"] and ladder["timers"]["OffTimer"]["q"]
          and not ladder["timers"]["Pulse"]["q"], "CLI Ladder: lote completo y prioridades SR/RS")
    thermal = run("--v4-physics", "carnot:500:300:2000")
    check(thermal["conservationVerified"] and thermal["secondaryMetric"] == 800, "CLI Carnot 800 J")
    with tempfile.TemporaryDirectory() as td:
        step, stl = (os.path.join(td, "modelo." + ext) for ext in ("step", "stl"))
        cad = run("--v4-cad", "enclosure", "--cad-step-out", step, "--cad-stl-out", stl)
        check(os.path.getsize(step) == cad["stepBytes"] > 0 and os.path.getsize(stl) == cad["stlBytes"] > 0,
              "exportaciones CLI STEP y STL")
        for bad in [("--v4-cad", "enclosure", "--cad-step-out", td), ("--v4-physics", "shm:0:0:0"),
                    ("--v4-wire", "1:0:20:1e6:2:mat_copper"),
                    ("--v4-rf-ic", "dds", "--v4-p1", "-1", "--v4-p2", "0"),
                    ("--v4-rf-ic", "pll", "--v4-p1", "0"),
                    ("--v4-em2d", "coax", "--v4-rho-c-m3", "1e-10"),
                    ("--v4-em2d", "wire", "--v4-p2", "0"),
                    ("--v4-em3d", "pml", "--v4-er", "0.5"),
                    ("--v4-em3d", "fem_parallel_plate", "--v4-er", "0.5"),
                    ("--v4-em2d", "parallel_plate", "--v4-p2", "0.5"),
                    ("--v4-em2d", "parallel_plate", "--v4-rho-c-m3", "NaN"),
                    ("--v4-ecg", "75:0.08:0"), ("--v4-motor", "12:rubbish:1"), ("--v4-converter", "buck:12:0.5oops:10"),
                    ("--v4-synth-passive", "R:1000:E24:1:NaN:20"), ("--v4-vlsi-cmos", "1.8:bad:1.15"),
                    ("--v4-digital-timing", "74LS:10:5:Q:1"), ("--v4-three-phase", "208:10:0")]:
            cp = subprocess.run([exe, *bad], capture_output=True, timeout=20)
            check(cp.returncode in (1, 2), f"CLI rechaza salida o argumentos invalidos: {bad[0]}")


def main():
    cli = McpClient()
    fails = 0
    def check(cond, msg):
        nonlocal fails
        if not cond:
            print("FAIL:", msg)
            fails += 1
        else:
            print("OK  :", msg)

    try:
        init = cli.request("initialize")
        check(init["result"]["serverInfo"]["name"] == "tec-electronics-lab-mcp", "initialize serverInfo")
        tools = cli.request("tools/list")["result"]["tools"]
        names = {t["name"] for t in tools}
        check({"lab_state", "place_component", "set_probe", "read_screen", "audit_precision"} <= names,
              f"tools/list expone {len(names)} herramientas")
        place = next(t for t in tools if t["name"] == "place_component")["inputSchema"]["properties"]
        check({"subtype", "rated_power_w"} <= place.keys(), "place_component anuncia subtipo y potencia")

        check_em_smith_headless(cli, tools, check)
        check_v4_routes(cli, tools, check)
        check_v4_cli(check)
        status = cli.call_tool("live_status")
        check(status["mode"] == "headless_cli" and not status["connected"] and status["url"] is None
              and not {"connect_live_gui", "launch_live_gui"} & names,
              "MCP headless aislado de la GUI y de LAB_LIVE_URL")
        inv = cli.call_tool("list_instruments")["instruments"]
        psu = next(x for x in inv if x["id"] == "gpe2323")
        hk = next(x for x in inv if x["id"] == "hdg3000b")
        check(psu["model"] == "GPE-2323" and "series" in hk["model"].lower(),
              "inventario confirma GPE-2323 y Hantek serie")

        audit = cli.call_tool("audit_precision")
        check(audit["all_passed"] is True and len(audit["checks"]) == 3,
              f"audit_precision 10V/1M/1M pasa: {audit['checks']}")

        cli.call_tool("set_preset", {"preset_id": 5})
        before = cli.call_tool("set_gen", {"offset": 0.5})
        after = cli.call_tool("set_gen", {"load50": True})
        gen = cli.call_tool("lab_state")["state"]["gen"]
        check(gen["load50"] and gen["vpp"] == 2 and gen["offset"] == 0.25
              and before["scope"] == after["scope"], "HighZ a 50 Ohm sin modificar la salida")
        cli.call_tool("set_gen", {"load50": False, "vpp": 3, "offset": 0.2})
        gen = cli.call_tool("lab_state")["state"]["gen"]
        check(not gen["load50"] and gen["vpp"] == 3 and gen["offset"] == 0.2,
              "set_gen respeta amplitud y offset explicitos al cambiar referencia")

        cli.call_tool("set_preset", {"preset_id": 10})
        product = cli.call_tool("set_scope_math", {"mode": "ch1*ch2"})["scope"]
        check(product["math_mode"] == 3 and 3.2 < product["math_vpp"] < 3.4,
              f"Math CH1*CH2 via MCP: {product['math_vpp']:.4f} V^2 pp")
        rc = cli.call_tool("run_ac_bode_sweep")
        # Double the resistor in place, without changing the preset ID.
        rm = next(c for c in cli.call_tool("lab_state")["state"]["comps"] if c["id"] == "Rm")
        cli.call_tool("place_component", {"id": rm["id"], "kind": "R", "a": rm["a"], "b": rm["b"], "nominal": 2000})
        changed = cli.call_tool("run_ac_bode_sweep")
        f0, f1 = rc["cutoffMinus3DbHz"], changed["cutoffMinus3DbHz"]
        check(rc["ok"] and changed["ok"] and 14500 < f0 < 15500 and 7500 < f1 < 8000,
              f"Bode usa RC editado: Rm 1k a 2k, fc {f0} a {f1} Hz")

        # Flujo real (H01 + H05): con probe off, osciloscopio desconectado (=0V) y nodo teórico=5V; al conectar 1x cae a 3.333333V
        cli.call_tool("set_preset", {"preset_id": 0})
        cli.call_tool("set_dmm_mode", {"probes": "off"})
        m_off = cli.call_tool("set_probe", {"ch": 1, "mode": "off"})
        check(abs(m_off["circuit"]["node_mid_v"] - 5.0) < 1e-4 and abs(m_off["scope"]["ch1_dc"]) < 1e-9,
              f"H01 off via MCP -> node={m_off['circuit']['node_mid_v']:.4f}V scope={m_off['scope']['ch1_dc']:.4f}V")
        m = cli.call_tool("set_probe", {"ch": 1, "mode": "1x"})
        check(abs(m["scope"]["ch1_dc"] - 10.0 / 3.0) < 1e-4, f"sonda 1x via MCP -> {m['scope']['ch1_dc']:.6f} V")
        m_psu = cli.call_tool("set_psu", {"mode": "series", "voltage": 10.0})
        check(abs(m_psu["psu"]["series_vout"] - 20.0) < 0.05, f"H05 GPE-2323 series via MCP -> {m_psu['psu']['series_vout']:.4f} V")
        cli.call_tool("set_psu", {"mode": "indep", "voltage": 10.0})
        cli.call_tool("set_probe", {"ch": 1, "mode": "1x"})
        m_scr = cli.call_tool("read_screen", {"instrument": "scope"})
        check(os.path.exists(m_scr["image_path"]), f"read_screen genera {m_scr['image_path']}")

        # Cambiar componente + guardar/cargar proyecto
        with tempfile.TemporaryDirectory() as td:
            p = os.path.join(td, "proj.json")
            cli.call_tool("place_component", {"id": "R3", "kind": "R", "a": "H:3:6", "b": "H:3:11", "nominal": 1000000.0})
            m2 = cli.call_tool("measure")
            check(abs(m2["scope"]["ch1_dc"] - 2.5) < 1e-4, f"componente extra R3 en paralelo carga el nudo -> {m2['scope']['ch1_dc']:.4f} V")
            cli.call_tool("save_project", {"path": p})
            cli.call_tool("set_preset", {"preset_id": 1})
            m_load = cli.call_tool("load_project", {"path": p})
            check(abs(m_load["scope"]["ch1_dc"] - m2["scope"]["ch1_dc"]) < 1e-5, "save/load project preserva circuito exacto")

            # Fase 1 y Fase 2 MCP tools: mesa vacia, patilla desconectada, ngspice crosscheck, Lab 8 Math/isolator, SPICE .cir y CSV
            check({"set_solver_backend", "clear_breadboard", "disconnect_pin", "set_scope_math",
                   "set_ground_isolator", "export_spice_netlist", "export_scope_csv"} <= names,
                  "tools/list expone herramientas Fase 1 y Fase 2")

            m_empty = cli.call_tool("clear_breadboard")
            check(not m_empty["scope"]["ch1_connected"] and not m_empty["psu"]["on"],
                  "clear_breadboard deja mesa vacia y sin sondas")

            # Exercise the actual stdio -> CLI -> JSON path, not just the schema.
            power = dict(id="RP", kind="R", a="H:4:6", b="H:4:18", nominal=47)
            film = dict(id="CF", kind="C", a="H:14:31", b="H:14:34", nominal=220e-9)
            cli.call_tool("place_component", dict(power, subtype="POWER_AXIAL", rated_power_w=5))
            cli.call_tool("place_component", dict(film, subtype="FILM"))
            cli.call_tool("place_component", dict(power, nominal=56))
            cli.call_tool("place_component", dict(film, a=film["b"], b=film["a"]))
            cli.call_tool("save_project", {"path": p})
            cli.call_tool("clear_breadboard")
            cli.call_tool("load_project", {"path": p})
            parts = {c["id"]: c for c in cli.call_tool("lab_state")["state"]["comps"]}
            check(parts["RP"]["subtype"] == "POWER_AXIAL" and parts["RP"]["rated_power_w"] == 5
                  and parts["RP"]["nominal"] == 56 and parts["CF"]["subtype"] == "FILM"
                  and parts["CF"]["nominal"] == film["nominal"] and parts["CF"]["a"] == film["b"],
                  "edición de valor, inversión de terminales y save/load preservan subtipo y potencia")
            for bad in ({"rated_power_w": 0}, {"rated_power_w": 1001}, {"subtype": 42}):
                rejected = cli.request("tools/call", {"name": "place_component", "arguments": dict(power, **bad)})
                current = {c["id"]: c for c in cli.call_tool("lab_state")["state"]["comps"]}
                check(rejected["result"]["isError"] and current == parts, f"rechaza {bad} sin mutar la mesa")
            cli.call_tool("place_component", dict(power, subtype="", rated_power_w=.5))
            changed = next(c for c in cli.call_tool("lab_state")["state"]["comps"] if c["id"] == "RP")
            check(changed["subtype"] == "" and changed["rated_power_w"] == .5,
                  "actualización explícita de subtipo y potencia sin inferencia por valor")
            cli.call_tool("place_component", dict(power, subtype="POWER_AXIAL", rated_power_w=5))
            cli.call_tool("place_component", dict(power, kind="C", nominal=film["nominal"]))
            replaced = next(c for c in cli.call_tool("lab_state")["state"]["comps"] if c["id"] == "RP")
            check(replaced["kind"] == "C" and replaced["subtype"] == "" and replaced["rated_power_w"] == .25,
                  "otro tipo con el mismo ID no hereda el encapsulado ni la potencia")

            cli.call_tool("set_preset", {"preset_id": 13})
            m_rc = cli.call_tool("set_solver_backend", {"backend": "crosscheck"})
            check(m_rc["solver"]["crosscheck_ran"] and m_rc["solver"]["within_1pct"],
                  f"Preset 13 RC crosscheck via MCP: active={m_rc['solver']['active']} diff={m_rc['solver']['max_rel_pct']:.3f}%")

            m_disc = cli.call_tool("disconnect_pin", {"id": "R1", "pin": "B", "disconnected": True})
            check(abs(m_disc["scope"]["ch1_dc"]) < 1e-3,
                  f"disconnect_pin R1.B abre rama -> ch1_dc={m_disc['scope']['ch1_dc']:.4f}V")
            m_rec = cli.call_tool("disconnect_pin", {"id": "R1", "pin": "B", "disconnected": False})
            check(abs(m_rec["scope"]["ch1_dc"] - 5.0) < 0.05,
                  f"disconnect_pin reconnect R1.B recupera -> ch1_dc={m_rec['scope']['ch1_dc']:.4f}V")

            cir_p = os.path.join(td, "rc.cir")
            csv_p = os.path.join(td, "rc.csv")
            r_cir = cli.call_tool("export_spice_netlist", {"path": cir_p})
            r_csv = cli.call_tool("export_scope_csv", {"path": csv_p})
            check(os.path.exists(cir_p) and r_cir["bytes"] > 200 and ".print tran" in open(cir_p, encoding="utf-8").read(),
                  f"export_spice_netlist genera {r_cir['bytes']} bytes con .print tran")
            check(os.path.exists(csv_p) and r_csv["bytes"] > 1000,
                  f"export_scope_csv genera {r_csv['bytes']} bytes")

            cli.call_tool("set_preset", {"preset_id": 14})
            cli.call_tool("set_scope_math", {"mode": "ch1-ch2"})
            cli.call_tool("set_ground_isolator", {"isolated": False})
            m_l8 = cli.call_tool("set_solver_backend", {"backend": "crosscheck"})
            check(m_l8["solver"]["within_1pct"] and 4.8 < m_l8["scope"]["math_vpp"] < 5.7,
                  f"Lab 8 Math via MCP: diff={m_l8['solver']['max_rel_pct']:.4f}% math_vpp={m_l8['scope']['math_vpp']:.3f}V")

            # Multi-architecture MCUs, VHDL/FPGA/Nexys 4 DDR, and BOM instruments/sensors/materials via MCP
            check({"v4_mcu_multiarch_run", "v4_vhdl_fpga_run"} <= names,
                  "tools/list expone v4_mcu_multiarch_run y v4_vhdl_fpga_run")
            r_pic = cli.call_tool("v4_mcu_multiarch_run", {"arch": "pic16f84a", "param": 10})
            check(r_pic["ok"] and r_pic["metrics"]["wReg"] == 55 and r_pic["metrics"]["portB"] == 55,
                  "MCP v4_mcu_multiarch_run PIC16F84A sum=55")
            r_msp = cli.call_tool("v4_mcu_multiarch_run", {"arch": "msp430g2553", "param": 10})
            check(r_msp["ok"] and r_msp["metrics"]["r5Sum"] == 55 and r_msp["metrics"]["lpm0Entered"] == 1,
                  "MCP v4_mcu_multiarch_run MSP430G2553 sum=55 + LPM0")
            r_bad_arch = cli.request("tools/call", {"name": "v4_mcu_multiarch_run", "arguments": {"arch": "bogus_isa"}})
            check(r_bad_arch["result"].get("isError") is True, "MCP v4_mcu_multiarch_run rechaza ISA desconocida")

            r_booth = cli.call_tool("v4_vhdl_fpga_run", {"mode": "74ls384n", "p1": -25, "p2": 13})
            check(r_booth["ok"] and r_booth["metrics"]["product16"] == -325 and r_booth["metrics"]["isBoothMultiplierNotDff"] == 1,
                  "MCP v4_vhdl_fpga_run 74LS384N Booth -25*13=-325")
            r_nexys = cli.call_tool("v4_vhdl_fpga_run", {"mode": "nexys4ddr", "p1": 48, "p2": 5, "payload": "E3,J15,H17"})
            check(r_nexys["ok"] and r_nexys["metrics"]["timingMet"] == 1, "MCP v4_vhdl_fpga_run Nexys 4 DDR STA")
            r_bad_pin = cli.request("tools/call", {"name": "v4_vhdl_fpga_run", "arguments": {"mode": "nexys4ddr", "p1": 16, "p2": 4, "payload": "ZZ99"}})
            check(r_bad_pin["result"].get("isError") is True, "MCP v4_vhdl_fpga_run rechaza pin XDC invalido")

            r_galv = cli.call_tool("v4_virtual_instrument", {"kind": "galvanometer", "p1": 1010, "p2": 100, "p3": 50})
            check(r_galv["ok"] and abs(r_galv["measurements"]["galvCurrentMicroA"] - (-11.281588)) < 1e-3,
                  "MCP galvanometer MNA Wheatstone exacto")
            r_sz02 = cli.call_tool("v4_virtual_instrument", {"kind": "aneng_sz02", "p1": 10, "p2": 0, "p3": 2})
            check(r_sz02["ok"] and r_sz02["measurements"]["trueRms"] == 1 and abs(r_sz02["measurements"]["displayedVoltageV"] - 10.0) < 0.02,
                  "MCP ANENG SZ02 True-RMS")
            r_mpx = cli.call_tool("v4_sensor_sim", {"kind": "mpx5050dp", "p1": 16, "p2": 5})
            check(r_mpx["ok"] and r_mpx["metrics"]["educationalOnly"] == 1 and r_mpx["metrics"]["clinicallyValidated"] == 0,
                  "MCP MPX5050DP + ADS1115 educativo")
            r_opt = cli.call_tool("v4_subsystem_model", {"domain": "materials_advanced", "model": "optical_materials", "p1": 0, "p2": 587.56, "p3": 5})
            check(r_opt["ok"] and abs(r_opt["metrics"]["refractiveIndex"] - 1.5168) < 0.001,
                  "MCP materials_advanced optical_materials N-BK7")
            r_bga = cli.call_tool("v4_subsystem_model", {"domain": "workbench_tools", "model": "bga_reballing", "p1": 0.45, "p2": 0.80, "p3": 0.12})
            check(r_bga["ok"] and r_bga["metrics"]["releasePass"] == 1,
                  "MCP workbench_tools bga_reballing IPC-7525")
    finally:
        cli.close()

    if fails:
        print(f"RESUMEN MCP: {fails} fallo(s)")
        return 1
    print("RESUMEN MCP: todas las pruebas pasaron OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
