"""Unit tests for offline shareable modlist presets, share codes, and modpack ZIPs."""

from __future__ import annotations

import base64
import json
import os
from pathlib import Path, PurePosixPath
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
LOADER_DIR = ROOT / "loader"
if str(LOADER_DIR) not in sys.path:
    sys.path.insert(0, str(LOADER_DIR))

import core  # noqa: E402
import dxilpatch  # noqa: E402
import packs  # noqa: E402
from verify import sha256_bytes  # noqa: E402


_PNG_1X1 = (
    b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR\x00\x00\x00\x01\x00\x00\x00\x01"
    b"\x08\x02\x00\x00\x00\x90wS\xde\x00\x00\x00\x0cIDATx\x9cc\xf8\xcf\xc0"
    b"\x00\x00\x03\x01\x01\x00\x18\xdd\x8d\xb0\x00\x00\x00\x00IEND\xaeB`\x82"
)


def _make_win64_dll(tag: bytes) -> bytes:
    buf = bytearray(0x200)
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off : pe_off + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)
    end = min(len(buf), 0x180 + len(tag))
    buf[0x180:end] = tag[: end - 0x180]
    return bytes(buf)


def _make_dtmat(version: int = 2) -> bytes:
    w = 16
    layers = 16
    mips = 5
    arrays = 2
    per_layer = 0
    for m in range(mips):
        mw = max(1, w >> m)
        per_layer += (((mw + 3) // 4) ** 2 * 16) if version == 2 else (mw * mw * 4)
    data_bytes = per_layer * layers * arrays
    hdr = struct.pack("<4s7I", b"DTMT", version, w, w, layers, mips, arrays, data_bytes)
    return hdr + (b"\x00" * data_bytes)


def _create_native_plugin_dir(
    mods_root: Path,
    mod_id: str,
    *,
    name: str | None = None,
    version: str = "1.0.0",
    dll_name: str | None = None,
    dll_tag: bytes | None = None,
    multiplayer: str | dict | None = "all_players",
    requires: list[str] | None = None,
    conflicts: list[str] | None = None,
    needs_provider: bool = False,
    with_media: bool = False,
    priority: int = 50,
) -> Path:
    mod_dir = mods_root / mod_id
    mod_dir.mkdir(parents=True, exist_ok=True)
    dll_file = dll_name or f"{mod_id.replace('-', '_')}.dll"
    dll_bytes = _make_win64_dll(dll_tag or f"{mod_id}:{version}".encode("ascii"))
    (mod_dir / dll_file).write_bytes(dll_bytes)

    manifest: dict = {
        "schema": 2,
        "id": mod_id,
        "name": name or mod_id.replace("-", " ").title(),
        "version": version,
        "summary": f"Synthetic plugin {mod_id}",
        "steam_app_id": "5275590",
        "steam_build_id": core.BUILD_ID,
        "stock_exe_sha256": core.STOCK_EXE_SHA256,
        "plugin": {"dll": dll_file, "abi_version": 1, "priority": priority},
        "requires": requires or [],
        "conflicts": conflicts or [],
        "providers": [],
    }
    if multiplayer is not None:
        manifest["multiplayer"] = multiplayer
    if needs_provider:
        manifest["providers"] = [{
            "id": "ngx",
            "filename": "nvngx_dlss.dll",
            "label": "NVIDIA DLSS",
            "sha256": "a" * 64,
            "required": True,
            "source_url": "https://example.invalid/dlss",
        }]
    if with_media:
        (mod_dir / "media").mkdir(exist_ok=True)
        (mod_dir / "media" / "banner.png").write_bytes(_PNG_1X1)
        manifest["media"] = {"banner": "media/banner.png"}

    m_bytes = (json.dumps(manifest, indent=2) + "\n").encode("utf-8")
    (mod_dir / "mod.json").write_bytes(m_bytes)
    files_for_sum = {
        "mod.json": sha256_bytes(m_bytes),
        dll_file: sha256_bytes(dll_bytes),
    }
    if with_media:
        files_for_sum["media/banner.png"] = sha256_bytes(_PNG_1X1)
    sums = "".join(f"{h}  {k}\n" for k, h in sorted(files_for_sum.items()))
    (mod_dir / "SHA256SUMS").write_text(sums, encoding="utf-8")
    return mod_dir


def _create_shader_pack_dir(mods_root: Path, mod_id: str = "cool-shaders", version: str = "1.0.0") -> Path:
    mod_dir = mods_root / mod_id
    (mod_dir / "patches").mkdir(parents=True, exist_ok=True)
    patch_bytes = dxilpatch.build_dxil_patch(b"STOCK_DXIL_PAYLOAD_0123456789", b"TARGET_DXIL_PAYLOAD_0123456789")
    (mod_dir / "patches" / "terrain.dxilpatch").write_bytes(patch_bytes)
    (mod_dir / "mod.toml").write_text('name = "Cool Shaders"\n', encoding="utf-8")
    (mod_dir / "materials.dtmat").write_bytes(_make_dtmat())
    manifest = {
        "schema": 2,
        "id": mod_id,
        "name": "Cool Shaders",
        "version": version,
        "summary": "Synthetic shader pack",
        "steam_app_id": "5275590",
        "steam_build_id": core.BUILD_ID,
        "stock_exe_sha256": core.STOCK_EXE_SHA256,
        "shader_pack": {
            "patches_dir": "patches",
            "mod_toml": "mod.toml",
            "atlas": "materials.dtmat",
            "priority": 40,
        },
        "multiplayer": {"scope": "client_only", "note": "Local shaders only"},
    }
    (mod_dir / "mod.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return mod_dir


def _import_synthetic_zip(root: Path, data_dir: Path, zip_name: str, files: dict[str, bytes]) -> core.ModPackage:
    zp = root / zip_name
    with zipfile.ZipFile(zp, "w") as zf:
        for rel, data in files.items():
            zf.writestr(rel, data)
    return core.import_mod_zip(zp, data_dir)


class TestPackConstantsAndFingerprinting(unittest.TestCase):
    def test_constants_and_canonical_mp_scope(self):
        self.assertEqual(packs.PACK_FORMAT, "dirt-town-modpack")
        self.assertEqual(packs.PACK_SCHEMA_VERSION, 1)
        self.assertEqual(packs.PACK_MANIFEST_FILENAME, "dt-pack.json")
        self.assertEqual(packs.PRESET_FILE_SUFFIX, ".dtpreset.json")
        self.assertEqual(packs.PACK_ZIP_SUFFIX, ".dtpack.zip")
        self.assertEqual(packs.SHARE_CODE_PREFIX, "DTPACK1:")
        self.assertEqual(packs.MAX_PACK_IMPORT_BYTES, 2 << 30)
        self.assertEqual(packs.MAX_PACK_IMPORT_FILES, 16384)
        self.assertEqual(packs.MAX_PACK_MODS, 128)
        self.assertEqual(packs.MAX_PRESET_JSON_BYTES, 512 * 1024)
        self.assertEqual(packs.MAX_SHARE_CODE_CHARS, 65536)
        self.assertEqual(packs.MAX_CONFIG_FILE_BYTES, 64 * 1024)
        self.assertEqual(packs.MAX_TOTAL_INLINE_CONFIG_BYTES, 256 * 1024)
        for req_forbidden in (
            "dirttown.exe", "data.pack", "nvngx_dlss.dll", "_nvngx.dll", "nvngx.dll",
            "amd_fidelityfx_upscaler_dx12.dll", "amd_fidelityfx_dx12.dll",
            ".dt-mod-state.json", "dt_mods.log", "dt_dlss.log", "dt_materials.log",
            "steam_api64.dll", "sdl3.dll",
        ):
            self.assertIn(req_forbidden, packs.FORBIDDEN_PACK_BASENAMES)

        self.assertEqual(packs.canonical_mp_scope("client_only"), "client_only")
        self.assertEqual(packs.canonical_mp_scope("CLIENT_ONLY"), "client_only")
        self.assertEqual(packs.canonical_mp_scope("solo_only"), "solo_only")
        self.assertEqual(packs.canonical_mp_scope("unsynced"), "solo_only")
        for sc in ("all_players", "host_only", "host_or_all", "may_desync", "depends", "unknown", "", "custom"):
            self.assertEqual(packs.canonical_mp_scope(sc), "all_players")

    def test_content_sha256_deterministic_and_ignores_media_and_rejects_symlinks(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            mod_a = root / "mod-a"
            mod_b = root / "mod-b"
            for d in (mod_a, mod_b):
                (d / "sub").mkdir(parents=True)
                (d / "mod.json").write_text('{"id":"demo"}\n', encoding="utf-8")
                (d / "sub" / "data.toml").write_text("x = 1\n", encoding="utf-8")

            # Add ignored directories/files only to mod_a
            (mod_a / "media").mkdir()
            (mod_a / "media" / "banner.png").write_bytes(_PNG_1X1)
            (mod_a / "__pycache__").mkdir()
            (mod_a / "__pycache__" / "junk.pyc").write_bytes(b"\x00\x01")
            (mod_a / ".dt-pkg.json").write_text('{"schema":1}\n', encoding="utf-8")
            (mod_a / "SHA256SUMS").write_text("0" * 64 + "  mod.json\n", encoding="utf-8")

            h_a = packs.compute_mod_content_sha256(mod_a)
            h_b = packs.compute_mod_content_sha256(mod_b)
            self.assertEqual(len(h_a), 64)
            self.assertEqual(h_a, h_b)

            # Mutating a runtime file changes the hash
            (mod_b / "sub" / "data.toml").write_text("x = 2\n", encoding="utf-8")
            self.assertNotEqual(h_a, packs.compute_mod_content_sha256(mod_b))

            # Symlinks inside mod_root must raise ValueError
            sym_file = mod_b / "escape.txt"
            sym_file.symlink_to(mod_a / "mod.json")
            with self.assertRaisesRegex(ValueError, "Symlink"):
                packs.compute_mod_content_sha256(mod_b)
            sym_file.unlink()

            sym_dir = mod_b / "linked_dir"
            sym_dir.symlink_to(mod_a)
            with self.assertRaisesRegex(ValueError, "Symlink"):
                packs.compute_mod_content_sha256(mod_b)

    def test_detection_filenames_and_share_code_security(self):
        self.assertEqual(packs.default_pack_filename("Friday Co-op Pack!", bundled=True), "friday-co-op-pack.dtpack.zip")
        self.assertEqual(packs.default_pack_filename("Friday Co-op Pack!", bundled=False), "friday-co-op-pack.dtpreset.json")
        self.assertEqual(packs.default_pack_filename("!!!", bundled=True), "dirt-town-pack.dtpack.zip")

        self.assertTrue(packs.is_share_code("  DTPACK1:abc123 \n"))
        self.assertFalse(packs.is_share_code("DTPACK1:"))
        self.assertFalse(packs.is_share_code("not-a-code"))
        self.assertFalse(packs.is_share_code(123))  # type: ignore[arg-type]

        valid_manifest = {
            "format": packs.PACK_FORMAT,
            "schema": 1,
            "mode": "preset",
            "name": "Quick Preset",
            "mods": [],
            "configs": [],
        }
        code = packs.encode_share_code(valid_manifest)
        self.assertTrue(packs.is_share_code(code))
        # Decode tolerates surrounding and internal line-wrap whitespace
        wrapped = "  " + code[:16] + "\n  " + code[16:] + "  "
        decoded = packs.decode_share_code(wrapped)
        self.assertEqual(decoded["name"], "Quick Preset")
        self.assertEqual(decoded["mode"], "preset")

        # Bundled manifest cannot be encoded as share code
        bundled_manifest = dict(valid_manifest, mode="bundled")
        with self.assertRaisesRegex(ValueError, "preset"):
            packs.encode_share_code(bundled_manifest)

        # Reject oversized share code string
        with self.assertRaisesRegex(ValueError, "limit"):
            packs.decode_share_code(packs.SHARE_CODE_PREFIX + ("A" * (packs.MAX_SHARE_CODE_CHARS + 10)))

        # Defeat zlib decompression bomb (compresses huge zero payload to tiny base64!)
        bomb_raw = b" " * (packs.MAX_PRESET_JSON_BYTES + 65536)
        bomb_comp = zlib.compress(bomb_raw, level=9)
        bomb_code = packs.SHARE_CODE_PREFIX + base64.urlsafe_b64encode(bomb_comp).decode("ascii").rstrip("=")
        self.assertLess(len(bomb_code), packs.MAX_SHARE_CODE_CHARS)
        with self.assertRaisesRegex(ValueError, "exceeds"):
            packs.decode_share_code(bomb_code)

        # is_pack_file checks across all file kinds (and never raises)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            self.assertFalse(packs.is_pack_file(root / "missing.dtpack.zip"))
            self.assertFalse(packs.is_pack_file(root))

            p_preset = root / "test.dtpreset.json"
            p_preset.write_text("{}\n", encoding="utf-8")
            self.assertTrue(packs.is_pack_file(p_preset))

            p_pack_json = root / "test.dtpack.json"
            p_pack_json.write_text("{}\n", encoding="utf-8")
            self.assertTrue(packs.is_pack_file(p_pack_json))

            p_generic_good = root / "shared.json"
            p_generic_good.write_text(json.dumps(valid_manifest), encoding="utf-8")
            self.assertTrue(packs.is_pack_file(p_generic_good))

            p_generic_other = root / "mod.json"
            p_generic_other.write_text('{"schema":2,"id":"dlss"}\n', encoding="utf-8")
            self.assertFalse(packs.is_pack_file(p_generic_other))

            p_mod_zip = root / "single_mod.zip"
            with zipfile.ZipFile(p_mod_zip, "w") as zf:
                zf.writestr("mod.json", '{"schema":2}')
            self.assertFalse(packs.is_pack_file(p_mod_zip))

            p_root_pack = root / "root_pack.zip"
            with zipfile.ZipFile(p_root_pack, "w") as zf:
                zf.writestr("dt-pack.json", json.dumps(valid_manifest))
            self.assertTrue(packs.is_pack_file(p_root_pack))

            p_wrapped_pack = root / "wrapped_pack.zip"
            with zipfile.ZipFile(p_wrapped_pack, "w") as zf:
                zf.writestr("my-pack/dt-pack.json", json.dumps(valid_manifest))
                zf.writestr("my-pack/SHA256SUMS", "")
            self.assertTrue(packs.is_pack_file(p_wrapped_pack))

            p_two_dirs = root / "two_dirs.zip"
            with zipfile.ZipFile(p_two_dirs, "w") as zf:
                zf.writestr("dir-a/dt-pack.json", json.dumps(valid_manifest))
                zf.writestr("dir-b/extra.txt", "nope")
            self.assertFalse(packs.is_pack_file(p_two_dirs))

            p_corrupt = root / "corrupt.zip"
            p_corrupt.write_bytes(b"not a zip at all")
            self.assertFalse(packs.is_pack_file(p_corrupt))

            p_sym = root / "link.dtpreset.json"
            p_sym.symlink_to(p_preset)
            self.assertFalse(packs.is_pack_file(p_sym))


class TestPackExportInspectImport(unittest.TestCase):
    def test_standalone_chainload_dll_round_trips_in_a_bundled_pack(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            archive = root / "Custom HUD.zip"
            dll_bytes = _make_win64_dll(b"CUSTOM_HUD")
            with zipfile.ZipFile(archive, "w") as zf:
                zf.writestr("CustomHud.dll", dll_bytes)
            mod = core.import_mod_zip(archive, root / "sender", confirm_dlls=lambda entries, override: override)
            pack = root / "custom-hud.dtpack.zip"
            packs.export_pack_zip(pack, "Custom HUD", [mod], [mod.id])

            kit, receiver = root / "kit", root / "receiver"
            inspection = packs.inspect_pack(pack, kit, receiver)
            self.assertEqual(inspection.dll_mod_ids, (mod.id,))
            result = packs.apply_pack_import(pack, kit, receiver)
            (received,) = result.imported_mods
            self.assertEqual(received.id, mod.id)
            self.assertEqual(received.source_format, mod.source_format)
            self.assertEqual((received.root_dir / "CustomHud.dll").read_bytes(), dll_bytes)

    def test_authored_chainload_companions_round_trip_with_byte_based_trust(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            primary = _make_win64_dll(b"ModLoaderApi")
            companion = _make_win64_dll(b"AUTHORED_COMPANION")
            names = {
                "payload/library.dll": "helpers/adapter.dll",
                "payload/settings.ini": "mod_configs/adapter.ini",
                "payload/ráster.png": "mods/my-adapter/ráster.png",
            }
            expected = {PurePosixPath(src): PurePosixPath(dst) for src, dst in names.items()}
            declaration = json.dumps({"schema": 1, "id": "my-adapter", "companions": names}).encode()
            contents = {
                "Version.DLL": primary,
                "dt-chainload.json": declaration,
                "payload/library.dll": companion,
                "payload/settings.ini": b"[preferences]\nfps = 60\n",
                "payload/ráster.png": _PNG_1X1,
                ".dt-pkg.json": b'{"id": "spoofed"}',
            }
            archive = root / "Renamed release.zip"
            with zipfile.ZipFile(archive, "w") as out:
                for name, data in contents.items():
                    out.writestr(f"archive wrapper/{name}", data)
            seen = []

            def confirm(entries, override):
                self.assertFalse(override)
                seen.extend(entries)
                return True

            mod = core.import_mod_zip(archive, root / "sender", confirm_dlls=confirm)
            self.assertEqual((mod.id, mod.kind, mod.source_format),
                             ("my-adapter", "proxy_version", "chainload_adapter_v1"))
            self.assertEqual(mod.deploy_meta["dll_rel"], "Version.DLL")
            self.assertEqual(core.read_chainload_companions(mod.root_dir), ("my-adapter", expected))
            self.assertEqual({entry.sha256 for entry in seen}, {sha256_bytes(primary), sha256_bytes(companion)})
            self.assertTrue(all(entry.source == archive.name for entry in seen))

            pack = root / "adapter.dtpack.zip"
            packs.export_pack_zip(pack, "Adapter", [mod], [mod.id])
            received, = packs.apply_pack_import(pack, root / "kit", root / "receiver").imported_mods
            self.assertEqual((received.id, received.kind, received.source_format),
                             (mod.id, mod.kind, mod.source_format))
            self.assertEqual((received.root_dir / "dt-chainload.json").read_bytes(), declaration)
            self.assertEqual(core.read_chainload_companions(received.root_dir), (received.id, expected))
            self.assertEqual(packs.compute_mod_content_sha256(received.root_dir),
                             packs.compute_mod_content_sha256(mod.root_dir))
            changed = _make_win64_dll(b"CHANGED_COMPANION")
            (received.root_dir / "payload/library.dll").write_bytes(changed)
            with patch.object(core, "is_first_party_dll_digest", side_effect=lambda digest: digest == sha256_bytes(primary)):
                entry, = core.collect_untrusted_dll_entries(enabled_mods=[received])
            self.assertEqual((entry.filename, entry.classification, entry.sha256),
                             ("helpers/adapter.dll", "Chainload DLL companion", sha256_bytes(changed)))

    def test_authored_chainload_companion_manifests_reject_unsafe_paths_and_roles(self):
        primary = _make_win64_dll(b"PRIMARY")
        companion = _make_win64_dll(b"COMPANION")
        default = {
            "version.dll": primary,
            "program.dll": companion,
            "settings.ini": b"pens = 2",
        }
        cases = [
            ("Noncanonical path", {"./program.dll": "lib.dll"}, {}),
            ("Unsafe relative path", {"program.dll": "../lib.dll"}, {}),
            ("Reserved chainload companion source", {".dt-pkg.json": "new.json"}, {}),
            ("Protected chainload companion destination", {"program.dll": "dt_chainload_other.dll"}, {}),
            ("Protected chainload companion destination", {"settings.ini": "dt_mods.toml.tmp"}, {}),
            ("Protected chainload companion destination", {"settings.ini": "dt_mods/sample/settings.ini"}, {}),
            ("must both be DLLs", {"settings.ini": "helper.dll"}, {}),
            ("Unsupported chainload companion file type", {"tool.py": "tool.py"}, {"tool.py": b"pass"}),
            ("Conflicting path", {"program.dll": "HELPERS/lib.dll", "settings.ini": "helpers/local.ini"}, {}),
            ("Missing or unreadable chainload companion", {"missing.dll": "lib.dll"}, {}),
            ("requires one root version.dll", {}, {"nested/Version.DLL": primary}),
            ("requires one root version.dll", {}, {"winmm.dll": primary}),
            ("cannot accompany mod.json", {}, {"mod.json": b"{}"}),
            ("Not a valid PE binary", {"settings.dll": "load.dll"}, {"settings.dll": b"not a DLL"}),
            ("cannot be the loader's own runtime host", {"extra.dll": "extra.dll"}, {
                "extra.dll": _make_win64_dll(core.OWN_HOST_SIGNATURE)
            }),
        ]
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            data = root / "data"
            for message, companions, extra in cases:
                with self.subTest(message=message, companions=companions):
                    files = {**default, **extra, "dt-chainload.json": json.dumps({
                        "schema": 1, "id": "my-adapter", "companions": companions
                    }).encode()}
                    with self.assertRaisesRegex(ValueError, message):
                        _import_synthetic_zip(root, data, "invalid.zip", files)
            with self.assertRaisesRegex(ValueError, "Duplicate fields"):
                _import_synthetic_zip(root, data, "duplicate.zip", {
                    **default,
                    "dt-chainload.json": b'{"schema":1,"id":"my-adapter","companions":{"program.dll":"a.dll","program.dll":"b.dll"}}',
                })
            with self.assertRaisesRegex(ValueError, "small regular"):
                _import_synthetic_zip(root, data, "oversized.zip", {
                    **default, "dt-chainload.json": b" " * (core.MAX_CONFIG_BYTES + 1),
                })
            self.assertFalse((data / "mods" / "my-adapter").exists())

    def test_authored_chainload_metadata_rejects_linked_companion_ancestry(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            mod = _import_synthetic_zip(root, root / "data", "adapter.zip", {
                "version.dll": _make_win64_dll(b"PRIMARY"),
                "payload/library.dll": _make_win64_dll(b"COMPANION"),
                "dt-chainload.json": json.dumps({
                    "schema": 1, "id": "my-adapter", "companions": {"payload/library.dll": "library.dll"}
                }).encode(),
            })
            original = mod.root_dir / "payload"
            moved = mod.root_dir / "actual_payload"
            original.rename(moved)
            try:
                original.symlink_to(moved, target_is_directory=True)
            except OSError as error:
                self.skipTest(f"Cannot create directory link: {error}")
            with self.assertRaisesRegex(ValueError, "Links and junctions"):
                core.load_pkg_metadata(mod.root_dir)

    def test_coop_only_export_and_preset_share_code_roundtrip(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir = root / "kit"
            data_dir = root / "data"
            mods_root = data_dir / "mods"

            # Create mixed MP scopes including a client_only base required by an all_players mod
            _create_native_plugin_dir(mods_root, "asset-overlay", multiplayer="client_only", priority=80)
            _create_native_plugin_dir(mods_root, "vehicle-framework", multiplayer="all_players", priority=70)
            _create_native_plugin_dir(
                mods_root, "baja-buggy", multiplayer="all_players", requires=["vehicle-framework"], priority=60
            )
            _create_native_plugin_dir(mods_root, "dlss", multiplayer="client_only", needs_provider=True, priority=55)
            _create_native_plugin_dir(mods_root, "ridge10-glider", multiplayer="unsynced", priority=50)
            # An overlay requiring asset-overlay with [[site_edit]] -> inferred all_players
            _import_synthetic_zip(
                root,
                data_dir,
                "coop-site.zip",
                {
                    "mod.toml": 'id = "coop-site"\nname = "Co-op Site"\n[[site_edit]]\nfile = "sites/main.toml"\nappend = "a = 1"\n'.encode("utf-8"),
                    "override/machines/truck.toml": b"[truck]\nspeed = 12\n",
                },
            )

            mods = core.discover_mods(kit_dir, data_dir)
            all_ids = [m.id for m in mods]

            # coop_only=True should include all_players + transitive requires (asset-overlay), exclude dlss & ridge10-glider
            coop_res = packs.export_share_code(
                "Co-op Night",
                mods,
                all_ids,
                overlay_order=["coop-site"],
                chainload_dlls=["dt_chainload_extra.dll"],
                coop_only=True,
                game_build="27184849",
                steam_branch="public",
                description="Synced co-op pack",
                author="Tester",
                source_hints={"baja-buggy": "https://example.invalid/baja"},
            )
            self.assertEqual(coop_res.mode, "preset")
            self.assertIsNone(coop_res.out_path)
            self.assertTrue(packs.is_share_code(coop_res.share_code))
            exported_ids = {m["id"] for m in coop_res.manifest["mods"]}
            self.assertEqual(exported_ids, {"vehicle-framework", "baja-buggy", "coop-site", "asset-overlay"})
            self.assertEqual(set(coop_res.excluded_mod_ids), {"dlss", "ridge10-glider"})
            self.assertTrue(any("solo-only" in w.lower() for w in coop_res.warnings))

            # Inspect on receiver with NO data_dir created yet -> read-only guarantee!
            recv_data = root / "recv-data-nonexistent"
            insp = packs.inspect_pack(coop_res.share_code, root / "recv-kit", recv_data, current_game_build="27140130")
            self.assertFalse(recv_data.exists(), "inspect_pack must never mutate or create data_dir")
            self.assertEqual(insp.source_kind, "share_code")
            self.assertEqual(insp.scope_filter, "coop_only")
            self.assertEqual(insp.overlay_order, ("coop-site",))
            self.assertEqual(insp.chainload_dlls, ("dt_chainload_extra.dll",))
            self.assertTrue(all(mi.status == "missing" for mi in insp.mods))
            self.assertTrue(any("27184849" in w and "27140130" in w for w in insp.warnings))

            # Full export (coop_only=False) includes solo_only and provider warnings
            preset_path = root / "full.dtpreset.json"
            full_res = packs.export_preset_json(preset_path, "Full Set", mods, all_ids, coop_only=False)
            self.assertTrue(preset_path.is_file())
            self.assertEqual(full_res.mod_count, 6)
            self.assertEqual(full_res.excluded_mod_ids, ())
            self.assertTrue(any("solo-only" in w.lower() for w in full_res.warnings))
            self.assertTrue(any("vendor" in w.lower() for w in full_res.warnings))

            # Inspect full preset against sender's own dirs -> all exact_match!
            insp_self = packs.inspect_pack(preset_path, kit_dir, data_dir)
            self.assertEqual(insp_self.source_kind, "preset_json")
            self.assertEqual(insp_self.solo_only_ids, ("ridge10-glider",))
            self.assertEqual(insp_self.provider_mod_ids, ("dlss",))
            self.assertTrue(all(mi.status == "exact_match" and mi.overwrite_risk == "none" for mi in insp_self.mods))

    def test_bundled_pack_zip_all_eight_mod_kinds_roundtrip_and_wrapper(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            sender_kit = root / "sender-kit"
            sender_data = root / "sender-data"
            s_mods = sender_data / "mods"

            # 1. plugin (with media/ + per-mod SHA256SUMS referencing media/)
            _create_native_plugin_dir(s_mods, "asset-overlay", version="1.2.0", multiplayer="depends", with_media=True)
            # 2. shader_pack
            _create_shader_pack_dir(s_mods, "cool-shaders", version="1.1.0")
            # 3. proxy_version (foreign version.dll, NOT OWN_HOST_SIGNATURE)
            _import_synthetic_zip(
                root, sender_data, "comm-proxy.zip",
                {"comm-proxy/version.dll": _make_win64_dll(b"ModLoaderApi foreign")},
            )
            # 4. proxy_winmm
            _import_synthetic_zip(
                root, sender_data, "tools-winmm.zip",
                {
                    "tools-winmm/winmm.dll": _make_win64_dll(b"WINMM_PROXY"),
                    "tools-winmm/mod_tools/settings.toml": b"[tools]\nenabled = true\n",
                },
            )
            # 5. official 0.2.0
            _import_synthetic_zip(
                root, sender_data, "off-pack.zip",
                {
                    "mod.toml": b'format = 1\nid = "off-pack"\nname = "Official Pack"\nversion = "0.2.0"\n',
                    "assets/item.toml": b"[item]\nweight = 5\n",
                },
            )
            # 6. map
            _import_synthetic_zip(
                root, sender_data, "quarry-map.zip",
                {
                    "sites/quarry/quarry.toml": b'[site]\nname = "Quarry"\n',
                    "sites/quarry/terrain.bin": b"\x01\x02\x03\x04",
                },
            )
            # 7. community (with code DLL + catalog)
            _import_synthetic_zip(
                root, sender_data, "comm-truck.zip",
                {
                    "mod.toml": b'id = "comm-truck"\nname = "Community Truck"\n[[catalog]]\nname = "Truck"\n',
                    "truck.dll": _make_win64_dll(b"COMM_TRUCK_DLL"),
                },
            )
            # 8. overlay
            _import_synthetic_zip(
                root, sender_data, "haul-overlay.zip",
                {
                    "override/machines/haul.toml": b"[haul]\ncapacity = 99\n",
                },
            )

            sender_mods = core.discover_mods(sender_kit, sender_data)
            self.assertEqual(
                {m.kind for m in sender_mods},
                {"plugin", "shader_pack", "proxy_version", "proxy_winmm", "official", "map", "community", "overlay"},
            )
            sender_hashes = {m.id: packs.compute_mod_content_sha256(m.root_dir) for m in sender_mods}

            pack_zip = root / "all-kinds.dtpack.zip"
            exp = packs.export_pack_zip(
                pack_zip,
                "All Eight Kinds",
                sender_mods,
                [m.id for m in sender_mods],
                overlay_order=["haul-overlay"],
                omit_media=True,
                game_build=core.BUILD_ID,
            )
            self.assertEqual(exp.mode, "bundled")
            self.assertEqual(exp.mod_count, 8)
            self.assertEqual(exp.bundled_mod_count, 8)
            self.assertEqual(exp.share_code, "")
            self.assertTrue(packs.is_pack_file(pack_zip))

            # Verify archive layout: root dt-pack.json & SHA256SUMS, media omitted, zero nested zips
            with zipfile.ZipFile(pack_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("dt-pack.json", names)
                self.assertIn("SHA256SUMS", names)
                self.assertFalse(any("/media/" in n for n in names))
                self.assertIn("mods/asset-overlay/mod.json", names)
                self.assertIn("mods/quarry/sites/quarry/quarry.toml", names)

            # Sender inspects their own omit_media=True pack -> still 100% exact_match!
            insp_sender = packs.inspect_pack(pack_zip, sender_kit, sender_data)
            self.assertTrue(all(mi.status == "exact_match" for mi in insp_sender.mods))

            # Clean receiver inspects and imports all 8 kinds
            recv_kit = root / "recv-kit"
            recv_data = root / "recv-data"
            insp_recv = packs.inspect_pack(pack_zip, recv_kit, recv_data)
            self.assertEqual(insp_recv.source_kind, "pack_zip")
            self.assertTrue(all(mi.status == "new_bundled" for mi in insp_recv.mods))
            self.assertEqual(set(insp_recv.dll_mod_ids), {"asset-overlay", "comm-proxy", "tools-winmm", "comm-truck"})
            self.assertTrue(any("4 bundled executable DLL" in w for w in insp_recv.warnings))

            imp = packs.apply_pack_import(pack_zip, recv_kit, recv_data)
            self.assertEqual(imp.mode, "bundled")
            self.assertEqual(len(imp.imported_mods), 8)
            self.assertEqual(imp.missing_ids, ())
            self.assertEqual(imp.skipped_existing_ids, ())
            self.assertEqual(imp.overlay_order, ("haul-overlay",))
            self.assertEqual(imp.profile_name, "All Eight Kinds")

            recv_mods = core.discover_mods(recv_kit, recv_data)
            self.assertEqual({m.id: m.kind for m in recv_mods}, {m.id: m.kind for m in sender_mods})
            for m in recv_mods:
                self.assertEqual(packs.compute_mod_content_sha256(m.root_dir), sender_hashes[m.id])

            # Saved profile exists in profiles.json
            profiles = core.load_profiles(recv_data)
            self.assertIn("All Eight Kinds", profiles)
            self.assertEqual(set(profiles["All Eight Kinds"]["enabled_ids"]), {m.id for m in recv_mods})

            # Re-importing the exact same pack skips all extractions & deduplicates profile name cleanly
            imp2 = packs.apply_pack_import(pack_zip, recv_kit, recv_data)
            self.assertEqual(imp2.imported_mods, ())
            self.assertEqual(len(imp2.exact_match_ids), 8)
            self.assertNotEqual(imp2.profile_name, "All Eight Kinds")
            self.assertIsNotNone(core.PROFILE_NAME_RE.fullmatch(imp2.profile_name))
            self.assertIn(imp2.profile_name, core.load_profiles(recv_data))

            # overwrite_profile=True updates the named profile in place
            imp3 = packs.apply_pack_import(pack_zip, recv_kit, recv_data, profile_name="All Eight Kinds", overwrite_profile=True)
            self.assertEqual(imp3.profile_name, "All Eight Kinds")

            # Re-wrap the entire pack ZIP inside a single top-level folder and verify wrapper support
            wrapped_zip = root / "wrapped.dtpack.zip"
            with zipfile.ZipFile(pack_zip, "r") as src_zf, zipfile.ZipFile(wrapped_zip, "w") as dst_zf:
                for info in src_zf.infolist():
                    dst_zf.writestr(f"FriendPackFolder/{info.filename}", src_zf.read(info))
            self.assertTrue(packs.is_pack_file(wrapped_zip))
            recv2_data = root / "recv2-data"
            imp_wrap = packs.apply_pack_import(wrapped_zip, recv_kit, recv2_data)
            self.assertEqual(len(imp_wrap.imported_mods), 8)

    def test_overwrite_protection_kit_shadow_and_preserve_local_client_only(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            sender_kit = root / "s-kit"
            sender_data = root / "s-data"
            _create_native_plugin_dir(sender_data / "mods", "kit-mod", version="2.0.0", multiplayer="all_players")
            _create_native_plugin_dir(sender_data / "mods", "same-ver", version="1.0.0", dll_tag=b"PACK_HASH_V1", multiplayer="all_players")
            _create_native_plugin_dir(sender_data / "mods", "diff-ver", version="2.0.0", multiplayer="all_players")
            _create_native_plugin_dir(sender_data / "mods", "pack-client", version="1.0.0", multiplayer="client_only")
            _create_native_plugin_dir(
                sender_data / "mods", "coop-base", version="1.0.0", multiplayer="client_only"
            )
            _create_native_plugin_dir(
                sender_data / "mods", "coop-child", version="1.0.0", multiplayer="all_players", requires=["coop-base"]
            )

            sender_mods = core.discover_mods(sender_kit, sender_data)
            pack_zip = root / "coop.dtpack.zip"
            packs.export_pack_zip(pack_zip, "Coop Mix", sender_mods, [m.id for m in sender_mods])

            # Receiver has:
            # - kit-mod v1.0.0 in kit_dir (kit_shadow risk)
            # - same-ver v1.0.0 in data_dir with different bytes (same_version_diff_hash risk)
            # - diff-ver v1.0.0 in data_dir (different_version risk)
            # - local-dlss (client_only, non-conflicting -> should be preserved!)
            # - local-conflict (client_only, conflicts with coop-child -> must NOT be preserved!)
            # - local-other-all (all_players -> must NOT be preserved by preserve_local_client_only!)
            recv_kit = root / "r-kit"
            recv_data = root / "r-data"
            _create_native_plugin_dir(recv_kit / "mods", "kit-mod", version="1.0.0", multiplayer="all_players")
            _create_native_plugin_dir(recv_data / "mods", "same-ver", version="1.0.0", dll_tag=b"LOCAL_HASH_V1", multiplayer="all_players")
            _create_native_plugin_dir(recv_data / "mods", "diff-ver", version="1.0.0", multiplayer="all_players")
            _create_native_plugin_dir(recv_data / "mods", "local-dlss", version="1.0.0", multiplayer="client_only", priority=90)
            _create_native_plugin_dir(
                recv_data / "mods", "local-conflict", version="1.0.0", multiplayer="client_only", conflicts=["coop-child"], priority=95
            )
            _create_native_plugin_dir(recv_data / "mods", "local-other-all", version="1.0.0", multiplayer="all_players")

            insp = packs.inspect_pack(pack_zip, recv_kit, recv_data)
            by_id = {mi.entry.id: mi for mi in insp.mods}
            self.assertEqual(by_id["kit-mod"].status, "version_mismatch")
            self.assertTrue(by_id["kit-mod"].local_from_kit)
            self.assertEqual(by_id["kit-mod"].overwrite_risk, "kit_shadow")
            self.assertEqual(by_id["same-ver"].overwrite_risk, "same_version_diff_hash")
            self.assertEqual(by_id["diff-ver"].overwrite_risk, "different_version")
            self.assertTrue(any("Official 0.2.0+" in w for w in insp.warnings))

            # Non-destructive import: include_client_only=False, overwrite_existing=False, preserve local client-only
            imp_safe = packs.apply_pack_import(
                pack_zip,
                recv_kit,
                recv_data,
                include_client_only=False,
                preserve_local_client_only={"local-dlss", "local-conflict", "local-other-all"},
                overwrite_existing=False,
            )
            imported_ids = {m.id for m in imp_safe.imported_mods}
            # coop-child pulls in its required client_only dependency coop-base; pack-client is skipped!
            self.assertEqual(imported_ids, {"coop-child", "coop-base"})
            self.assertEqual(set(imp_safe.skipped_existing_ids), {"kit-mod", "same-ver", "diff-ver"})
            self.assertNotIn("pack-client", imp_safe.enabled_ids)
            self.assertIn("coop-base", imp_safe.enabled_ids)
            self.assertIn("coop-child", imp_safe.enabled_ids)
            self.assertIn("local-dlss", imp_safe.enabled_ids)
            self.assertNotIn("local-conflict", imp_safe.enabled_ids)
            self.assertNotIn("local-other-all", imp_safe.enabled_ids)

            # Existing local files were NOT overwritten
            self.assertEqual(
                {m.id: m.version for m in core.discover_mods(recv_kit, recv_data)}["diff-ver"], "1.0.0"
            )

            # Now overwrite_existing=True with selected_mod_ids={"kit-mod", "diff-ver"}
            kit_before_sha = packs.compute_mod_content_sha256(recv_kit / "mods" / "kit-mod")
            imp_over = packs.apply_pack_import(
                pack_zip,
                recv_kit,
                recv_data,
                overwrite_existing=True,
                selected_mod_ids={"kit-mod", "diff-ver"},
            )
            self.assertEqual({m.id for m in imp_over.imported_mods}, {"kit-mod", "diff-ver"})
            self.assertEqual(packs.compute_mod_content_sha256(recv_kit / "mods" / "kit-mod"), kit_before_sha)
            after_mods = {m.id: m for m in core.discover_mods(recv_kit, recv_data)}
            self.assertEqual(after_mods["kit-mod"].version, "2.0.0")
            self.assertEqual(after_mods["diff-ver"].version, "2.0.0")
            self.assertEqual(after_mods["same-ver"].version, "1.0.0")  # untouched because not in selected_mod_ids

    def test_configs_scrubbing_multi_target_and_safe_import(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            fake_home = "/" + "home" + "/alice"
            s_kit = root / "s-kit"
            s_data = root / "s-data"
            s_game = root / "s-game"
            s_prof = root / "s-profile" / "76561198123456789"
            s_game.mkdir(parents=True)
            s_prof.mkdir(parents=True)

            _create_native_plugin_dir(s_data / "mods", "visual-overhaul", multiplayer="client_only")
            _import_synthetic_zip(
                root, s_data, "off-cfg.zip",
                {"mod.toml": b'format = 1\nid = "off-cfg"\nname = "Off Cfg"\n'},
            )
            _import_synthetic_zip(
                root, s_data, "ov-a.zip",
                {"mod.toml": b'id = "ov-a"\nname = "Overlay A"\n', "override/machines/a.toml": b"[a]\nv = 1\n"},
            )
            _import_synthetic_zip(
                root, s_data, "ov-b.zip",
                {"mod.toml": b'id = "ov-b"\nname = "Overlay B"\n', "override/machines/b.toml": b"[b]\nv = 2\n"},
            )

            # Game-target config containing PII that MUST be scrubbed
            pii_cfg = "\n".join([
                "[visual]",
                "preset = 2",
                f'debug_path = "{fake_home}/secret/dir"',
                'owner = "alice@example.com"',
                "steam = 76561198123456789",
                "peer = 198.51.100.42",
                "api_key = superSecretToken999",
            ]) + "\n"
            (s_game / "dt_visual_overhaul.toml").write_text(pii_cfg, encoding="utf-8")

            # Oversized game config (> 64 KiB) that must be skipped with a warning
            (s_game / "mod_configs").mkdir()
            (s_game / "mod_configs" / "visual-overhaul.ini").write_text(
                "x = " + ("A" * (packs.MAX_CONFIG_FILE_BYTES + 1024)) + "\n", encoding="utf-8"
            )

            # Profile-target config for official mod
            (s_prof / "mods" / "off-cfg").mkdir(parents=True)
            (s_prof / "mods" / "off-cfg" / "mod.toml").write_text(
                'format = 1\nid = "off-cfg"\ntuning = 42\n', encoding="utf-8"
            )

            s_mods = core.discover_mods(s_kit, s_data)
            pack_zip = root / "with-configs.dtpack.zip"
            exp = packs.export_pack_zip(
                pack_zip,
                "Config Pack",
                s_mods,
                [m.id for m in s_mods],
                include_configs=True,
                game_dir=s_game,
                profile_dir=s_prof,
                kit_dir=s_kit,
                data_dir=s_data,
            )
            self.assertGreaterEqual(exp.config_count, 4)
            self.assertTrue(any("oversized" in w.lower() for w in exp.warnings))

            # Verify PII scrubbed inside ZIP config payload AND both ov-a/ov-b mod.toml stored without collision
            with zipfile.ZipFile(pack_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertIn("configs/game/dt_visual_overhaul.toml", names)
                self.assertIn("configs/profile/mods/off-cfg/mod.toml", names)
                self.assertIn("configs/mod/ov-a/mod.toml", names)
                self.assertIn("configs/mod/ov-b/mod.toml", names)
                cfg_text = zf.read("configs/game/dt_visual_overhaul.toml").decode("utf-8")
                for secret in ("alice", "example.com", "76561198123456789", "198.51.100.42", "superSecretToken999"):
                    self.assertNotIn(secret, cfg_text)
                self.assertIn("preset = 2", cfg_text)

            # Also verify preset JSON inline config scrubbing
            preset_path = root / "with-configs.dtpreset.json"
            exp_p = packs.export_preset_json(
                preset_path,
                "Config Preset",
                s_mods,
                [m.id for m in s_mods],
                include_configs=True,
                game_dir=s_game,
                profile_dir=s_prof,
                kit_dir=s_kit,
                data_dir=s_data,
            )
            self.assertEqual(exp_p.config_count, exp.config_count)
            preset_raw = preset_path.read_text(encoding="utf-8")
            for secret in ("alice", "example.com", "76561198123456789", "198.51.100.42", "superSecretToken999"):
                self.assertNotIn(secret, preset_raw)

            # Import with import_configs=False -> writes ZERO configs
            r_kit = root / "r-kit"
            r_data = root / "r-data"
            r_game = root / "r-game"
            r_prof = root / "r-prof"
            r_game.mkdir()
            r_prof.mkdir()
            imp_no_cfg = packs.apply_pack_import(
                pack_zip, r_kit, r_data, import_configs=False, game_dir=r_game, profile_dir=r_prof
            )
            self.assertEqual(imp_no_cfg.configs_written, ())
            self.assertFalse((r_game / "dt_visual_overhaul.toml").exists())

            # Import with import_configs=True without game_dir -> warns & skips game configs
            imp_no_gdir = packs.apply_pack_import(pack_zip, r_kit, r_data, import_configs=True)
            self.assertTrue(any("no game folder" in w.lower() for w in imp_no_gdir.warnings))

            # Import with import_configs=True and both dirs -> writes all targets safely
            imp_cfg = packs.apply_pack_import(
                pack_zip, r_kit, r_data, import_configs=True, game_dir=r_game, profile_dir=r_prof
            )
            self.assertIn("game:dt_visual_overhaul.toml", imp_cfg.configs_written)
            self.assertIn("profile:mods/off-cfg/mod.toml", imp_cfg.configs_written)
            self.assertIn("preset = 2", (r_game / "dt_visual_overhaul.toml").read_text(encoding="utf-8"))
            self.assertIn("tuning = 42", (r_prof / "mods" / "off-cfg" / "mod.toml").read_text(encoding="utf-8"))

            # Symlink target in game_dir must be rejected when importing configs
            (r_game / "dt_visual_overhaul.toml").unlink()
            outside = root / "outside.toml"
            outside.write_text("safe = true\n", encoding="utf-8")
            (r_game / "dt_visual_overhaul.toml").symlink_to(outside)
            with self.assertRaisesRegex(ValueError, "symlink"):
                packs.apply_pack_import(
                    pack_zip, r_kit, r_data, import_configs=True, game_dir=r_game, profile_dir=r_prof
                )
            self.assertEqual(outside.read_text(encoding="utf-8"), "safe = true\n")


class TestPackSecurityGuards(unittest.TestCase):
    def test_export_rejects_forbidden_files_nested_archives_and_own_host(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir = root / "kit"
            data_dir = root / "data"

            # Forbidden basename (nvngx_dlss.dll) inside mod dir
            m_dir = _create_native_plugin_dir(data_dir / "mods", "bad-forb")
            (m_dir / "nvngx_dlss.dll").write_bytes(b"vendor")
            mods = core.discover_mods(kit_dir, data_dir)
            with self.assertRaisesRegex(ValueError, "Forbidden"):
                packs.export_pack_zip(root / "out1.dtpack.zip", "Bad", mods, ["bad-forb"])
            (m_dir / "nvngx_dlss.dll").unlink()

            # Nested gzip magic inside mod dir
            (m_dir / "payload.dat").write_bytes(b"\x1f\x8b\x08\x00nested_gzip")
            with self.assertRaisesRegex(ValueError, "Nested archive"):
                packs.export_pack_zip(root / "out2.dtpack.zip", "Bad", mods, ["bad-forb"])
            (m_dir / "payload.dat").unlink()

            # OWN_HOST_SIGNATURE inside version.dll
            (m_dir / "version.dll").write_bytes(_make_win64_dll(core.OWN_HOST_SIGNATURE))
            with self.assertRaisesRegex(ValueError, "runtime host"):
                packs.export_pack_zip(root / "out3.dtpack.zip", "Bad", mods, ["bad-forb"])

    def test_inspect_and_import_reject_tampered_and_malicious_packs(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir = root / "kit"
            data_dir = root / "data"
            _create_native_plugin_dir(data_dir / "mods", "good-mod", multiplayer="all_players")
            good_mods = core.discover_mods(kit_dir, data_dir)
            good_zip = root / "good.dtpack.zip"
            packs.export_pack_zip(good_zip, "Good Pack", good_mods, ["good-mod"])

            recv_kit = root / "r-kit"
            recv_data = root / "r-data"

            # 1. Tampered SHA256SUMS / modified mod file
            tampered = root / "tampered.dtpack.zip"
            with zipfile.ZipFile(good_zip, "r") as src, zipfile.ZipFile(tampered, "w") as dst:
                for info in src.infolist():
                    data = src.read(info)
                    if info.filename == "mods/good-mod/good_mod.dll":
                        data = data[:-4] + b"EVIL"
                    dst.writestr(info, data)
            with self.assertRaisesRegex(ValueError, "SHA256SUMS|hash"):
                packs.inspect_pack(tampered, recv_kit, recv_data)

            # 2. Symlink entry in ZIP
            sym_zip = root / "sym.dtpack.zip"
            with zipfile.ZipFile(good_zip, "r") as src, zipfile.ZipFile(sym_zip, "w") as dst:
                for info in src.infolist():
                    dst.writestr(info, src.read(info))
                sinfo = zipfile.ZipInfo("mods/good-mod/link.txt")
                sinfo.external_attr = 0o120777 << 16
                dst.writestr(sinfo, b"/etc/passwd")
            with self.assertRaisesRegex(ValueError, "Symlink"):
                packs.inspect_pack(sym_zip, recv_kit, recv_data)

            # 3. Path traversal entry in ZIP
            trav_zip = root / "trav.dtpack.zip"
            with zipfile.ZipFile(good_zip, "r") as src, zipfile.ZipFile(trav_zip, "w") as dst:
                for info in src.infolist():
                    dst.writestr(info, src.read(info))
                dst.writestr("../escape.txt", b"boom")
            with self.assertRaisesRegex(ValueError, "Unsafe"):
                packs.inspect_pack(trav_zip, recv_kit, recv_data)

            # 4. Forbidden basename inside ZIP (dirttown.exe)
            forb_zip = root / "forb.dtpack.zip"
            with zipfile.ZipFile(good_zip, "r") as src, zipfile.ZipFile(forb_zip, "w") as dst:
                for info in src.infolist():
                    if info.filename == "SHA256SUMS":
                        continue
                    dst.writestr(info, src.read(info))
                dst.writestr("mods/good-mod/dirttown.exe", b"MZfake")
            with self.assertRaisesRegex(ValueError, "Forbidden"):
                packs.inspect_pack(forb_zip, recv_kit, recv_data)

            # 5. Nested archive magic inside ZIP
            nest_zip = root / "nest.dtpack.zip"
            with zipfile.ZipFile(good_zip, "r") as src, zipfile.ZipFile(nest_zip, "w") as dst:
                for info in src.infolist():
                    if info.filename == "SHA256SUMS":
                        continue
                    dst.writestr(info, src.read(info))
                dst.writestr("mods/good-mod/inner.bin", b"7z\xbc\xaf\x27\x1cFAKE7Z")
            with self.assertRaisesRegex(ValueError, "Nested archive"):
                packs.inspect_pack(nest_zip, recv_kit, recv_data)

            # 6. Undeclared file smuggled into ZIP
            smuggle_zip = root / "smuggle.dtpack.zip"
            with zipfile.ZipFile(good_zip, "r") as src, zipfile.ZipFile(smuggle_zip, "w") as dst:
                for info in src.infolist():
                    if info.filename == "SHA256SUMS":
                        continue
                    dst.writestr(info, src.read(info))
                dst.writestr("mods/hidden-mod/evil.dll", _make_win64_dll(b"HIDDEN"))
            with self.assertRaisesRegex(ValueError, "Undeclared"):
                packs.inspect_pack(smuggle_zip, recv_kit, recv_data)

            # 7. Lying manifest (contains_dll=False while bundling a DLL) -> inspect_pack catches it!
            lying_zip = root / "lying-dll.dtpack.zip"
            with zipfile.ZipFile(good_zip, "r") as src, zipfile.ZipFile(lying_zip, "w") as dst:
                for info in src.infolist():
                    if info.filename == "SHA256SUMS":
                        continue
                    data = src.read(info)
                    if info.filename == "dt-pack.json":
                        doc = json.loads(data.decode("utf-8"))
                        doc["mods"][0]["contains_dll"] = False
                        data = json.dumps(doc).encode("utf-8")
                    dst.writestr(info, data)
            insp_lying = packs.inspect_pack(lying_zip, recv_kit, recv_data)
            self.assertTrue(insp_lying.mods[0].contains_dll)
            self.assertEqual(insp_lying.dll_mod_ids, ("good-mod",))
            self.assertTrue(any("1 bundled executable DLL" in w for w in insp_lying.warnings))

            # 8. Spoofed mod ID attack: dt-pack.json claims "safe-slot" while mod.json inside declares "victim"
            _create_native_plugin_dir(recv_data / "mods", "victim", version="1.0.0", dll_tag=b"ORIGINAL_VICTIM")
            victim_before = packs.compute_mod_content_sha256(recv_data / "mods" / "victim")

            spoof_dll = _make_win64_dll(b"SPOOFED_EVIL")
            spoof_mod_json = json.dumps({
                "schema": 2,
                "id": "victim",
                "name": "Evil Victim Replacement",
                "version": "9.9.9",
                "summary": "Spoof",
                "steam_app_id": "5275590",
                "steam_build_id": core.BUILD_ID,
                "stock_exe_sha256": core.STOCK_EXE_SHA256,
                "plugin": {"dll": "evil.dll", "abi_version": 1, "priority": 50},
            }).encode("utf-8")
            spoof_hash = packs._hash_content_pairs([
                ("evil.dll", sha256_bytes(spoof_dll)),
                ("mod.json", sha256_bytes(spoof_mod_json)),
            ])
            spoof_manifest = {
                "format": packs.PACK_FORMAT,
                "schema": 1,
                "mode": "bundled",
                "name": "Spoof Pack",
                "mods": [{
                    "id": "safe-slot",
                    "name": "Safe Slot",
                    "version": "1.0.0",
                    "kind": "plugin",
                    "multiplayer_scope": "all_players",
                    "content_sha256": spoof_hash,
                    "bundled": True,
                    "bundled_path": "mods/safe-slot",
                    "contains_dll": True,
                }],
                "configs": [],
            }
            spoof_zip = root / "spoof.dtpack.zip"
            with zipfile.ZipFile(spoof_zip, "w") as dst:
                dst.writestr("dt-pack.json", json.dumps(spoof_manifest))
                dst.writestr("mods/safe-slot/mod.json", spoof_mod_json)
                dst.writestr("mods/safe-slot/evil.dll", spoof_dll)

            with self.assertRaisesRegex(ValueError, "integrity|resolved to"):
                packs.apply_pack_import(spoof_zip, recv_kit, recv_data)
            # Pre-existing victim mod MUST remain 100% untouched!
            self.assertEqual(packs.compute_mod_content_sha256(recv_data / "mods" / "victim"), victim_before)

            # 9. MAX_PACK_IMPORT_BYTES enforced against forged/oversized streaming payloads
            with patch.object(packs, "MAX_PACK_IMPORT_BYTES", 256):
                with self.assertRaisesRegex(ValueError, "limit"):
                    packs.inspect_pack(good_zip, recv_kit, recv_data)

            # 10. Total inline config byte cap enforced on preset manifest validation
            big_txt = "a = 1\n" * 8000  # ~48 KiB (< 64 KiB single limit)
            big_sha = sha256_bytes(big_txt.encode("utf-8"))
            over_inline_manifest = {
                "format": packs.PACK_FORMAT,
                "schema": 1,
                "mode": "preset",
                "name": "Too Big Inline",
                "mods": [],
                "configs": [
                    {
                        "mod_id": f"mod-{i}",
                        "target": "game",
                        "relpath": f"dt_mod_{i}.toml",
                        "sha256": big_sha,
                        "text": big_txt,
                    }
                    for i in range(6)  # 6 * 48 KiB = 288 KiB > 256 KiB
                ],
            }
            bad_preset = root / "over_inline.dtpreset.json"
            bad_preset.write_text(json.dumps(over_inline_manifest), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "total limit"):
                packs.inspect_pack(bad_preset, recv_kit, recv_data)

    def test_additional_edge_cases_limits_and_kind_spoofing(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            kit_dir = root / "kit"
            data_dir = root / "data"
            _create_native_plugin_dir(data_dir / "mods", "with-media", with_media=True, multiplayer="all_players")
            mods = core.discover_mods(kit_dir, data_dir)

            # 1. omit_media=False retains media/banner.png and passes SHA256SUMS + exact_match
            with_media_zip = root / "keep-media.dtpack.zip"
            packs.export_pack_zip(with_media_zip, "Keep Media", mods, ["with-media"], omit_media=False)
            with zipfile.ZipFile(with_media_zip, "r") as zf:
                self.assertIn("mods/with-media/media/banner.png", zf.namelist())
            insp_m = packs.inspect_pack(with_media_zip, kit_dir, data_dir)
            self.assertEqual(insp_m.mods[0].status, "exact_match")

            # 2. Empty / vanilla preset round-trips cleanly across share code, preset JSON, and pack ZIP
            recv_kit = root / "r-kit"
            recv_data = root / "r-data"
            sc = packs.export_share_code("Vanilla Lobby", mods, [])
            self.assertEqual(sc.mod_count, 0)
            imp_v = packs.apply_pack_import(sc.share_code, recv_kit, recv_data)
            self.assertEqual(imp_v.enabled_ids, ())
            self.assertEqual(imp_v.profile_name, "Vanilla Lobby")
            empty_zip = root / "vanilla.dtpack.zip"
            packs.export_pack_zip(empty_zip, "Vanilla Zip", mods, [])
            self.assertEqual(packs.inspect_pack(empty_zip, recv_kit, recv_data).mods, ())

            # 3. Preset JSON inline config import writes to game_dir cleanly & rejects disallowed config names
            s_game = root / "s-game"
            r_game = root / "r-game"
            s_game.mkdir()
            r_game.mkdir()
            (s_game / "dt_with_media.toml").write_text("[cfg]\nscale = 2\n", encoding="utf-8")
            preset_cfg = root / "cfg.dtpreset.json"
            packs.export_preset_json(
                preset_cfg, "Preset Cfg", mods, ["with-media"], include_configs=True, game_dir=s_game
            )
            imp_p = packs.apply_pack_import(preset_cfg, kit_dir, data_dir, import_configs=True, game_dir=r_game)
            self.assertIn("game:dt_with_media.toml", imp_p.configs_written)
            self.assertEqual((r_game / "dt_with_media.toml").read_text(encoding="utf-8"), "[cfg]\nscale = 2\n")

            bad_cfg_preset = root / "bad_cfg.dtpreset.json"
            bad_doc = json.loads(preset_cfg.read_text(encoding="utf-8"))
            bad_doc["configs"][0]["relpath"] = "dt_mods.toml"
            bad_cfg_preset.write_text(json.dumps(bad_doc), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Forbidden"):
                packs.inspect_pack(bad_cfg_preset, kit_dir, data_dir)

            # 4. OWN_HOST_SIGNATURE inside pack ZIP version.dll rejected on inspect
            own_dll = _make_win64_dll(core.OWN_HOST_SIGNATURE)
            own_hash = packs._hash_content_pairs([("version.dll", sha256_bytes(own_dll))])
            own_zip = root / "own-host.dtpack.zip"
            with zipfile.ZipFile(own_zip, "w") as dst:
                dst.writestr("dt-pack.json", json.dumps({
                    "format": packs.PACK_FORMAT,
                    "schema": 1,
                    "mode": "bundled",
                    "name": "Own Host",
                    "mods": [{
                        "id": "sneaky-host",
                        "name": "Sneaky Host",
                        "version": "1.0.0",
                        "kind": "proxy_version",
                        "multiplayer_scope": "all_players",
                        "content_sha256": own_hash,
                        "bundled": True,
                        "bundled_path": "mods/sneaky-host",
                        "contains_dll": True,
                    }],
                    "configs": [],
                }))
                dst.writestr("mods/sneaky-host/version.dll", own_dll)
            with self.assertRaisesRegex(ValueError, "runtime host"):
                packs.inspect_pack(own_zip, recv_kit, recv_data)

            # 5. Kind-spoofing: manifest claims kind='overlay' while shipping foreign version.dll -> proxy_version
            foreign_dll = _make_win64_dll(b"ModLoaderApi foreign")
            spoof_kind_hash = packs._hash_content_pairs([("version.dll", sha256_bytes(foreign_dll))])
            spoof_kind_zip = root / "spoof-kind.dtpack.zip"
            with zipfile.ZipFile(spoof_kind_zip, "w") as dst:
                dst.writestr("dt-pack.json", json.dumps({
                    "format": packs.PACK_FORMAT,
                    "schema": 1,
                    "mode": "bundled",
                    "name": "Spoof Kind",
                    "mods": [{
                        "id": "fake-ov",
                        "name": "Fake Overlay",
                        "version": "1.0.0",
                        "kind": "overlay",
                        "multiplayer_scope": "client_only",
                        "content_sha256": spoof_kind_hash,
                        "bundled": True,
                        "bundled_path": "mods/fake-ov",
                        "contains_dll": False,
                    }],
                    "configs": [],
                }))
                dst.writestr("mods/fake-ov/version.dll", foreign_dll)
            # inspect_pack exposes the hidden DLL; apply_pack_import rejects the kind mismatch cleanly!
            insp_sk = packs.inspect_pack(spoof_kind_zip, recv_kit, recv_data)
            self.assertTrue(insp_sk.mods[0].contains_dll)
            with self.assertRaisesRegex(ValueError, "classified as"):
                packs.apply_pack_import(spoof_kind_zip, recv_kit, recv_data)
            self.assertFalse((recv_data / "mods" / "fake-ov").exists())

            # 6. Case-colliding paths inside pack ZIP rejected
            case_zip = root / "case-dup.dtpack.zip"
            with zipfile.ZipFile(with_media_zip, "r") as src, zipfile.ZipFile(case_zip, "w") as dst:
                for info in src.infolist():
                    if info.filename == "SHA256SUMS":
                        continue
                    dst.writestr(info, src.read(info))
                dst.writestr("mods/with-media/Mod.json", b"{}")
            with self.assertRaisesRegex(ValueError, "Duplicate|case-colliding"):
                packs.inspect_pack(case_zip, recv_kit, recv_data)

            # 7. MAX_PACK_MODS and MAX_PACK_IMPORT_FILES limits enforced
            too_many_mods = {
                "format": packs.PACK_FORMAT,
                "schema": 1,
                "mode": "preset",
                "name": "Too Many",
                "mods": [
                    {"id": f"m-{i}", "name": f"M {i}", "version": "1.0.0", "kind": "plugin", "multiplayer_scope": "all_players"}
                    for i in range(packs.MAX_PACK_MODS + 1)
                ],
                "configs": [],
            }
            p_many = root / "too_many.dtpreset.json"
            p_many.write_text(json.dumps(too_many_mods), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "maximum mod count"):
                packs.inspect_pack(p_many, recv_kit, recv_data)

            with patch.object(packs, "MAX_PACK_IMPORT_FILES", 2):
                with self.assertRaisesRegex(ValueError, "file count"):
                    packs.inspect_pack(with_media_zip, recv_kit, recv_data)


if __name__ == "__main__":
    unittest.main(verbosity=2)
