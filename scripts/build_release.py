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


VERSION = "0.4.0"
REPO_URL = "https://github.com/RaresKeY/dirt-town-mods"


@dataclass(frozen=True)
class PluginReleaseSpec:
    slug: str
    zip_stem: str
    needs_dxc: bool = False


PLUGINS: tuple[PluginReleaseSpec, ...] = (
    PluginReleaseSpec("core-optimizations", "dirt-town-core-optimizations", needs_dxc=False),
    PluginReleaseSpec("dlss", "dirt-town-dlss-dlaa", needs_dxc=True),
    PluginReleaseSpec("fsr", "dirt-town-fsr", needs_dxc=True),
    PluginReleaseSpec("ingame-control", "dirt-town-ingame-control"),
    PluginReleaseSpec("material-runtime", "dirt-town-material-runtime", needs_dxc=False),
    PluginReleaseSpec("outlines", "dirt-town-outlines", needs_dxc=False),
    PluginReleaseSpec("qh400-helicopter", "dirt-town-qh400-helicopter", needs_dxc=True),
    PluginReleaseSpec("resolution-picker", "dirt-town-resolution-picker", needs_dxc=False),
    PluginReleaseSpec("multiplayer-optimizations", "dirt-town-multiplayer-optimizations", needs_dxc=False),
    PluginReleaseSpec("tow-optimization", "dirt-town-tow-optimization", needs_dxc=False),
)


@dataclass(frozen=True)
class ShaderPackReleaseSpec:
    slug: str
    zip_stem: str
    source_subdir: str
    has_atlas: bool


SHADER_PACKS: tuple[ShaderPackReleaseSpec, ...] = (
    ShaderPackReleaseSpec("surface-shaders", "dirt-town-surface-shaders", "shaders-v2", has_atlas=False),
    ShaderPackReleaseSpec("textures-atlas", "dirt-town-textures-atlas", "textures-v2", has_atlas=True),
    ShaderPackReleaseSpec("materials-combined", "dirt-town-materials-combined", "combined-v2", has_atlas=True),
)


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
    with zipfile.ZipFile(dest, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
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


def build_loader_zip(out_dir: Path, host_dll: Path) -> Path:
    verify_win64_dll(host_dll)
    entries: dict[str, tuple[bytes, int]] = {}
    loader_dir = ROOT / "loader"
    for name in (
        "main.py", "core.py", "dxilpatch.py", "verify.py", "steam.py", "theme.py",
        "ui.py", "ui_tk.py", "stock-files.sha256", "stock-files-27140130.sha256",
    ):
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


def build_runtime_only_zip(out_dir: Path, host_dll: Path, source_revision: str | None = None) -> Path:
    """Build the minimal 3-file Runtime Only ZIP (runtime/version.dll, README.md, SHA256SUMS)."""
    verify_win64_dll(host_dll)
    rev = source_revision or "main"
    readme = (
        f"# Dirt Town Native Mod Runtime {VERSION}\n\n"
        f"Runtime Only for Steam build {BUILD_ID} (with backwards compatibility for build 27140130). "
        "This is the host required by In-game Mod Control and other compatible Dirt Town plugins. "
        "It hooks the game in memory to load plugins, checks the stock game build, and leaves the game executable unchanged on disk. "
        "It works offline.\n\n"
        "1. Close Dirt Town. In Steam, use **Manage → Browse local files**.\n"
        "2. Extract this ZIP and copy `runtime/version.dll` beside `dirttown.exe`. "
        "If that name is already in use, identify the existing loader before replacing its file.\n"
        "3. Copy each compatible plugin's `mod.json` and DLL into `mods/<id>/` in that game folder, "
        "using the manifest's `id` as the folder name. To add **MODS / F6**, install In-game Mod Control separately in `mods/ingame-control/`.\n"
        '4. On Linux or Steam Deck using Proton, set the game\'s Steam launch option to `WINEDLLOVERRIDES="version=n,b" %command%`.\n'
        "5. Launch Dirt Town. Use **Apply** in the mod menu and restart the game for checkbox changes to take effect.\n\n"
        "To remove this runtime, close the game and remove the `version.dll` you copied from this ZIP. "
        "Remove individual plugins by moving their folders out of `mods/`.\n\n"
        f"[Runtime source]({REPO_URL}/tree/{rev}/host) · "
        f"[Authorship and AI disclosure]({REPO_URL}/tree/{rev}/PROVENANCE.md)\n\n"
        "Build with Clang and LLD from the linked source checkout using `python3 host/build.py --out version.dll`.\n"
    ).encode("utf-8")
    entries: dict[str, tuple[bytes, int]] = {
        "runtime/version.dll": (host_dll.read_bytes(), 0o644),
        "README.md": (readme, 0o644),
    }
    dest = out_dir / f"dirt-town-native-mod-loader-runtime-{VERSION}-b{BUILD_ID}.zip"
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
    manifest = json.loads((mod_dir / "mod.json").read_text(encoding="utf-8"))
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
        else:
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
    if spec.slug == "qh400-helicopter":
        readme, mode = entries["README.md"]
        readme = readme.replace(
            b"](qh400-showcase.png)",
            b"](https://raw.githubusercontent.com/RaresKeY/dirt-town-mods/main/"
            b"mods/qh400-helicopter/qh400-showcase.png)",
        )
        entries["README.md"] = (readme, mode)
    if (mod_dir / "install.py").is_file():
        entries["install.py"] = read_entry(mod_dir / "install.py")
    for src_file in sorted((mod_dir / "src").iterdir()):
        if src_file.is_file():
            entries[f"src/{src_file.name}"] = read_entry(src_file)
    for rel_asset in manifest.get("assets", []):
        asset_path = mod_dir / rel_asset
        entries[rel_asset] = read_entry(asset_path)

    dest = out_dir / f"{spec.zip_stem}-{manifest['version']}-b{BUILD_ID}.zip"
    write_zip(dest, entries)
    print(f"Built {dll_name:22s}: {built_dll.stat().st_size:6d} B -> {dest.name} ({dest.stat().st_size} B)")
    return dest


def build_shader_pack_zip(
    spec: ShaderPackReleaseSpec,
    stock_shaders_dir: Path,
    materials_build_dir: Path,
    out_dir: Path,
    work_dir: Path,
    legacy_builds: list[tuple[str, Path, Path]] | None = None,
) -> Path:
    mod_dir = ROOT / "mods" / spec.slug
    manifest = json.loads((mod_dir / "mod.json").read_text(encoding="utf-8"))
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
        "mod.json": read_entry(mod_dir / "mod.json"),
        "mod.toml": read_entry(mod_dir / "mod.toml"),
        "dxilpatch.py": read_entry(ROOT / "loader/dxilpatch.py"),
        "build.py": read_entry(mod_dir / "build.py"),
        "install.py": read_entry(mod_dir / "install.py"),
        "README.md": read_entry(mod_dir / "README.md"),
        "PROVENANCE.md": read_entry(ROOT / "PROVENANCE.md"),
        "vendored/THIRD_PARTY_NOTICES.md": read_entry(ROOT / "vendored/THIRD_PARTY_NOTICES.md"),
    }
    primary_by_stem: dict[str, bytes] = {}
    for pfile in patch_files:
        data = pfile.read_bytes()
        entries[f"patches/{pfile.name}"] = (data, 0o644)
        primary_by_stem[pfile.stem] = data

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
                entries[f"patches/{pfile.stem}.{legacy_bid}.dxilpatch"] = (data, 0o644)
                legacy_added += 1

    file_entries: dict[str, tuple[Path, int]] = {}
    if atlas_path is not None:
        file_entries["materials.dtmat"] = (atlas_path, 0o644)

    dest = out_dir / f"{spec.zip_stem}-{manifest['version']}-b{BUILD_ID}.zip"
    write_zip_with_files(dest, entries, file_entries)
    extra = f" (+{legacy_added} legacy)" if legacy_added else ""
    print(f"Built {spec.slug:22s}: {len(patch_files):2d} patches{extra} -> {dest.name} ({dest.stat().st_size} B)")
    return dest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dxc", type=Path, help="Path to DXC v1.10.2611 binary (required for DLSS/FSR plugins)")
    parser.add_argument("--shader-dir", type=Path, help="Directory containing precompiled motion DXIL shaders")
    parser.add_argument("--stock-shaders", type=Path, help="Local stock Dirt Town shaders/ dir (for shader-pack deltas)")
    parser.add_argument("--materials-build", type=Path, help="Built shader/atlas packs dir containing shaders-v2, textures-v2, combined-v2")
    parser.add_argument(
        "--legacy-materials", nargs=3, action="append", metavar=("BUILD_ID", "STOCK_SHADERS", "MATERIALS_BUILD"),
        help="Optional legacy build stock shaders + materials build for backwards-compatible .dxilpatch deltas",
    )
    parser.add_argument("--source-revision", help="Optional git commit hash linked in Runtime Only README.md")
    parser.add_argument("--host-dll", type=Path, help="Optional prebuilt version.dll (otherwise built via host/build.py)")
    parser.add_argument("--only", action="append", help="Optional plugin or shader-pack slug filter (repeatable)")
    parser.add_argument("--out", type=Path, required=True, help="Output directory for release ZIPs and SHA256SUMS")
    args = parser.parse_args()

    only_set = set(args.only) if args.only else None
    selected = PLUGINS if not only_set else tuple(p for p in PLUGINS if p.slug in only_set)
    selected_packs: tuple[ShaderPackReleaseSpec, ...] = ()
    if args.materials_build or (only_set and any(sp.slug in only_set for sp in SHADER_PACKS)):
        if not args.stock_shaders or not args.materials_build:
            parser.error("Provide both --stock-shaders and --materials-build to package shader packs")
        selected_packs = SHADER_PACKS if not only_set else tuple(sp for sp in SHADER_PACKS if sp.slug in only_set)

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
        runtime_zip = build_runtime_only_zip(out_dir, host_dll, source_revision=args.source_revision)
        print(f"Built {runtime_zip.name} ({runtime_zip.stat().st_size} B)")

        needs_motion_shaders = any(p.slug in {"dlss", "fsr"} for p in selected)
        dxc_resolved = args.dxc.expanduser().resolve() if args.dxc else None
        if any(p.slug == "qh400-helicopter" for p in selected) and dxc_resolved is None:
            parser.error("Provide --dxc when building qh400-helicopter plugin")

        shaders: dict[str, Path] | None = None
        if needs_motion_shaders:
            if dxc_resolved:
                dlss_mod = _load_module("dt_dlss_shaders", ROOT / "mods/dlss/build.py")
                shader_dir = work / "shaders"
                shader_dir.mkdir()
                shaders = dlss_mod.compile_motion_shaders(
                    dxc_resolved, shader_dir, ROOT / "mods/dlss/src"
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
            build_plugin_zip(spec, out_dir, work, shaders, dxc_resolved)

        legacy_builds = [
            (bid, Path(stock_dir).expanduser().resolve(), Path(mat_dir).expanduser().resolve())
            for bid, stock_dir, mat_dir in (args.legacy_materials or [])
        ]
        for sp_spec in selected_packs:
            build_shader_pack_zip(
                sp_spec,
                args.stock_shaders.expanduser().resolve(),
                args.materials_build.expanduser().resolve(),
                out_dir,
                work,
                legacy_builds=legacy_builds,
            )

    sums_lines = []
    for artifact in sorted(out_dir.glob("*.zip")):
        digest = sha256_file_stream(artifact)
        sums_lines.append(f"{digest}  {artifact.name}\n")
    (out_dir / "SHA256SUMS").write_text("".join(sums_lines), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
