#!/usr/bin/env python3
"""Build separate release ZIPs for Dirt Town Native Mod Loader and all plugins.

Compiles the freestanding Win64 runtime plugin host (version.dll) and every standalone plugin
under mods/<slug>/ directly from clean-room sources — zero stock game files required.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import importlib.util
import inspect
import json
from pathlib import Path, PurePosixPath
import shutil
import stat
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "loader"))
sys.path.insert(0, str(ROOT / "scripts"))
from release_policy import HELD_RELEASE_MOD_IDS, PARTIAL_SUPPORT_BUILDS

from build_windows_portable import linux_launcher  # noqa: E402
from core import (  # noqa: E402
    KNOWN_STOCK_BUILDS, OPTIONAL_BUILD_MISSING_SHADERS, PATCH_STEM_PATTERN, load_mod_manifest,
    parse_native_manifest_json, parse_requirement_versions, parse_service_declarations, read_checksums,
)
from dxilpatch import inspect_dxil_patch
from verify import BUILD_ID, KNOWN_BUILD_LABELS, verify_win64_dll  # noqa: E402


VERSION = "0.7.10"
REPO_URL = "https://github.com/RaresKeY/dirt-town-mods"

KNOWN_ZIP_STEMS: dict[str, str] = {
    "dlss": "dirt-town-dlss-dlaa",
}
KNOWN_SHADER_SUBDIRS: dict[str, str] = {
    "materials": "combined-v2",
    "heavy-shaders": "heavy-shaders",
    "visual-overhaul": "visual-overhaul",
    "flowing-water": "flowing-water",
    "surface-shaders": "shaders-v2",
    "textures-atlas": "textures-v2",
    "materials-combined": "combined-v2",
}
NESTED_ARCHIVE_MAGICS = (b"PK\x03\x04", b"PK\x05\x06", b"7z\xbc\xaf\x27\x1c", b"\x1f\x8b")
FORBIDDEN_BUNDLE_BASENAMES = frozenset({
    "dirttown.exe",
    "nvngx_dlss.dll",
    "_nvngx.dll",
    "nvngx.dll",
    "amd_fidelityfx_upscaler_dx12.dll",
})
BUNDLE_SKIP_TOP_LEVEL = frozenset({
    "SHA256SUMS",
    "PROVENANCE.md",
    "vendored",
    "src",
    "sdk",
    "build.py",
    "install.py",
})
BUNDLE_SUPERSEDED_BY_VISUAL_OVERHAUL: frozenset[str] = frozenset({
    "materials",
    "heavy-shaders",
})


@dataclass(frozen=True)
class PluginReleaseSpec:
    slug: str
    zip_stem: str
    needs_dxc: bool = False


@dataclass(frozen=True)
class ShaderPackReleaseSpec:
    slug: str
    zip_stem: str
    source_subdir: str
    has_atlas: bool
    has_plugin: bool = False
    procedural_subdir: str | None = None
    clean_subdir: str | None = None
    presets_dir: str | None = None
    needs_dxc: bool = False


def _plugin_needs_dxc(mod_dir: Path) -> bool:
    build_py = mod_dir / "build.py"
    if not build_py.is_file():
        return False
    text = build_py.read_text(encoding="utf-8")
    return any(
        token in text
        for token in (
            "compile_motion_shaders", "compile_qh400_shaders", "compile_vf_shaders",
            "compile_outline_shaders", "compile_embedded_shaders", "compile_glider_shaders",
            "build_dlss_dll", "build_fsr_dll", "build_qh400_dll", "build_vehicle_framework_dll",
            "build_outlines_dll", "build_heavy_shaders_dll", "build_visual_overhaul_dll",
            "build_ridge10_dll",
        )
    )


def discover_release_specs(root: Path = ROOT) -> tuple[tuple[PluginReleaseSpec, ...], tuple[ShaderPackReleaseSpec, ...]]:
    """Auto-discover every plugin and shader pack under mods/*/mod.json so new mods are packaged automatically."""
    plugins: list[PluginReleaseSpec] = []
    shader_packs: list[ShaderPackReleaseSpec] = []
    mods_root = root / "mods"
    if not mods_root.is_dir():
        return (), ()
    for child in sorted(mods_root.iterdir()):
        manifest_path = child / "mod.json"
        if not child.is_dir() or child.is_symlink() or not manifest_path.is_file():
            continue
        raw = json.loads(manifest_path.read_text(encoding="utf-8"))
        if raw.get("id") in HELD_RELEASE_MOD_IDS:
            continue
        slug = child.name
        zip_stem = KNOWN_ZIP_STEMS.get(slug, f"dirt-town-{slug}")
        if raw.get("shader_pack") is not None:
            sp = raw["shader_pack"]
            shader_packs.append(
                ShaderPackReleaseSpec(
                    slug=slug,
                    zip_stem=zip_stem,
                    source_subdir=KNOWN_SHADER_SUBDIRS.get(slug, slug),
                    has_atlas=bool(sp.get("atlas")),
                    has_plugin=isinstance(raw.get("plugin"), dict),
                    procedural_subdir=(
                        ("shaders_procedural" if slug == "visual-overhaul" else "shaders-v2")
                        if sp.get("procedural_patches_dir")
                        else None
                    ),
                    clean_subdir="shaders_clean" if sp.get("clean_patches_dir") else None,
                    presets_dir=str(sp["presets_dir"]).strip("/") if sp.get("presets_dir") else None,
                    needs_dxc=_plugin_needs_dxc(child),
                )
            )
        else:
            plugins.append(
                PluginReleaseSpec(
                    slug=slug,
                    zip_stem=zip_stem,
                    needs_dxc=_plugin_needs_dxc(child),
                )
            )
    return tuple(plugins), tuple(shader_packs)


PLUGINS, SHADER_PACKS = discover_release_specs(ROOT)


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec and spec.loader
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file_stream(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def write_zip_with_files(
    dest: Path,
    entries: dict[str, tuple[bytes, int]],
    file_entries: dict[str, tuple[Path, int]] | None = None,
) -> str:
    """Write a deterministic flat ZIP supporting both in-memory bytes and large streamed files."""
    file_entries = file_entries or {}
    digests: dict[str, str] = {name: sha256_bytes(data) for name, (data, _) in entries.items()}
    for name, (fpath, _) in file_entries.items():
        digests[name] = sha256_file_stream(fpath)
    sums = "".join(f"{digests[name]}  {name}\n" for name in sorted(digests)).encode("utf-8")
    all_mem = {**entries, "SHA256SUMS": (sums, 0o644)}
    all_names = sorted(set(all_mem) | set(file_entries))

    dest.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(dest, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for name in all_names:
            if name in all_mem:
                data, mode = all_mem[name]
                info = zipfile.ZipInfo(name, date_time=(2026, 12, 7, 0, 0, 0))
                info.create_system = 3
                info.external_attr = (stat.S_IFREG | mode) << 16
                zf.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
            else:
                fpath, mode = file_entries[name]
                info = zipfile.ZipInfo(name, date_time=(2026, 12, 7, 0, 0, 0))
                info.create_system = 3
                info.external_attr = (stat.S_IFREG | mode) << 16
                info.compress_type = zipfile.ZIP_DEFLATED
                with zf.open(info, "w") as out_stream, fpath.open("rb") as in_stream:
                    while True:
                        chunk = in_stream.read(4 * 1024 * 1024)
                        if not chunk:
                            break
                        out_stream.write(chunk)
    return sha256_file_stream(dest)


def write_zip(dest: Path, entries: dict[str, tuple[bytes, int]]) -> str:
    """Write a deterministic flat ZIP (with SHA256SUMS) and return its SHA-256."""
    sums = "".join(f"{sha256_bytes(data)}  {name}\n" for name, (data, _) in sorted(entries.items())).encode("utf-8")
    all_entries = {**entries, "SHA256SUMS": (sums, 0o644)}
    dest.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(dest, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for name, (data, mode) in sorted(all_entries.items()):
            info = zipfile.ZipInfo(name, date_time=(2026, 12, 7, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | mode) << 16
            zf.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    return sha256_bytes(dest.read_bytes())


def read_entry(path: Path) -> tuple[bytes, int]:
    return path.read_bytes(), stat.S_IMODE(path.stat().st_mode)


def _validate_release_dependencies(manifest: dict, context: Path) -> None:
    versioned = "requires_versions" in manifest
    services = "provides_services" in manifest or "requires_services" in manifest
    if not (versioned or services):
        return
    hard_requires = [mod_id for mod_id in manifest.get("requires", []) if mod_id != manifest.get("id")]
    if versioned:
        parse_requirement_versions(manifest["requires_versions"], hard_requires, str(context))
    if services:
        parse_service_declarations(manifest, hard_requires, str(context))


def read_release_manifest(path: Path) -> tuple[dict, tuple[bytes, int]]:
    entry = read_entry(path)
    manifest = parse_native_manifest_json(entry[0].decode("utf-8"), path)
    _validate_release_dependencies(manifest, path)
    return manifest, entry


def collect_sdk_headers(root: Path = ROOT) -> dict[str, tuple[bytes, int]]:
    """Collect every public C ABI header under sdk/*.h so standalone ZIPs can rebuild cleanly."""
    sdk_dir = root / "sdk"
    headers = sorted(p for p in sdk_dir.glob("*.h") if p.is_file() and not p.is_symlink())
    if not headers:
        raise FileNotFoundError(f"No SDK headers found under {sdk_dir}")
    return {f"sdk/{hdr.name}": read_entry(hdr) for hdr in headers}


def _collect_tree_entries(base_dir: Path, prefix: str) -> dict[str, tuple[bytes, int]]:
    """Recursively collect regular source/shader files under base_dir preserving relative subfolders."""
    collected: dict[str, tuple[bytes, int]] = {}
    if not base_dir.is_dir() or base_dir.is_symlink():
        return collected
    for path in sorted(base_dir.rglob("*")):
        if not path.is_file() or path.is_symlink():
            continue
        if "__pycache__" in path.parts or path.suffix.lower() in (".pyc", ".pyo"):
            continue
        rel = path.relative_to(base_dir).as_posix()
        collected[f"{prefix}/{rel}"] = read_entry(path)
    return collected


def _add_loader_media_entries(loader_dir: Path, entries: dict[str, tuple[bytes, int]]) -> None:
    media_dir = loader_dir / "media"
    if not media_dir.is_dir() or media_dir.is_symlink():
        return
    for item in sorted(media_dir.iterdir()):
        if item.is_file() and not item.is_symlink() and item.suffix.lower() in {".png", ".jpg", ".jpeg", ".webp", ".gif", ".json"}:
            entries[f"loader/media/{item.name}"] = (item.read_bytes(), 0o644)


def _add_mod_media_entries(mod_dir: Path, manifest: dict, entries: dict[str, tuple[bytes, int]]) -> None:
    raw_media = manifest.get("media")
    if not isinstance(raw_media, dict):
        return
    rels: list[str] = []
    for key in ("banner", "cover"):
        val = raw_media.get(key)
        if isinstance(val, str):
            rels.append(val)
    for item in raw_media.get("gallery", []) or []:
        if isinstance(item, str):
            rels.append(item)
        elif isinstance(item, dict) and isinstance(item.get("path"), str):
            rels.append(item["path"])
    for item in raw_media.get("comparisons", []) or []:
        if isinstance(item, dict):
            for key in ("before", "after"):
                val = item.get(key)
                if isinstance(val, str):
                    rels.append(val)
    mod_root = mod_dir.resolve()
    for rel_str in sorted(set(rels)):
        rel = PurePosixPath(rel_str)
        if rel.is_absolute() or ".." in rel.parts or not rel.parts:
            raise ValueError(f"Unsafe media path {rel_str!r} in {mod_dir / 'mod.json'}")
        src = (mod_dir / rel).resolve()
        if src.is_symlink() or not src.is_file() or not src.is_relative_to(mod_root):
            raise ValueError(f"Missing or unsafe media file {rel_str!r} in {mod_dir}")
        entries[rel.as_posix()] = (src.read_bytes(), 0o644)


def build_loader_zip(out_dir: Path, host_dll: Path, *, version: str = VERSION, dll_catalog: bytes | None = None) -> Path:
    verify_win64_dll(host_dll)
    entries: dict[str, tuple[bytes, int]] = {}
    loader_dir = ROOT / "loader"
    for name in (
        "ui.py",
        "ui_pack_qt.py",
        "archive_reader.py",
        "backup_restore.py",
        "core.py",
        "deployment_journal.py",
        "diagnostics.py",
        "dxilpatch.py",
        "install_inventory.py",
        "library.py",
        "main.py",
        "native-hook-catalog.json",
        "native_hooks.py",
        "package_check.py",
        "packs.py",
        "provider_paths.py",
        "revisions.py",
        "save_sets.py",
        "saves.py",
        "steam.py",
        "theme.py",
        "updates.py",
        "verify.py",
        "win_dnd.py",
        "ui_tk.py",
        "ui_pack_tk.py",
        *sorted({manifest for _, manifest in KNOWN_STOCK_BUILDS.values()}),
    ):
        entries[f"loader/{name}"] = read_entry(loader_dir / name)
    entries["loader/first-party-dlls.sha256"] = (dll_catalog if dll_catalog is not None else (loader_dir / "first-party-dlls.sha256").read_bytes(), 0o644)
    _add_loader_media_entries(loader_dir, entries)
    entries["runtime/version.dll"] = (host_dll.read_bytes(), 0o644)
    entries.update(collect_sdk_headers(ROOT))

    cmd_data = (
        "@echo off\r\n"
        "setlocal\r\n"
        'cd /d "%~dp0"\r\n'
        'if "%~1"=="" goto run_normal\r\n'
        'if /i "%~x1"==".zip" goto run_open\r\n'
        'if /i "%~x1"==".7z" goto run_open\r\n'
        'if /i "%~x1"==".rar" goto run_open\r\n'
        'if /i "%~x1"==".json" goto run_open\r\n'
        "goto run_normal\r\n"
        ":run_open\r\n"
        "where py >nul 2>nul\r\n"
        "if %errorlevel%==0 goto py_open\r\n"
        "where python >nul 2>nul\r\n"
        "if %errorlevel%==0 goto python_open\r\n"
        "goto missing\r\n"
        ":py_open\r\n"
        "py -3 loader\\main.py --open %*\r\n"
        "exit /b %errorlevel%\r\n"
        ":python_open\r\n"
        "python loader\\main.py --open %*\r\n"
        "exit /b %errorlevel%\r\n"
        ":run_normal\r\n"
        "where py >nul 2>nul\r\n"
        "if %errorlevel%==0 goto py_normal\r\n"
        "where python >nul 2>nul\r\n"
        "if %errorlevel%==0 goto python_normal\r\n"
        "goto missing\r\n"
        ":py_normal\r\n"
        "py -3 loader\\main.py %*\r\n"
        "exit /b %errorlevel%\r\n"
        ":python_normal\r\n"
        "python loader\\main.py %*\r\n"
        "exit /b %errorlevel%\r\n"
        ":missing\r\n"
        "echo Dirt Town Native Mod Loader requires Python 3.10 or later.\r\n"
        "echo Or download the Windows Portable ZIP which needs no Python installation.\r\n"
        "pause\r\n"
        "exit /b 1\r\n"
    ).encode("utf-8")
    entries["Start Loader.sh"] = (linux_launcher(), 0o755)
    entries["Start Loader.cmd"] = (cmd_data, 0o644)
    for doc in ("README.md", "PROVENANCE.md", "vendored/THIRD_PARTY_NOTICES.md"):
        entries[doc] = read_entry(ROOT / doc)

    dest = out_dir / f"dirt-town-native-mod-loader-{version}-b{BUILD_ID}.zip"
    write_zip(dest, entries)
    return dest


def _format_supported_builds_sentence() -> str:
    """Build the Runtime Only README build-support summary from canonical policy tables."""
    all_ids = sorted({bid for bid, _ in KNOWN_STOCK_BUILDS.values()}, key=int, reverse=True)
    full_ids = [bid for bid in all_ids if bid not in PARTIAL_SUPPORT_BUILDS]
    partial_parts = [
        f"{KNOWN_BUILD_LABELS.get(bid, f'Build {bid}')} (partial {len(PARTIAL_SUPPORT_BUILDS[bid]) + 1}-profile support)"
        for bid in all_ids
        if bid in PARTIAL_SUPPORT_BUILDS
    ]
    full_labels = [KNOWN_BUILD_LABELS.get(bid, f"Build {bid}") for bid in full_ids]
    summary = ", ".join(full_labels)
    if partial_parts:
        summary = f"{summary}, and {', '.join(partial_parts)}"
    return f"Runtime Only includes the host for {len(all_ids)} Steam build profiles: {summary}. "


def build_runtime_only_zip(
    out_dir: Path,
    host_dll: Path,
    source_revision: str | None = None,
    *,
    version: str = VERSION,
) -> Path:
    """Build the minimal 3-file Runtime Only ZIP (runtime/version.dll, README.md, SHA256SUMS)."""
    verify_win64_dll(host_dll)
    rev = source_revision or "main"
    readme = (
        f"# Dirt Town Native Mod Runtime {version}\n\n"
        f"{_format_supported_builds_sentence()}"
        "This single `runtime/version.dll` is the plugin host required by Dirt Town native plugins — "
        "it hooks the game in memory, checks the stock game build, leaves `dirttown.exe` unchanged on disk, "
        "and works 100% offline with zero scripts or executables.\n\n"
        "For native mods keep `mod.json` with the plugin DLL. The official game's `mod.toml` "
        "route cannot load these plugins. Shader packs require Apply to Steam in the desktop loader. "
        "An unknown executable leaves pinned hooks disabled. An unverified build warning means "
        "the remaining features still need runtime checks.\n\n"
        "## Import a standalone DLL ZIP\n\n"
        f"In the [desktop loader]({REPO_URL}/releases/tag/v{version}), use **Import Mod / Pack**. "
        "For an unrecognized package with a single standalone Win64 DLL, review the filename and choose "
        "**Load this DLL anyway**, then **Apply to Steam**. The runtime tries the DLL on the next launch.\n\n"
        "## Built-in In-Game UI\n\n"
        "`runtime/version.dll` includes both the **MODS** manager menu and **MOD SETTINGS** built directly into the host "
        "— you do **not** need to install standalone `In-game Mod Control` anymore (any leftover legacy "
        "`dt_mods/ingame-control/` or `mods/ingame-control/` folder is automatically skipped while the built-in menu is active):\n\n"
        "- Choose **UNIVERSAL MODS** on the title screen (**MODS** on older builds), **MODS** in the pause menu, "
        "or press **F6** when running standalone (automatically switches to **F8** when chainloading a third-party "
        "`version.dll` loader so hotkeys do not collide with community F6/F7/F10 menus; `f6`/`f7`/`f8`/`none` configurable via `[ui]`).\n"
        "- **MOD SETTINGS:** Configure live plugin options directly from the **Main Menu** or **ESC Pause Menu**.\n"
        "- **Co-op tags & summary:** See multiplayer compatibility badges (`Client-Only`, `Host + Clients`, etc.) "
        "and an at-a-glance co-op summary across your active mods.\n"
        "- **Chainload tab:** Inspect, toggle, and manage sibling `dt_chainload_*.dll` loaders in-game.\n"
        "- **One-click Fix Deps & setup hints:** Automatically resolve missing requirements and conflicts with **Fix Deps**, "
        "get inline missing-provider guidance (for local DLSS/FSR vendor DLLs), and see a hint if any unextracted `.zip` "
        "archive was dropped into `dt_mods/` or `mods/`.\n"
        "- **Export Diag (`dt_diagnostics.txt`):** Click **Export Diag** inside the **MODS** menu to write a "
        "privacy-scrubbed `dt_diagnostics.txt` report beside `dirttown.exe` for troubleshooting.\n\n"
        "## Installation\n\n"
        "1. Close Dirt Town. In Steam, use **Manage → Browse local files**.\n"
        "2. Extract this ZIP and copy `runtime/version.dll` beside `dirttown.exe`.\n"
        "   - **Already using another `version.dll` mod loader?** Rename the existing `version.dll` to "
        "`dt_chainload_<name>.dll` (for example `dt_chainload_community.dll` or `dt_chainload_launcher.dll`) "
        "beside `dirttown.exe`, then copy this ZIP's `runtime/version.dll` into place. "
        "This runtime automatically discovers and pre-chainloads `dt_chainload_*.dll` files in alphabetical order "
        "on pristine game code before loading native plugins, and forwards `ModLoaderApi`, "
        "`ModLoaderNoticeBottom`, `ModLoaderVersion`, and `ModLoaderMachineDisplay` automatically.\n"
        "3. Extract each compatible native plugin's `mod.json` and DLL into `dt_mods/<id>/` (recommended whenever "
        "chainloading another loader so third-party `mods/` scanners never double-load native plugins) or "
        "`mods/<id>/` when using this runtime alone, using the manifest's `id` as the folder name. "
        "Include all runtime assets from the plugin ZIP. Use the desktop loader for shader packs so it can "
        "apply the `.dxilpatch` files to the correct stock shaders.\n"
        "4. *(Optional)* Create or edit `dt_mods.toml` beside `dirttown.exe` to customize the built-in UI hotkey, "
        "disable the built-in **MODS** menu, set a custom chainload order, or toggle an auto-discovered "
        "`dt_chainload_*.dll` without deleting it:\n\n"
        "   ```toml\n"
        "   [ui]\n"
        "   mods_menu = true          # true (default) or false to disable the built-in MODS menu\n"
        '   hotkey = "auto"           # "auto" (F6 standalone / F8 chainload), "f6", "f7", "f8", or "none"\n\n'
        "   [chainload]\n"
        '   "dt_chainload_first.dll" = true\n'
        '   "dt_chainload_disabled.dll" = false\n'
        "   ```\n\n"
        '5. On Linux or Steam Deck using Proton, set the game\'s Steam launch option to `WINEDLLOVERRIDES="version=n,b" %command%`.\n'
        "6. Launch Dirt Town. Use **UNIVERSAL MODS** (`F6` standalone or `F8` when chainloading) to manage installed plugins, "
        "chainloads, and **Export Diag** (`dt_diagnostics.txt`), or check `dt_mod_loader.log`. "
        "Use **Apply** in the **MODS** menu and restart the game for checkbox or chainload changes to take effect.\n\n"
        "To remove this runtime, close the game, remove this `version.dll`, and rename any `dt_chainload_*.dll` "
        "back to `version.dll` if you want to return to it standalone. "
        "Remove individual plugins by moving their folders out of `dt_mods/` or `mods/`.\n\n"
        "Get the Portable Windows Loader on [Nexus Mods](https://www.nexusmods.com/dirttown/mods/77?tab=files) or download the All-in-One Bundles from "
        f"[GitHub Releases]({REPO_URL}/releases).\n\n"
        f"[Runtime source]({REPO_URL}/tree/{rev}/host) · "
        f"[Authorship and AI disclosure]({REPO_URL}/tree/{rev}/PROVENANCE.md)\n\n"
        "Build with Clang and LLD from the linked source checkout using `python3 host/build.py --out version.dll`.\n"
    ).encode("utf-8")
    entries: dict[str, tuple[bytes, int]] = {
        "runtime/version.dll": (host_dll.read_bytes(), 0o644),
        "README.md": (readme, 0o644),
    }
    dest = out_dir / f"dirt-town-native-mod-loader-runtime-{version}-b{BUILD_ID}.zip"
    write_zip(dest, entries)
    return dest


def build_plugin_zip(
    spec: PluginReleaseSpec,
    out_dir: Path,
    work_dir: Path,
    shaders: dict[str, Path] | None,
    dxc_path: Path | None = None,
) -> Path:
    mod_dir = ROOT / "mods" / spec.slug
    manifest, manifest_entry = read_release_manifest(mod_dir / "mod.json")
    if manifest.get("id") in HELD_RELEASE_MOD_IDS:
        raise ValueError(f"Release packaging is held for {manifest['id']}")
    dll_name = manifest["plugin"]["dll"]
    builder = _load_module(f"dt_build_{spec.slug.replace('-', '_')}", mod_dir / "build.py")

    built_dll = work_dir / spec.slug / dll_name
    if spec.needs_dxc:
        if hasattr(builder, "build_qh400_dll"):
            assert dxc_path is not None, "DXC binary is required to compile qh400-helicopter HLSL shaders"
            qh_shader_dir = work_dir / "qh400_shaders"
            qh_shader_dir.mkdir(exist_ok=True)
            qh_shaders = builder.compile_qh400_shaders(dxc_path, qh_shader_dir, mod_dir / "src")
            builder.build_qh400_dll(built_dll, qh_shaders)
        elif hasattr(builder, "build_ridge10_dll"):
            assert dxc_path is not None, "DXC binary is required to compile ridge10-glider HLSL shaders"
            r10_shader_dir = work_dir / "ridge10_shaders"
            r10_shader_dir.mkdir(exist_ok=True)
            r10_shaders = builder.compile_glider_shaders(dxc_path, r10_shader_dir, mod_dir / "src")
            builder.build_ridge10_dll(built_dll, r10_shaders)
        elif hasattr(builder, "build_vehicle_framework_dll"):
            assert dxc_path is not None, "DXC binary is required to compile vehicle-framework HLSL shaders"
            vf_shader_dir = work_dir / "vf_shaders"
            vf_shader_dir.mkdir(exist_ok=True)
            vf_shaders = builder.compile_vf_shaders(dxc_path, vf_shader_dir, mod_dir / "src")
            builder.build_vehicle_framework_dll(built_dll, vf_shaders)
        elif hasattr(builder, "build_outlines_dll"):
            assert dxc_path is not None, "DXC binary is required to compile outlines HLSL shaders"
            out_shader_dir = work_dir / "outlines_shaders"
            out_shader_dir.mkdir(exist_ok=True)
            out_shaders = builder.compile_outline_shaders(dxc_path, out_shader_dir, mod_dir / "shaders")
            builder.build_outlines_dll(built_dll, out_shaders)
        elif hasattr(builder, "build_dlss_dll"):
            if shaders is not None:
                dlss_shaders = shaders
            else:
                assert dxc_path is not None, "DXC binary or --shader-dir is required to compile dlss HLSL shaders"
                dlss_shader_dir = work_dir / "dlss_shaders"
                dlss_shader_dir.mkdir(exist_ok=True)
                dlss_shaders = builder.compile_motion_shaders(dxc_path, dlss_shader_dir, mod_dir / "src")
            builder.build_dlss_dll(built_dll, dlss_shaders)
        elif hasattr(builder, "build_fsr_dll"):
            # Compile mods/fsr/src/*.hlsl independently — never feed mods/dlss/src/ DXILs into FSR.
            if dxc_path is not None:
                fsr_shader_dir = work_dir / "fsr_shaders"
                fsr_shader_dir.mkdir(exist_ok=True)
                fsr_shaders = builder.compile_motion_shaders(dxc_path, fsr_shader_dir, mod_dir / "src")
            else:
                assert shaders is not None, "DXC binary or --shader-dir is required to build fsr plugin"
                fsr_shaders = shaders
            builder.build_fsr_dll(built_dll, fsr_shaders)
        else:
            raise ValueError(f"Unsupported DXC plugin builder for {spec.slug}")
    else:
        builder.build_plugin_dll(built_dll)
    verify_win64_dll(built_dll)

    entries: dict[str, tuple[bytes, int]] = {
        "mod.json": manifest_entry,
        dll_name: (built_dll.read_bytes(), 0o644),
        "build.py": read_entry(mod_dir / "build.py"),
        "README.md": read_entry(mod_dir / "README.md"),
        "PROVENANCE.md": read_entry(ROOT / "PROVENANCE.md"),
        "vendored/THIRD_PARTY_NOTICES.md": read_entry(ROOT / "vendored/THIRD_PARTY_NOTICES.md"),
    }
    entries.update(collect_sdk_headers(ROOT))
    if spec.slug == "qh400-helicopter":
        readme, mode = entries["README.md"]
        readme = readme.replace(
            b"](qh400-showcase.png)",
            b"](https://raw.githubusercontent.com/RaresKeY/dirt-town-mods/main/"
            b"mods/qh400-helicopter/qh400-showcase.png)",
        )
        entries["README.md"] = (readme, mode)
    if spec.slug == "core-optimizations":
        readme, mode = entries["README.md"]
        for image in (
            b"core-optimizations-benchmarks.png", b"tow-chain-benchmarks-v3.png",
            b"tow-chain-benchmarks-v2.png", b"tow-chain-benchmarks.png",
        ):
            readme = readme.replace(
                b"](" + image + b")",
                b"](https://raw.githubusercontent.com/RaresKeY/dirt-town-mods/main/"
                b"mods/core-optimizations/" + image + b")",
            )
        entries["README.md"] = (readme, mode)
    if spec.slug == "multiplayer-optimizations":
        readme, mode = entries["README.md"]
        readme = readme.replace(
            b"](multiplayer-optimizations-benchmarks.png)",
            b"](https://raw.githubusercontent.com/RaresKeY/dirt-town-mods/main/"
            b"mods/multiplayer-optimizations/multiplayer-optimizations-benchmarks.png)",
        )
        entries["README.md"] = (readme, mode)
    if spec.slug == "outlines":
        readme, mode = entries["README.md"]
        readme = readme.replace(
            b"](outlines-benchmarks.png)",
            b"](https://raw.githubusercontent.com/RaresKeY/dirt-town-mods/main/"
            b"mods/outlines/outlines-benchmarks.png)",
        )
        entries["README.md"] = (readme, mode)
    if (mod_dir / "install.py").is_file():
        entries["install.py"] = read_entry(mod_dir / "install.py")
    entries.update(_collect_tree_entries(mod_dir / "src", "src"))
    entries.update(_collect_tree_entries(mod_dir / "shaders", "shaders"))
    file_entries: dict[str, tuple[Path, int]] = {}
    for rel_asset in manifest.get("assets", []):
        asset_path = mod_dir / rel_asset
        file_entries[rel_asset] = (asset_path, stat.S_IMODE(asset_path.stat().st_mode))
    _add_mod_media_entries(mod_dir, manifest, entries)

    dest = out_dir / f"{spec.zip_stem}-{manifest['version']}-b{BUILD_ID}.zip"
    write_zip_with_files(dest, entries, file_entries)
    print(f"Built {dll_name:22s}: {built_dll.stat().st_size:6d} B -> {dest.name} ({dest.stat().st_size} B)")
    return dest


def verify_shader_pack_multi_build_coverage(
    manifest: dict,
    patches: dict[str, bytes],
    *,
    allow_single_build_dev: bool = False,
) -> None:
    """Require a usable stock input for each shipped stem, lane and supported build."""
    sp = manifest.get("shader_pack")
    if not sp or allow_single_build_dev:
        return
    primary = str(manifest.get("steam_build_id", BUILD_ID))
    supported = manifest.get("supported_steam_builds") or [primary]
    receipts = {bid: name for bid, name in KNOWN_STOCK_BUILDS.values()}
    stock = {bid: read_checksums(ROOT / "loader" / receipts[bid]) for bid in map(str, supported) if bid in receipts}
    if set(map(str, supported)) != stock.keys():
        raise ValueError(f"Unknown stock build in {supported}")
    lanes = [sp.get("patches_dir", "patches"), sp.get("clean_patches_dir"), sp.get("procedural_patches_dir")]
    for lane in filter(None, lanes):
        variants: dict[str, set[str]] = {}
        for name, data in patches.items():
            path = PurePosixPath(name)
            if path.parent.as_posix() != lane or path.suffix != ".dxilpatch":
                continue
            match = PATCH_STEM_PATTERN.fullmatch(path.stem)
            if not match:
                raise ValueError(f"Invalid shader patch name {name}")
            variants.setdefault(match[1], set()).add(str(inspect_dxil_patch(data)["stock_sha256"]))
        if not variants:
            raise ValueError(f"Missing shader patches under {lane}")
        for stem, digests in variants.items():
            for bid, files in stock.items():
                expected = files.get(f"shaders/{stem}.dxil")
                if expected is None and stem in OPTIONAL_BUILD_MISSING_SHADERS.get(bid, ()):
                    continue
                if expected not in digests:
                    raise ValueError(f"{manifest['id']}: no {lane}/{stem} patch matches stock build {bid}")


def build_shader_pack_zip(
    spec: ShaderPackReleaseSpec,
    stock_shaders_dir: Path,
    materials_build_dir: Path,
    out_dir: Path,
    work_dir: Path,
    legacy_builds: list[tuple[str, Path, Path]] | None = None,
    *,
    allow_single_build_dev: bool = False,
    dxc_path: Path | None = None,
) -> Path:
    mod_dir = ROOT / "mods" / spec.slug
    manifest, manifest_entry = read_release_manifest(mod_dir / "mod.json")
    builder = _load_module(f"dt_build_{spec.slug.replace('-', '_')}", mod_dir / "build.py")
    stage = work_dir / spec.slug
    stage.mkdir(parents=True, exist_ok=True)

    src_pack = materials_build_dir / spec.source_subdir
    if spec.has_atlas:
        patch_files, atlas_path = builder.build_shader_pack(stock_shaders_dir, src_pack, stage)
    else:
        patch_files = builder.build_shader_pack(stock_shaders_dir, src_pack / "shaders", stage)
        atlas_path = None

    entries: dict[str, tuple[bytes, int]] = {
        "mod.json": manifest_entry,
        "dxilpatch.py": read_entry(ROOT / "loader/dxilpatch.py"),
        "build.py": read_entry(mod_dir / "build.py"),
        "README.md": read_entry(mod_dir / "README.md"),
        "PROVENANCE.md": read_entry(ROOT / "PROVENANCE.md"),
        "vendored/THIRD_PARTY_NOTICES.md": read_entry(ROOT / "vendored/THIRD_PARTY_NOTICES.md"),
    }
    if (mod_dir / "mod.toml").is_file():
        entries["mod.toml"] = read_entry(mod_dir / "mod.toml")
    if (mod_dir / "install.py").is_file():
        entries["install.py"] = read_entry(mod_dir / "install.py")
    if spec.has_plugin:
        dll_name = manifest["plugin"]["dll"]
        built_dll = work_dir / spec.slug / dll_name
        build_sig = inspect.signature(builder.build_plugin_dll)
        if "dxc" in build_sig.parameters:
            builder.build_plugin_dll(built_dll, dxc=dxc_path)
        else:
            builder.build_plugin_dll(built_dll)
        verify_win64_dll(built_dll)
        entries[dll_name] = (built_dll.read_bytes(), 0o644)
        entries.update(collect_sdk_headers(ROOT))
        entries.update(_collect_tree_entries(mod_dir / "src", "src"))
        entries.update(_collect_tree_entries(mod_dir / "shaders", "shaders"))

    sp_cfg = manifest.get("shader_pack") or {}
    patches_rel = str(sp_cfg.get("patches_dir") or "patches").strip("/")
    clean_rel = str(sp_cfg.get("clean_patches_dir") or "clean_patches").strip("/")
    proc_rel = str(sp_cfg.get("procedural_patches_dir") or "patches_procedural").strip("/")
    presets_rel = str(sp_cfg.get("presets_dir") or spec.presets_dir or "").strip("/")

    def _resolve_clean_src(base_mat_dir: Path, pack_root: Path) -> Path:
        assert spec.clean_subdir is not None
        for cand in (
            pack_root / "shaders_clean",
            base_mat_dir / spec.clean_subdir / "shaders",
            base_mat_dir / spec.clean_subdir,
        ):
            if cand.is_dir():
                return cand
        return pack_root / "shaders_clean"

    def _resolve_proc_src(base_mat_dir: Path, pack_root: Path) -> Path:
        assert spec.procedural_subdir is not None
        for cand in (
            pack_root / "shaders_procedural",
            base_mat_dir / spec.procedural_subdir / "shaders",
            base_mat_dir / spec.procedural_subdir,
        ):
            if cand.is_dir():
                return cand
        return base_mat_dir / spec.procedural_subdir / "shaders"

    primary_by_stem: dict[str, bytes] = {}
    for pfile in patch_files:
        data = pfile.read_bytes()
        entries[f"{patches_rel}/{pfile.name}"] = (data, 0o644)
        primary_by_stem[pfile.stem] = data

    clean_by_stem: dict[str, bytes] = {}
    if spec.clean_subdir:
        clean_stage = stage / "clean"
        clean_stage.mkdir(parents=True, exist_ok=True)
        clean_src = _resolve_clean_src(materials_build_dir, src_pack)
        clean_files = builder.build_clean_patches(stock_shaders_dir, clean_src, clean_stage)
        for pfile in clean_files:
            data = pfile.read_bytes()
            entries[f"{clean_rel}/{pfile.name}"] = (data, 0o644)
            clean_by_stem[pfile.stem] = data

    proc_by_stem: dict[str, bytes] = {}
    if spec.procedural_subdir:
        proc_stage = stage / "procedural"
        proc_stage.mkdir(parents=True, exist_ok=True)
        proc_src = _resolve_proc_src(materials_build_dir, src_pack)
        proc_files = builder.build_procedural_patches(stock_shaders_dir, proc_src, proc_stage)
        for pfile in proc_files:
            data = pfile.read_bytes()
            entries[f"{proc_rel}/{pfile.name}"] = (data, 0o644)
            proc_by_stem[pfile.stem] = data

    if presets_rel:
        presets_src = mod_dir / presets_rel
        if not presets_src.is_dir() or presets_src.is_symlink():
            raise FileNotFoundError(f"Missing declared presets directory: {presets_src}")
        for preset_file in sorted(presets_src.glob("*.toml")):
            if preset_file.is_file() and not preset_file.is_symlink():
                entries[f"{presets_rel}/{preset_file.name}"] = (preset_file.read_bytes(), 0o644)

    # Include build-specific .dxilpatch deltas only for shaders whose stock bytecode differs on legacy builds.
    legacy_added = 0
    for legacy_bid, legacy_stock_dir, legacy_mat_dir in (legacy_builds or []):
        legacy_stage = work_dir / f"{spec.slug}-{legacy_bid}"
        legacy_stage.mkdir(parents=True, exist_ok=True)
        legacy_pack = legacy_mat_dir / spec.source_subdir
        if spec.has_atlas:
            legacy_patches, _ = builder.build_shader_pack(legacy_stock_dir, legacy_pack, legacy_stage)
        else:
            legacy_patches = builder.build_shader_pack(legacy_stock_dir, legacy_pack / "shaders", legacy_stage)
        for pfile in legacy_patches:
            data = pfile.read_bytes()
            if primary_by_stem.get(pfile.stem) != data:
                entries[f"{patches_rel}/{pfile.stem}.{legacy_bid}.dxilpatch"] = (data, 0o644)
                legacy_added += 1
        if spec.clean_subdir:
            legacy_clean_stage = legacy_stage / "clean"
            legacy_clean_stage.mkdir(parents=True, exist_ok=True)
            legacy_clean_src = _resolve_clean_src(legacy_mat_dir, legacy_pack)
            legacy_clean_patches = builder.build_clean_patches(legacy_stock_dir, legacy_clean_src, legacy_clean_stage)
            for pfile in legacy_clean_patches:
                data = pfile.read_bytes()
                if clean_by_stem.get(pfile.stem) != data:
                    entries[f"{clean_rel}/{pfile.stem}.{legacy_bid}.dxilpatch"] = (data, 0o644)
                    legacy_added += 1
        if spec.procedural_subdir:
            legacy_proc_stage = legacy_stage / "procedural"
            legacy_proc_stage.mkdir(parents=True, exist_ok=True)
            legacy_proc_src = _resolve_proc_src(legacy_mat_dir, legacy_pack)
            legacy_proc_patches = builder.build_procedural_patches(legacy_stock_dir, legacy_proc_src, legacy_proc_stage)
            for pfile in legacy_proc_patches:
                data = pfile.read_bytes()
                if proc_by_stem.get(pfile.stem) != data:
                    entries[f"{proc_rel}/{pfile.stem}.{legacy_bid}.dxilpatch"] = (data, 0o644)
                    legacy_added += 1

    verify_shader_pack_multi_build_coverage(
        manifest,
        {n: data for n, (data, _) in entries.items() if n.endswith(".dxilpatch")},
        allow_single_build_dev=allow_single_build_dev,
    )
    _add_mod_media_entries(mod_dir, manifest, entries)

    file_entries: dict[str, tuple[Path, int]] = {}
    if atlas_path is not None:
        file_entries["materials.dtmat"] = (atlas_path, 0o644)
    for rel_asset in manifest.get("assets", []):
        asset_path = mod_dir / rel_asset
        file_entries[rel_asset] = (asset_path, stat.S_IMODE(asset_path.stat().st_mode))

    dest = out_dir / f"{spec.zip_stem}-{manifest['version']}-b{BUILD_ID}.zip"
    write_zip_with_files(dest, entries, file_entries)
    clean_txt = f" + {len(clean_by_stem)} clean" if clean_by_stem else ""
    proc_txt = f" + {len(proc_by_stem)} procedural" if proc_by_stem else ""
    extra = f" (+{legacy_added} legacy)" if legacy_added else ""
    print(f"Built {spec.slug:22s}: {len(patch_files):2d} patches{clean_txt}{proc_txt}{extra} -> {dest.name} ({dest.stat().st_size} B)")
    return dest


def copy_verified_prebuilt_shader_pack(
    spec: ShaderPackReleaseSpec,
    prebuilt_dir: Path,
    out_dir: Path,
    *,
    allow_single_build_dev: bool = False,
) -> Path:
    """Verify SHA256SUMS, manifest, and multi-build .dxilpatch coverage of a prebuilt shader-pack ZIP and copy it."""
    manifest, _ = read_release_manifest(ROOT / "mods" / spec.slug / "mod.json")
    expected_name = f"{spec.zip_stem}-{manifest['version']}-b{BUILD_ID}.zip"
    src_zip = prebuilt_dir / expected_name
    if not src_zip.is_file():
        raise FileNotFoundError(f"Prebuilt shader-pack ZIP not found: {src_zip}")
    with zipfile.ZipFile(src_zip, "r") as zf:
        if "SHA256SUMS" not in zf.namelist() or "mod.json" not in zf.namelist():
            raise ValueError(f"Prebuilt shader-pack ZIP missing SHA256SUMS or mod.json: {src_zip}")
        pkg_manifest = parse_native_manifest_json(zf.read("mod.json").decode("utf-8"), src_zip)
        manifest_defaults = {
            "id": None, "version": None, "shader_pack": None, "supported_steam_builds": None, "steam_build_id": None,
            "requires": [], "requires_versions": {}, "provides_services": {}, "requires_services": {},
        }
        for key, default in manifest_defaults.items():
            if pkg_manifest.get(key, default) != manifest.get(key, default):
                raise ValueError(f"Prebuilt shader-pack ZIP manifest mismatch for {key} in {src_zip}")
        _validate_release_dependencies(pkg_manifest, src_zip)
        verify_shader_pack_multi_build_coverage(
            manifest,
            {n: zf.read(n) for n in zf.namelist() if n.endswith(".dxilpatch")},
            allow_single_build_dev=allow_single_build_dev,
        )
        sums: dict[str, str] = {}
        for line in zf.read("SHA256SUMS").decode("utf-8").splitlines():
            if not line.strip():
                continue
            digest, rel = line.split("  ", 1)
            if rel in sums:
                raise ValueError(f"Duplicate checksum entry in {src_zip.name}: {rel}")
            sums[rel] = digest
        members = [info.filename for info in zf.infolist() if not info.is_dir() and info.filename != "SHA256SUMS"]
        if set(members) != sums.keys() or len(members) != len(sums):
            raise ValueError(f"Incomplete or ambiguous SHA256SUMS in {src_zip.name}")
        for rel, expected in sums.items():
            h = hashlib.sha256()
            with zf.open(rel, "r") as stream:
                while True:
                    chunk = stream.read(4 * 1024 * 1024)
                    if not chunk:
                        break
                    h.update(chunk)
            if h.hexdigest() != expected:
                raise ValueError(f"Prebuilt shader-pack checksum mismatch for {rel} in {src_zip}")
    dest = out_dir / expected_name
    if src_zip.resolve() != dest.resolve():
        shutil.copy2(src_zip, dest)
    print(f"Verified prebuilt {spec.slug:22s} -> {dest.name} ({dest.stat().st_size} B)")
    return dest


def _share_bundle_gallery_images(manifest: dict, sums: dict[str, str]) -> set[str]:
    """Point comparisons at identical, verified gallery PNGs in the same bundle directory."""
    media = manifest.get("media") or {}
    shots = {}
    for entry in media.get("gallery") or []:
        name = entry if isinstance(entry, str) else entry.get("path")
        if name in sums and name.startswith("media/") and name.lower().endswith(".png"):
            shots.setdefault(sums[name], name)
    replaced = set()
    for pair in media.get("comparisons") or []:
        name = pair.get("after")
        if name not in sums or not name.startswith("media/") or not name.lower().endswith(".png"):
            continue
        shot = shots.get(sums[name])
        if shot and shot != name:
            pair["after"] = shot
            replaced.add(name)
    # A cover, runtime asset or another comparison may still refer to the old path.
    remaining = json.dumps(manifest)
    return {name for name in replaced if json.dumps(name) not in remaining}


def stage_mod_zips_for_bundle(
    mod_zips: list[Path],
    stage_root: Path,
    *,
    exclude_mod_ids: frozenset[str] | set[str] | tuple[str, ...] | None = None,
) -> tuple[dict[str, tuple[bytes, int]], dict[str, tuple[Path, int]], list[tuple[str, str]]]:
    """Validate and unpack standalone mod ZIPs into clean mods/<id>/ bundle entries.

    When `exclude_mod_ids` is None and `visual-overhaul` is present among `mod_zips`,
    superseded standalone packs (`BUNDLE_SUPERSEDED_BY_VISUAL_OVERHAUL`) are excluded
    from the bundle while remaining published as lighter standalone release ZIPs.
    """
    mem_entries: dict[str, tuple[bytes, int]] = {}
    file_entries: dict[str, tuple[Path, int]] = {}
    bundled_mods: list[tuple[str, str]] = []
    candidates: list[tuple[Path, str, str]] = []
    seen_ids: set[str] = set()

    for zip_path in mod_zips:
        with zipfile.ZipFile(zip_path, "r") as zf:
            names = [info.filename for info in zf.infolist() if not info.is_dir()]
            if "mod.json" not in names:
                raise ValueError(f"Mod ZIP missing mod.json: {zip_path}")
            raw_manifest = json.loads(zf.read("mod.json").decode("utf-8"))
            mod_id = str(raw_manifest["id"])
            mod_name = str(raw_manifest.get("name", mod_id))
            if mod_id in seen_ids:
                raise ValueError(f"Duplicate mod id in bundle: {mod_id}")
            seen_ids.add(mod_id)
            candidates.append((zip_path, mod_id, mod_name))

    if exclude_mod_ids is None:
        effective_excludes = (
            BUNDLE_SUPERSEDED_BY_VISUAL_OVERHAUL if "visual-overhaul" in seen_ids else frozenset()
        )
    else:
        effective_excludes = frozenset(exclude_mod_ids)

    for zip_path, mod_id, mod_name in candidates:
        # Nexus file 630 is on hold. Never include it in either distribution bundle.
        if mod_id in HELD_RELEASE_MOD_IDS or mod_id in effective_excludes:
            continue
        with zipfile.ZipFile(zip_path, "r") as zf:
            mod_stage = stage_root / mod_id
            mod_stage.mkdir(parents=True, exist_ok=True)
            for info in zf.infolist():
                if info.is_dir():
                    continue
                rel = PurePosixPath(info.filename)
                if rel.is_absolute() or ".." in rel.parts or not rel.parts:
                    raise ValueError(f"Unsafe member path {info.filename!r} in {zip_path}")
                if rel.name.lower() in FORBIDDEN_BUNDLE_BASENAMES:
                    raise ValueError(f"Forbidden vendor or stock binary in {zip_path}: {info.filename}")
                out_path = mod_stage / rel
                out_path.parent.mkdir(parents=True, exist_ok=True)
                with zf.open(info, "r") as src, out_path.open("wb") as dst:
                    first = src.read(8)
                    if any(first.startswith(magic) for magic in NESTED_ARCHIVE_MAGICS):
                        raise ValueError(f"Nested archive rejected in bundle: {zip_path}:{info.filename}")
                    dst.write(first)
                    shutil.copyfileobj(src, dst, length=4 * 1024 * 1024)

            sums = {}
            if (mod_stage / "SHA256SUMS").is_file():
                sums = read_checksums(mod_stage / "SHA256SUMS")
                for rel_name, expected in sums.items():
                    target = mod_stage / rel_name
                    if not target.is_file() or sha256_file_stream(target) != expected:
                        raise ValueError(f"Checksum mismatch for {rel_name} in {zip_path}")

            # Validate manifest, Win64 DLL / assets / shader pack structure via the real loader.
            load_mod_manifest(mod_stage)
            manifest = parse_native_manifest_json((mod_stage / "mod.json").read_text(encoding="utf-8"), zip_path)
            shared_images = _share_bundle_gallery_images(manifest, sums)

            for path in sorted(mod_stage.rglob("*")):
                if not path.is_file():
                    continue
                rel = PurePosixPath(path.relative_to(mod_stage).as_posix())
                if rel.parts[0] in BUNDLE_SKIP_TOP_LEVEL or str(rel) in shared_images:
                    continue
                bundle_name = f"mods/{mod_id}/{rel.as_posix()}"
                mode = 0o644
                if shared_images and str(rel) == "mod.json":
                    data = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
                    mem_entries[bundle_name] = (data, mode)
                elif path.stat().st_size > 4 * 1024 * 1024:
                    file_entries[bundle_name] = (path, mode)
                else:
                    mem_entries[bundle_name] = (path.read_bytes(), mode)

            bundled_mods.append((mod_id, mod_name))

    bundled_mods.sort(key=lambda item: (item[1].lower(), item[0]))
    return mem_entries, file_entries, bundled_mods


def build_all_mods_bundle_zip(
    out_dir: Path,
    host_dll: Path,
    mod_zips: list[Path],
    work_dir: Path,
    *,
    version: str = VERSION,
    exclude_mod_ids: frozenset[str] | set[str] | tuple[str, ...] | None = None,
    dll_catalog: bytes | None = None,
) -> tuple[Path, dict[str, tuple[bytes, int]], dict[str, tuple[Path, int]], list[tuple[str, str]]]:
    """Build cross-platform all-in-one loader + all-mods ZIP (mods pre-staged in mods/<id>/)."""
    verify_win64_dll(host_dll)
    mod_mem, mod_files, bundled_mods = stage_mod_zips_for_bundle(
        mod_zips, work_dir / "bundle_stage", exclude_mod_ids=exclude_mod_ids
    )

    entries: dict[str, tuple[bytes, int]] = {}
    loader_dir = ROOT / "loader"
    for name in (
        "ui.py",
        "ui_pack_qt.py",
        "archive_reader.py",
        "backup_restore.py",
        "core.py",
        "deployment_journal.py",
        "diagnostics.py",
        "dxilpatch.py",
        "install_inventory.py",
        "library.py",
        "main.py",
        "native-hook-catalog.json",
        "native_hooks.py",
        "package_check.py",
        "packs.py",
        "provider_paths.py",
        "revisions.py",
        "save_sets.py",
        "saves.py",
        "steam.py",
        "theme.py",
        "updates.py",
        "verify.py",
        "win_dnd.py",
        "ui_tk.py",
        "ui_pack_tk.py",
        *sorted({manifest for _, manifest in KNOWN_STOCK_BUILDS.values()}),
    ):
        entries[f"loader/{name}"] = read_entry(loader_dir / name)
    entries["loader/first-party-dlls.sha256"] = (dll_catalog if dll_catalog is not None else (loader_dir / "first-party-dlls.sha256").read_bytes(), 0o644)
    _add_loader_media_entries(loader_dir, entries)
    entries["runtime/version.dll"] = (host_dll.read_bytes(), 0o644)
    entries.update(collect_sdk_headers(ROOT))

    cmd_data = (
        "@echo off\r\n"
        "setlocal\r\n"
        'cd /d "%~dp0"\r\n'
        'if "%~1"=="" goto run_normal\r\n'
        'if /i "%~x1"==".zip" goto run_open\r\n'
        'if /i "%~x1"==".7z" goto run_open\r\n'
        'if /i "%~x1"==".rar" goto run_open\r\n'
        'if /i "%~x1"==".json" goto run_open\r\n'
        "goto run_normal\r\n"
        ":run_open\r\n"
        "where py >nul 2>nul\r\n"
        "if %errorlevel%==0 goto py_open\r\n"
        "where python >nul 2>nul\r\n"
        "if %errorlevel%==0 goto python_open\r\n"
        "goto missing\r\n"
        ":py_open\r\n"
        "py -3 loader\\main.py --open %*\r\n"
        "exit /b %errorlevel%\r\n"
        ":python_open\r\n"
        "python loader\\main.py --open %*\r\n"
        "exit /b %errorlevel%\r\n"
        ":run_normal\r\n"
        "where py >nul 2>nul\r\n"
        "if %errorlevel%==0 goto py_normal\r\n"
        "where python >nul 2>nul\r\n"
        "if %errorlevel%==0 goto python_normal\r\n"
        "goto missing\r\n"
        ":py_normal\r\n"
        "py -3 loader\\main.py %*\r\n"
        "exit /b %errorlevel%\r\n"
        ":python_normal\r\n"
        "python loader\\main.py %*\r\n"
        "exit /b %errorlevel%\r\n"
        ":missing\r\n"
        "echo Dirt Town Native Mod Loader requires Python 3.10 or later.\r\n"
        "echo Or download the Windows Portable All-in-One Bundle ZIP which needs no Python installation.\r\n"
        "pause\r\n"
        "exit /b 1\r\n"
    ).encode("utf-8")
    entries["Start Loader.sh"] = (linux_launcher(), 0o755)
    entries["Start Loader.cmd"] = (cmd_data, 0o644)
    for doc in ("README.md", "PROVENANCE.md", "vendored/THIRD_PARTY_NOTICES.md"):
        entries[doc] = read_entry(ROOT / doc)
    entries.update(mod_mem)

    dest = out_dir / f"dirt-town-all-mods-bundle-{version}-b{BUILD_ID}.zip"
    write_zip_with_files(dest, entries, mod_files)
    print(f"Built {dest.name} ({dest.stat().st_size} B, {len(bundled_mods)} bundled mods)")
    return dest, mod_mem, mod_files, bundled_mods


def should_build_bundle(*, only: list[str] | None, bundle: bool, no_bundle: bool) -> bool:
    """Full release/pre-release builds always produce All-in-One Bundles unless --no-bundle is explicitly passed."""
    if no_bundle:
        return False
    if bundle:
        return True
    return not only


def check_release_bundle_at_top(
    out_dir: Path,
    *,
    require_windows_bundle: bool = True,
) -> list[str]:
    """Verify All-in-One Bundle ZIP(s) exist, appear in SHA256SUMS, and sort first in GitHub Release downloads."""
    findings: list[str] = []
    release_files = [
        p.name for p in out_dir.iterdir()
        if p.is_file() and (p.suffix.lower() == ".zip" or p.name == "SHA256SUMS")
    ]
    zips = sorted(n for n in release_files if n.lower().endswith(".zip"))
    if not zips:
        return [f"{out_dir}: no release .zip files found"]

    # GitHub Releases orders assets case-insensitively A-Z.
    sorted_assets = sorted(release_files, key=lambda name: (name.casefold(), name))
    win_bundles = [
        n for n in sorted_assets
        if n.startswith("dirt-town-all-mods-bundle-") and n.endswith("-windows-x64.zip")
    ]
    cross_bundles = [
        n for n in sorted_assets
        if n.startswith("dirt-town-all-mods-bundle-") and n.endswith(".zip") and not n.endswith("-windows-x64.zip")
    ]

    if len(cross_bundles) != 1:
        findings.append(
            f"{out_dir}: expected exactly 1 cross-platform All-in-One Bundle "
            f"(dirt-town-all-mods-bundle-*-b*.zip), found {len(cross_bundles)}"
        )
    if require_windows_bundle:
        if len(win_bundles) != 1:
            findings.append(
                f"{out_dir}: expected exactly 1 Windows x64 All-in-One Bundle "
                f"(dirt-town-all-mods-bundle-*-b*-windows-x64.zip), found {len(win_bundles)}"
            )
    elif len(win_bundles) > 1:
        findings.append(
            f"{out_dir}: expected at most 1 Windows x64 All-in-One Bundle, found {len(win_bundles)}"
        )

    expected_top: list[str] = []
    if len(win_bundles) == 1:
        expected_top.append(win_bundles[0])
    if len(cross_bundles) == 1:
        expected_top.append(cross_bundles[0])

    if expected_top and sorted_assets[: len(expected_top)] != expected_top:
        findings.append(
            f"{out_dir}: All-in-One Bundle(s) must sort at the very top of release downloads; "
            f"expected top {expected_top}, actual top {sorted_assets[: max(len(expected_top), 2)]}"
        )

    sums_path = out_dir / "SHA256SUMS"
    if not sums_path.is_file():
        findings.append(f"{out_dir}: missing SHA256SUMS manifest")
    else:
        listed: set[str] = set()
        for raw_line in sums_path.read_text(encoding="utf-8").splitlines():
            line = raw_line.strip()
            if not line:
                continue
            parts = line.split("  ", 1)
            if len(parts) != 2 or len(parts[0]) != 64:
                findings.append(f"{out_dir}: malformed SHA256SUMS line {raw_line!r}")
                continue
            listed.add(parts[1])
        missing_in_sums = sorted(set(zips) - listed)
        extra_in_sums = sorted(listed - set(zips))
        if missing_in_sums:
            findings.append(f"{out_dir}: SHA256SUMS missing release archive(s): {', '.join(missing_in_sums)}")
        if extra_in_sums:
            findings.append(f"{out_dir}: SHA256SUMS lists absent archive(s): {', '.join(extra_in_sums)}")

    return findings


def verify_release_bundle_at_top(
    out_dir: Path,
    *,
    require_windows_bundle: bool = True,
) -> None:
    """Fail closed if All-in-One Bundle archives are missing or do not sort first in release downloads."""
    findings = check_release_bundle_at_top(out_dir, require_windows_bundle=require_windows_bundle)
    if findings:
        raise ValueError("Release bundle-at-top rule violated:\n  - " + "\n  - ".join(findings))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dxc", type=Path, help="Path to DXC v1.10.2611 binary (required for DLSS/FSR/QH-400 plugins)")
    parser.add_argument("--shader-dir", type=Path, help="Directory containing precompiled motion DXIL shaders")
    parser.add_argument("--stock-shaders", type=Path, help="Local stock Dirt Town shaders/ dir (for shader-pack deltas)")
    parser.add_argument("--materials-build", type=Path, help="Built shader/atlas packs dir containing shaders-v2, textures-v2, combined-v2")
    parser.add_argument("--prebuilt-shader-packs", type=Path, help="Directory of already-built verified dual-build shader-pack ZIPs")
    parser.add_argument(
        "--legacy-materials", nargs=3, action="append", metavar=("BUILD_ID", "STOCK_SHADERS", "MATERIALS_BUILD"),
        help="Optional legacy build stock shaders + materials build for backwards-compatible .dxilpatch deltas",
    )
    parser.add_argument(
        "--legacy-heavy-shaders", nargs=3, action="append", metavar=("BUILD_ID", "STOCK_SHADERS", "MATERIALS_BUILD"),
        help="Optional legacy build stock shaders + build dir override for heavy-shaders .dxilpatch deltas",
    )
    parser.add_argument(
        "--legacy-visual-overhaul", nargs=3, action="append", metavar=("BUILD_ID", "STOCK_SHADERS", "MATERIALS_BUILD"),
        help="Optional legacy build stock shaders + build dir override for visual-overhaul .dxilpatch deltas",
    )
    parser.add_argument(
        "--allow-single-build-dev", action="store_true",
        help="Allow packaging a multi-build shader pack without legacy .dxilpatch coverage (dev previews only)",
    )
    parser.add_argument("--source-revision", help="Optional git commit hash linked in Runtime Only README.md")
    parser.add_argument("--release-version", default=VERSION, help=f"Release version label (default {VERSION})")
    parser.add_argument("--host-dll", type=Path, help="Optional prebuilt version.dll (otherwise built via host/build.py)")
    parser.add_argument("--only", action="append", help="Optional plugin or shader-pack slug filter (repeatable)")
    parser.add_argument(
        "--bundle", action="store_true",
        help="Build all-in-one loader + all-mods bundle ZIP(s) (default ON for full release builds; use with --only for partial CI bundles)",
    )
    parser.add_argument(
        "--no-bundle", action="store_true",
        help="Skip all-in-one bundle ZIPs (non-release dev builds only; forbidden for GitHub releases and pre-releases)",
    )
    parser.add_argument("--windows-runtime-input", type=Path, help="Pinned Windows CPython tarball for Windows portable loader/bundle ZIPs")
    parser.add_argument("--windows-runtime-cache", type=Path, help="Cache dir for pinned Windows CPython tarball")
    parser.add_argument("--fetch-windows-runtime", action="store_true", help="Download pinned Windows CPython tarball if missing from cache")
    parser.add_argument("--out", type=Path, required=True, help="Output directory for release ZIPs and SHA256SUMS")
    args = parser.parse_args()
    if args.bundle and args.no_bundle:
        parser.error("Cannot pass both --bundle and --no-bundle")
    build_bundle = should_build_bundle(only=args.only, bundle=args.bundle, no_bundle=args.no_bundle)

    plugins, shader_packs = discover_release_specs(ROOT)
    only_set = set(args.only) if args.only else None
    if only_set:
        unavailable = only_set - {s.slug for s in (*plugins, *shader_packs)}
        if unavailable:
            parser.error(f"Unknown or held release targets: {', '.join(sorted(unavailable))}")
    selected = plugins if not only_set else tuple(p for p in plugins if p.slug in only_set)
    selected_packs: tuple[ShaderPackReleaseSpec, ...] = ()
    if args.materials_build or args.prebuilt_shader_packs or (only_set and any(sp.slug in only_set for sp in shader_packs)):
        if not args.prebuilt_shader_packs and (not args.stock_shaders or not args.materials_build):
            parser.error("Provide --prebuilt-shader-packs or both --stock-shaders and --materials-build for shader packs")
        selected_packs = shader_packs if not only_set else tuple(sp for sp in shader_packs if sp.slug in only_set)

    if any(p.needs_dxc for p in selected) and not args.dxc and not args.shader_dir:
        parser.error("Provide --dxc or --shader-dir when building DXC-dependent plugins")

    dxc_resolved = args.dxc.expanduser().resolve() if args.dxc else None
    dxc_only_slugs = [
        p.slug for p in selected if p.needs_dxc and p.slug not in {"dlss", "fsr"}
    ] + [
        sp.slug for sp in selected_packs if sp.needs_dxc and not args.prebuilt_shader_packs
    ]
    if dxc_only_slugs and dxc_resolved is None:
        parser.error(f"Provide --dxc when building: {', '.join(dxc_only_slugs)}")
    if {"dlss", "fsr"} <= {p.slug for p in selected} and dxc_resolved is None:
        parser.error("Provide --dxc when building both dlss and fsr plugins (their motion HLSL shaders differ)")

    out_dir = args.out.expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    rel_ver = args.release_version

    with tempfile.TemporaryDirectory(prefix="dt-release-") as td:
        work = Path(td)
        if args.host_dll:
            host_dll = args.host_dll.expanduser().resolve()
        else:
            host_builder = _load_module("dt_host_build", ROOT / "host/build.py")
            host_dll = host_builder.build_host_dll(work / "version.dll")
        print(f"Built {'version.dll':22s}: {host_dll.stat().st_size:6d} B")

        runtime_zip = build_runtime_only_zip(out_dir, host_dll, source_revision=args.source_revision, version=rel_ver)
        print(f"Built {runtime_zip.name} ({runtime_zip.stat().st_size} B)")

        needs_dlss_shaders = any(p.slug == "dlss" for p in selected)
        needs_prebuilt_motion = any(p.slug in {"dlss", "fsr"} for p in selected) and dxc_resolved is None
        shaders: dict[str, Path] | None = None
        if needs_dlss_shaders and dxc_resolved is not None:
            dlss_mod = _load_module("dt_dlss_shaders", ROOT / "mods/dlss/build.py")
            shader_dir = work / "dlss_shaders"
            shader_dir.mkdir()
            shaders = dlss_mod.compile_motion_shaders(
                dxc_resolved, shader_dir, ROOT / "mods/dlss/src"
            )
        elif needs_prebuilt_motion:
            sd = args.shader_dir.expanduser().resolve()
            shaders = {
                "camera": sd / "camera-motion.dxil",
                "rigid_vs": sd / "rigid-vs.dxil",
                "rigid_ps": sd / "rigid-ps.dxil",
                "skin_vs": sd / "skin-motion.dxil",
            }

        built_mod_zips: list[Path] = []
        for spec in selected:
            built_mod_zips.append(build_plugin_zip(spec, out_dir, work, shaders, dxc_resolved))

        legacy_builds = [
            (bid, Path(stock_dir).expanduser().resolve(), Path(mat_dir).expanduser().resolve())
            for bid, stock_dir, mat_dir in (args.legacy_materials or [])
        ]
        legacy_heavy_builds = [
            (bid, Path(stock_dir).expanduser().resolve(), Path(mat_dir).expanduser().resolve())
            for bid, stock_dir, mat_dir in (args.legacy_heavy_shaders or [])
        ]
        legacy_vo_builds = [
            (bid, Path(stock_dir).expanduser().resolve(), Path(mat_dir).expanduser().resolve())
            for bid, stock_dir, mat_dir in (args.legacy_visual_overhaul or [])
        ]
        for sp_spec in selected_packs:
            if args.prebuilt_shader_packs:
                built_mod_zips.append(
                    copy_verified_prebuilt_shader_pack(
                        sp_spec,
                        args.prebuilt_shader_packs.expanduser().resolve(),
                        out_dir,
                        allow_single_build_dev=args.allow_single_build_dev,
                    )
                )
            else:
                pack_legacy = legacy_builds
                if sp_spec.slug == "visual-overhaul" and legacy_vo_builds:
                    pack_legacy = legacy_vo_builds
                elif sp_spec.slug == "heavy-shaders" and legacy_heavy_builds:
                    pack_legacy = legacy_heavy_builds
                built_mod_zips.append(
                    build_shader_pack_zip(
                        sp_spec,
                        args.stock_shaders.expanduser().resolve(),
                        args.materials_build.expanduser().resolve(),
                        out_dir,
                        work,
                        legacy_builds=pack_legacy,
                        allow_single_build_dev=args.allow_single_build_dev,
                        dxc_path=dxc_resolved,
                    )
                )

        # Extend the offline catalog only with DLLs compiled here from this checkout.
        # Prebuilt shader packs and externally supplied hosts keep their existing trust status.
        pin_lines = set((ROOT / "loader/first-party-dlls.sha256").read_text(encoding="ascii").splitlines())
        if not args.host_dll:
            pin_lines.add(f"{sha256_file_stream(host_dll)}  version.dll")
        for path in built_mod_zips:
            with zipfile.ZipFile(path) as archive:
                meta = json.loads(archive.read("mod.json"))
                dll = meta.get("plugin", {}).get("dll")
                if dll and not (meta.get("shader_pack") and args.prebuilt_shader_packs):
                    digest = hashlib.sha256(archive.read(dll)).hexdigest()
                    pin_lines.add(f"{digest}  {dll}")
        catalog = ("\n".join(sorted(pin_lines)) + "\n").encode("ascii")
        loader_zip = build_loader_zip(out_dir, host_dll, version=rel_ver, dll_catalog=catalog)
        print(f"Built {loader_zip.name} ({loader_zip.stat().st_size} B)")

        win_tarball: Path | None = None
        win_portable_mod = None
        win_lock = None
        if args.windows_runtime_input or args.windows_runtime_cache:
            import build_windows_portable as win_portable_mod  # noqa: E402
            win_lock = win_portable_mod.load_lock()
            win_tarball = win_portable_mod.ensure_input_tarball(
                win_lock,
                args.windows_runtime_input,
                args.windows_runtime_cache,
                args.fetch_windows_runtime,
            )
            win_loader = win_portable_mod.build_portable_zip(win_tarball, host_dll, win_lock, out_dir, version=rel_ver, dll_catalog=catalog)
            print(f"Built {win_loader.name} ({win_loader.stat().st_size} B)")

        if build_bundle:
            _, mod_mem, mod_files, bundled_mods = build_all_mods_bundle_zip(
                out_dir, host_dll, built_mod_zips, work, version=rel_ver, dll_catalog=catalog
            )
            if win_tarball is not None and win_portable_mod is not None and win_lock is not None:
                win_bundle = win_portable_mod.build_portable_zip(
                    win_tarball,
                    host_dll,
                    win_lock,
                    out_dir,
                    dll_catalog=catalog,
                    extra_entries=mod_mem,
                    extra_file_entries=mod_files,
                    dest_name=f"dirt-town-all-mods-bundle-{rel_ver}-b{BUILD_ID}-windows-x64.zip",
                    readme_bytes=win_portable_mod.portable_readme(rel_ver, bundled_mods=bundled_mods),
                    version=rel_ver,
                )
                print(f"Built {win_bundle.name} ({win_bundle.stat().st_size} B, {len(bundled_mods)} bundled mods)")

    sums_lines = []
    for artifact in sorted(out_dir.glob("*.zip")):
        digest = sha256_file_stream(artifact)
        sums_lines.append(f"{digest}  {artifact.name}\n")
    (out_dir / "SHA256SUMS").write_text("".join(sums_lines), encoding="utf-8")
    if build_bundle:
        verify_release_bundle_at_top(out_dir, require_windows_bundle=(win_tarball is not None))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
