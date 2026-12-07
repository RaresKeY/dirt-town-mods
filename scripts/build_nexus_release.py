#!/usr/bin/env python3
"""Package reviewed Dirt Town release files for manual Nexus installation."""

from __future__ import annotations

import argparse
import importlib.util
import json
from pathlib import Path, PurePosixPath
import re
from shutil import copyfile
import stat
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from build_release import BUILD_ID, sha256_bytes
from verify import verify_win64_dll

FORBIDDEN_GAME_OR_VENDOR_FILES = {
    "dirttown.exe",
    "data.pack",
    "steam_api64.dll",
    "nvngx_dlss.dll",
    "amd_fidelityfx_upscaler_dx12.dll",
}
NESTED_ARCHIVE_MAGICS = (b"PK\x03\x04", b"PK\x05\x06", b"7z\xbc\xaf\x27\x1c", b"\x1f\x8b")


def scan_text(label: str, text: str) -> list[str]:
    local_audit = Path(__file__).resolve().parents[1] / ".local" / "audit_public_tree.py"
    if local_audit.is_file():
        spec = importlib.util.spec_from_file_location("audit_public_tree", local_audit)
        if spec and spec.loader:
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            return mod.scan_text(label, text)
    findings: list[str] = []
    for pattern, reason in (
        (r"/home/[a-zA-Z0-9._-]+", "hardcoded Linux home path"),
        (r"C:\\Users\\[a-zA-Z0-9._-]+", "hardcoded Windows user path"),
    ):
        if m := re.search(pattern, text):
            findings.append(f"{label}: {reason} (matched {m.group(0)!r})")
    return findings


REPO_URL = "https://github.com/RaresKeY/dirt-town-mods"
RUNTIME_DLL = "runtime/version.dll"
SUMS = "SHA256SUMS"
MOD_ID = re.compile(r"[a-z0-9][a-z0-9-]{0,63}")


def verified_members(path: Path) -> dict[str, bytes]:
    with ZipFile(path) as archive:
        members = {}
        seen = set()
        for entry in archive.infolist():
            name = entry.filename
            kind = stat.S_IFMT(entry.external_attr >> 16)
            if (entry.is_dir() or kind not in (0, stat.S_IFREG) or name.casefold() in seen
                    or any(part in ("", ".", "..") for part in name.split("/"))
                    or any(ord(char) < 32 or char in "\\:" for char in name)):
                raise ValueError(f"Unsafe or duplicate member in {path.name}: {name}")
            seen.add(name.casefold())
            members[name] = archive.read(entry)
    expected = checksum_text({name: data for name, data in members.items() if name != SUMS})
    if members.get(SUMS) != expected:
        raise ValueError(f"Member checksums do not match in {path.name}")
    return members


def checksum_text(members: dict[str, bytes]) -> bytes:
    return "".join(f"{sha256_bytes(data)}  {name}\n" for name, data in sorted(members.items())).encode()


def render_readme(manifest: dict, runtime_version: str, source_url: str) -> bytes:
    mod_id = manifest["id"]
    builds = manifest.get("supported_steam_builds") or [BUILD_ID]
    builds_txt = " or ".join(f"`{b}`" for b in builds)
    lines = [
        f"# {manifest['name']}", "", manifest["summary"], "",
        f"Requires Dirt Town Steam build {builds_txt} and Dirt Town Runtime Only `{runtime_version}`.", "",
        "1. Close the game. In Steam, use **Manage → Browse local files** to open Dirt Town.",
        "2. From Runtime Only, copy `runtime/version.dll` beside `dirttown.exe` once.",
        f"3. Copy the `mods/{mod_id}/` folder in this ZIP into the game's `mods/` folder.",
        "4. Launch Dirt Town. With In-game Mod Control installed, use **MODS / F6** and "
        "**Apply** to change which installed mods run after restart.", "",
        'On Steam Proton set the launch option `WINEDLLOVERRIDES="version=n,b" %command%`.',
        f"To remove this mod, close the game and move `mods/{mod_id}/` out of the game folder.", "",
    ]
    if conflicts := manifest.get("conflicts"):
        names = {"dlss": "Dirt Town DLSS & DLAA", "fsr": "Dirt Town Temporal FSR"}
        lines += ["**Mutually exclusive with " + ", ".join(names.get(item, item) for item in conflicts) + ".**",
                  "Install only one of these mods at a time. When switching, remove the old mod folder before launching.", ""]
    if requirements := manifest.get("requires"):
        lines += ["Required plugins: " + ", ".join(f"`{item}`" for item in requirements) + ".", ""]
    for provider in manifest.get("providers", []):
        lines += [f"Supply your local `{provider['filename']}` beside `dirttown.exe`.",
                  f"Expected SHA-256 `{provider['sha256']}`. [{provider['label']}]({provider['source_url']})", ""]
    lines += [f"[Source, build instructions and credits]({source_url})", ""]
    return "\n".join(lines).encode()


def package_plugin(source: Path, revision: str, version: str, output: Path) -> dict:
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError("Provide a full source commit for each plugin ZIP")
    original = verified_members(source)
    manifest = json.loads(original["mod.json"])
    mod_id = manifest["id"]
    plugin_version = manifest["version"]
    dll = manifest["plugin"]["dll"]
    if (manifest["schema"] != 2 or str(manifest["steam_build_id"]) != BUILD_ID
            or manifest["plugin"]["abi_version"] != 1 or not MOD_ID.fullmatch(mod_id)
            or not re.fullmatch(r"[0-9A-Za-z.-]+", plugin_version)
            or not re.fullmatch(r"[a-zA-Z0-9_-]+\.dll", dll)):
        raise ValueError(f"Incompatible manifest in {source.name}")
    assets = manifest.get("assets", [])
    if any(not name.startswith("assets/") for name in assets):
        raise ValueError(f"Runtime assets must be declared under assets/ in {source.name}")
    payload = {name: original[name] for name in ("mod.json", dll, *assets)}
    for doc in ("PROVENANCE.md", "vendored/THIRD_PARTY_NOTICES.md"):
        if doc in original:
            payload[doc] = original[doc]
    source_url = f"{REPO_URL}/tree/{revision}/mods/{mod_id}"
    payload["README.md"] = render_readme(manifest, version, source_url)
    with TemporaryDirectory() as temp:
        dll_path = Path(temp) / dll
        dll_path.write_bytes(payload[dll])
        verify_win64_dll(dll_path)
    for name, data in payload.items():
        if (PurePosixPath(name).name.lower() in FORBIDDEN_GAME_OR_VENDOR_FILES
                or data.startswith(NESTED_ARCHIVE_MAGICS + (b"Rar!\x1a\x07",))
                or (name != dll and data.startswith((b"MZ", b"\x7fELF", b"DXBC")))):
            raise ValueError(f"Unexpected executable, archive or private game file: {name}")
        if name.endswith((".md", ".json")) and (findings := scan_text(name, data.decode())):
            raise ValueError("\n".join(findings))

    filename = f"{source.stem}-nexus.zip"
    payload[SUMS] = checksum_text(payload)
    with ZipFile(output / filename, "x", compression=ZIP_DEFLATED, compresslevel=9) as archive:
        for name, data in sorted(payload.items()):
            info = ZipInfo(f"mods/{mod_id}/{name}", (2026, 12, 7, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | 0o644) << 16
            archive.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=9)

    listing = {key: manifest[key] for key in ("id", "name", "summary", "version")}
    listing.update({key: manifest.get(key, []) for key in ("conflicts", "requires", "providers")})
    return dict(listing, file=filename, source=source_url, input_sha256=sha256_bytes(source.read_bytes()))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, required=True, help="Existing Runtime Only release ZIP to copy unchanged")
    parser.add_argument("--plugin", nargs=2, action="append", required=True, metavar=("SOURCE_COMMIT", "ZIP"))
    parser.add_argument("--out", type=Path, required=True, help="New output directory")
    args = parser.parse_args()
    runtime_version = re.fullmatch(rf"dirt-town-native-mod-loader-runtime-([0-9.]+)-b{BUILD_ID}\.zip", args.runtime.name)
    if args.out.exists() or not runtime_version:
        parser.error("Select a new output directory and a Runtime Only ZIP for this game build")
    source = verified_members(args.runtime)
    if set(source) != {RUNTIME_DLL, "README.md", SUMS}:
        parser.error("Runtime Only must contain the runtime DLL, README and checksums")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=args.out.parent) as temp:
        output = Path(temp) / "release"
        output.mkdir()
        dll_path = Path(temp) / "version.dll"
        dll_path.write_bytes(source[RUNTIME_DLL])
        verify_win64_dll(dll_path)
        copyfile(args.runtime, output / args.runtime.name)
        listings = [package_plugin(Path(path), rev, runtime_version[1], output) for rev, path in args.plugin]
        if len({item["id"] for item in listings}) != len(listings):
            raise ValueError("Only one package per mod belongs in the output")
        (output / "listings.json").write_text(json.dumps({"runtime": args.runtime.name, "mods": listings}, indent=2) + "\n")
        (output / SUMS).write_bytes(checksum_text({path.name: path.read_bytes() for path in output.glob("*.zip")}))
        output.rename(args.out)


if __name__ == "__main__":
    main()
