#!/usr/bin/env python3
"""Compilación real con arduino-cli (arduino:avr:uno) y ejecución de binarios Intel .hex
en el núcleo ATmega328P (TWI/I2C PCF8574+HD44780, Timer0/Timer1 ISR, Servo, L298N, NACK).
Retorna 77 (SKIP_RETURN_CODE) si arduino-cli no está instalado.
--manifest-only valida el contrato del lote sin compilador ni ejecución de HEX."""
from __future__ import annotations

from contextlib import redirect_stdout
from io import StringIO
from itertools import product
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent
LAB_CLI = Path(sys.argv[1]).resolve() if len(sys.argv) >= 2 else (ROOT / "build" / "lab_cli.exe")
sys.path.insert(0, str(ROOT / "tools"))
import compile_tec_sketches as cts


PANTALLA = Path("P2/Arduino/Codigo_pantalla/Codigo_pantalla.ino")
PANTALLA_SHA = "604605dceb5a23bb1f028661475926230478ef7942d3a76654be6ce45f4aa4d1"


def expected_pantalla_failure(source: Path, result: dict) -> bool:
    """Only the original P2 input and its one observed AVR diagnostic count."""
    if (source.parts[-len(PANTALLA.parts):] != PANTALLA.parts
            or result.get("sketch") != PANTALLA.name or result.get("source_sha256") != PANTALLA_SHA
            or result.get("fqbn") != "arduino:avr:uno" or result.get("ok") is not False
            or result.get("exit_code") != 1 or "hex_path" in result):
        return False
    log = result.get("stderr", "") + "\n" + result.get("stdout", "")
    log = re.sub(r"\x1b\[[0-9;]*m", "", log).replace("\\", "/")
    errors = [line.strip() for line in log.splitlines() if re.search(r"\berror\s*:", line, re.I)]
    return len(errors) == 1 and re.fullmatch(
        r"(?:.*/)?Codigo_pantalla/Codigo_pantalla\.ino:49:1:\s*error:\s*"
        r"['‘]binario_txt['’] was not declared in this scope", errors[0]) is not None


def check_manifest_contract(check):
    # The default permits partial compilation; strict mode never reports 3/4 as success.
    cases = 0
    for n in range(9):
        for states in product((False, True), repeat=n):
            for strict in (False, True):
                report = cts.compilation_summary([{"ok": s} for s in states], require_all=strict)
                expected = {"ok": bool(n) and (all(states) if strict else any(states)),
                            "success_policy": "all" if strict else "any",
                            "all_compiled": bool(n) and all(states),
                            "partial": any(states) and not all(states),
                            "total": n, "compiled": states.count(True), "failed": states.count(False)}
                cases += report == expected
    check(cases == 1022, f"Política de compilación: {cases}/1022 lotes de 0 a 8 sketches")
    for invalid in ({}, {"ok": 1}, {"ok": "false"}, {"ok": None}):
        try:
            cts.compilation_summary([invalid])
        except ValueError:
            continue
        check(False, f"Estado inválido aceptado: {invalid!r}")

    msg = "tmp/Codigo_pantalla/Codigo_pantalla.ino:49:1: error: 'binario_txt' was not declared in this scope"
    failure = {"sketch": PANTALLA.name, "source_sha256": PANTALLA_SHA, "ok": False,
               "fqbn": "arduino:avr:uno", "exit_code": 1, "stderr": msg}
    variants = (msg, msg.replace("/", "\\"), msg.replace("'binario_txt'", "‘binario_txt’"),
                msg.replace("error:", "\x1b[31merror:\x1b[0m") + "\r\nError durante la compilación: exit status 1")
    check(all(expected_pantalla_failure(PANTALLA, {**failure, "stderr": v}) for v in variants),
          "Diagnóstico de P2: separadores, comillas y ANSI")
    wrong = [{"ok": True}, {"source_sha256": "0" * 64}, {"sketch": "otro.ino"},
             {"exit_code": 0}, {"fqbn": "arduino:avr:mega"}, {"hex_path": "old.hex"},
             {"stdout": "otro.cpp:3:1: fatal error: x"}]
    wrong += [{"stderr": v} for v in ("binario_txt", msg.replace("49:1", "48:1"), msg.replace("49:1", "49:2"),
                                      msg.replace("pantalla.ino", "servos.ino"), msg.replace("error:", "warning:"),
                                      msg.replace("binario_txt", "otro"), msg.replace("not declared", "redefined"),
                                      msg + "\n" + msg, msg + "\notro.cpp:1:1: error: x")]
    check(not expected_pantalla_failure(Path("P3") / PANTALLA.relative_to("P2"), failure)
          and not any(expected_pantalla_failure(PANTALLA, {**failure, **w}) for w in wrong),
          f"P2: {len(wrong) + 1} variantes ajenas al fallo original descartadas")

    # Exercise actual argument parsing, return code, console JSON and persisted manifest.
    with tempfile.TemporaryDirectory(prefix="tec_manifest_test_") as td:
        base = Path(td)
        samples = [{"sketch": f"s{i}.ino", "ok": True} for i in range(3)] + [failure]
        for s in samples:
            (base / s["sketch"]).touch()
        for strict in (False, True):
            output = StringIO()
            with (patch.object(cts, "find_arduino_cli", return_value=(Path("mock-cli"), None)),
                  patch.object(cts, "find_drive_copy_root", return_value=base),
                  patch.object(cts, "compile_sketch", side_effect=lambda cli, cfg, src, *a:
                               next(s for s in samples if s["sketch"] == src.name)),
                  redirect_stdout(output)):
                rc = cts.main(["--out-dir", str(base)] + (["--require-all"] if strict else []))
            manifest = json.loads((base / "compile_manifest.json").read_text(encoding="utf-8"))
            check(rc == int(strict) and manifest == json.loads(output.getvalue())
                  and manifest["ok"] is not strict and manifest["partial"] and not manifest["all_compiled"]
                  and manifest["success_policy"] == ("all" if strict else "any")
                  and manifest["compiled"] == 3 and manifest["failed"] == 1 and failure in manifest["results"],
                  f"CLI con compilador simulado: 3/4, require_all={strict}, rc={rc}")


def run_hex(hex_path: Path, ms: float, pins: list[str] | None = None, l298n: str | None = None) -> dict:
    cmd = [str(LAB_CLI), "--avr-hex", str(hex_path), "--avr-ms", str(ms)]
    for p in (pins or []):
        cmd += ["--avr-pin", p]
    if l298n:
        cmd += ["--avr-l298n", l298n]
    cp = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
    if cp.returncode != 0:
        raise RuntimeError(f"lab_cli --avr-hex failed ({cp.returncode}): {cp.stdout} {cp.stderr}")
    return json.loads(cp.stdout)


def main() -> int:
    fails = 0

    def check(cond: bool, msg: str):
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + msg)
        if not cond:
            fails += 1

    check_manifest_contract(check)
    if fails or sys.argv[1:] == ["--manifest-only"]:
        print(f"ARDUINO_MANIFEST_TESTS: fails={fails}")
        return 1 if fails else 0
    cli, cfg = cts.find_arduino_cli()
    if not cli:
        print("SKIP: arduino-cli no instalado (código 77)")
        return 77
    if not LAB_CLI.is_file():
        print(f"FAIL: falta {LAB_CLI}")
        return 1

    with tempfile.TemporaryDirectory(prefix="tec_avr_hex_test_") as td:
        tmp = Path(td)
        out_dir = tmp / "hex"

        # 1. Synthetic CI sketch: I2C LCD (0x27) + Servo (D9, Timer1) + L298N (D7,D2,D6 Timer0 PWM) + Serial
        syn_ino = tmp / "ci_i2c_servo_l298n.ino"
        syn_ino.write_text(
            "#include <Wire.h>\n"
            "#include <Servo.h>\n"
            "#include <LiquidCrystal_I2C.h>\n"
            "LiquidCrystal_I2C lcd(0x27, 16, 2);\n"
            "Servo srv;\n"
            "void setup() {\n"
            "  Serial.begin(9600);\n"
            "  pinMode(7, OUTPUT); pinMode(2, OUTPUT); pinMode(6, OUTPUT);\n"
            "  digitalWrite(7, HIGH); digitalWrite(2, LOW); analogWrite(6, 200);\n"
            "  srv.attach(9, 500, 2500);\n"
            "  srv.write(180);\n"
            "  lcd.init(); lcd.backlight();\n"
            "  lcd.setCursor(0, 0); lcd.print(\"TEC AVR REAL HEX\");\n"
            "  lcd.setCursor(0, 1); lcd.print(\"I2C+SERVO+L298N \");\n"
            "  Serial.println(\"HEX_BOOT_OK\");\n"
            "}\n"
            "void loop() {}\n",
            encoding="utf-8",
        )
        c1 = cts.compile_sketch(cli, cfg, syn_ino, out_dir)
        check(bool(c1["ok"]), f"Synthetic CI sketch compiled with avr-gcc ({c1.get('hex_bytes', 0)} B)")
        if c1["ok"]:
            r1 = run_hex(Path(c1["hex_path"]), ms=1250, l298n="7,2,6")
            a1 = r1["actuators"]
            avr1 = r1["avr"]
            s9 = float(a1["servoAnglesByPin"].get("9", -1.0))
            check(
                a1["i2cActive"] and a1["lcdBacklight"]
                and "TEC AVR REAL HEX" in a1["lcdLine0"]
                and "I2C+SERVO+L298N" in a1["lcdLine1"],
                f"Real avr-gcc I2C LCD 0x27 decoded: {a1['lcdLine0']!r} | {a1['lcdLine1']!r}",
            )
            check(170.0 <= s9 <= 180.0, f"Real Timer1 ISR Servo D9 pulse angle={s9:.1f} deg (~180)")
            check(a1["l298nDirection"] == "CW" and a1["l298nPwm"] > 0.7,
                  f"Real L298N pin binding: dir={a1['l298nDirection']} pwm={a1['l298nPwm']:.2f}")
            check("HEX_BOOT_OK" in a1["serialLog"] and avr1["unknownOpcodeCount"] == 0,
                  f"Real USART_UDRE ISR serial={a1['serialLog'].strip()!r}, unkOp={avr1['unknownOpcodeCount']}")

        # 1b. Synthetic CI sketch: Hardware SPI (W25Q128), Internal EEPROM, I2C 24C256/MPU6050/BME280/SSD1306 & PCINT2
        periph_ino = tmp / "ci_spi_eeprom_pcint_i2c.ino"
        periph_ino.write_text(
            "#include <SPI.h>\n"
            "#include <EEPROM.h>\n"
            "#include <Wire.h>\n"
            "volatile uint8_t pcHits = 0;\n"
            "ISR(PCINT2_vect) { pcHits++; }\n"
            "void setup() {\n"
            "  Serial.begin(9600);\n"
            "  // 1. Internal EEPROM write + readback\n"
            "  EEPROM.write(12, 0x5C);\n"
            "  uint8_t ee = EEPROM.read(12);\n"
            "  // 2. Hardware SPI W25Q128 JEDEC ID + Program + Read\n"
            "  pinMode(10, OUTPUT); digitalWrite(10, HIGH);\n"
            "  SPI.begin();\n"
            "  digitalWrite(10, LOW);\n"
            "  SPI.transfer(0x9F);\n"
            "  uint8_t j0 = SPI.transfer(0); uint8_t j1 = SPI.transfer(0); uint8_t j2 = SPI.transfer(0);\n"
            "  digitalWrite(10, HIGH);\n"
            "  digitalWrite(10, LOW); SPI.transfer(0x06); digitalWrite(10, HIGH);\n"
            "  digitalWrite(10, LOW); SPI.transfer(0x02); SPI.transfer(0); SPI.transfer(0); SPI.transfer(0x20); SPI.transfer(0x7E); digitalWrite(10, HIGH);\n"
            "  digitalWrite(10, LOW); SPI.transfer(0x03); SPI.transfer(0); SPI.transfer(0); SPI.transfer(0x20); uint8_t f0 = SPI.transfer(0); digitalWrite(10, HIGH);\n"
            "  // 3. Hardware I2C 24C256 (0x50), MPU6050 (0x68), BME280 (0x76) & SSD1306 (0x3C)\n"
            "  Wire.begin();\n"
            "  Wire.beginTransmission(0x50); Wire.write(0x00); Wire.write(0x10); Wire.write(0xAB); Wire.endTransmission();\n"
            "  Wire.beginTransmission(0x50); Wire.write(0x00); Wire.write(0x10); Wire.endTransmission(false);\n"
            "  Wire.requestFrom(0x50, 1); uint8_t e24 = Wire.available() ? Wire.read() : 0;\n"
            "  Wire.beginTransmission(0x68); Wire.write(0x75); Wire.endTransmission(false);\n"
            "  Wire.requestFrom(0x68, 1); uint8_t mpu = Wire.available() ? Wire.read() : 0;\n"
            "  Wire.beginTransmission(0x76); Wire.write(0xD0); Wire.endTransmission(false);\n"
            "  Wire.requestFrom(0x76, 1); uint8_t bme = Wire.available() ? Wire.read() : 0;\n"
            "  Wire.beginTransmission(0x3C); Wire.write(0x00); Wire.write(0xAF); Wire.endTransmission();\n"
            "  Wire.beginTransmission(0x3C); Wire.write(0x40); Wire.write(0xFF); Wire.write(0xAA); Wire.endTransmission();\n"
            "  // 4. Hardware PCINT2 on PD4 (D4 toggled via software output)\n"
            "  pinMode(4, OUTPUT); digitalWrite(4, LOW);\n"
            "  PCICR |= (1 << PCIE2); PCMSK2 |= (1 << PCINT20);\n"
            "  digitalWrite(4, HIGH); digitalWrite(4, LOW);\n"
            "  Serial.print(\"PERIPH:\"); Serial.print(ee, HEX); Serial.print(',');\n"
            "  Serial.print(j0, HEX); Serial.print(j1, HEX); Serial.print(j2, HEX); Serial.print(',');\n"
            "  Serial.print(f0, HEX); Serial.print(','); Serial.print(e24, HEX); Serial.print(',');\n"
            "  Serial.print(mpu, HEX); Serial.print(','); Serial.print(bme, HEX); Serial.print(',');\n"
            "  Serial.println(pcHits);\n"
            "}\n"
            "void loop() {}\n",
            encoding="utf-8",
        )
        c1b = cts.compile_sketch(cli, cfg, periph_ino, out_dir)
        check(bool(c1b["ok"]), f"Synthetic SPI+EEPROM+PCINT+I2C sketch compiled ({c1b.get('hex_bytes', 0)} B)")
        if c1b["ok"]:
            r1b = run_hex(Path(c1b["hex_path"]), ms=80)
            s_log = r1b["actuators"]["serialLog"]
            avr1b = r1b["avr"]
            check(
                "PERIPH:5C,EF4018,7E,AB,68,60,2" in s_log
                and int(avr1b["spiTransferCount"]) >= 12
                and int(avr1b["eepromWriteCount"]) >= 1
                and int(avr1b["pcintTriggerCount"]) >= 2
                and bool(avr1b["oledDisplayOn"])
                and int(avr1b["oledBytesWritten"]) >= 2
                and int(avr1b["unknownOpcodeCount"]) == 0,
                f"Real avr-gcc SPI(W25Q128)+EEPROM+PCINT2+24C256+MPU6050+BME280+SSD1306: serial={s_log.strip()!r}",
            )

        # 2. Negative I2C test: address 0x3F with no slave must return NACK (Wire err == 2)
        nack_ino = tmp / "ci_i2c_nack.ino"
        nack_ino.write_text(
            "#include <Wire.h>\n"
            "void setup() {\n"
            "  Serial.begin(9600);\n"
            "  Wire.begin();\n"
            "  Wire.beginTransmission(0x3F);\n"
            "  byte err = Wire.endTransmission();\n"
            "  Serial.print(\"NACK_ERR=\");\n"
            "  Serial.println(err);\n"
            "}\n"
            "void loop() {}\n",
            encoding="utf-8",
        )
        c2 = cts.compile_sketch(cli, cfg, nack_ino, out_dir)
        check(bool(c2["ok"]), f"Synthetic I2C NACK sketch compiled ({c2.get('hex_bytes', 0)} B)")
        if c2["ok"]:
            r2 = run_hex(Path(c2["hex_path"]), ms=40)
            check(
                int(r2["avr"]["twiNackCount"]) >= 1 and "NACK_ERR=2" in r2["actuators"]["serialLog"],
                f"Negative I2C NACK (0x3F): nackCount={r2['avr']['twiNackCount']} serial={r2['actuators']['serialLog'].strip()!r}",
            )

        # 3. Negative invalid opcode (0xFFFF) in Intel HEX
        bad_op_hex = tmp / "invalid_opcode.hex"
        # :02000000FFFF00 -> checksum = -(0x02 + 0 + 0 + 0 + 0xFF + 0xFF) & 0xFF = 0x00
        bad_op_hex.write_text(":02000000FFFF00\n:00000001FF\n", encoding="utf-8")
        r_bad = run_hex(bad_op_hex, ms=1)
        check(int(r_bad["avr"]["unknownOpcodeCount"]) >= 1,
              f"Negative invalid AVR opcode 0xFFFF flagged (unknownOpcodeCount={r_bad['avr']['unknownOpcodeCount']})")

        # 4. Real TEC Drive .ino sketches (read-only copy & compile)
        drive = cts.find_drive_copy_root()
        if drive:
            sketches = sorted(drive.rglob("*.ino"))
            check(len(sketches) == 4, f"4 sketches .ino encontrados en Drive TEC ({len(sketches)})")
            compiled_map: dict[str, dict] = {}
            for s in sketches:
                res = cts.compile_sketch(cli, cfg, s, out_dir)
                compiled_map[s.name] = res

            check(
                compiled_map.get("Codigo.ino", {}).get("ok") is True
                and compiled_map.get("Codigo_servos.ino", {}).get("ok") is True
                and compiled_map.get("control_de_motores_2p_dl1.ino", {}).get("ok") is True,
                "3/3 sketches .ino válidos del Drive compilan a .hex real con avr-gcc",
            )
            cp_sources = [s for s in sketches if s.name == PANTALLA.name]
            check(
                len(cp_sources) == 1 and expected_pantalla_failure(cp_sources[0], compiled_map.get(PANTALLA.name, {})),
                "P2 original: único error de Codigo_pantalla.ino:49:1, identificador binario_txt no declarado",
            )

            # Execute Codigo.hex: L1=D8 HIGH -> LCD "=> AGREGANDO <=" / "PRIMER LIQUIDO" + ServoV1(D3)=180
            if compiled_map.get("Codigo.ino", {}).get("ok"):
                rc = run_hex(
                    Path(compiled_map["Codigo.ino"]["hex_path"]),
                    ms=2200,
                    pins=["D8=5", "D11=0", "D12=0", "D13=0", "D4=0"],
                )
                ac = rc["actuators"]
                d3_ang = float(ac["servoAnglesByPin"].get("3", -1.0))
                check(
                    "AGREGANDO" in ac["lcdLine0"] and "PRIMER LIQUIDO" in ac["lcdLine1"]
                    and d3_ang >= 175.0 and rc["avr"]["unknownOpcodeCount"] == 0,
                    f"Real Codigo.hex: LCD={ac['lcdLine0']!r}|{ac['lcdLine1']!r}, D3={d3_ang:.1f} deg, unkOp={rc['avr']['unknownOpcodeCount']}",
                )

            # Execute Codigo_servos.hex: L1=D8 HIGH, MX=D4 HIGH -> D3=180, D10(MX)=HIGH
            if compiled_map.get("Codigo_servos.ino", {}).get("ok"):
                rs = run_hex(
                    Path(compiled_map["Codigo_servos.ino"]["hex_path"]),
                    ms=120,
                    pins=["D8=5", "D4=5"],
                )
                d10 = next(p for p in rs["pins"] if p["name"] == "D10")
                d3_s = float(rs["actuators"]["servoAnglesByPin"].get("3", -1.0))
                check(
                    d3_s >= 175.0 and bool(d10["digitalHigh"]) and rs["avr"]["unknownOpcodeCount"] == 0,
                    f"Real Codigo_servos.hex: D3={d3_s:.1f} deg, D10(MX)={d10['digitalHigh']}, unkOp={rs['avr']['unknownOpcodeCount']}",
                )

            # Execute control_de_motores_2p_dl1.hex: L1=D8 HIGH, MX=D4 HIGH -> D3=180, D10=HIGH, Serial "1\r\n_"
            if compiled_map.get("control_de_motores_2p_dl1.ino", {}).get("ok"):
                rm = run_hex(
                    Path(compiled_map["control_de_motores_2p_dl1.ino"]["hex_path"]),
                    ms=120,
                    pins=["D8=5", "D4=5"],
                )
                d10m = next(p for p in rm["pins"] if p["name"] == "D10")
                d3_m = float(rm["actuators"]["servoAnglesByPin"].get("3", -1.0))
                check(
                    d3_m >= 175.0 and bool(d10m["digitalHigh"]) and "1\r\n_" in rm["actuators"]["serialLog"]
                    and rm["avr"]["unknownOpcodeCount"] == 0,
                    f"Real control_de_motores_2p_dl1.hex: D3={d3_m:.1f} deg, D10={d10m['digitalHigh']}, Serial ok",
                )

    print(f"ARDUINO_REAL_HEX_TESTS: fails={fails}")
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
