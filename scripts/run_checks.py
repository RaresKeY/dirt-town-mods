#!/usr/bin/env python3
"""Run repeatable test layers and keep a compact, revision-bound receipt."""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
QUICK = (
    "test_check_reporting",
    "test_steam_launch",
    "test_deploy_preflight",
    "test_deploy_content_identity",
    "test_manual_install_status",
    "test_deployment_journal",
    "test_save_sets",
    "test_versioned_dependencies",
    "test_native_hooks",
    "test_workshop_installations",
    "test_mod_library",
    "test_diagnostics",
    "test_release_holds",
    "test_public_hygiene",
    "test_release_readiness",
    "test_build_capabilities",
)
LOADER = QUICK + (
    "test_backup_restore_transaction", "test_game_backup_restore",
    "test_native_redeploy", "test_native_dll_receipts", "test_native_hooks_cli",
    "test_profile_sidecar_backups", "test_vehicle_sidecar_restore",
    "test_offline_profile_deploy", "test_recover_apply_cli",
    "test_loadout_recovery", "test_loadout_recovery_cli",
    "test_profile_revisions", "test_revision_store",
    "test_map_edit_backups", "test_storage_locations.TestStorageLocations", "test_storage_settings_root",
    "test_mod_inbox", "test_mod_inbox_cli", "test_kit_archive_copy", "test_updates",
    "test_provider_paths", "test_package_version_requirements",
    "test_packs", "test_pack_cli", "test_pack_revision_matches",
    "test_overlay_conflicts", "test_restore_foreign_cli", "test_port_staging_build",
)
PROFILES = {
    "quick": QUICK,
    "loader": LOADER,
    "native": ("test_host_and_verify", "test_plugins_freestanding", "test_plugin_offset_contracts"),
    "desktop": (
        "test_steam_panel", "test_ui", "test_desktop_profile_scope", "test_desktop_launch_recovery",
        "test_desktop_manual_chainload", "test_desktop_mod_inbox",
        "test_desktop_restore_sidecars", "test_desktop_copy_kit_archives",
        "test_chainload_controls_qt", "test_pack_ui_qt", "test_pack_ui_tk",
        "test_provider_paths_qt", "test_provider_paths_tk",
        "test_profile_revisions_ui", "test_preserved_chainload_tk",
        "test_storage_locations.TestStorageLocationsDesktop",
        "test_map_edit_backups_qt", "test_map_edit_backups_tk",
    ),
    "full": None,
}


def git_output(*args: str) -> str:
    try:
        return subprocess.check_output(
            ["git", "-C", str(ROOT), *args], text=True, stderr=subprocess.DEVNULL
        ).strip()
    except (OSError, subprocess.CalledProcessError):
        return "unavailable"



def source_state() -> dict:
    state = {"commit": git_output("rev-parse", "HEAD"), "status": git_output("status", "--porcelain")}
    try:
        difference = subprocess.check_output(["git", "-C", str(ROOT), "diff", "--binary", "HEAD"])
        digest = hashlib.sha256(difference)
        untracked = subprocess.check_output(["git", "-C", str(ROOT), "ls-files", "--others", "--exclude-standard", "-z"])
        for raw in sorted(untracked.split(b"\0")):
            if not raw:
                continue
            path = ROOT / os.fsdecode(raw)
            digest.update(raw + b"\0")
            if path.is_symlink():
                digest.update(os.fsencode(os.readlink(path)))
            elif path.is_file():
                with path.open("rb") as stream:
                    for chunk in iter(lambda: stream.read(1 << 20), b""):
                        digest.update(chunk)
        state["local_changes_sha256"] = digest.hexdigest()
    except (OSError, subprocess.CalledProcessError):
        state["local_changes_sha256"] = "unavailable"
    return state


def write_json(path: Path, data: dict) -> None:
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    temporary.replace(path)


class RecordedResult(unittest.TextTestResult):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.records: list[dict] = []
        self.started = 0.0

    def _stream_problem(self, test, err, category: str) -> None:
        # Surface diagnostics now; a later native compile may take several minutes.
        self.stream.writeln(f"\n{category}: {test.id()}")
        self.stream.writeln(self._exc_info_to_string(err, test))
        self.stream.flush()

    def addFailure(self, test, err):
        super().addFailure(test, err)
        self._stream_problem(test, err, "FAILURE")

    def addError(self, test, err):
        super().addError(test, err)
        self._stream_problem(test, err, "ERROR")

    def addSubTest(self, test, subtest, err):
        super().addSubTest(test, subtest, err)
        if err is not None:
            self._stream_problem(subtest, err, "SUBTEST")

    def startTest(self, test):
        self.started = time.perf_counter()
        super().startTest(test)

    def stopTest(self, test):
        self.records.append({"test": test.id(), "seconds": round(time.perf_counter() - self.started, 6)})
        super().stopTest(test)


def run_child(profile: str, result_file: Path) -> int:
    # Existing test helpers intentionally import sibling modules without a package.
    sys.path[:0] = [str(ROOT / "tests"), str(ROOT / "loader"), str(ROOT)]
    os.chdir(ROOT)
    loader = unittest.TestLoader()
    suite = (loader.discover(str(ROOT / "tests")) if profile == "full"
             else loader.loadTestsFromNames(PROFILES[profile]))
    result = unittest.TextTestRunner(verbosity=2, resultclass=RecordedResult).run(suite)
    write_json(result_file, {
        "tests_run": result.testsRun,
        "failures": [case.id() for case, _ in result.failures],
        "errors": [case.id() for case, _ in result.errors],
        "skipped": [{"test": case.id(), "reason": reason} for case, reason in result.skipped],
        "expected_failures": [case.id() for case, _ in result.expectedFailures],
        "unexpected_successes": [case.id() for case in result.unexpectedSuccesses],
        "timings": result.records,
        "test_success": result.wasSuccessful(),
    })
    return 0 if result.wasSuccessful() else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", choices=PROFILES, default="quick")
    parser.add_argument("--out", type=Path, help="New receipt directory outside the source checkout")
    parser.add_argument("--list", action="store_true", help="List selected modules without running them")
    parser.add_argument("--require-no-skips", action="store_true", help="Treat untested skipped cases as an incomplete gate")
    parser.add_argument("--timeout", type=int, default=900, help="Whole-profile timeout in seconds")
    parser.add_argument("--child-result", type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.child_result:
        return run_child(args.profile, args.child_result)
    if args.list:
        print("\n".join(PROFILES[args.profile] or ("unittest discovery: tests/test*.py",)))
        return 0
    if args.out is None or args.timeout <= 0:
        parser.error("--out and a positive --timeout are required")
    output = args.out.expanduser().resolve()
    if output == ROOT or ROOT in output.parents:
        parser.error("Keep generated receipts outside the source checkout")
    if output.exists():
        parser.error("--out must be a new directory; old evidence is never overwritten")
    if args.profile in ("desktop", "full") and sys.platform.startswith("linux"):
        if os.environ.get("DT_TEST_PRIVATE_DISPLAY") != "1" or not os.environ.get("DISPLAY"):
            parser.error("Desktop tests need a verified private display and DT_TEST_PRIVATE_DISPLAY=1")
    output.mkdir(parents=True)
    result_file = output / "result.json"
    log_file = output / "tests.log"
    before = source_state()
    started = time.perf_counter()
    receipt = {
        "schema": 1,
        "profile": args.profile,
        "started_utc": datetime.now(timezone.utc).isoformat(),
        "source_before": before,
        "python": platform.python_version(),
        "platform": platform.platform(),
        "native_compiler_override": os.environ.get("CXX"),
        "log": log_file.name,
        "scope": "Automated source/fixture checks; no live-game, Steam Cloud or real-peer qualification implied",
    }
    with tempfile.TemporaryDirectory(prefix="work-", dir=output) as temporary:
        env = os.environ.copy()
        env.update(TMPDIR=temporary, TMP=temporary, TEMP=temporary, PYTHONDONTWRITEBYTECODE="1")
        env["QT_QPA_PLATFORM"] = "offscreen"
        command = [sys.executable, str(Path(__file__).resolve()), "--profile", args.profile,
                   "--child-result", str(result_file)]
        receipt["command"] = command
        with log_file.open("w", encoding="utf-8") as log:
            process = subprocess.Popen(command, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT,
                                       start_new_session=(os.name != "nt"))
            try:
                code = process.wait(timeout=args.timeout)
            except (subprocess.TimeoutExpired, KeyboardInterrupt) as interrupted:
                if os.name == "nt":
                    subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                                   stdout=log, stderr=subprocess.STDOUT, check=False)
                else:
                    import signal
                    os.killpg(process.pid, signal.SIGKILL)
                process.wait()
                code = 124 if isinstance(interrupted, subprocess.TimeoutExpired) else 130
                receipt["timeout"] = code == 124
    receipt.update(seconds=round(time.perf_counter() - started, 3), exit_code=code,
                   source_after=source_state())
    if result_file.is_file():
        receipt.update(json.loads(result_file.read_text(encoding="utf-8")))
    receipt["source_changed_during_run"] = receipt["source_before"] != receipt["source_after"]
    # An interrupted run must never look like an empty successful test suite.
    if code == 0 and (not receipt.get("tests_run") or receipt["source_changed_during_run"]):
        code = 2
        receipt["exit_code"] = code
        receipt["qualification"] = "incomplete: empty suite or source changed during run"
    elif code == 0 and receipt.get("skipped"):
        receipt["qualification"] = "passed with explicitly untested skips"
        if args.require_no_skips:
            code = 2
            receipt["exit_code"] = code
            receipt["qualification"] = "incomplete: required cases were skipped"
    else:
        receipt["qualification"] = "passed" if code == 0 else "failed"
    write_json(result_file, receipt)
    print(f"{args.profile}: {receipt['qualification']}; {receipt.get('tests_run', 0)} tests; "
          f"{len(receipt.get('skipped', []))} skips; {receipt['seconds']:.2f}s")
    print(f"Receipt: {result_file}")
    print(f"Log: {log_file}")
    return code


if __name__ == "__main__":
    raise SystemExit(main())
