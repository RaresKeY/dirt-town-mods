"""Reusable Win64 PE metadata & deterministic link-flag helper (zero Windows SDK).

Generates a minimal VS_VERSION_INFO resource script compiled with llvm-rc and
supplies standard PE link flags (/release for a valid PE CheckSum, a pinned
contemporary /timestamp honoring SOURCE_DATE_EPOCH, and /version:<maj>.<min>).
Never emits /cetcompat because runtime hooking requires non-CET compatibility.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import re
import shutil
import subprocess

DEFAULT_COMPANY_NAME = "Small Loop Works"
DEFAULT_PRODUCT_NAME = "Dirt Town Universal Mod Loader"
DEFAULT_PRODUCT_VERSION = "0.7.5-rc1"
# Pinned deterministic release epoch for v0.7.5-rc1 (2026-12-21T08:00:00Z).
DEFAULT_RELEASE_TIMESTAMP = 1797840000


def resolve_pe_timestamp(default: int = DEFAULT_RELEASE_TIMESTAMP) -> int:
    """Return a deterministic Unix epoch timestamp for lld-link /timestamp."""
    raw = os.environ.get("SOURCE_DATE_EPOCH", "").strip()
    if raw:
        try:
            val = int(raw, 10)
            if 0 < val <= 0xFFFFFFFF:
                return val
        except ValueError:
            pass
    return default


def parse_version_tuple(version: str) -> tuple[int, int, int, int]:
    """Parse the pre-hyphen numeric core into a 4-part uint16 Windows version tuple."""
    core = (version or "").split("-", 1)[0]
    nums = [min(int(part, 10), 65535) for part in re.findall(r"\d+", core)[:4]]
    while len(nums) < 4:
        nums.append(0)
    return (nums[0], nums[1], nums[2], nums[3])


def _escape_rc_string(value: str) -> str:
    cleaned = "".join(ch if 32 <= ord(ch) <= 126 else " " for ch in (value or ""))
    return cleaned.replace("\\", "\\\\").replace('"', '""')


def generate_version_rc(
    *,
    file_description: str,
    file_version: str,
    internal_name: str,
    original_filename: str,
    product_name: str = DEFAULT_PRODUCT_NAME,
    product_version: str = DEFAULT_PRODUCT_VERSION,
    company_name: str = DEFAULT_COMPANY_NAME,
    is_dll: bool = True,
) -> str:
    """Build a self-contained VS_VERSION_INFO .rc script requiring no Windows SDK headers."""
    fv = parse_version_tuple(file_version)
    pv = parse_version_tuple(product_version)
    fv_comma = f"{fv[0]},{fv[1]},{fv[2]},{fv[3]}"
    pv_comma = f"{pv[0]},{pv[1]},{pv[2]},{pv[3]}"
    fv_str = f"{fv[0]}.{fv[1]}.{fv[2]}.{fv[3]}"
    pv_str = f"{pv[0]}.{pv[1]}.{pv[2]}.{pv[3]}"
    file_type = "0x2L" if is_dll else "0x1L"

    entries = [
        ("CompanyName", company_name),
        ("FileDescription", file_description),
        ("FileVersion", fv_str),
        ("InternalName", internal_name),
        ("OriginalFilename", original_filename),
        ("ProductName", product_name),
        ("ProductVersion", pv_str),
    ]
    lines = [
        "1 VERSIONINFO",
        f"FILEVERSION {fv_comma}",
        f"PRODUCTVERSION {pv_comma}",
        "FILEFLAGSMASK 0x3fL",
        "FILEFLAGS 0x0L",
        "FILEOS 0x40004L",
        f"FILETYPE {file_type}",
        "FILESUBTYPE 0x0L",
        "BEGIN",
        '    BLOCK "StringFileInfo"',
        "    BEGIN",
        '        BLOCK "040904b0"',
        "        BEGIN",
    ]
    for key, val in entries:
        lines.append(f'            VALUE "{key}", "{_escape_rc_string(val)}\\0"')
    lines.extend([
        "        END",
        "    END",
        '    BLOCK "VarFileInfo"',
        "    BEGIN",
        '        VALUE "Translation", 0x0409, 1200',
        "    END",
        "END",
        "",
    ])
    return "\n".join(lines)


def compile_version_res(
    work_dir: Path,
    *,
    file_description: str,
    file_version: str,
    internal_name: str,
    original_filename: str,
    product_name: str = DEFAULT_PRODUCT_NAME,
    product_version: str = DEFAULT_PRODUCT_VERSION,
    company_name: str = DEFAULT_COMPANY_NAME,
    is_dll: bool = True,
) -> Path:
    """Write and compile a VS_VERSION_INFO .res file into work_dir using llvm-rc."""
    rc_tool = shutil.which("llvm-rc")
    if rc_tool is None:
        raise FileNotFoundError("llvm-rc is required to compile PE VS_VERSION_INFO resources")
    rc_path = work_dir / "version_info.rc"
    res_path = work_dir / "version_info.res"
    rc_path.write_text(
        generate_version_rc(
            file_description=file_description,
            file_version=file_version,
            internal_name=internal_name,
            original_filename=original_filename,
            product_name=product_name,
            product_version=product_version,
            company_name=company_name,
            is_dll=is_dll,
        ),
        encoding="utf-8",
    )
    subprocess.run([rc_tool, "/fo", str(res_path), str(rc_path)], check=True)
    return res_path


def pe_link_args(
    work_dir: Path,
    *,
    file_description: str,
    file_version: str,
    internal_name: str,
    original_filename: str,
    product_name: str = DEFAULT_PRODUCT_NAME,
    product_version: str = DEFAULT_PRODUCT_VERSION,
    company_name: str = DEFAULT_COMPANY_NAME,
    timestamp: int | None = None,
    is_dll: bool = True,
) -> list[str]:
    """Return lld-link PE metadata flags (/release, /timestamp, /version) plus compiled .res."""
    res_path = compile_version_res(
        work_dir,
        file_description=file_description,
        file_version=file_version,
        internal_name=internal_name,
        original_filename=original_filename,
        product_name=product_name,
        product_version=product_version,
        company_name=company_name,
        is_dll=is_dll,
    )
    ts = resolve_pe_timestamp() if timestamp is None else int(timestamp)
    maj, min_, _, _ = parse_version_tuple(file_version)
    return [
        "/release",
        f"/timestamp:{ts}",
        f"/version:{maj}.{min_}",
        str(res_path),
    ]


def pe_link_args_for_mod(
    mod_dir: Path,
    work_dir: Path,
    output_dll_name: str | None = None,
    *,
    product_name: str = DEFAULT_PRODUCT_NAME,
    product_version: str = DEFAULT_PRODUCT_VERSION,
    company_name: str = DEFAULT_COMPANY_NAME,
    timestamp: int | None = None,
) -> list[str]:
    """Read mods/<id>/mod.json and return lld-link PE metadata args + compiled .res."""
    manifest_path = mod_dir / "mod.json"
    meta: dict[str, object] = {}
    if manifest_path.is_file():
        meta = json.loads(manifest_path.read_text(encoding="utf-8"))
    version = str(meta.get("version") or product_version)
    mod_name = str(meta.get("name") or meta.get("id") or mod_dir.name)
    plugin_meta = meta.get("plugin")
    manifest_dll = plugin_meta.get("dll") if isinstance(plugin_meta, dict) else None
    dll_name = Path(output_dll_name or str(manifest_dll or f"{mod_dir.name.replace('-', '_')}.dll")).name
    if "dirt town" in mod_name.lower():
        description = f"{mod_name} (Native Plugin)"
    else:
        description = f"Dirt Town: {mod_name} (Native Plugin)"
    return pe_link_args(
        work_dir,
        file_description=description,
        file_version=version,
        internal_name=Path(dll_name).stem,
        original_filename=dll_name,
        product_name=product_name,
        product_version=product_version,
        company_name=company_name,
        timestamp=timestamp,
        is_dll=True,
    )
