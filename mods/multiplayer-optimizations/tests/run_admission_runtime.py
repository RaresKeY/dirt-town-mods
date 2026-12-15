#!/usr/bin/env python3
"""Qualify real multiplayer DLL admission patches against exact local stock EXEs.

Maps each EXE as data, calls the DLL's real dt_mod_init through a verifying
callback host, and executes isolated before/after admission instructions.
A test compressor checks the ghost serializer's call signature. On Public
27366926 and Staging 3 the DLL's slot hooks also run on synthetic state.
No game entry point, game imports, Steam session, or network traffic is used.
This is not an end-to-end multiplayer qualification.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
MOD = ROOT / "mods" / "multiplayer-optimizations"
sys.path.insert(0, str(ROOT / "scripts"))
from verify_plugin_offsets import SHA_TO_BUILD  # noqa: E402

PROXY_KEYS = ("http_proxy", "https_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "all_proxy")


def digest(path: Path) -> str:
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def windows_path(path: Path) -> str:
    return "Z:" + path.resolve().as_posix()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, action="append", required=True, help="Exact local stock EXE; repeat per build.")
    parser.add_argument("--out", type=Path, required=True, help="Owned output directory for binaries and receipts.")
    parser.add_argument("--wine-prefix", type=Path, required=True, help="Owned Wine prefix; do not share with a concurrent job.")
    parser.add_argument("--dll", type=Path, help="Existing first-party multiplayer DLL to qualify; otherwise build current source.")
    args = parser.parse_args(argv)
    compiler = shutil.which("x86_64-w64-mingw32-g++")
    wine = shutil.which("wine")
    if not compiler or not wine:
        parser.error("x86_64-w64-mingw32-g++ and Wine are required")
    fixtures = []
    for exe in args.exe:
        exe = exe.resolve(strict=True)
        if exe.stat().st_size > 128 * 1024 * 1024:
            parser.error(f"Fixture is too large: {exe}")
        sha = digest(exe)
        if sha not in SHA_TO_BUILD:
            parser.error(f"Unrecognized stock EXE SHA-256: {sha}")
        fixtures.append((exe, sha, SHA_TO_BUILD[sha]))

    out = args.out.resolve()
    if out.exists():
        parser.error("--out must be a new directory; existing evidence is never overwritten")
    out.mkdir(parents=True, exist_ok=False)
    prefix = args.wine_prefix.resolve()
    prefix.mkdir(parents=True, exist_ok=True)
    runtime_dir = out / "xdg-runtime"
    runtime_dir.mkdir(mode=0o700, exist_ok=True)
    harness = out / "test_mp_admission_runtime.exe"
    compile_cmd = [
        compiler, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-static",
        "-I" + str(ROOT / "sdk"), str(MOD / "tests" / "test_mp_admission_runtime.cpp"), "-o", str(harness),
    ]
    compile_result = subprocess.run(compile_cmd, capture_output=True, text=True, timeout=60)
    (out / "compile.log").write_text(compile_result.stdout + compile_result.stderr, encoding="utf-8")
    if compile_result.returncode:
        print(compile_result.stderr, file=sys.stderr)
        return compile_result.returncode
    dll = args.dll.resolve(strict=True) if args.dll else out / "multiplayer_optimizations.dll"
    if not args.dll:
        built = subprocess.run(
            [sys.executable, str(MOD / "build.py"), "--out", str(dll)],
            capture_output=True, text=True, timeout=120,
        )
        (out / "build.log").write_text(built.stdout + built.stderr, encoding="utf-8")
        if built.returncode:
            print(built.stderr, file=sys.stderr)
            return built.returncode
    env = os.environ.copy()
    for key in PROXY_KEYS:
        env.pop(key, None)
    env.update(
        WINEPREFIX=str(prefix), WINEARCH="win64", WINEDEBUG="-all",
        WINEDLLOVERRIDES="winemenubuilder.exe=d", XDG_RUNTIME_DIR=str(runtime_dir),
    )
    receipts = {
        "scope": "Offline DLL initialization, isolated admission guards, ghost compression inputs and current-build slot hooks.",
        "dll": str(dll), "dll_sha256": digest(dll),
        "harness_sha256": digest(harness), "fixtures": [], "cases": [],
        "expected_cases": 4 * len(fixtures), "completed_cases": 0,
        "complete": False, "passed": False, "errors": [],
    }
    failures = 0
    try:
        for exe, sha, build in fixtures:
            receipts["fixtures"].append({"path": str(exe), "sha256": sha, "build": build})
            for mode in ("normal", "disabled", "unsupported", "mismatch"):
                cmd = [wine, str(harness), windows_path(dll), windows_path(exe), build, sha, mode]
                try:
                    result = subprocess.run(cmd, env=env, cwd=out, capture_output=True, text=True, timeout=60)
                    output = result.stdout + result.stderr
                    returncode = result.returncode
                except subprocess.TimeoutExpired as exc:
                    def decoded(value: str | bytes | None) -> str:
                        return value.decode("utf-8", "replace") if isinstance(value, bytes) else (value or "")
                    output = decoded(exc.stdout) + decoded(exc.stderr) + f"\nTimed out after {exc.timeout}s\n"
                    returncode = 124
                    server = shutil.which("wineserver")
                    if server:
                        try:
                            stopped = subprocess.run(
                                [server, "-k"], env=env, cwd=out, capture_output=True, text=True, timeout=10,
                            )
                            output += "Owned-prefix cleanup: " + str(stopped.returncode) + "\n"
                            output += stopped.stdout + stopped.stderr
                            if stopped.returncode == 0:
                                subprocess.run([server, "-w"], env=env, cwd=out, timeout=10, check=True)
                        except (OSError, subprocess.SubprocessError) as cleanup_error:
                            output += f"Owned-prefix cleanup failed: {cleanup_error}\n"
                    else:
                        output += "Owned-prefix cleanup unavailable: wineserver not found\n"
                passed = returncode == 0 and f"PASS build={build} mode={mode}" in output
                failures += not passed
                log = out / f"{build}-{mode}.log"
                log.write_text(output, encoding="utf-8")
                receipts["cases"].append({"build": build, "mode": mode, "passed": passed,
                                           "returncode": returncode, "log": str(log)})
                receipts["completed_cases"] = len(receipts["cases"])
                print(f"{'PASS' if passed else 'FAIL'} {build} {mode}", flush=True)
                if not passed:
                    print(output, file=sys.stderr)
            unchanged = digest(exe) == sha
            receipts["fixtures"][-1]["unchanged_after"] = unchanged
            if not unchanged:
                failures += 1
                print(f"FAIL fixture changed: {exe}", file=sys.stderr)
    except Exception as exc:
        failures += 1
        receipts["errors"].append(f"{type(exc).__name__}: {exc}")
        print(f"FAIL runner: {exc}", file=sys.stderr)
    finally:
        receipts["failed_cases"] = failures
        receipts["complete"] = (
            receipts["completed_cases"] == receipts["expected_cases"]
            and len(receipts["fixtures"]) == len(fixtures)
            and all("unchanged_after" in fixture for fixture in receipts["fixtures"])
        )
        receipts["passed"] = receipts["complete"] and failures == 0
        (out / "result.json").write_text(json.dumps(receipts, indent=2) + "\n", encoding="utf-8")
    return int(not receipts["passed"])


if __name__ == "__main__":
    raise SystemExit(main())
