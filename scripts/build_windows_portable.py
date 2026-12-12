#!/usr/bin/env python3
"""Build a self-contained portable Windows x64 ZIP of Dirt Town Native Mod Loader.

Bundles a hash-verified standalone Windows CPython + tkinter runtime (unpacked Lib/,
zero nested archives, zero LGPLv3 libraries) and the version.dll runtime plugin host
so Windows users require no Python install and never modify dirttown.exe on disk.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import stat
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "loader"))

from verify import BUILD_ID, KNOWN_STOCK_BUILDS, verify_win64_dll  # noqa: E402

LOCK_PATH = ROOT / "vendored/windows-runtime.lock.json"
VERSION = "0.6.10-rc7"

NESTED_ARCHIVE_MAGICS = (b"PK\x03\x04", b"PK\x05\x06", b"7z\xbc\xaf\x27\x1c", b"\x1f\x8b")
FORBIDDEN_BUNDLE_BASENAMES = frozenset({
    "dirttown.exe",
    "nvngx_dlss.dll",
    "_nvngx.dll",
    "nvngx.dll",
    "amd_fidelityfx_upscaler_dx12.dll",
})


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def load_lock() -> dict:
    lock = json.loads(LOCK_PATH.read_text(encoding="utf-8"))
    if lock.get("schema") != 1:
        raise ValueError(f"Unsupported lockfile schema in {LOCK_PATH}")
    return lock


def ensure_input_tarball(lock: dict, input_path: Path | None, cache_dir: Path | None, fetch: bool) -> Path:
    meta = lock["archive"]
    expected_sha = meta["sha256"]
    expected_bytes = meta["bytes"]

    if input_path is not None:
        tarball = input_path.expanduser().resolve()
        if not tarball.is_file():
            raise ValueError(f"Runtime archive not found: {tarball}")
    else:
        if cache_dir is None:
            raise ValueError("Provide --input PATH or --cache-dir DIR with --fetch")
        tarball = cache_dir.expanduser().resolve() / meta["name"]
        if not tarball.is_file():
            if not fetch:
                raise ValueError(f"Cached runtime archive not found at {tarball}; pass --fetch to download it")
            tarball.parent.mkdir(parents=True, exist_ok=True)
            tmp = tarball.with_suffix(".tmp")
            print(f"Downloading {meta['name']}...", flush=True)
            urllib.request.urlretrieve(meta["url"], tmp)
            tmp.replace(tarball)

    actual_bytes = tarball.stat().st_size
    actual_sha = sha256_file(tarball)
    if actual_bytes != expected_bytes or actual_sha != expected_sha:
        raise ValueError(
            f"Runtime archive verification failed for {tarball.name}: "
            f"expected {expected_bytes} B / {expected_sha}, got {actual_bytes} B / {actual_sha}"
        )
    return tarball


def resolve_host_dll(host_dll: Path | None, work_dir: Path) -> Path:
    if host_dll is not None:
        resolved = host_dll.expanduser().resolve()
        verify_win64_dll(resolved)
        return resolved
    spec = importlib.util.spec_from_file_location("dt_host_build", ROOT / "host/build.py")
    assert spec and spec.loader
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    built = mod.build_host_dll(work_dir / "version.dll")
    verify_win64_dll(built)
    return built


def should_include_runtime_member(name: str, lock: dict) -> bool:
    rel = PurePosixPath(name)
    if rel.is_absolute() or ".." in rel.parts or not rel.parts or rel.parts[0] != "python":
        return False
    posix = rel.as_posix()
    if rel.suffix.lower() in {".dll", ".exe", ".pyd"}:
        return posix in lock["native_members"]
    if "/__pycache__/" in posix or posix.endswith("/__pycache__"):
        return False
    for prefix in lock["exclude_prefixes"]:
        if posix.startswith(prefix):
            return False
    if rel.suffix.lower() in lock["exclude_extensions"]:
        return False
    return True


def linux_launcher() -> bytes:
    return b'#!/usr/bin/env bash\nset -euo pipefail\ncd -- "$(dirname -- "$0")"\nexec python3 loader/main.py "$@"\n'


def portable_cmd_launcher() -> bytes:
    """ComfyUI-style Windows launcher: pythonw.exe for GUI/file-drop, python.exe for CLI."""
    lines = [
        "@echo off",
        "setlocal",
        'cd /d "%~dp0"',
        'if "%~1"=="" goto gui',
        'if /i "%~x1"==".zip" goto open_gui',
        'if /i "%~x1"==".7z" goto open_gui',
        'if /i "%~x1"==".rar" goto open_gui',
        'if /i "%~x1"==".json" goto open_gui',
        'if /i "%~x1"==".dll" goto open_gui',
        'if exist "%~1\\NUL" goto open_gui',
        "goto cli",
        ":gui",
        'if not exist "%~dp0python\\pythonw.exe" goto cli',
        'start "" "%~dp0python\\pythonw.exe" -I "%~dp0loader\\main.py"',
        "exit /b 0",
        ":open_gui",
        'if not exist "%~dp0python\\pythonw.exe" goto open_cli',
        'start "" "%~dp0python\\pythonw.exe" -I "%~dp0loader\\main.py" --open %*',
        "exit /b 0",
        ":open_cli",
        'if not exist "%~dp0python\\python.exe" goto missing',
        '"%~dp0python\\python.exe" -I "%~dp0loader\\main.py" --open %*',
        "exit /b %errorlevel%",
        ":cli",
        'if not exist "%~dp0python\\python.exe" goto missing',
        '"%~dp0python\\python.exe" -I "%~dp0loader\\main.py" %*',
        "exit /b %errorlevel%",
        ":missing",
        "echo Bundled portable Python runtime was not found. Extract the entire ZIP before running.",
        "pause",
        "exit /b 1",
        "",
    ]
    return "\r\n".join(lines).encode("utf-8")


def portable_readme(version: str = VERSION, bundled_mods: list[tuple[str, str]] | None = None) -> bytes:
    launch = [
        "1. Extract the entire ZIP to a new writable folder outside your Steam library.",
        "   When upgrading, close the loader first and keep the old folder separate.",
        "2. Windows x64: Double-click Start Loader.cmd. Python and Tk are included.",
        "   Linux / Steam Deck: Use system Python 3.10+ (python3) with tkinter or",
        "   PySide6 for the desktop app. Open a terminal in the extracted folder and run",
        "   bash 'Start Loader.sh'",
        "   This works even if extraction removed executable permissions.",
        "   Launch via Steam uses xdg-open with a registered Steam URI handler.",
    ]
    cli = [
        '  Windows: "Start Loader.cmd" --help',
        "  Linux: bash 'Start Loader.sh' --help",
    ]
    if bundled_mods:
        header = f"Dirt Town All-in-One Mod Bundle v{version} (Windows x64 and Linux)"
        mod_lines = [f"  - {name} ({mid})" for mid, name in bundled_mods]
        lines = [
            header,
            "=" * len(header),
            "",
            "Includes the portable Dirt Town Native Mod Loader",
            "and current standalone mods pre-staged under mods\\<id>\\.",
            "Never modifies dirttown.exe on disk. Excludes third-party vendor DLLs",
            "and stock game files.",
            "",
            *launch,
            "3. Check every mod you want active simultaneously. Dirt Town Visual",
            "   Overhaul is bundled and enabled by default (starts on the Full Heavy",
            "   preset; lighter in-game presets are available under MOD SETTINGS ->",
            "   VISUAL OVERHAUL, and standalone materials / heavy-shaders ZIPs are",
            "   available separately on the GitHub release page).",
            "   Conflicting or vendor-DLL mods (such as DLSS vs FSR) start unchecked",
            "   so you can choose one cleanly:",
            "   - NVIDIA DLSS / DLAA: supply local nvngx_dlss.dll (see THIRD_PARTY_NOTICES.md)",
            "   - AMD Temporal FSR: supply local amd_fidelityfx_upscaler_dx12.dll",
            "4. Confirm your Steam Dirt Town folder",
            "   and click 'Apply to Steam'.",
            "   - Installs runtime\\version.dll + enabled mods\\<id>\\ + dt_mods.toml.",
            "   - Stock dirttown.exe stays 100% untouched on disk.",
            "   - Click 'Uninstall Host' at any time for clean vanilla.",
            "",
            "Included mods:",
            *mod_lines,
            "",
            "Diagnostics / CLI:",
            *cli,
            "",
            "Bundled Python and Tcl/Tk notices: LICENSES\\PYTHON-LICENSE.txt",
            "and vendored\\THIRD_PARTY_NOTICES.md.",
            "",
        ]
        return "\r\n".join(lines).encode("utf-8")

    lines = [
        f"Dirt Town Native Mod Loader v{version} (Windows x64 and Linux)",
        "=========================================================",
        "",
        "Never modifies dirttown.exe on disk.",
        "",
        *launch,
        "3. Click 'Import Mod / Pack...' and select one or more compatible plugin archives",
        "   (DLSS, FSR, Outlines, Resolution Picker, Tow-Chain Optimization, etc.).",
        "4. Check every mod you want active simultaneously, confirm your Steam Dirt Town",
        "   folder, provide any required local vendor DLL",
        "   (e.g. nvngx_dlss.dll for DLSS or amd_fidelityfx_upscaler_dx12.dll for FSR),",
        "   and click 'Apply to Steam'.",
        "   - Installs runtime\\version.dll + enabled mods\\<id>\\ + dt_mods.toml.",
        "   - Stock dirttown.exe stays 100% untouched on disk.",
        "   - Click 'Uninstall Host' at any time for clean vanilla.",
        "",
        "Diagnostics / CLI:",
        *cli,
        "",
        "Imported mods and settings are stored under:",
        "  Windows: %LOCALAPPDATA%\\DirtTownNativeModLoader",
        "  Linux: $XDG_DATA_HOME/dirt-town-native-mod-loader (defaults to",
        "  ~/.local/share/dirt-town-native-mod-loader)",
        "",
        "Bundled Python and Tcl/Tk notices: LICENSES\\PYTHON-LICENSE.txt",
        "and vendored\\THIRD_PARTY_NOTICES.md.",
        "",
    ]
    return "\r\n".join(lines).encode("utf-8")


def _validate_bundle_member(name: str, head: bytes) -> None:
    rel = PurePosixPath(name)
    if rel.is_absolute() or ".." in rel.parts or not rel.parts:
        raise ValueError(f"Unsafe archive member path: {name}")
    if rel.name.lower() in FORBIDDEN_BUNDLE_BASENAMES:
        raise ValueError(f"Forbidden vendor or stock binary in bundle: {name}")
    for magic in NESTED_ARCHIVE_MAGICS:
        if head.startswith(magic):
            raise ValueError(f"Nested archive leaked into portable bundle: {name}")


def build_portable_zip(
    tarball: Path,
    host_dll: Path,
    lock: dict,
    out_dir: Path,
    *,
    dll_catalog: bytes | None = None,
    extra_entries: dict[str, tuple[bytes, int]] | None = None,
    extra_file_entries: dict[str, tuple[Path, int]] | None = None,
    dest_name: str | None = None,
    readme_bytes: bytes | None = None,
    version: str = VERSION,
) -> Path:
    verify_win64_dll(host_dll)
    entries: dict[str, tuple[bytes, int]] = {}
    file_entries: dict[str, tuple[Path, int]] = {}
    python_license: bytes | None = None

    with tarfile.open(tarball, "r:gz") as tf:
        for member in tf.getmembers():
            if not member.isfile():
                continue
            name = member.name.lstrip("./")
            if not should_include_runtime_member(name, lock):
                continue
            extracted = tf.extractfile(member)
            if extracted is None:
                continue
            data = extracted.read()
            _validate_bundle_member(name, data[:8])
            entries[name] = (data, 0o644)
            if name == "python/LICENSE.txt":
                python_license = data

    required_runtime = (*lock["native_members"], "python/Lib/tkinter/__init__.py")
    missing = [req for req in required_runtime if req not in entries]
    if missing:
        raise ValueError(f"Portable runtime is missing required files: {', '.join(missing)}")
    if python_license is None:
        raise ValueError("Missing python/LICENSE.txt in runtime archive")

    loader_dir = ROOT / "loader"
    for fname in (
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
        entries[f"loader/{fname}"] = ((loader_dir / fname).read_bytes(), 0o644)
    entries["loader/first-party-dlls.sha256"] = (dll_catalog if dll_catalog is not None else (loader_dir / "first-party-dlls.sha256").read_bytes(), 0o644)
    loader_media_dir = loader_dir / "media"
    if loader_media_dir.is_dir() and not loader_media_dir.is_symlink():
        for mfile in sorted(loader_media_dir.iterdir()):
            if mfile.is_file() and not mfile.is_symlink() and mfile.suffix.lower() in {".png", ".jpg", ".jpeg", ".webp", ".gif", ".json"}:
                data = mfile.read_bytes()
                member_name = f"loader/media/{mfile.name}"
                _validate_bundle_member(member_name, data[:8])
                entries[member_name] = (data, 0o644)

    entries["runtime/version.dll"] = (host_dll.read_bytes(), 0o644)
    for hdr in sorted((ROOT / "sdk").glob("*.h")):
        if hdr.is_file() and not hdr.is_symlink():
            entries[f"sdk/{hdr.name}"] = (hdr.read_bytes(), 0o644)
    entries["Start Loader.sh"] = (linux_launcher(), 0o755)
    entries["Start Loader.cmd"] = (portable_cmd_launcher(), 0o644)
    entries["README.txt"] = (readme_bytes if readme_bytes is not None else portable_readme(version), 0o644)
    entries["PROVENANCE.md"] = ((ROOT / "PROVENANCE.md").read_bytes(), 0o644)
    entries["vendored/THIRD_PARTY_NOTICES.md"] = ((ROOT / "vendored/THIRD_PARTY_NOTICES.md").read_bytes(), 0o644)
    entries["LICENSES/PYTHON-LICENSE.txt"] = (python_license, 0o644)
    entries["LICENSES/windows-runtime.lock.json"] = (LOCK_PATH.read_bytes(), 0o644)

    for name, (data, mode) in (extra_entries or {}).items():
        _validate_bundle_member(name, data[:8])
        if name in entries or name in file_entries:
            raise ValueError(f"Duplicate bundle member: {name}")
        entries[name] = (data, mode)
    for name, (fpath, mode) in (extra_file_entries or {}).items():
        with fpath.open("rb") as fh:
            head = fh.read(8)
        _validate_bundle_member(name, head)
        if name in entries or name in file_entries:
            raise ValueError(f"Duplicate bundle member: {name}")
        file_entries[name] = (fpath, mode)

    digests: dict[str, str] = {name: sha256_bytes(data) for name, (data, _) in entries.items()}
    for name, (fpath, _) in file_entries.items():
        digests[name] = sha256_file(fpath)
    sums = "".join(f"{digests[name]}  {name}\n" for name in sorted(digests)).encode("utf-8")
    entries["SHA256SUMS"] = (sums, 0o644)

    out_dir.mkdir(parents=True, exist_ok=True)
    dest = out_dir / (dest_name or f"dirt-town-native-mod-loader-{version}-b{BUILD_ID}-windows-x64.zip")
    all_names = sorted(set(entries) | set(file_entries))
    with zipfile.ZipFile(dest, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for name in all_names:
            if name in entries:
                data, mode = entries[name]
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
    return dest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, help="Path to pre-downloaded pinned CPython .tar.gz")
    parser.add_argument("--cache-dir", type=Path, help="Cache folder for pinned runtime archive")
    parser.add_argument("--fetch", action="store_true", help="Download missing runtime archive and verify SHA-256")
    parser.add_argument("--host-dll", type=Path, help="Path to prebuilt runtime/version.dll (otherwise compiled via host/build.py)")
    parser.add_argument("--out", type=Path, required=True, help="Output folder for Windows portable ZIP")
    args = parser.parse_args()

    lock = load_lock()
    tarball = ensure_input_tarball(lock, args.input, args.cache_dir, args.fetch)
    out_dir = args.out.expanduser().resolve()
    with tempfile.TemporaryDirectory(prefix="dt-win-portable-") as td:
        host_dll = resolve_host_dll(args.host_dll, Path(td))
        dest = build_portable_zip(tarball, host_dll, lock, out_dir)
    digest = sha256_file(dest)
    size_mib = dest.stat().st_size / (1024 * 1024)
    print(f"Built {dest.name}: {size_mib:.2f} MiB ({dest.stat().st_size} bytes)")
    print(f"SHA-256: {digest}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
