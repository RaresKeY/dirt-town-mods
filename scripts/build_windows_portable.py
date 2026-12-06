#!/usr/bin/env python3
"""Build a self-contained portable Windows x64 ZIP of Dirt Town Native Mod Loader (v0.2.0).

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

from verify import BUILD_ID, verify_win64_dll  # noqa: E402

LOCK_PATH = ROOT / "vendored/windows-runtime.lock.json"
VERSION = "0.3.0"

NESTED_ARCHIVE_MAGICS = (b"PK\x03\x04", b"PK\x05\x06", b"7z\xbc\xaf\x27\x1c", b"\x1f\x8b")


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
    if "/__pycache__/" in posix or posix.endswith("/__pycache__"):
        return False
    for prefix in lock["exclude_prefixes"]:
        if posix.startswith(prefix):
            return False
    if posix in lock["exclude_files"]:
        return False
    if rel.suffix.lower() in lock["exclude_extensions"]:
        return False
    return True


def portable_cmd_launcher() -> bytes:
    """ComfyUI-style Windows launcher: uses bundled isolated pythonw.exe for GUI, python.exe for CLI."""
    lines = [
        "@echo off",
        "setlocal",
        'cd /d "%~dp0"',
        'if "%~1"=="" (',
        '    if exist "%~dp0python\\pythonw.exe" (',
        '        start "" "%~dp0python\\pythonw.exe" -I "%~dp0loader\\main.py"',
        "        exit /b 0",
        "    )",
        ")",
        'if exist "%~dp0python\\python.exe" (',
        '    "%~dp0python\\python.exe" -I "%~dp0loader\\main.py" %*',
        "    exit /b %errorlevel%",
        ")",
        "echo Bundled portable Python runtime was not found. Extract the entire ZIP before running.",
        "pause",
        "exit /b 1",
        "",
    ]
    return "\r\n".join(lines).encode("utf-8")


def portable_readme() -> bytes:
    lines = [
        "Dirt Town Native Mod Loader v0.3.0 (Windows x64 Portable)",
        "=========================================================",
        "",
        "No Python installation required. Never modifies dirttown.exe on disk.",
        "",
        "1. Extract this ENTIRE ZIP to a folder outside your Steam library",
        "   (for example: C:\\Tools\\DirtTownModLoader).",
        "2. Double-click Start Loader.cmd.",
        "3. Click 'Import Mod ZIP...' and select one or more compatible plugin archives",
        "   (DLSS, FSR, Outlines, Resolution Picker, Tow-Chain Optimization, etc.).",
        "4. Check every mod you want active simultaneously, confirm your Steam Dirt Town",
        "   folder (Build 27140130), provide any required local vendor DLL",
        "   (e.g. nvngx_dlss.dll for DLSS or amd_fidelityfx_upscaler_dx12.dll for FSR),",
        "   and click 'Apply to Steam'.",
        "   - Installs runtime\\version.dll + enabled mods\\<id>\\ + dt_mods.toml.",
        "   - Stock dirttown.exe stays 100% untouched on disk.",
        "   - Click 'Uninstall Host' at any time for clean vanilla.",
        "",
        "Diagnostics / CLI:",
        '  Open a terminal in this folder and run: "Start Loader.cmd" --help',
        "",
        "Imported mods and settings are stored under:",
        "  %LOCALAPPDATA%\\DirtTownNativeModLoader",
        "",
        "Bundled Python / Tcl-Tk / OpenSSL notices: LICENSES\\PYTHON-LICENSE.txt",
        "and vendored\\THIRD_PARTY_NOTICES.md.",
        "",
    ]
    return "\r\n".join(lines).encode("utf-8")


def build_portable_zip(tarball: Path, host_dll: Path, lock: dict, out_dir: Path) -> Path:
    verify_win64_dll(host_dll)
    entries: dict[str, tuple[bytes, int]] = {}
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
            for magic in NESTED_ARCHIVE_MAGICS:
                if data.startswith(magic):
                    raise ValueError(f"Nested archive leaked into portable bundle: {name}")
            entries[name] = (data, 0o644)
            if name == "python/LICENSE.txt":
                python_license = data

    required_runtime = (
        "python/python.exe",
        "python/pythonw.exe",
        "python/python312.dll",
        "python/vcruntime140.dll",
        "python/DLLs/_tkinter.pyd",
        "python/DLLs/tcl86t.dll",
        "python/DLLs/tk86t.dll",
        "python/Lib/tkinter/__init__.py",
    )
    missing = [req for req in required_runtime if req not in entries]
    if missing:
        raise ValueError(f"Portable runtime is missing required files: {', '.join(missing)}")
    if python_license is None:
        raise ValueError("Missing python/LICENSE.txt in runtime archive")

    loader_dir = ROOT / "loader"
    for fname in ("main.py", "core.py", "verify.py", "steam.py", "theme.py", "ui.py", "ui_tk.py", "stock-files.sha256"):
        entries[f"loader/{fname}"] = ((loader_dir / fname).read_bytes(), 0o644)

    entries["runtime/version.dll"] = (host_dll.read_bytes(), 0o644)
    entries["sdk/dt_mod_api.h"] = ((ROOT / "sdk/dt_mod_api.h").read_bytes(), 0o644)
    entries["Start Loader.cmd"] = (portable_cmd_launcher(), 0o644)
    entries["README.txt"] = (portable_readme(), 0o644)
    entries["PROVENANCE.md"] = ((ROOT / "PROVENANCE.md").read_bytes(), 0o644)
    entries["vendored/THIRD_PARTY_NOTICES.md"] = ((ROOT / "vendored/THIRD_PARTY_NOTICES.md").read_bytes(), 0o644)
    entries["LICENSES/PYTHON-LICENSE.txt"] = (python_license, 0o644)
    entries["LICENSES/windows-runtime.lock.json"] = (LOCK_PATH.read_bytes(), 0o644)

    sums = "".join(f"{sha256_bytes(data)}  {name}\n" for name, (data, _) in sorted(entries.items())).encode("utf-8")
    entries["SHA256SUMS"] = (sums, 0o644)

    out_dir.mkdir(parents=True, exist_ok=True)
    dest = out_dir / f"dirt-town-native-mod-loader-{VERSION}-b{BUILD_ID}-windows-x64.zip"
    with zipfile.ZipFile(dest, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for name, (data, mode) in sorted(entries.items()):
            info = zipfile.ZipInfo(name, date_time=(2026, 12, 6, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | mode) << 16
            zf.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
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
