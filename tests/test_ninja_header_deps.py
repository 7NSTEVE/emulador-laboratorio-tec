#!/usr/bin/env python3
"""Reproducible test verifying MSVC Spanish + Ninja UTF-8 header dependency tracking."""
from __future__ import annotations

import argparse
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time


def verify_live_objects(root: pathlib.Path, build: pathlib.Path) -> tuple[bool, list[str]]:
    """Audit the configured checkout, not a sample TU or stale historical targets."""
    def stamp() -> tuple[tuple[int, int], ...]:
        files = (build / name for name in (".ninja_deps", ".ninja_log", "compile_commands.json"))
        return tuple((st.st_size, st.st_mtime_ns) for st in (file.stat() for file in files))

    before = stamp()
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    ninja = re.search(r"^CMAKE_MAKE_PROGRAM:[^=]+=(.+)$", cache, re.MULTILINE)
    if not ninja:
        raise ValueError("CMAKE_MAKE_PROGRAM missing from CMakeCache.txt")
    commands = json.loads((build / "compile_commands.json").read_text(encoding="utf-8-sig"))
    deps = subprocess.run(
        [ninja[1], "-C", str(build), "-t", "deps"], check=True, capture_output=True,
        encoding="utf-8", errors="replace", timeout=60,
    )

    def path_key(path: str | pathlib.Path) -> str:
        return os.path.normcase(os.path.normpath(build / path))

    # Ninja 'VALID' only means the dependency record matches its object;
    # a VALID record with zero includes is exactly the failure to catch.
    records: dict[str, tuple[str, set[str]]] = {}
    zero_src_objs = []
    active = None
    for line in deps.stdout.splitlines():
        if line.startswith("    "):
            if active is not None:
                active.add(path_key(line.strip()))
        elif line:
            match = re.fullmatch(r"(.+): #deps \d+, deps mtime \d+ \(([^)]+)\)", line)
            active = set() if match else None
            if match:
                records[path_key(match[1])] = match[2], active
                # Preserve the additional src/ audit without reading a second
                # potentially different Ninja database halfway through CTest.
                name = match[1].replace("\\", "/")
                if ": #deps 0," in line and "/src/" in name and name.endswith(".cpp.obj"):
                    zero_src_objs.append(name)

    count = 0
    bridge_consumers = []
    failures = []
    for cmd in commands:
        cwd = pathlib.Path(cmd["directory"])
        source = cwd / cmd["file"]
        bridge_moc = source == build / "lab_3d_autogen" / "mocs_compilation.cpp"
        if not bridge_moc and (source.is_relative_to(build) or not source.is_relative_to(root)):
            continue  # qrc and empty mocs_compilation TUs can legitimately have no includes.
        obj = cwd / cmd["output"]
        rel = source.relative_to(build if bridge_moc else root).as_posix()
        includes = source.read_text(encoding="utf-8-sig", errors="replace")
        if not re.search(r'^\s*#\s*include\s*["<]', includes, re.MULTILINE):
            continue
        count += 1
        required = []
        if rel == "src/engine.cpp":
            required.append("src/engine.h")
        if bridge_moc or (rel.startswith("src/lab_3d/") and re.search(
            r'^\s*#\s*include\s*"(?:LabBridge|LiveControlServer)\.h"', includes, re.MULTILINE
        )):
            bridge_consumers.append(source.name)
            required.extend(["src/lab_3d/LabBridge.h", "src/lab_circuit.h"])
        if rel == "src/lab_3d/LabBridgeSchematic.cpp":
            required += [f"src/breadboard_{part}.h" for part in ("plan", "verify", "roundtrip", "session")]
        if rel == "src/lab_3d/main.cpp":
            required.append("tests/schematic_ui.inc")
        status, headers = records.get(path_key(obj), ("NO RECORD", set()))
        missing = [hdr for hdr in required if path_key(root / hdr) not in headers]
        stale = [hdr for hdr in required if obj.is_file() and (root / hdr).stat().st_mtime_ns > obj.stat().st_mtime_ns]
        if status != "VALID" or not headers or missing or stale or not obj.is_file():
            failures.append(
                f"{rel} -> {obj.relative_to(build)}: {status}, {len(headers)} deps, "
                f"missing={missing}, newer={stale}"
            )
    if not count:
        raise ValueError("No project translation units found in compile_commands.json")
    if stamp() != before:
        failures.append("Ninja database changed while checking dependencies. "
                        "Wait for the concurrent build to finish and rerun this test.")
    print(f"[NINJA] {count} source objects checked; LabBridge consumers: {', '.join(sorted(bridge_consumers))}")
    for issue in failures:
        print(f"[FAIL] {issue}", file=sys.stderr)
    if failures:
        print("[FAIL] Header tracking incomplete. Recompile these sources with the UTF-8 build.bat "
              "environment before packaging.", file=sys.stderr)
    return not failures, zero_src_objs


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    ap.add_argument("--build", default="build")
    ap.add_argument("--check-only", action="store_true", help="Check the live build without compiling a probe")
    args = ap.parse_args()

    root = pathlib.Path(args.root).resolve()
    build_dir = pathlib.Path(args.build).resolve()
    passed = 0
    failed = 0

    def check(cond: bool, msg: str) -> None:
        nonlocal passed, failed
        if cond:
            passed += 1
            print(f"[PASS] {msg}")
        else:
            failed += 1
            print(f"[FAIL] {msg}")

    # 1. Verify build.bat enforces UTF-8 (chcp 65001) before invoking CMake
    bat_text = (root / "build.bat").read_text(encoding="utf-8")
    idx_chcp = bat_text.lower().find("chcp 65001")
    idx_cmake = bat_text.lower().find('"%cmake%"')
    check(idx_chcp != -1 and idx_cmake != -1 and idx_chcp < idx_cmake,
          "build.bat sets chcp 65001 before CMake configure/build")

    # 2. Verify build/CMakeFiles/rules.ninja uses UTF-8 msvc_deps_prefix when MSVC Spanish is present
    rules_path = build_dir / "CMakeFiles" / "rules.ninja"
    check(rules_path.exists(), "build/CMakeFiles/rules.ninja exists")
    if rules_path.exists():
        raw = rules_path.read_bytes()
        pfx_lines = [ln for ln in raw.splitlines() if b"msvc_deps_prefix" in ln]
        check(len(pfx_lines) >= 1, "rules.ninja defines msvc_deps_prefix")
        if pfx_lines:
            # Either English ASCII or UTF-8 Spanish (`inclusi\xc3\xb3n`), never CP850 (`\xa2`) or CP1252 (`\xf3`)
            pfx = pfx_lines[0]
            no_cp850 = (b"inclusi\xa2n" not in pfx) and (b"inclusi\xf3n" not in pfx)
            utf8_ok = (b"inclusi\xc3\xb3n" in pfx) or (b"Note: including file:" in pfx)
            check(no_cp850 and utf8_ok, f"rules.ninja msvc_deps_prefix is valid UTF-8/ASCII: {pfx!r}")

    # 3. Read-only guard, also used by build.bat before packaging.
    try:
        valid, zero_src_objs = verify_live_objects(root, build_dir)
        check(valid, "Live Ninja deps cover project objects and shared ABI headers")
        check(not zero_src_objs, "build/.ninja_deps has zero src/*.cpp.obj with #deps 0 "
              f"(found {len(zero_src_objs)}: {zero_src_objs[:5]})")
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        check(False, f"Cannot verify live Ninja dependencies in {build_dir}: {error}")
    if args.check_only:
        return 1 if failed else 0

    # 4. End-to-end isolated CMake + Ninja + MSVC Spanish struct-edit incremental rebuild proof
    vcvars = pathlib.Path(r"D:\DevTools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat")
    cmake_exe = pathlib.Path(r"D:\DevTools\CMake\bin\cmake.exe")
    if vcvars.exists() and cmake_exe.exists():
        scratch = build_dir / "test-results"
        scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="ninja_hdr_deps_", dir=scratch) as td:
            p = pathlib.Path(td)
            (p / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(HdrDepProbe CXX)\n"
                "if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL \"MSVC\" AND CMAKE_GENERATOR MATCHES \"Ninja\")\n"
                "    if(DEFINED CMAKE_CL_SHOWINCLUDES_PREFIX AND CMAKE_CL_SHOWINCLUDES_PREFIX MATCHES \"^Nota: inclusi\")\n"
                "        string(HEX \"${CMAKE_CL_SHOWINCLUDES_PREFIX}\" _hex)\n"
                "        if(NOT _hex MATCHES \"696e636c757369c3b36e\")\n"
                "            set(CMAKE_CL_SHOWINCLUDES_PREFIX \"Nota: inclusión del archivo: \" CACHE STRING \"\" FORCE)\n"
                "            set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX \"Nota: inclusión del archivo: \" CACHE STRING \"\" FORCE)\n"
                "        endif()\n"
                "    endif()\n"
                "endif()\n"
                "add_executable(probe main.cpp)\n"
                "target_compile_options(probe PRIVATE /utf-8)\n",
                encoding="utf-8",
            )
            (p / "payload.h").write_text("#pragma once\nstruct Payload { int a = 1; };\n", encoding="utf-8")
            (p / "main.cpp").write_text(
                '#include "payload.h"\n#include <cstdio>\nint main(){ Payload p; std::printf("%zu\\n", sizeof(p)); return 0; }\n',
                encoding="utf-8",
            )
            bdir = p / "b"
            bat1 = p / "step1.bat"
            # Intentionally start in CP850, then normalize with chcp 65001 as build.bat does
            bat1.write_text(
                f"@echo off\r\n"
                f"chcp 850 >nul\r\n"
                f"call \"{vcvars}\" >nul\r\n"
                f"chcp 65001 >nul\r\n"
                f"set \"PATH=D:\\DevTools\\Python311\\Scripts;%PATH%\"\r\n"
                f"\"{cmake_exe}\" -S . -B b -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl.exe\r\n"
                f"if errorlevel 1 exit /b 11\r\n"
                f"\"{cmake_exe}\" --build b\r\n",
                encoding="ascii",
            )
            r1 = subprocess.run(["cmd.exe", "/d", "/c", bat1.name], cwd=p, capture_output=True, text=True, encoding="utf-8", errors="replace")
            check(r1.returncode == 0 and (bdir / "probe.exe").exists(), "Isolated Ninja+MSVC initial build succeeded")
            if r1.returncode or not (bdir / "probe.exe").is_file():
                print(r1.stdout, r1.stderr)
                return 1
            out1 = subprocess.run([str(bdir / "probe.exe")], capture_output=True, text=True).stdout.strip()
            check(out1 == "4", f"Initial sizeof(Payload) == 4 (got {out1!r})")

            # Modify struct layout in header ONLY (do not touch main.cpp)
            time.sleep(1.1)
            (p / "payload.h").write_text("#pragma once\nstruct Payload { int a = 1; int b = 2; int c = 3; };\n", encoding="utf-8")

            bat2 = p / "step2.bat"
            bat2.write_text(
                f"@echo off\r\n"
                f"chcp 850 >nul\r\n"
                f"call \"{vcvars}\" >nul\r\n"
                f"chcp 65001 >nul\r\n"
                f"set \"PATH=D:\\DevTools\\Python311\\Scripts;%PATH%\"\r\n"
                f"\"{cmake_exe}\" --build b\r\n",
                encoding="ascii",
            )
            r2 = subprocess.run(["cmd.exe", "/d", "/c", bat2.name], cwd=p, capture_output=True, text=True, encoding="utf-8", errors="replace")
            check(r2.returncode == 0 and "main.cpp.obj" in r2.stdout,
                  "Header struct edit automatically recompiled main.cpp.obj without clean")
            if r2.returncode:
                print(r2.stdout, r2.stderr)
                return 1
            out2 = subprocess.run([str(bdir / "probe.exe")], capture_output=True, text=True).stdout.strip()
            check(out2 == "12", f"Incremental rebuild updated sizeof(Payload) to 12 (got {out2!r})")

    print(f"[SUMMARY] ninja_header_deps_tests: {passed} passed, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
