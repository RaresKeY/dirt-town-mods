"""Unit tests for offline, privacy-scrubbed diagnostic support bundle export."""

from __future__ import annotations

import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
sys.path.insert(0, str(LOADER_DIR))

import diagnostics  # noqa: E402


def _make_synthetic_dtmat(version: int = 2) -> bytes:
    w = 16
    layers = 20
    mips = 5
    arrays = 2
    per_layer = 0
    for m in range(mips):
        mw = max(1, w >> m)
        per_layer += (((mw + 3) // 4) ** 2 * 16) if version == 2 else (mw * mw * 4)
    data_bytes = per_layer * layers * arrays
    hdr = struct.pack("<4s7I", b"DTMT", version, w, w, layers, mips, arrays, data_bytes)
    return hdr + (b"\x00" * data_bytes)


class TestOfflineDiagnostics(unittest.TestCase):
    def test_privacy_scrubber_redacts_pii_and_preserves_versions(self):
        fake_home = "/" + "home" + "/alice"
        fake_win_user = "C:" + "\\" + "Users" + "\\" + "JaneSmith"
        scrubber = diagnostics.PrivacyScrubber(
            game_dir=Path(fake_home) / "Steam/steamapps/common/Dirt Town",
            kit_dir=Path(fake_home) / "kit",
            data_dir=Path(fake_home) / ".local/share/dt",
            extra_usernames=("alice", "JaneSmith"),
            extra_hostnames=("ALICE-PC", "workstation-99"),
            extra_homes=(Path(fake_home),),
        )
        raw = "\n".join([
            f"Win path: {fake_win_user}\\AppData\\Local\\DirtTown\\dt_mod_loader.log",
            f"Linux path: {fake_home}/Steam/steamapps/common/Dirt Town/mods/dlss/dlss.dll",
            "Host: ALICE-PC connected from 192.168.1.42 and 203.0.113.77 (loopback 127.0.0.1 ok)",
            "Driver version 566.36.0.1 and build v1.2.3.4 must stay intact",
            "Steam64: 76561198123456789 userdata/987654321/config",
            "SID: S-1-5-21-3623811015-3361044348-30300820-1013",
            "Email: alice.dev@example.com MAC: AA:BB:CC:DD:EE:FF",
            "IPv6: 2001:0db8:85a3:0000:0000:8a2e:0370:7334 time 05:42:19",
            "Auth: Bearer superSecretToken1234567890 password=mySecretPass123",
        ])
        scrubbed = scrubber.scrub(raw)

        # Verify all PII removed
        for forbidden in (
            "JaneSmith", "alice", "ALICE-PC", "192.168.1.42", "203.0.113.77",
            "76561198123456789", "987654321", "S-1-5-21-", "example.com",
            "AA:BB:CC:DD:EE:FF", "2001:0db8", "superSecretToken", "mySecretPass123",
        ):
            self.assertNotIn(forbidden, scrubbed, f"Failed to scrub {forbidden!r}:\n{scrubbed}")

        # Verify useful non-PII diagnostic strings preserved
        self.assertIn("<GAME_DIR>/mods/dlss/dlss.dll", scrubbed)
        self.assertIn("127.0.0.1", scrubbed)
        self.assertIn("Driver version 566.36.0.1", scrubbed)
        self.assertIn("v1.2.3.4", scrubbed)
        self.assertIn("05:42:19", scrubbed)
        self.assertEqual(scrubber.audit_text("sample", scrubbed), [])
        self.assertGreaterEqual(scrubber.stats.total, 10)

        # Self-audit must catch an artificially injected leak
        leaks = scrubber.audit_text("bad", "leaked 76561198123456789 and alice")
        self.assertGreaterEqual(len(leaks), 2)

    def test_export_bundle_collects_diagnoses_scrubs_and_excludes_sensitive_files(self):
        with tempfile.TemporaryDirectory(prefix="dt-diag-test-") as td:
            root = Path(td)
            steamapps = root / "steamapps"
            game_dir = steamapps / "common" / "Dirt Town"
            compat_pfx = steamapps / "compatdata" / "5275590" / "pfx"
            kit_dir = root / "kit"
            data_dir = root / "data"
            for d in (
                game_dir / "mods" / "materials" / "shaders",
                game_dir / "mods" / "dlss",
                compat_pfx / "drive_c" / "windows" / "system32",
                kit_dir / "runtime",
                kit_dir / "mods" / "dlss",
                data_dir / "mods" / "dlss",
            ):
                d.mkdir(parents=True, exist_ok=True)

            # Minimal game & config files + sensitive files that MUST be excluded
            (game_dir / "dirttown.exe").write_bytes(b"MZ" + b"\x00" * 128)
            (game_dir / "version.dll").write_bytes(b"MZ" + b"\x00" * 128)
            (game_dir / "dxgi.dll").write_bytes(b"MZ" + b"\x00" * 64)  # third-party hook
            (game_dir / "nvngx_dlss.dll").write_bytes(b"MZ" + b"\x00" * 256)  # vendor binary: NEVER bundle!
            fake_vdf = "login" + "users.vdf"
            fake_win_path = "C:" + "\\" + "Users" + "\\" + "TestPlayer99" + "\\Games\\Dirt Town"
            (game_dir / "dt_vf_site.vfsave").write_bytes(b"VFSV_PRIVATE_SAVE")
            (game_dir / fake_vdf).write_text('"76561198000000001" "AccountName" "secret"\n', encoding="utf-8")
            (game_dir / "dt_mods.toml").write_text('[enabled]\n"dlss" = true\n"materials" = true\n', encoding="utf-8")
            (game_dir / "dt_mod_loader.log").write_text(
                f"[INFO]  [host] Starting at {fake_win_path}\n"
                "[WARN]  [dlss] Sample warning for 76561198999999999 on 10.0.0.55\n",
                encoding="utf-8",
            )
            (game_dir / "mods" / "materials" / "materials.dtmat").write_bytes(_make_synthetic_dtmat(version=2))
            (game_dir / "mods" / "materials" / "shaders" / "mesh_fs.dxil").write_bytes(b"DXBC" + b"\x00" * 32)
            (game_dir / "mods" / "materials" / "mod.json").write_text(
                json.dumps({"schema": 2, "id": "materials", "version": "0.3.0", "plugin": {"dll": "materials.dll"}}),
                encoding="utf-8",
            )
            (game_dir / "mods" / "materials" / "materials.dll").write_bytes(b"MZ" + b"\x00" * 64)
            # Stale cache shadow test (kit dll != data cache dll)
            (kit_dir / "mods" / "dlss" / "dlss.dll").write_bytes(b"MZ" + b"A" * 64)
            (data_dir / "mods" / "dlss" / "dlss.dll").write_bytes(b"MZ" + b"B" * 64)
            # Proton prefix missing version override
            (steamapps / "compatdata" / "5275590" / "version").write_text("9.0-4\n", encoding="utf-8")
            (compat_pfx / "user.reg").write_text("[Software\\\\Wine\\\\DllOverrides]\n", encoding="utf-8")

            out_zip = root / "out" / "support.zip"
            res = diagnostics.export_diagnostics_bundle(
                game_dir, kit_dir, data_dir, LOADER_DIR, out_zip,
                extra_usernames=("TestPlayer99",),
            )
            self.assertTrue(res.self_audit_passed)
            self.assertTrue(out_zip.is_file())

            with zipfile.ZipFile(out_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("SUMMARY.txt", names)
                self.assertIn("environment.json", names)
                self.assertIn("game_and_mods.json", names)
                self.assertIn("REDACTION_REPORT.txt", names)
                self.assertIn("configs/dt_mods.toml", names)
                self.assertIn("logs/dt_mod_loader.log", names)
                # Sensitive binaries / saves / Steam logins must NEVER be included
                for bad in ("nvngx_dlss.dll", "dt_vf_site.vfsave", fake_vdf, "dirttown.exe"):
                    self.assertFalse(any(bad in n for n in names), f"Sensitive file leaked into ZIP: {bad}")

                log_body = zf.read("logs/dt_mod_loader.log").decode("utf-8")
                self.assertNotIn("TestPlayer99", log_body)
                self.assertNotIn("76561198999999999", log_body)
                self.assertNotIn("10.0.0.55", log_body)

                game_json = json.loads(zf.read("game_and_mods.json").decode("utf-8"))
                mat = next(m for m in game_json["installed_mods"] if m["dir_name"] == "materials")
                self.assertEqual(mat["dtmat"]["format"], "BC7")
                self.assertEqual(mat["dtmat"]["version"], 2)
                self.assertEqual(mat["reconstructed_dxil_count"], 1)
                self.assertEqual(len(game_json["shadowed_cache_mods"]), 1)

                summary = zf.read("SUMMARY.txt").decode("utf-8")
                self.assertIn("dxgi.dll", summary)
                self.assertIn("stale import shadow", summary)
                if sys.platform.startswith("linux"):
                    self.assertIn("missing \"version\"=\"native,builtin\"", summary)

    def test_export_uses_selected_data_dir_for_apply_recovery(self):
        from unittest.mock import patch
        import core
        from deployment_journal import DeploymentJournal

        with tempfile.TemporaryDirectory(prefix="dt-diag-recovery-") as td:
            root = Path(td)
            game, kit, selected, default = (
                root / name for name in ("game", "kit", "selected-data", "other-data")
            )
            for folder in (game, kit, selected, default):
                folder.mkdir()
            (game / "dirttown.exe").write_bytes(b"MZ" + b"\x00" * 64)
            with patch.object(core, "default_data_dir", return_value=default):
                for pending_data, expected in ((selected, True), (default, False)):
                    with self.subTest(selected_has_recovery=expected):
                        with DeploymentJournal(pending_data, game) as journal:
                            out = root / ("selected.zip" if expected else "other.zip")
                            result = diagnostics.export_diagnostics_bundle(
                                game, kit, selected, LOADER_DIR, out,
                            )
                            self.assertTrue(result.self_audit_passed)
                            with zipfile.ZipFile(out) as bundle:
                                info = json.loads(bundle.read("game_and_mods.json"))
                                codes = {issue["code"] for issue in info["inspection"]["health_issues"]}
                                self.assertEqual("pending_apply_recovery" in codes, expected)
                                summary = bundle.read("SUMMARY.txt").decode("utf-8")
                                self.assertEqual("(pending_apply_recovery)" in summary, expected)
                            journal.commit()

    def test_cli_export_diagnostics_subcommand(self):
        with tempfile.TemporaryDirectory(prefix="dt-diag-cli-") as td:
            root = Path(td)
            game_dir = root / "game"
            game_dir.mkdir()
            (game_dir / "dirttown.exe").write_bytes(b"MZ" + b"\x00" * 64)
            out_zip = root / "cli_diag.zip"
            proc = subprocess.run(
                [
                    sys.executable, str(LOADER_DIR / "main.py"),
                    "--kit", str(ROOT), "--data", str(root / "data"),
                    "export-diagnostics", "--game", str(game_dir), "--out", str(out_zip),
                ],
                capture_output=True, text=True,
            )
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("Privacy self-audit: PASS", proc.stdout)
            self.assertTrue(out_zip.is_file())

    def test_diagnostics_scrubs_appdata_and_profile_account_id_and_reports_branch_health_kinds(self):
        fake_win_user = "C:" + "\\" + "Users" + "\\" + "DriverOne"
        fake_account_id = "667788991"
        with tempfile.TemporaryDirectory(prefix="dt-diag-unified-") as td:
            root = Path(td)
            steamapps = root / "steamapps"
            game_dir = steamapps / "common" / "Dirt Town"
            profile_dir = (
                steamapps / "compatdata" / "5275590" / "pfx" / "drive_c" / "users"
                / "steamuser" / "AppData" / "Roaming" / "Dirt Town" / fake_account_id
            )
            kit_dir = root / "kit"
            data_dir = root / "data"
            for d in (
                game_dir / "dt_mods" / "asset-overlay",
                game_dir / "dt_overlays",
                profile_dir / "mods",
                kit_dir / "runtime",
                data_dir / "mods" / "shop-unlock",
            ):
                d.mkdir(parents=True, exist_ok=True)

            (steamapps / "appmanifest_5275590.acf").write_text(
                '"AppState"\n{\n  "appid" "5275590"\n  "buildid" "27236198"\n'
                '  "UserConfig"\n  {\n    "BetaKey" "staging"\n  }\n}\n',
                encoding="utf-8",
            )
            (game_dir / "dirttown.exe").write_bytes(b"MZ" + b"\x00" * 128)
            (game_dir / "version.dll").write_bytes(b"MZ" + b"\x00" * 128)
            (game_dir / "dt_mods" / "asset-overlay" / "mod.json").write_text(
                json.dumps({"schema": 2, "id": "asset-overlay", "version": "0.2.0", "plugin": {"dll": "asset_overlay.dll"}}),
                encoding="utf-8",
            )
            (game_dir / "dt_mods" / "asset-overlay" / "asset_overlay.dll").write_bytes(b"MZ" + b"\x00" * 64)
            (game_dir / "dt_overlays" / "order.toml").write_text(
                '[[overlay]]\nid = "shop-unlock"\npath = "dt_overlays/shop-unlock"\npriority = 10\nmerge_toml = true\n',
                encoding="utf-8",
            )
            (game_dir / "dt_mod_loader.log").write_text(
                f"[INFO] Profile {fake_win_user}\\AppData\\Roaming\\Dirt Town\\{fake_account_id}\\mods\\truck\n"
                f"[INFO] Proton profile {profile_dir}/sites/quarry\n",
                encoding="utf-8",
            )
            (data_dir / "mods" / "shop-unlock" / ".dt-pkg.json").write_text(
                json.dumps({
                    "schema": 1,
                    "id": "shop-unlock",
                    "name": "Shop Unlock",
                    "version": "1.0.0",
                    "summary": "Unlocks shop items",
                    "kind": "overlay",
                    "source_format": "overlay_pack",
                    "requires": ["asset-overlay"],
                    "deploy_meta": {"merge_toml": True, "overlay_files": ["shop.toml"]},
                }),
                encoding="utf-8",
            )
            (data_dir / "mods" / "shop-unlock" / "shop.toml").write_text("[shop]\nunlock = true\n", encoding="utf-8")

            out_zip = root / "unified_diag.zip"
            res = diagnostics.export_diagnostics_bundle(
                game_dir, kit_dir, data_dir, LOADER_DIR, out_zip,
                profile_dir=profile_dir,
                extra_usernames=("DriverOne",),
            )
            self.assertTrue(res.self_audit_passed)

            with zipfile.ZipFile(out_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("configs/dt_overlays/order.toml", names)
                for member in names:
                    body = zf.read(member).decode("utf-8")
                    self.assertNotIn(fake_account_id, body, f"Steam account ID leaked in {member}")
                    self.assertNotIn("DriverOne", body, f"Windows username leaked in {member}")
                    self.assertNotIn(str(profile_dir), body, f"Raw profile path leaked in {member}")

                log_txt = zf.read("logs/dt_mod_loader.log").decode("utf-8")
                self.assertIn("<APPDATA>", log_txt)
                self.assertIn("<STEAM_ACCOUNT>", log_txt)
                self.assertIn("<PROFILE_DIR>", log_txt)

                ginfo = json.loads(zf.read("game_and_mods.json").decode("utf-8"))
                self.assertEqual(ginfo["inspection"]["steam_branch"], "staging")
                self.assertEqual(ginfo["inspection"]["steam_manifest_build"], "27236198")
                self.assertTrue(ginfo["inspection"]["profile_dir_found"])
                self.assertTrue(any(h["code"] == "unknown_build" for h in ginfo["inspection"]["health_issues"]))
                ov_meta = next(m for m in ginfo["discovered_loader_mods"] if m["id"] == "shop-unlock")
                self.assertEqual(ov_meta["kind"], "overlay")
                self.assertEqual(ov_meta["kind_label"], "Overlay / TOML")
                self.assertTrue(any(m["root"] == "dt_mods" and m["dir_name"] == "asset-overlay" for m in ginfo["installed_mods"]))

                summary = zf.read("SUMMARY.txt").decode("utf-8")
                self.assertIn("staging", summary)
                self.assertIn("unknown_build", summary)

            # Verify audit_text explicitly catches an unredacted Dirt Town account path or AppData path.
            scrubber = diagnostics.PrivacyScrubber(profile_dir=profile_dir)
            leaks = scrubber.audit_text(
                "injected",
                f"{fake_win_user}\\AppData\\Roaming\\Dirt Town\\{fake_account_id}\\mods",
            )
            self.assertTrue(any("appdata_path" in x for x in leaks))
            self.assertTrue(any("steam_account_id" in x for x in leaks))

    def test_settings_dir_configs_fsr_warning_and_extended_mod_inventory(self):
        self.assertNotIn("dt_vehicle_opt.log", diagnostics.ALLOWED_LOG_NAMES)
        self.assertIn("dt_mods.ingame.toml", diagnostics.ALLOWED_CONFIG_FILES)
        self.assertIn("dt_heavy_shaders.toml", diagnostics.ALLOWED_CONFIG_FILES)

        with tempfile.TemporaryDirectory(prefix="dt-diag-ext-") as td:
            root = Path(td)
            steamapps = root / "steamapps"
            game_dir = steamapps / "common" / "Dirt Town"
            settings_dir = (
                steamapps / "compatdata" / "5275590" / "pfx" / "drive_c" / "users"
                / "steamuser" / "AppData" / "Roaming" / "Dirt Town"
            )
            profile_dir = settings_dir / "11223344"
            kit_dir = root / "kit"
            data_dir = root / "data"
            for d in (
                game_dir / "mods" / "heavy-shaders" / "shaders_procedural",
                game_dir / "mods" / "qh400-helicopter" / "assets",
                game_dir / "mods" / "vehicle-optimization" / "assets",
                game_dir / "mods" / "fsr",
                profile_dir,
                kit_dir / "runtime",
                data_dir,
            ):
                d.mkdir(parents=True, exist_ok=True)

            (game_dir / "dirttown.exe").write_bytes(b"MZ" + b"\x00" * 128)
            (game_dir / "version.dll").write_bytes(b"MZ" + b"\x00" * 128)
            (game_dir / ".dt-mod-state.json").write_text(
                json.dumps({"enabled_mods": ["fsr", "heavy-shaders", "qh400-helicopter", "vehicle-optimization"]}),
                encoding="utf-8",
            )
            (game_dir / "dt_mods.ingame.toml").write_text(
                '[meta]\nbase_sha256 = "' + ("a" * 64) + '"\n[enabled]\n"fsr" = true\n',
                encoding="utf-8",
            )
            (game_dir / "dt_heavy_shaders.toml").write_text("enabled = true\n", encoding="utf-8")

            # SettingsDir() configs live under AppData/Roaming/Dirt Town (NOT game_dir).
            for sname in diagnostics.SETTINGS_DIR_CONFIG_FILES:
                (settings_dir / sname).write_text(f"# {sname}\nenabled = true\n", encoding="utf-8")

            # Procedural shaders, DTBK v2 atlas, QH4M mesh, and declared assets (1 present, 1 missing).
            (game_dir / "mods" / "heavy-shaders" / "mod.json").write_text(
                json.dumps({"schema": 2, "id": "heavy-shaders", "version": "0.1.0", "plugin": {"dll": "heavy_shaders.dll"}}),
                encoding="utf-8",
            )
            (game_dir / "mods" / "heavy-shaders" / "heavy_shaders.dll").write_bytes(b"MZ" + b"\x00" * 64)
            (game_dir / "mods" / "heavy-shaders" / "shaders_procedural" / "terrain_fs.dxil").write_bytes(b"DXBC" + b"\x00" * 16)
            (game_dir / "mods" / "heavy-shaders" / "shaders_procedural" / "water_fs.dxil").write_bytes(b"DXBC" + b"\x00" * 16)

            (game_dir / "mods" / "vehicle-optimization" / "mod.json").write_text(
                json.dumps({
                    "schema": 2,
                    "id": "vehicle-optimization",
                    "version": "0.1.0",
                    "plugin": {"dll": "vehicle_opt.dll"},
                    "assets": ["assets/vehicles_baked.dtbak"],
                }),
                encoding="utf-8",
            )
            (game_dir / "mods" / "vehicle-optimization" / "vehicle_opt.dll").write_bytes(b"MZ" + b"\x00" * 64)
            (game_dir / "mods" / "vehicle-optimization" / "assets" / "vehicles_baked.dtbak").write_bytes(
                struct.pack("<4sI", b"DTBK", 2) + (b"\x00" * 40)
            )

            (game_dir / "mods" / "qh400-helicopter" / "mod.json").write_text(
                json.dumps({
                    "schema": 2,
                    "id": "qh400-helicopter",
                    "version": "0.1.0",
                    "plugin": {"dll": "qh400.dll"},
                    "assets": ["assets/body.qh4m", "assets/missing_rotor.qh4m"],
                }),
                encoding="utf-8",
            )
            (game_dir / "mods" / "qh400-helicopter" / "qh400.dll").write_bytes(b"MZ" + b"\x00" * 64)
            (game_dir / "mods" / "qh400-helicopter" / "assets" / "body.qh4m").write_bytes(
                struct.pack("<4sI", b"QH4M", 1) + (b"\x00" * 32)
            )

            out_zip = root / "ext_diag.zip"
            res = diagnostics.export_diagnostics_bundle(
                game_dir, kit_dir, data_dir, LOADER_DIR, out_zip, profile_dir=profile_dir,
            )
            self.assertTrue(res.self_audit_passed)

            with zipfile.ZipFile(out_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("configs/dt_mods.ingame.toml", names)
                self.assertIn("configs/dt_heavy_shaders.toml", names)
                for sname in diagnostics.SETTINGS_DIR_CONFIG_FILES:
                    self.assertIn(f"configs/{sname}", names)

                ginfo = json.loads(zf.read("game_and_mods.json").decode("utf-8"))
                by_dir = {m["dir_name"]: m for m in ginfo["installed_mods"]}
                self.assertEqual(by_dir["heavy-shaders"]["procedural_dxil_count"], 2)
                self.assertEqual(by_dir["vehicle-optimization"]["vehicles_baked_dtbak"]["format"], "BC7")
                self.assertTrue(by_dir["vehicle-optimization"]["vehicles_baked_dtbak"]["valid"])
                self.assertEqual(by_dir["vehicle-optimization"]["declared_assets"]["missing_count"], 0)

                qh = by_dir["qh400-helicopter"]
                self.assertEqual(len(qh["qh4m_meshes"]), 1)
                self.assertTrue(qh["qh4m_meshes"][0]["valid"])
                self.assertEqual(qh["declared_assets"]["present"], 1)
                self.assertEqual(qh["declared_assets"]["missing_count"], 1)
                self.assertEqual(qh["declared_assets"]["missing_sample"], ["assets/missing_rotor.qh4m"])

                summary = zf.read("SUMMARY.txt").decode("utf-8")
                self.assertIn("amd_fidelityfx_upscaler_dx12.dll is missing", summary)
                self.assertIn("missing_rotor.qh4m", summary)

            # Once amd_fidelityfx_upscaler_dx12.dll exists beside dirttown.exe, warning clears and DLL is never bundled.
            (game_dir / "amd_fidelityfx_upscaler_dx12.dll").write_bytes(b"MZ" + b"\x00" * 128)
            out_zip2 = root / "ext_diag_with_fsr_dll.zip"
            res2 = diagnostics.export_diagnostics_bundle(
                game_dir, kit_dir, data_dir, LOADER_DIR, out_zip2, profile_dir=profile_dir,
            )
            self.assertTrue(res2.self_audit_passed)
            with zipfile.ZipFile(out_zip2, "r") as zf2:
                self.assertFalse(any("amd_fidelityfx_upscaler_dx12.dll" in n for n in zf2.namelist()))
                self.assertNotIn("amd_fidelityfx_upscaler_dx12.dll is missing", zf2.read("SUMMARY.txt").decode("utf-8"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
