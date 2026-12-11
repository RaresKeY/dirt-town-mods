"""Unit and CLI integration tests for shareable mod packs, presets, share codes, and --open GUI forwarding."""

from __future__ import annotations

import contextlib
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
import main as loader_main  # noqa: E402
from verify import sha256_bytes  # noqa: E402


def _make_win64_dll(tag: bytes) -> bytes:
    buf = bytearray(0x200)
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)
    buf[0x1C0:0x1C0 + len(tag)] = tag
    return bytes(buf)


def _make_tiny_png() -> bytes:
    def _chunk(ctype: bytes, data: bytes) -> bytes:
        body = ctype + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0)
    raw = b"\x00\x20\x40\x60"
    return (
        b"\x89PNG\r\n\x1a\n"
        + _chunk(b"IHDR", ihdr)
        + _chunk(b"IDAT", zlib.compress(raw))
        + _chunk(b"IEND", b"")
    )


def _write_plugin_zip(
    dest: Path,
    mod_id: str,
    name: str,
    dll_name: str,
    *,
    version: str = "1.0.0",
    mp_scope: str = "all_players",
    requires: list[str] | None = None,
    include_media: bool = False,
    tag: bytes | None = None,
) -> Path:
    dll_bytes = _make_win64_dll(tag or f"{mod_id}-{version}".encode("ascii")[:32])
    manifest: dict = {
        "schema": 2,
        "id": mod_id,
        "name": name,
        "version": version,
        "summary": f"Synthetic plugin {mod_id} v{version}",
        "steam_app_id": "5275590",
        "steam_build_id": "27184849",
        "stock_exe_sha256": core.STOCK_EXE_SHA256,
        "allow_unknown_build": True,
        "plugin": {"dll": dll_name, "abi_version": 1, "priority": 50},
        "requires": requires or [],
        "multiplayer": {"scope": mp_scope, "note": f"Test scope {mp_scope}"},
    }
    files: dict[str, bytes] = {dll_name: dll_bytes}
    if include_media:
        manifest["media"] = {"cover": "media/cover.png"}
        files["media/cover.png"] = _make_tiny_png()
    files["mod.json"] = (json.dumps(manifest, indent=2) + "\n").encode("utf-8")
    sums = "".join(f"{sha256_bytes(v)}  {k}\n" for k, v in sorted(files.items())).encode("utf-8")
    files["SHA256SUMS"] = sums
    with zipfile.ZipFile(dest, "w") as zf:
        for rel, data in files.items():
            zf.writestr(rel, data)
    return dest


def _write_overlay_zip(dest: Path, mod_id: str, toml_rel: str, toml_body: str) -> Path:
    with zipfile.ZipFile(dest, "w") as zf:
        zf.writestr(f"{mod_id}/override/{toml_rel}", toml_body.encode("utf-8"))
    return dest


def _make_fake_game(steamapps: Path, build_id: str = "27184849", beta_key: str = "") -> Path:
    game_dir = steamapps / "common" / "Dirt Town"
    game_dir.mkdir(parents=True, exist_ok=True)
    (game_dir / "dirttown.exe").write_bytes(b"MZ" + b"\x00" * 128)
    beta_block = f'  "UserConfig"\n  {{\n    "BetaKey" "{beta_key}"\n  }}\n' if beta_key else ""
    (steamapps / "appmanifest_5275590.acf").write_text(
        f'"AppState"\n{{\n  "appid" "5275590"\n  "buildid" "{build_id}"\n{beta_block}}}\n',
        encoding="utf-8",
    )
    return game_dir


def _make_fake_kit(kit_dir: Path) -> Path:
    (kit_dir / "runtime").mkdir(parents=True, exist_ok=True)
    (kit_dir / "runtime" / "version.dll").write_bytes(_make_win64_dll(b"SYNTH_HOST_PACK"))
    return kit_dir


class TestOpenGuiForwarding(unittest.TestCase):
    def test_open_forwards_multiple_paths_to_run_gui(self) -> None:
        with tempfile.TemporaryDirectory(prefix="dt-open-cli-") as td:
            root = Path(td).resolve()
            p1 = root / "friday.dtpack.zip"
            p2 = root / "friends.dtpreset.json"
            with patch.object(loader_main, "run_gui", return_value=0) as mock_gui:
                rc = loader_main.main([
                    "--kit", str(root / "kit"),
                    "--data", str(root / "data"),
                    "--open", str(p1), str(p2),
                ])
            self.assertEqual(rc, 0)
            mock_gui.assert_called_once()
            _, kwargs = mock_gui.call_args
            self.assertEqual(kwargs.get("initial_paths"), [p1, p2])

    def test_open_repeatable_flag_flattens_paths(self) -> None:
        with tempfile.TemporaryDirectory(prefix="dt-open-rep-") as td:
            root = Path(td).resolve()
            p1 = root / "first.dtpack.zip"
            p2 = root / "second.zip"
            with patch.object(loader_main, "run_gui", return_value=0) as mock_gui:
                rc = loader_main.main([
                    "--kit", str(root / "kit"),
                    "--data", str(root / "data"),
                    "--ui", "tk",
                    "--open", str(p1),
                    "--open", str(p2),
                ])
            self.assertEqual(rc, 0)
            args, kwargs = mock_gui.call_args
            self.assertEqual(args[2], "tk")
            self.assertEqual(kwargs.get("initial_paths"), [p1, p2])

    def test_default_launch_without_open_passes_empty_initial_paths(self) -> None:
        with tempfile.TemporaryDirectory(prefix="dt-open-none-") as td:
            root = Path(td).resolve()
            with patch.object(loader_main, "run_gui", return_value=0) as mock_gui:
                rc = loader_main.main([
                    "--kit", str(root / "kit"),
                    "--data", str(root / "data"),
                ])
            self.assertEqual(rc, 0)
            _, kwargs = mock_gui.call_args
            self.assertEqual(kwargs.get("initial_paths"), [])

    def test_call_gui_runner_respects_modern_and_legacy_signatures(self) -> None:
        kit = Path("/tmp/kit")
        data = Path("/tmp/data")
        loader_dir = LOADER_DIR
        p1 = Path("/tmp/sample.dtpack.zip")

        seen: list[tuple] = []

        def modern_runner(k: Path, d: Path, ld: Path, initial_paths=None) -> int:
            seen.append(("modern", k, d, ld, initial_paths))
            return 0

        def legacy_runner(k: Path, d: Path, ld: Path) -> int:
            seen.append(("legacy", k, d, ld))
            return 0

        def kwargs_runner(k: Path, d: Path, ld: Path, **kw) -> int:
            seen.append(("kwargs", kw.get("initial_paths")))
            return 0

        self.assertEqual(loader_main._call_gui_runner(modern_runner, kit, data, loader_dir, initial_paths=[p1]), 0)
        self.assertEqual(loader_main._call_gui_runner(modern_runner, kit, data, loader_dir, initial_paths=[]), 0)
        self.assertEqual(loader_main._call_gui_runner(legacy_runner, kit, data, loader_dir, initial_paths=[p1]), 0)
        self.assertEqual(loader_main._call_gui_runner(kwargs_runner, kit, data, loader_dir, initial_paths=[p1]), 0)

        self.assertEqual(seen[0], ("modern", kit, data, loader_dir, [p1]))
        self.assertEqual(seen[1], ("modern", kit, data, loader_dir, None))
        self.assertEqual(seen[2], ("legacy", kit, data, loader_dir))
        self.assertEqual(seen[3], ("kwargs", [p1]))

    def test_pack_inspection_text_and_json_formatting_helpers(self) -> None:
        entry_dll = SimpleNamespace(
            id="coop-truck",
            name="Co-op Truck",
            version="1.2.0",
            kind="plugin",
            multiplayer_scope="all_players",
            content_sha256="a" * 64,
            bundled=True,
            contains_dll=True,
            source_hint="",
            needs_provider=False,
        )
        entry_missing = SimpleNamespace(
            id="quarry-map",
            name="Quarry Map",
            version="2.0.0",
            kind="map",
            multiplayer_scope="all_players",
            content_sha256="b" * 64,
            bundled=False,
            contains_dll=False,
            source_hint="https://example.invalid/quarry-map",
            needs_provider=False,
        )
        insp = SimpleNamespace(
            source_kind="preset",
            source_label="friday.dtpreset.json",
            mode="preset",
            name="Friday Crew",
            description="Co-op evening loadout",
            author="HostOne",
            created_utc="2026-12-10T00:00:00Z",
            loader_version="0.6.1",
            game_build="27184849",
            steam_branch="public",
            scope_filter="coop_only",
            overlay_order=("shop-tweak",),
            chainload_dlls=("extra.dll",),
            mods=(
                SimpleNamespace(
                    entry=entry_dll,
                    status="version_mismatch",
                    local_version="1.0.0",
                    local_sha256="c" * 64,
                    local_revision_sha256="",
                    local_from_kit=False,
                    overwrite_risk=True,
                    contains_dll=True,
                    bundled_bytes=4096,
                ),
                SimpleNamespace(
                    entry=entry_missing,
                    status="missing",
                    local_version=None,
                    local_sha256=None,
                    local_revision_sha256="",
                    local_from_kit=False,
                    overwrite_risk=False,
                    contains_dll=False,
                    bundled_bytes=0,
                ),
            ),
            configs=({"path": "dt_coop_truck.toml"},),
            dll_mod_ids=("coop-truck",),
            solo_only_ids=(),
            provider_mod_ids=(),
            warnings=("Pack includes executable DLL mod(s): coop-truck",),
            manifest={},
        )

        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            loader_main._print_pack_inspection(insp)
        text = buf.getvalue()
        self.assertIn("Friday Crew", text)
        self.assertIn("27184849", text)
        self.assertIn("public", text)
        self.assertIn("[version_mismatch]", text)
        self.assertIn("[DLL]", text)
        self.assertIn("[missing]", text)
        self.assertIn("https://example.invalid/quarry-map", text)
        self.assertIn("Configs    : 1", text)
        self.assertIn("Warning", text)

        payload = loader_main._pack_inspection_to_dict(insp)
        encoded = json.dumps(payload, default=str)
        decoded = json.loads(encoded)
        self.assertEqual(decoded["name"], "Friday Crew")
        self.assertEqual(decoded["config_count"], 1)
        self.assertEqual(decoded["mods"][0]["status"], "version_mismatch")
        self.assertTrue(decoded["mods"][0]["contains_dll"])
        self.assertEqual(decoded["mods"][0]["local_revision_sha256"], "")
        self.assertEqual(decoded["mods"][1]["source_hint"], "https://example.invalid/quarry-map")


class TestPackCliEndToEnd(unittest.TestCase):
    def _run_cli(
        self,
        kit_dir: Path,
        data_dir: Path,
        *argv: str,
        cwd: Path | None = None,
    ) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [
                sys.executable,
                str(LOADER_DIR / "main.py"),
                "--kit",
                str(kit_dir),
                "--data",
                str(data_dir),
                *argv,
            ],
            cwd=str(cwd) if cwd else None,
            capture_output=True,
            text=True,
            timeout=20,
        )

    def _populate_source_data(self, root: Path, data_dir: Path) -> dict[str, Path]:
        zips_dir = root / "zips"
        zips_dir.mkdir(parents=True, exist_ok=True)

        z_truck = _write_plugin_zip(
            zips_dir / "coop-truck.zip",
            "coop-truck",
            "Co-op Truck",
            "coop_truck.dll",
            version="1.0.0",
            mp_scope="all_players",
            include_media=True,
        )
        z_hud = _write_plugin_zip(
            zips_dir / "client-hud.zip",
            "client-hud",
            "Client HUD",
            "client_hud.dll",
            version="1.0.0",
            mp_scope="client_only",
        )
        z_ao = _write_plugin_zip(
            zips_dir / "asset-overlay.zip",
            "asset-overlay",
            "Asset Overlay",
            "asset_overlay.dll",
            version="1.0.0",
            mp_scope="depends",
        )
        z_ov = _write_overlay_zip(
            zips_dir / "shop-tweak.zip",
            "shop-tweak",
            "shop.toml",
            "[shop]\nprices = 0.5\n",
        )
        for zp in (z_truck, z_hud, z_ao, z_ov):
            core.import_mod_zip(zp, data_dir)
        return {
            "coop-truck": z_truck,
            "client-hud": z_hud,
            "asset-overlay": z_ao,
            "shop-tweak": z_ov,
        }

    def test_pack_subcommand_help(self) -> None:
        with tempfile.TemporaryDirectory(prefix="dt-pack-help-") as td:
            root = Path(td).resolve()
            for args in (
                ("pack", "--help"),
                ("pack", "export", "--help"),
                ("pack", "inspect", "--help"),
                ("pack", "import", "--help"),
                ("pack", "code", "--help"),
            ):
                res = self._run_cli(root / "kit", root / "data", *args)
                self.assertEqual(res.returncode, 0, f"{args}: {res.stderr}")

    def test_pack_export_zip_preset_code_profile_and_media_flag(self) -> None:
        with tempfile.TemporaryDirectory(prefix="dt-pack-export-") as td:
            root = Path(td).resolve()
            kit_dir = _make_fake_kit(root / "kit")
            data_dir = root / "src_data"
            game_dir = _make_fake_game(root / "steamapps", build_id="27184849")
            self._populate_source_data(root, data_dir)

            # Missing both --name and --profile must fail clearly on pack export.
            bad = self._run_cli(kit_dir, data_dir, "pack", "export", "--mod", "coop-truck")
            self.assertNotEqual(bad.returncode, 0)
            self.assertIn("--name", bad.stderr)

            # Export bundled ZIP (default omits media/).
            out_zip = root / "out" / "friday.dtpack.zip"
            res_zip = self._run_cli(
                kit_dir,
                data_dir,
                "pack",
                "export",
                "--name",
                "Friday Co-op",
                "--mod",
                "coop-truck",
                "--mod",
                "client-hud",
                "--mode",
                "zip",
                "--out",
                str(out_zip),
                "--game",
                str(game_dir),
                "--description",
                "Weekend haul",
                "--author",
                "Tester",
            )
            self.assertEqual(res_zip.returncode, 0, res_zip.stderr)
            self.assertTrue(out_zip.is_file())
            self.assertIn("Friday Co-op", res_zip.stdout)
            self.assertIn(str(out_zip), res_zip.stdout)
            with zipfile.ZipFile(out_zip, "r") as zf:
                names_no_media = zf.namelist()
            self.assertFalse(any("media/cover.png" in n for n in names_no_media))

            # Export bundled ZIP with --include-media includes media/cover.png.
            out_zip_media = root / "out" / "friday_media.dtpack.zip"
            res_media = self._run_cli(
                kit_dir,
                data_dir,
                "pack",
                "export",
                "--name",
                "Friday Media",
                "--mod",
                "coop-truck",
                "--mode",
                "zip",
                "--include-media",
                "--out",
                str(out_zip_media),
            )
            self.assertEqual(res_media.returncode, 0, res_media.stderr)
            with zipfile.ZipFile(out_zip_media, "r") as zf:
                names_with_media = zf.namelist()
            self.assertTrue(any("media/cover.png" in n for n in names_with_media))

            # --coop-only excludes client-hud while keeping coop-truck.
            out_coop = root / "out" / "coop_only.dtpack.zip"
            res_coop = self._run_cli(
                kit_dir,
                data_dir,
                "pack",
                "export",
                "--name",
                "Co-op Only",
                "--mod",
                "coop-truck",
                "--mod",
                "client-hud",
                "--coop-only",
                "--mode",
                "zip",
                "--out",
                str(out_coop),
            )
            self.assertEqual(res_coop.returncode, 0, res_coop.stderr)
            self.assertIn("client-hud", res_coop.stdout)
            r_coop_insp = self._run_cli(kit_dir, data_dir, "pack", "inspect", str(out_coop), "--json")
            self.assertEqual(r_coop_insp.returncode, 0, r_coop_insp.stderr)
            coop_ids = {m["id"] for m in json.loads(r_coop_insp.stdout)["mods"]}
            self.assertEqual(coop_ids, {"coop-truck"})

            # Save a profile and export via --profile (default pack name + default cwd filename).
            core.save_profile(
                data_dir,
                "SavedCrew",
                ["coop-truck", "asset-overlay", "shop-tweak"],
                overlay_order=["shop-tweak"],
                chainload_dlls=["extra.dll"],
            )
            export_cwd = root / "export_cwd"
            export_cwd.mkdir()
            res_preset = self._run_cli(
                kit_dir,
                data_dir,
                "pack",
                "export",
                "--profile",
                "SavedCrew",
                "--mode",
                "preset",
                cwd=export_cwd,
            )
            self.assertEqual(res_preset.returncode, 0, res_preset.stderr)
            preset_files = list(export_cwd.glob("*.dtpreset.json"))
            self.assertEqual(len(preset_files), 1, f"Expected 1 preset in cwd, got {preset_files}")
            self.assertIn("SavedCrew", res_preset.stdout)

            # Default mod selection (neither --profile nor --mod) exports cleanly.
            out_default = root / "out" / "default_sel.dtpreset.json"
            res_default = self._run_cli(
                kit_dir,
                data_dir,
                "pack",
                "export",
                "--name",
                "Default Selection",
                "--mode",
                "preset",
                "--out",
                str(out_default),
            )
            self.assertEqual(res_default.returncode, 0, res_default.stderr)
            self.assertTrue(out_default.is_file())

            # Share code via `pack export --mode code` and `pack code` (friendly + --raw).
            res_code = self._run_cli(
                kit_dir,
                data_dir,
                "pack",
                "export",
                "--name",
                "CodePack",
                "--mod",
                "coop-truck",
                "--mode",
                "code",
            )
            self.assertEqual(res_code.returncode, 0, res_code.stderr)
            self.assertIn("DTPACK1:", res_code.stdout)
            self.assertIn("CodePack", res_code.stdout)

            res_raw = self._run_cli(
                kit_dir,
                data_dir,
                "pack",
                "code",
                "--profile",
                "SavedCrew",
                "--raw",
            )
            self.assertEqual(res_raw.returncode, 0, res_raw.stderr)
            raw_lines = [line for line in res_raw.stdout.splitlines() if line.strip()]
            self.assertEqual(len(raw_lines), 1, f"Expected ONLY raw share code, got: {res_raw.stdout!r}")
            self.assertTrue(raw_lines[0].startswith("DTPACK1:"))

    def test_pack_inspect_text_and_json_with_statuses_dll_and_build_mismatch(self) -> None:
        with tempfile.TemporaryDirectory(prefix="dt-pack-inspect-") as td:
            root = Path(td).resolve()
            kit_dir = _make_fake_kit(root / "kit")
            src_data = root / "src_data"
            dst_data = root / "dst_data"
            game_src = _make_fake_game(root / "steam_src", build_id="27184849")
            game_other = _make_fake_game(root / "steam_other", build_id="27236198", beta_key="staging")
            zips = self._populate_source_data(root, src_data)

            # In dst_data:
            # - client-hud is installed identically -> exact_match
            # - coop-truck is installed at older v0.9.0 -> version_mismatch
            # - asset-overlay is NOT installed -> new_bundled (zip) / missing (preset & code)
            core.import_mod_zip(zips["client-hud"], dst_data)
            old_truck_zip = _write_plugin_zip(
                root / "coop-truck-old.zip",
                "coop-truck",
                "Co-op Truck",
                "coop_truck.dll",
                version="0.9.0",
                mp_scope="all_players",
                tag=b"coop-truck-old-090",
            )
            core.import_mod_zip(old_truck_zip, dst_data)

            pack_zip = root / "inspect.dtpack.zip"
            pack_preset = root / "inspect.dtpreset.json"
            self.assertEqual(
                self._run_cli(
                    kit_dir,
                    src_data,
                    "pack",
                    "export",
                    "--name",
                    "Inspect Pack",
                    "--mod",
                    "coop-truck",
                    "--mod",
                    "client-hud",
                    "--mod",
                    "asset-overlay",
                    "--mode",
                    "zip",
                    "--game",
                    str(game_src),
                    "--out",
                    str(pack_zip),
                ).returncode,
                0,
            )
            self.assertEqual(
                self._run_cli(
                    kit_dir,
                    src_data,
                    "pack",
                    "export",
                    "--name",
                    "Inspect Preset",
                    "--mod",
                    "coop-truck",
                    "--mod",
                    "client-hud",
                    "--mod",
                    "asset-overlay",
                    "--mode",
                    "preset",
                    "--game",
                    str(game_src),
                    "--out",
                    str(pack_preset),
                ).returncode,
                0,
            )
            r_code = self._run_cli(
                kit_dir,
                src_data,
                "pack",
                "code",
                "--name",
                "Inspect Code",
                "--mod",
                "coop-truck",
                "--mod",
                "asset-overlay",
                "--game",
                str(game_src),
                "--raw",
            )
            self.assertEqual(r_code.returncode, 0, r_code.stderr)
            share_code = r_code.stdout.strip()

            # Text inspection of bundled ZIP on dst_data.
            r_txt = self._run_cli(kit_dir, dst_data, "pack", "inspect", str(pack_zip))
            self.assertEqual(r_txt.returncode, 0, r_txt.stderr)
            self.assertIn("Inspect Pack", r_txt.stdout)
            self.assertIn("27184849", r_txt.stdout)
            self.assertIn("[exact_match]", r_txt.stdout)
            self.assertIn("[version_mismatch]", r_txt.stdout)
            self.assertIn("[new_bundled]", r_txt.stdout)
            self.assertIn("[DLL]", r_txt.stdout)
            self.assertIn("[all_players]", r_txt.stdout)

            # JSON inspection of preset JSON on dst_data with different --game build.
            r_json = self._run_cli(
                kit_dir,
                dst_data,
                "pack",
                "inspect",
                str(pack_preset),
                "--game",
                str(game_other),
                "--json",
            )
            self.assertEqual(r_json.returncode, 0, r_json.stderr)
            parsed = json.loads(r_json.stdout)
            self.assertEqual(parsed["name"], "Inspect Preset")
            by_id = {m["id"]: m for m in parsed["mods"]}
            self.assertEqual(by_id["client-hud"]["status"], "exact_match")
            self.assertEqual(by_id["coop-truck"]["status"], "version_mismatch")
            self.assertEqual(by_id["asset-overlay"]["status"], "missing")
            self.assertTrue(by_id["coop-truck"]["contains_dll"])
            self.assertTrue(
                any("27184849" in w or "27236198" in w or "build" in w.lower() for w in parsed["warnings"]),
                f"Expected build mismatch warning in {parsed['warnings']}",
            )

            # Inspect DTPACK1:... share code directly.
            r_code_insp = self._run_cli(kit_dir, dst_data, "pack", "inspect", share_code, "--json")
            self.assertEqual(r_code_insp.returncode, 0, r_code_insp.stderr)
            parsed_code = json.loads(r_code_insp.stdout)
            self.assertEqual(parsed_code["name"], "Inspect Code")
            self.assertIn("asset-overlay", {m["id"] for m in parsed_code["mods"]})

    def test_pack_import_zip_preset_code_flags_configs_and_apply(self) -> None:
        with tempfile.TemporaryDirectory(prefix="dt-pack-import-") as td:
            root = Path(td).resolve()
            kit_dir = _make_fake_kit(root / "kit")
            src_data = root / "src_data"
            dst_data = root / "dst_data"
            game_src = _make_fake_game(root / "steam_src", build_id="27184849")
            game_dst = _make_fake_game(root / "steam_dst", build_id="27184849")
            self._populate_source_data(root, src_data)

            # Seed an editable mod config file in game_src for --include-configs / --import-configs.
            (game_src / "dt_coop_truck.toml").write_text("[tuning]\ntorque_scale = 1.75\n", encoding="utf-8")

            pack_zip = root / "full.dtpack.zip"
            r_exp = self._run_cli(
                kit_dir,
                src_data,
                "pack",
                "export",
                "--name",
                "Night Haul",
                "--mod",
                "coop-truck",
                "--mod",
                "client-hud",
                "--mode",
                "zip",
                "--include-configs",
                "--game",
                str(game_src),
                "--out",
                str(pack_zip),
            )
            self.assertEqual(r_exp.returncode, 0, r_exp.stderr)

            # --apply without --game must fail fast without creating a profile.
            r_bad_apply = self._run_cli(kit_dir, dst_data, "pack", "import", str(pack_zip), "--apply")
            self.assertNotEqual(r_bad_apply.returncode, 0)
            self.assertIn("--game", r_bad_apply.stderr)
            self.assertEqual(core.load_profiles(dst_data), {})

            # Invalid --provider syntax with --apply must also fail fast.
            r_bad_prov = self._run_cli(
                kit_dir,
                dst_data,
                "pack",
                "import",
                str(pack_zip),
                "--apply",
                "--game",
                str(game_dst),
                "--provider",
                "missing-equals-sign",
            )
            self.assertNotEqual(r_bad_prov.returncode, 0)
            self.assertEqual(core.load_profiles(dst_data), {})

            # Import with --coop-only -> excludes client-hud.
            r_coop_imp = self._run_cli(
                kit_dir,
                dst_data,
                "pack",
                "import",
                str(pack_zip),
                "--profile-name",
                "CoopOnlyProfile",
                "--coop-only",
            )
            self.assertEqual(r_coop_imp.returncode, 0, r_coop_imp.stderr)
            self.assertIn("CoopOnlyProfile", r_coop_imp.stdout)
            profs = core.load_profiles(dst_data)
            self.assertIn("CoopOnlyProfile", profs)
            self.assertIn("coop-truck", profs["CoopOnlyProfile"]["enabled_ids"])
            self.assertNotIn("client-hud", profs["CoopOnlyProfile"]["enabled_ids"])

            # Subset filter with --mod selects only client-hud.
            r_sub = self._run_cli(
                kit_dir,
                dst_data,
                "pack",
                "import",
                str(pack_zip),
                "--profile-name",
                "OnlyHud",
                "--mod",
                "client-hud",
            )
            self.assertEqual(r_sub.returncode, 0, r_sub.stderr)
            profs = core.load_profiles(dst_data)
            self.assertEqual(profs["OnlyHud"]["enabled_ids"], ["client-hud"])

            # Test --overwrite-mods on a mismatched local mod.
            mismatch_data = root / "mismatch_data"
            old_truck = _write_plugin_zip(
                root / "old_truck.zip",
                "coop-truck",
                "Co-op Truck",
                "coop_truck.dll",
                version="0.8.0",
                mp_scope="all_players",
                tag=b"old-truck-080",
            )
            core.import_mod_zip(old_truck, mismatch_data)

            r_no_ow = self._run_cli(
                kit_dir,
                mismatch_data,
                "pack",
                "import",
                str(pack_zip),
                "--profile-name",
                "KeepOld",
            )
            self.assertEqual(r_no_ow.returncode, 0, r_no_ow.stderr)
            mods_before = {m.id: m for m in core.discover_mods(kit_dir, mismatch_data)}
            self.assertEqual(mods_before["coop-truck"].version, "0.8.0")

            r_ow = self._run_cli(
                kit_dir,
                mismatch_data,
                "pack",
                "import",
                str(pack_zip),
                "--profile-name",
                "KeepOld",
                "--overwrite-profile",
                "--overwrite-mods",
                "--import-configs",
                "--game",
                str(game_dst),
                "--apply",
                "--skip-depot-verify",
            )
            self.assertEqual(r_ow.returncode, 0, r_ow.stderr)
            mods_after = {m.id: m for m in core.discover_mods(kit_dir, mismatch_data)}
            self.assertEqual(mods_after["coop-truck"].version, "1.0.0")
            self.assertTrue((game_dst / "dt_coop_truck.toml").is_file())
            self.assertIn("1.75", (game_dst / "dt_coop_truck.toml").read_text(encoding="utf-8"))
            self.assertTrue((game_dst / "version.dll").is_file())
            self.assertTrue((game_dst / "dt_mods.toml").is_file())

            # Import from preset JSON and DTPACK1 share code.
            preset_path = root / "share.dtpreset.json"
            self.assertEqual(
                self._run_cli(
                    kit_dir,
                    src_data,
                    "pack",
                    "export",
                    "--name",
                    "PresetNight",
                    "--mod",
                    "coop-truck",
                    "--mode",
                    "preset",
                    "--out",
                    str(preset_path),
                ).returncode,
                0,
            )
            r_imp_preset = self._run_cli(kit_dir, dst_data, "pack", "import", str(preset_path))
            self.assertEqual(r_imp_preset.returncode, 0, r_imp_preset.stderr)
            self.assertIn("PresetNight", core.load_profiles(dst_data))

            r_code = self._run_cli(
                kit_dir,
                src_data,
                "pack",
                "code",
                "--name",
                "CodeNight",
                "--mod",
                "coop-truck",
                "--raw",
            )
            self.assertEqual(r_code.returncode, 0, r_code.stderr)
            r_imp_code = self._run_cli(kit_dir, dst_data, "pack", "import", r_code.stdout.strip())
            self.assertEqual(r_imp_code.returncode, 0, r_imp_code.stderr)
            self.assertIn("CodeNight", core.load_profiles(dst_data))

    def test_import_command_auto_routes_pack_vs_single_mod_zip(self) -> None:
        with tempfile.TemporaryDirectory(prefix="dt-import-route-") as td:
            root = Path(td).resolve()
            kit_dir = _make_fake_kit(root / "kit")
            src_data = root / "src_data"
            dst_data = root / "dst_data"
            zips = self._populate_source_data(root, src_data)

            # 1. Single-mod ZIP uses import_mod_zip() identically and creates no profile.
            r_single = self._run_cli(kit_dir, dst_data, "import", str(zips["coop-truck"]))
            self.assertEqual(r_single.returncode, 0, r_single.stderr)
            self.assertIn("Imported Co-op Truck", r_single.stdout)
            self.assertIn("Co-op   :", r_single.stdout)
            self.assertEqual(core.load_profiles(dst_data), {})

            # 2. Pack ZIP auto-routes to inspect + apply_pack_import() with optional pack flags.
            pack_zip = root / "routed.dtpack.zip"
            self.assertEqual(
                self._run_cli(
                    kit_dir,
                    src_data,
                    "pack",
                    "export",
                    "--name",
                    "Routed Pack",
                    "--mod",
                    "coop-truck",
                    "--mod",
                    "client-hud",
                    "--mode",
                    "zip",
                    "--out",
                    str(pack_zip),
                ).returncode,
                0,
            )
            r_pack = self._run_cli(
                kit_dir,
                dst_data,
                "import",
                str(pack_zip),
                "--profile-name",
                "ViaImport",
                "--coop-only",
            )
            self.assertEqual(r_pack.returncode, 0, r_pack.stderr)
            self.assertIn("Routed Pack", r_pack.stdout)
            self.assertIn("ViaImport", r_pack.stdout)
            profs = core.load_profiles(dst_data)
            self.assertIn("ViaImport", profs)
            self.assertIn("coop-truck", profs["ViaImport"]["enabled_ids"])
            self.assertNotIn("client-hud", profs["ViaImport"]["enabled_ids"])

            # 3. Preset JSON also auto-routes through `import`.
            preset_path = root / "routed.dtpreset.json"
            self.assertEqual(
                self._run_cli(
                    kit_dir,
                    src_data,
                    "pack",
                    "export",
                    "--name",
                    "Routed Preset",
                    "--mod",
                    "coop-truck",
                    "--mode",
                    "preset",
                    "--out",
                    str(preset_path),
                ).returncode,
                0,
            )
            r_preset = self._run_cli(
                kit_dir,
                dst_data,
                "import",
                str(preset_path),
                "--profile-name",
                "ViaPreset",
            )
            self.assertEqual(r_preset.returncode, 0, r_preset.stderr)
            self.assertIn("ViaPreset", core.load_profiles(dst_data))


class TestMissingModsAndPendingShareResume(unittest.TestCase):
    def test_first_party_catalog_matches_repo_mods_and_source_resolution(self) -> None:
        import packs

        repo_mod_ids = {
            json.loads(p.read_text(encoding="utf-8"))["id"]
            for p in sorted((ROOT / "mods").glob("*/mod.json"))
        }
        self.assertEqual(len(repo_mod_ids), 20)
        self.assertEqual(packs.FIRST_PARTY_MOD_IDS, frozenset(repo_mod_ids))
        self.assertEqual(packs.FIRST_PARTY_MOD_IDS, core.KNOWN_MOD_MULTIPLAYER.keys() - {core.LEGACY_TOW_ID})
        self.assertEqual(
            packs.ALL_IN_ONE_BUNDLE_URL,
            "https://github.com/RaresKeY/dirt-town-mods/releases/latest",
        )
        self.assertEqual(
            packs.GITHUB_RELEASES_URL,
            "https://github.com/RaresKeY/dirt-town-mods/releases/latest",
        )

        # First-party mod resolves to canonical official links even if an untrusted hint is supplied.
        self.assertTrue(packs.is_first_party_mod("vehicle-framework"))
        self.assertTrue(packs.is_first_party_mod("  TX240-Trencher "))
        self.assertFalse(packs.is_first_party_mod("custom-third-party"))

        fp_src = packs.resolve_mod_download_source("vehicle-framework", "https://evil.invalid/phish")
        self.assertEqual(fp_src.label, packs.FIRST_PARTY_SOURCE_LABEL)
        self.assertEqual(fp_src.url, packs.ALL_IN_ONE_BUNDLE_URL)
        retired_src = packs.resolve_mod_download_source("Tow-Optimization", "https://evil.invalid/phish")
        self.assertFalse(packs.is_first_party_mod("tow-optimization"))
        self.assertIn("older GitHub releases", retired_src.label)
        self.assertEqual(retired_src.url, packs.GITHUB_RELEASES_URL.removesuffix("/latest"))

        # Third-party mod with safe HTTPS source hint extracts URL; unsafe schemes are stripped from URL.
        tp_https = packs.resolve_mod_download_source("custom-map", "Download at https://example.invalid/mods/map.")
        self.assertIn("https://example.invalid/mods/map", tp_https.label)
        self.assertEqual(tp_https.url, "https://example.invalid/mods/map")

        tp_unsafe = packs.resolve_mod_download_source("custom-map", "file:///etc/passwd")
        self.assertEqual(tp_unsafe.label, "file:///etc/passwd")
        self.assertEqual(tp_unsafe.url, "")

        tp_js = packs.resolve_mod_download_source("custom-map", "javascript:alert(1)")
        self.assertEqual(tp_js.url, "")

        tp_unknown = packs.resolve_mod_download_source("custom-map", "")
        self.assertEqual(tp_unknown.label, packs.UNKNOWN_SOURCE_LABEL)
        self.assertEqual(tp_unknown.url, "")

    def test_inspect_missing_metadata_coop_classification_and_partial_eligibility(self) -> None:
        import packs

        with tempfile.TemporaryDirectory(prefix="dt-share-missing-meta-") as td:
            root = Path(td).resolve()
            kit_dir = _make_fake_kit(root / "kit")
            host_data = root / "host_data"
            zips_dir = root / "zips"
            zips_dir.mkdir()

            z_vf = _write_plugin_zip(
                zips_dir / "vf.zip",
                "vehicle-framework",
                "Dirt Town Vehicle Framework",
                "vehicle_framework.dll",
                version="0.2.0",
                mp_scope="all_players",
            )
            z_outlines = _write_plugin_zip(
                zips_dir / "outlines.zip",
                "outlines",
                "Dirt Town Outline Toggle",
                "outlines.dll",
                version="0.5.0",
                mp_scope="client_only",
            )
            z_tp_coop = _write_plugin_zip(
                zips_dir / "custom-hauler.zip",
                "custom-hauler",
                "Custom Hauler",
                "custom_hauler.dll",
                version="1.3.0",
                mp_scope="all_players",
            )
            z_tp_client = _write_plugin_zip(
                zips_dir / "custom-ui.zip",
                "custom-ui",
                "Custom UI",
                "custom_ui.dll",
                version="0.9.1",
                mp_scope="client_only",
            )
            for zp in (z_vf, z_outlines, z_tp_coop, z_tp_client):
                core.import_mod_zip(zp, host_data)

            host_mods = core.discover_mods(kit_dir, host_data)
            code_res = packs.export_share_code(
                "Friday Haul",
                host_mods,
                ["vehicle-framework", "outlines", "custom-hauler", "custom-ui"],
                source_hints={"custom-hauler": "https://example.invalid/custom-hauler"},
            )
            share_code = code_res.share_code

            # Clean receiver (nonexistent data_dir): inspect_pack stays read-only and can_import_partial=False.
            clean_data = root / "clean_nonexistent"
            insp_clean = packs.inspect_pack(share_code, kit_dir, clean_data)
            self.assertFalse(clean_data.exists())
            self.assertEqual(insp_clean.share_code, share_code)
            self.assertFalse(insp_clean.can_import_partial)
            self.assertTrue(insp_clean.requires_partial_confirmation)
            self.assertEqual(
                {mi.entry.id for mi in insp_clean.missing_mods},
                {"vehicle-framework", "outlines", "custom-hauler", "custom-ui"},
            )
            self.assertEqual(
                {mi.entry.id for mi in insp_clean.missing_first_party_mods},
                {"vehicle-framework", "outlines"},
            )
            self.assertEqual(
                {mi.entry.id for mi in insp_clean.missing_coop_required_mods},
                {"vehicle-framework", "custom-hauler"},
            )
            by_id = {mi.entry.id: mi for mi in insp_clean.mods}
            self.assertTrue(by_id["vehicle-framework"].is_first_party)
            self.assertTrue(by_id["vehicle-framework"].required_for_coop)
            self.assertEqual(by_id["vehicle-framework"].source_url, packs.ALL_IN_ONE_BUNDLE_URL)
            self.assertFalse(by_id["custom-hauler"].is_first_party)
            self.assertTrue(by_id["custom-hauler"].required_for_coop)
            self.assertEqual(by_id["custom-hauler"].source_url, "https://example.invalid/custom-hauler")
            self.assertEqual(by_id["custom-ui"].source_label, packs.UNKNOWN_SOURCE_LABEL)
            self.assertEqual(by_id["custom-ui"].source_url, "")
            self.assertFalse(by_id["custom-ui"].required_for_coop)
            self.assertTrue(any(packs.ALL_IN_ONE_BUNDLE_URL in w for w in insp_clean.warnings))
            self.assertTrue(any("required for co-op" in w.lower() for w in insp_clean.warnings))

            # Receiver with only optional client-only mods missing: can_import_partial=True, no co-op gate!
            coop_ready_data = root / "coop_ready"
            core.import_mod_zip(z_vf, coop_ready_data)
            core.import_mod_zip(z_tp_coop, coop_ready_data)
            insp_opt = packs.inspect_pack(share_code, kit_dir, coop_ready_data)
            self.assertTrue(insp_opt.can_import_partial)
            self.assertFalse(insp_opt.requires_partial_confirmation)
            self.assertEqual(insp_opt.missing_coop_required_mods, ())
            self.assertEqual({mi.entry.id for mi in insp_opt.missing_mods}, {"outlines", "custom-ui"})
            self.assertEqual({mi.entry.id for mi in insp_opt.missing_first_party_mods}, {"outlines"})

    def test_partial_import_gating_and_pending_share_resume_lifecycle(self) -> None:
        import packs

        with tempfile.TemporaryDirectory(prefix="dt-share-resume-") as td:
            root = Path(td).resolve()
            kit_dir = _make_fake_kit(root / "kit")
            host_data = root / "host_data"
            recv_data = root / "recv_data"
            zips_dir = root / "zips"
            zips_dir.mkdir()

            z_vf = _write_plugin_zip(
                zips_dir / "vf.zip",
                "vehicle-framework",
                "Dirt Town Vehicle Framework",
                "vehicle_framework.dll",
                version="0.2.0",
                mp_scope="all_players",
            )
            z_outlines = _write_plugin_zip(
                zips_dir / "outlines.zip",
                "outlines",
                "Dirt Town Outline Toggle",
                "outlines.dll",
                version="0.5.0",
                mp_scope="client_only",
            )
            z_tp = _write_plugin_zip(
                zips_dir / "custom-hauler.zip",
                "custom-hauler",
                "Custom Hauler",
                "custom_hauler.dll",
                version="1.3.0",
                mp_scope="all_players",
            )
            for zp in (z_vf, z_outlines, z_tp):
                core.import_mod_zip(zp, host_data)
            # Receiver starts with outlines only
            core.import_mod_zip(z_outlines, recv_data)

            host_mods = core.discover_mods(kit_dir, host_data)
            share_code = packs.export_share_code(
                "Convoy Night",
                host_mods,
                ["vehicle-framework", "outlines", "custom-hauler"],
            ).share_code

            # 1. allow_partial=False rejects cleanly before touching profiles or pending state.
            with self.assertRaisesRegex(ValueError, r"allow_partial=False.*vehicle-framework"):
                packs.apply_pack_import(
                    share_code, kit_dir, recv_data, profile_name="Convoy Night", allow_partial=False,
                )
            self.assertEqual(core.load_profiles(recv_data), {})
            self.assertEqual(packs.load_pending_share_imports(recv_data), {})

            # 2. Partial import saves profile AND persists pending-share-imports.json automatically.
            partial_res = packs.apply_pack_import(
                share_code, kit_dir, recv_data, profile_name="Convoy Night", allow_partial=True,
            )
            self.assertTrue(partial_res.partial_import)
            self.assertTrue(partial_res.pending_resume_saved)
            self.assertEqual(partial_res.enabled_ids, ("outlines",))
            self.assertEqual(set(partial_res.missing_ids), {"vehicle-framework", "custom-hauler"})

            pending_file = recv_data / packs.PENDING_SHARE_IMPORTS_FILENAME
            self.assertTrue(pending_file.is_file())
            loaded = packs.load_pending_share_imports(recv_data)
            self.assertIn("Convoy Night", loaded)
            self.assertEqual(set(loaded["Convoy Night"]["missing_ids"]), {"vehicle-framework", "custom-hauler"})
            self.assertEqual(set(loaded["Convoy Night"]["missing_coop_ids"]), {"vehicle-framework", "custom-hauler"})
            self.assertEqual(loaded["Convoy Night"]["missing_first_party_ids"], ["vehicle-framework"])
            self.assertTrue(loaded["Convoy Night"]["created_at"])

            # 3. check_pending_share_resumes detects progress step-by-step as missing mods are added.
            resumes0 = packs.check_pending_share_resumes(recv_data, core.discover_mods(kit_dir, recv_data))
            self.assertEqual(len(resumes0), 1)
            self.assertFalse(resumes0[0].has_progress)
            self.assertFalse(resumes0[0].ready_to_complete)

            core.import_mod_zip(z_vf, recv_data)
            resumes1 = packs.check_pending_share_resumes(recv_data, core.discover_mods(kit_dir, recv_data))
            self.assertTrue(resumes1[0].has_progress)
            self.assertFalse(resumes1[0].ready_to_complete)
            self.assertEqual(resumes1[0].newly_installed_ids, ("vehicle-framework",))
            self.assertEqual(resumes1[0].still_missing_ids, ("custom-hauler",))

            core.import_mod_zip(z_tp, recv_data)
            resumes2 = packs.check_pending_share_resumes(recv_data, core.discover_mods(kit_dir, recv_data))
            self.assertTrue(resumes2[0].has_progress)
            self.assertTrue(resumes2[0].ready_to_complete)
            self.assertEqual(set(resumes2[0].newly_installed_ids), {"vehicle-framework", "custom-hauler"})
            self.assertEqual(resumes2[0].still_missing_ids, ())

            # 4. Resuming updates the profile in-place with all 3 mods and clears pending-share-imports.json!
            done_res = packs.resume_pending_share_import(recv_data, kit_dir, "Convoy Night", allow_partial=False)
            self.assertFalse(done_res.partial_import)
            self.assertFalse(done_res.pending_resume_saved)
            self.assertEqual(done_res.missing_ids, ())
            self.assertEqual(set(done_res.enabled_ids), {"vehicle-framework", "outlines", "custom-hauler"})
            self.assertEqual(packs.load_pending_share_imports(recv_data), {})
            self.assertEqual(
                set(core.load_profiles(recv_data)["Convoy Night"]["enabled_ids"]),
                {"vehicle-framework", "outlines", "custom-hauler"},
            )

            # 5. GUI-style partial import (selected_mod_ids omits missing rows) still records pending resume.
            gui_data = root / "gui_data"
            core.import_mod_zip(z_outlines, gui_data)
            gui_res = packs.apply_pack_import(
                share_code,
                kit_dir,
                gui_data,
                profile_name="GuiPartial",
                selected_mod_ids=["outlines"],
            )
            self.assertTrue(gui_res.partial_import)
            self.assertTrue(gui_res.pending_resume_saved)
            self.assertIn("GuiPartial", packs.load_pending_share_imports(gui_data))
            self.assertTrue(packs.clear_pending_share_import(gui_data, "GuiPartial"))
            self.assertFalse(packs.clear_pending_share_import(gui_data, "GuiPartial"))

            # 6. Manual postpone via save_pending_share_import + clear_pending_share_import.
            saved = packs.save_pending_share_import(
                gui_data, "Postponed", share_code, ["vehicle-framework"], pack_name="Convoy Night",
            )
            self.assertEqual(saved["missing_first_party_ids"], ["vehicle-framework"])
            self.assertIn("Postponed", packs.load_pending_share_imports(gui_data))
            self.assertTrue(packs.clear_pending_share_import(gui_data, "Postponed"))
            self.assertEqual(packs.load_pending_share_imports(gui_data), {})


if __name__ == "__main__":
    unittest.main(verbosity=2)
