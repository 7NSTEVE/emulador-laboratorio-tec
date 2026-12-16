#!/usr/bin/env python3
"""Fail on disconnected additions in the configured laboratory tree."""
from __future__ import annotations

import argparse
import ast
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

NATIVE = {".c", ".cc", ".cpp", ".cxx"}
HEADERS = {".h", ".hh", ".hpp", ".hxx", ".inl"}
SKIP = {"__pycache__", ".git", "node_modules", "fixtures"}
QML_LOAD = re.compile(r'\b(?:source|url)\s*:\s*["\']([^"\']+\.qml)["\']')


def text(path):
    return path.read_text(encoding="utf-8-sig")


def relative(path, root):
    try:
        return Path(path).resolve().relative_to(root).as_posix()
    except ValueError:
        return None


def source_files(root, folder, extensions):
    return {p.relative_to(root).as_posix(): p for p in (root / folder).rglob("*")
            if p.is_file() and p.suffix in extensions
            and not SKIP.intersection(p.relative_to(root).parts)}


def python_links(path, methods):
    data = text(path)
    tree = ast.parse(data, filename=str(path))
    imports = set()
    for n in ast.walk(tree):
        if isinstance(n, ast.Import):
            imports.update(a.name.split(".")[-1] for a in n.names)
        elif isinstance(n, ast.ImportFrom):
            if n.module:
                imports.add(n.module.split(".")[-1])
            imports.update(a.name for a in n.names)
    literals = {m for n in ast.walk(tree)
                if isinstance(n, ast.Constant) and isinstance(n.value, str)
                for m in re.findall(r"(?<![\w.-])[A-Za-z_][\w.-]*\.py\b", n.value)}
    return {p for name in imports for p in methods.get(name + ".py", ())} | {
        p for name in literals for p in methods.get(name, ())}


def closure(roots, edges):
    seen = set(roots)
    pending = list(seen)
    while pending:
        for n in edges.get(pending.pop(), ()):
            if n not in seen:
                seen.add(n)
                pending.append(n)
    return seen


SOURCE_DIRS = {"src", "tools", "tests", "blender", "data", "prototipo-web"}
HISTORICAL_DIRS = {
    "_backups_codex", "external_audit_packages", "analysis_exports", "ai_browser_orchestrator",
    "simulador de laboratorio de electrónica", "simulador-gds-1202b - copia",
    "simulador_unity_pro", "voltimetro-lm3914-3d", "recursos drive tec",
    "laboratorios_a_completar", "circuitos a armar", "fotos de los labs",
    "gpt personalizado", "instructivos", "libros", "lab 3", "lab 4", "lab 9",
}
OUTPUT_DIRS = {"build", "dist", "gds1000b-vm", "kicad_test_out", "evidencias", "references", "docs"}
CODE_EXTENSIONS = NATIVE | HEADERS | {
    ".py", ".qml", ".qrc", ".js", ".mjs", ".cjs", ".ts", ".tsx", ".jsx", ".cs",
    ".ps1", ".sh", ".bat", ".cmd", ".ino", ".v", ".sv", ".vhdl", ".m", ".cmake",
}
ROOT_ENTRY_FILES = {"CMakeLists.txt", "build.bat", "resume_miktex_complete_install.ps1"}


def unexpected_sources(root, build):
    # Scope: project tree only, outside existing delivery, evidence and legacy folders.
    # Don't follow junctions or symlinks or inspect the contents of backups.
    excluded = SOURCE_DIRS | HISTORICAL_DIRS | OUTPUT_DIRS | SKIP
    build_path = relative(build, root)
    if build_path and "/" not in build_path and build_path != ".":
        excluded = excluded | {build_path.casefold()}
    for base, dirs, files in os.walk(root):
        d = Path(base)
        local_skip = excluded if d == root else OUTPUT_DIRS | SKIP
        dirs[:] = [name for name in dirs if not name.startswith(".")
                   and name.casefold() not in local_skip
                   and not (getattr((d / name).lstat(),"st_file_attributes",0) & 0x400)
                   and not (d / name).is_symlink()]
        for f in files:
            loc = d / f
            if (loc.suffix.lower() in CODE_EXTENSIONS or f == "CMakeLists.txt") and (
                d != root or f not in ROOT_ENTRY_FILES
            ):
                yield loc.relative_to(root).as_posix()


def audit(root, build, tests, *, qt):
    errors = [f"Fuente fuera de las carpetas canónicas: {n}"
              for n in sorted(unexpected_sources(root,build))]
    db = json.loads(text(build / "compile_commands.json"))
    if not db:
        raise ValueError("compile_commands.json vacío")
    src = source_files(root, "src", NATIVE | HEADERS)
    test_src = source_files(root, "tests", NATIVE)
    compiled = {}
    for item in db:
        f = relative(Path(item["directory"]) / item["file"], root)
        if not f:
            continue
        command = item.get("output") or item.get("command") or " ".join(item.get("arguments", []))
        match = re.search(r"CMakeFiles[/\\]([^/\\ ]+)\.dir", command)
        compiled.setdefault(f, set()).add(match[1] if match else None)
    if "src/engine.cpp" not in compiled:
        raise ValueError("la base de compilación no corresponde a este árbol")
    commands = [t.get("command", []) for t in tests]
    args = {a for cmd in commands for a in cmd}
    tested_targets = {Path(a).stem for a in args if a.lower().endswith(".exe")}
    tested_targets |= {Path(cmd[0]).stem for cmd in commands if cmd}
    tested_targets |= {t["name"] for t in tests}
    for name in sorted(src):
        if Path(name).suffix in NATIVE and name not in compiled:
            if not qt and (name == "src/main.cpp" or name.startswith("src/lab_3d/")):
                continue
            errors.append(f"C++ sin destino compilado: {name}")
    for name in sorted(test_src):
        if not qt and name.startswith("tests/qt/"):
            continue
        if not (compiled.get(name, set()) & tested_targets):
            errors.append(f"C++ de prueba sin destino registrado en CTest: {name}")

    # Headers del árbol nativo: cubrir includes relativos y los normales en src.
    # Un nombre citado en prosa no se considera include.
    headers = {n for n,p in src.items() if p.suffix in HEADERS}
    headers_used = set()
    for name,p in {**src,**test_src,**source_files(root,"tools",NATIVE|HEADERS)}.items():
        for inc in re.findall(r'(?m)^\s*#\s*include\s*["<]([^">]+)[">]',text(p)):
            for base in (p.parent, root/"src"):
                f = relative(base/inc,root)
                if f in headers:
                    headers_used.add(f)
    for name in sorted(headers-headers_used):
        if qt or not name.startswith("src/lab_3d/"):
            errors.append(f"Cabecera sin consumidor por include: {name}")

    if qt:
        qml = source_files(root, "src", {".qml"})
        resources = source_files(root, "src", {".qrc"})
        packed = {}
        for qrc in resources.values():
            for entry in ET.parse(qrc).iter("file"):
                raw = (entry.text or "").strip()
                if raw.endswith(".qml"):
                    key = relative(qrc.parent / raw, root)
                    if key not in qml:
                        errors.append(f"Recurso QML ausente: {raw}")
                        continue
                    packed[key] = entry.get("alias") or raw
        edges = {}
        for name,p in qml.items():
            data = re.sub(r"(?m)^\s*//.*$","",text(p))
            edges[name] = {other for other,op in qml.items()
                           if other != name and (re.search(r"\b"+re.escape(op.stem)+r"\s*\{",data)
                              or any(Path(url).name==op.name for url in QML_LOAD.findall(data)))}
        native_text = "\n".join(text(p) for n,p in src.items() if n in compiled)
        roots = {name for name,alias in packed.items()
                 if re.search(r'["\'](?:qrc:)?/'+re.escape(alias)+r'["\']',native_text)}
        live = closure(roots,edges)
        for name in sorted(qml):
            if name not in packed:
                errors.append(f"QML fuera de recursos: {name}")
            elif name not in live:
                errors.append(f"QML empaquetado sin pantalla consumidora: {name}")

    py = {}
    for folder in ("tools","tests","blender"):
        py.update(source_files(root,folder,{".py"}))
    methods = {}
    for name,p in py.items():
        methods.setdefault(p.name,set()).add(name)
    edges = {name: python_links(p,methods) - {name} for name,p in py.items()}
    ctest_paths = {relative(a,root) for a in args if a.endswith(".py")}
    test_roots = set(ctest_paths) & set(py)
    for cmd in commands:
        for i,a in enumerate(cmd[:-1]):
            if a=="-s" and "discover" in cmd[:i] and "unittest" in cmd[:i]:
                start = relative(cmd[i+1],root)
                if start is not None:
                    test_roots.update(n for n in py if n.startswith(start+"/")
                        and Path(n).name.startswith("test_") and Path(n).parent.as_posix()==start)
    ctest_live = closure(test_roots,edges)
    docs = source_files(root,"docs",{".md"})
    root_docs = list(root.glob("*.md"))
    documentation = "\n".join(text(p) for p in [*docs.values(),*root_docs])
    doc_guides = text(root/"docs/Cierre-de-integracion.md")
    manual = {n for n in py if n.startswith(("tools/","blender/"))
              and (f"`{n}`" in doc_guides or re.search(r"(?m)^\s*(?:[-*]\s*)?`?(?:py(?:thon)?|blender)[^\n]*?(?:\s|[\"])" + re.escape(n) + r"(?=[\s`\"]|$)", documentation))}
    for n in sorted(py):
        if n.startswith("tests/") and Path(n).name.startswith("test_") and n not in ctest_live:
            # A dependency-gated test is declared in CMake even if its interpreter/tool is absent here.
            if n not in text(root/"CMakeLists.txt") and n not in doc_guides:
                errors.append(f"Prueba Python no descubierta ni registrada: {n}")
    live_py = closure(test_roots | manual,edges)
    for n in sorted(py):
        if n.startswith(("tools/","blender/")) and n not in live_py:
            errors.append(f"Herramienta Python sin consumidor o invocación documentada: {n}")
    for n in sorted(source_files(root,"tests",{".qml"})):
        if not any(n in a.replace("\\","/") for a in args) and n not in doc_guides:
            errors.append(f"Prueba QML sin registro ni guía de ejecución: {n}")
    return errors


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--root",type=Path,required=True)
    p.add_argument("--build",type=Path,required=True)
    p.add_argument("--ctest",required=True)
    p.add_argument("--qt",action="store_true")
    a = p.parse_args(argv)
    root, build = a.root.resolve(), a.build.resolve()
    try:
        raw = subprocess.check_output([a.ctest,"--test-dir",str(build),"--show-only=json-v1"],
                                      encoding="utf-8")
        tests = json.loads(raw)["tests"]
        if not tests:
            raise ValueError("Ctest no informó pruebas; reconfigure el proyecto")
        errors = audit(root,build,tests,qt=a.qt)
    except (OSError,ValueError,KeyError,SyntaxError,ET.ParseError,subprocess.CalledProcessError) as exc:
        print(f"INTEGRATION_ERROR: {exc}",file=sys.stderr)
        return 2
    for error in errors:
        print(error,file=sys.stderr)
    print(f"{'INTEGRATION_BLOCKED' if errors else 'INTEGRATION_OK'}: {len(errors)} incidencias; {len(tests)} pruebas CTest; Qt={'sí' if a.qt else 'no'}")
    return int(bool(errors))


if __name__ == "__main__":
    sys.exit(main())

