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
import json
from pathlib import Path
import stat
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "loader"))

from verify import BUILD_ID, verify_win64_dll  # noqa: E402


VERSION = "0.3.1"


@dataclass(frozen=True)
class PluginReleaseSpec:
    slug: str
    zip_stem: str
    needs_dxc: bool = False


PLUGINS: tuple[PluginReleaseSpec, ...] = (
    PluginReleaseSpec("dlss", "dirt-town-dlss-dlaa", needs_dxc=True),
    PluginReleaseSpec("fsr", "dirt-town-fsr", needs_dxc=True),
    PluginReleaseSpec("ingame-control", "dirt-town-ingame-control"),
    PluginReleaseSpec("outlines", "dirt-town-outlines", needs_dxc=False),
    PluginReleaseSpec("resolution-picker", "dirt-town-resolution-picker", needs_dxc=False),
    PluginReleaseSpec("tow-optimization", "dirt-town-tow-optimization", needs_dxc=False),
)


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec and spec.loader
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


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


def build_loader_zip(out_dir: Path, host_dll: Path) -> Path:
    verify_win64_dll(host_dll)
    entries: dict[str, tuple[bytes, int]] = {}
    loader_dir = ROOT / "loader"
    for name in ("main.py", "core.py", "verify.py", "steam.py", "theme.py", "ui.py", "ui_tk.py", "stock-files.sha256"):
        entries[f"loader/{name}"] = read_entry(loader_dir / name)
    entries["runtime/version.dll"] = (host_dll.read_bytes(), 0o644)
    entries["sdk/dt_mod_api.h"] = read_entry(ROOT / "sdk/dt_mod_api.h")

    sh_data = b'#!/usr/bin/env bash\nset -euo pipefail\ncd -- "$(dirname -- "$0")"\nexec python3 loader/main.py "$@"\n'
    cmd_data = (
        "@echo off\r\n"
        "setlocal\r\n"
        'cd /d "%~dp0"\r\n'
        "where py >nul 2>nul\r\n"
        "if %errorlevel%==0 (\r\n"
        "    py -3 loader\\main.py %*\r\n"
        "    exit /b %errorlevel%\r\n"
        ")\r\n"
        "where python >nul 2>nul\r\n"
        "if %errorlevel%==0 (\r\n"
        "    python loader\\main.py %*\r\n"
        "    exit /b %errorlevel%\r\n"
        ")\r\n"
        "echo Dirt Town Native Mod Loader requires Python 3.10 or later.\r\n"
        "echo Or download the Windows Portable ZIP which needs no Python installation.\r\n"
        "pause\r\n"
        "exit /b 1\r\n"
    ).encode("utf-8")
    entries["Start Loader.sh"] = (sh_data, 0o755)
    entries["Start Loader.cmd"] = (cmd_data, 0o644)
    for doc in ("README.md", "PROVENANCE.md", "vendored/THIRD_PARTY_NOTICES.md"):
        entries[doc] = read_entry(ROOT / doc)

    dest = out_dir / f"dirt-town-native-mod-loader-{VERSION}-b{BUILD_ID}.zip"
    write_zip(dest, entries)
    return dest


def build_plugin_zip(
    spec: PluginReleaseSpec,
    out_dir: Path,
    work_dir: Path,
    shaders: dict[str, Path] | None,
) -> Path:
    mod_dir = ROOT / "mods" / spec.slug
    manifest = json.loads((mod_dir / "mod.json").read_text(encoding="utf-8"))
    dll_name = manifest["plugin"]["dll"]
    builder = _load_module(f"dt_build_{spec.slug.replace('-', '_')}", mod_dir / "build.py")

    built_dll = work_dir / spec.slug / dll_name
    if spec.needs_dxc:
        assert shaders is not None
        if hasattr(builder, "build_dlss_dll"):
            builder.build_dlss_dll(built_dll, shaders)
        else:
            builder.build_fsr_dll(built_dll, shaders)
    else:
        builder.build_plugin_dll(built_dll)
    verify_win64_dll(built_dll)

    entries: dict[str, tuple[bytes, int]] = {
        "mod.json": read_entry(mod_dir / "mod.json"),
        dll_name: (built_dll.read_bytes(), 0o644),
        "build.py": read_entry(mod_dir / "build.py"),
        "sdk/dt_mod_api.h": read_entry(ROOT / "sdk/dt_mod_api.h"),
        "README.md": read_entry(mod_dir / "README.md"),
        "PROVENANCE.md": read_entry(ROOT / "PROVENANCE.md"),
        "vendored/THIRD_PARTY_NOTICES.md": read_entry(ROOT / "vendored/THIRD_PARTY_NOTICES.md"),
    }
    if spec.slug == "tow-optimization":
        # The release README points to the full-resolution benchmark images kept in the repository.
        readme, mode = entries["README.md"]
        for png_name in (b"tow-chain-benchmarks-v2.png", b"tow-chain-benchmarks.png"):
            readme = readme.replace(
                b"](" + png_name + b")",
                b"](https://raw.githubusercontent.com/RaresKeY/dirt-town-mods/main/"
                b"mods/tow-optimization/" + png_name + b")",
            )
        entries["README.md"] = (readme, mode)
    if (mod_dir / "install.py").is_file():
        entries["install.py"] = read_entry(mod_dir / "install.py")
    for src_file in sorted((mod_dir / "src").iterdir()):
        if src_file.is_file():
            entries[f"src/{src_file.name}"] = read_entry(src_file)

    dest = out_dir / f"{spec.zip_stem}-{manifest['version']}-b{BUILD_ID}.zip"
    write_zip(dest, entries)
    print(f"Built {dll_name:22s}: {built_dll.stat().st_size:6d} B -> {dest.name} ({dest.stat().st_size} B)")
    return dest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dxc", type=Path, help="Path to DXC v1.10.2611 binary (required for DLSS/FSR plugins)")
    parser.add_argument("--shader-dir", type=Path, help="Directory containing precompiled motion DXIL shaders")
    parser.add_argument("--host-dll", type=Path, help="Optional prebuilt version.dll (otherwise built via host/build.py)")
    parser.add_argument("--only", action="append", help="Optional plugin slug filter (repeatable)")
    parser.add_argument("--out", type=Path, required=True, help="Output directory for release ZIPs and SHA256SUMS")
    args = parser.parse_args()

    selected = PLUGINS if not args.only else tuple(p for p in PLUGINS if p.slug in set(args.only))
    if any(p.needs_dxc for p in selected) and not args.dxc and not args.shader_dir:
        parser.error("Provide --dxc or --shader-dir when building DLSS/FSR plugins")

    out_dir = args.out.expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="dt-release-") as td:
        work = Path(td)
        if args.host_dll:
            host_dll = args.host_dll.expanduser().resolve()
        else:
            host_builder = _load_module("dt_host_build", ROOT / "host/build.py")
            host_dll = host_builder.build_host_dll(work / "version.dll")
        print(f"Built {'version.dll':22s}: {host_dll.stat().st_size:6d} B")

        loader_zip = build_loader_zip(out_dir, host_dll)
        print(f"Built {loader_zip.name} ({loader_zip.stat().st_size} B)")

        shaders: dict[str, Path] | None = None
        if any(p.needs_dxc for p in selected):
            if args.dxc:
                dlss_mod = _load_module("dt_dlss_shaders", ROOT / "mods/dlss/build.py")
                shader_dir = work / "shaders"
                shader_dir.mkdir()
                shaders = dlss_mod.compile_motion_shaders(
                    args.dxc.expanduser().resolve(), shader_dir, ROOT / "mods/dlss/src"
                )
            else:
                sd = args.shader_dir.expanduser().resolve()
                shaders = {
                    "camera": sd / "camera-motion.dxil",
                    "rigid_vs": sd / "rigid-vs.dxil",
                    "rigid_ps": sd / "rigid-ps.dxil",
                    "skin_vs": sd / "skin-motion.dxil",
                }

        for spec in selected:
            build_plugin_zip(spec, out_dir, work, shaders)

    sums_lines = []
    for artifact in sorted(out_dir.glob("*.zip")):
        digest = sha256_bytes(artifact.read_bytes())
        sums_lines.append(f"{digest}  {artifact.name}\n")
    (out_dir / "SHA256SUMS").write_text("".join(sums_lines), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
