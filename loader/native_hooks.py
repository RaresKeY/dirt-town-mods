"""Read-only comparison of audited native hook sites in a selected loadout."""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass
import json
from pathlib import Path
import re
import stat

import core


CATALOG_FILENAME = "native-hook-catalog.json"
_CATALOG_LIMIT = 4 << 20
_SHA256 = re.compile(r"[0-9a-f]{64}")
_RELEASE_TAG = re.compile(r"v[0-9]+\.[0-9]+\.[0-9]+(?:-rc[0-9]+)?", re.ASCII)
_FIXED_LENGTHS = {"hook_call": 5, "hook_sdl_thunk": 7}
_VARIABLE_LENGTHS = {"patch_bytes": 1, "hook_jump": 5}


@dataclass(frozen=True)
class HookSite:
    mod_id: str
    rva: int
    length: int
    kind: str
    signature: str | None

    @property
    def end(self) -> int:
        return self.rva + self.length


@dataclass(frozen=True)
class HookOverlap:
    left: HookSite
    right: HookSite
    status: str


@dataclass(frozen=True)
class HookCoverage:
    mod_id: str
    name: str
    status: str
    detail: str
    sites: int = 0


@dataclass(frozen=True)
class HostCallTranslation:
    role: str
    source: HookSite
    destination: HookSite


@dataclass(frozen=True)
class NativeHookReport:
    build_id: str | None
    exe_sha256: str
    catalog_release: str | None
    coverage: tuple[HookCoverage, ...]
    overlaps: tuple[HookOverlap, ...]
    explicit_chainloads: bool = False
    note: str = ""
    from_build: str | None = None
    translations: tuple[HostCallTranslation, ...] = ()


def _is_sha256(value: object) -> bool:
    return isinstance(value, str) and _SHA256.fullmatch(value) is not None


def _regular_file(path: Path) -> bool:
    try:
        info = path.lstat()
    except OSError:
        return False
    return stat.S_ISREG(info.st_mode) and not (
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def _read_catalog(path: Path) -> dict:
    if not _regular_file(path):
        raise ValueError("No native hook catalog is available in this loader.")
    with path.open("rb") as stream:
        data = stream.read(_CATALOG_LIMIT + 1)
    if len(data) > _CATALOG_LIMIT:
        raise ValueError("The native hook catalog exceeds its size limit.")
    try:
        catalog = json.loads(data)
    except (ValueError, RecursionError) as error:
        raise ValueError("The native hook catalog is unreadable.") from error
    if (not isinstance(catalog, dict) or type(catalog.get("schema")) is not int or catalog["schema"] != 1
            or not isinstance(catalog.get("release"), str) or _RELEASE_TAG.fullmatch(catalog["release"]) is None
            or not isinstance(catalog.get("builds"), dict)):
        raise ValueError("The native hook catalog has an unsupported format.")
    return catalog


def _parse_sites(mod_id: str, rows: object) -> tuple[HookSite, ...]:
    if not isinstance(rows, list) or len(rows) > 4096:
        raise ValueError("The catalog has an invalid site list.")
    sites: set[HookSite] = set()
    for row in rows:
        if not isinstance(row, list) or len(row) != 4:
            raise ValueError("The catalog has an invalid site record.")
        rva, length, kind, signature = row
        if (type(rva) is not int or rva <= 0 or type(length) is not int or not 1 <= length <= 32
                or rva + length > 1 << 32 or not isinstance(kind, str)
                or (signature is not None and not _is_sha256(signature))):
            raise ValueError("The catalog has an invalid site record.")
        if kind in _FIXED_LENGTHS:
            valid_length = length == _FIXED_LENGTHS[kind]
        else:
            valid_length = kind in _VARIABLE_LENGTHS and length >= _VARIABLE_LENGTHS[kind]
        if not valid_length:
            raise ValueError("The catalog has an invalid hook size or type.")
        sites.add(HookSite(mod_id, rva, length, kind, signature))
    return tuple(sorted(sites, key=_site_order))


def _site_order(site: HookSite) -> tuple[int, int, str, str, str]:
    return site.rva, site.length, site.mod_id, site.kind, site.signature or ""


def _coverage_for(mod_id: str, name: str, dll: Path | None, records: dict) -> tuple[HookCoverage, tuple[HookSite, ...]]:
    entry = records.get(mod_id)
    if not isinstance(entry, dict) or not _is_sha256(entry.get("dll_sha256")):
        return HookCoverage(mod_id, name, "unverified", "No matching entry for this executable."), ()
    if dll is None or not _regular_file(dll):
        return HookCoverage(mod_id, name, "unverified", "The native DLL is unavailable."), ()
    try:
        # Archive extraction can replace equal-sized bytes while preserving timestamps.
        if core.sha256_file(dll) != entry["dll_sha256"]:
            return HookCoverage(mod_id, name, "unverified", "The DLL SHA-256 differs from the audited release."), ()
        sites = _parse_sites(mod_id, entry.get("sites"))
    except (OSError, ValueError) as error:
        return HookCoverage(mod_id, name, "unverified", str(error)), ()
    return HookCoverage(mod_id, name, "audited", "Exact executable and DLL SHA-256 match.", len(sites)), sites


def _overlap_status(left: HookSite, right: HookSite) -> str:
    if (left.rva, left.length, left.kind) != (right.rva, right.length, right.kind) or left.kind == "hook_jump":
        return "collision"
    if left.signature is None or right.signature is None:
        return "unverified"
    if left.signature != right.signature:
        return "collision"
    return "identical-patch" if left.kind == "patch_bytes" else "chainable"


def _find_overlaps(sites: list[HookSite]) -> tuple[HookOverlap, ...]:
    ordered = sorted(sites, key=_site_order)
    overlaps = []
    for index, left in enumerate(ordered):
        for neighbor in range(index + 1, len(ordered)):
            right = ordered[neighbor]
            if right.rva >= left.end:
                break
            if left.mod_id != right.mod_id:
                overlaps.append(HookOverlap(left, right, _overlap_status(left, right)))
    return tuple(overlaps)


def _host_calls(build: dict, host_digest: str) -> dict[str, HookSite]:
    records = build.get("mods")
    entry = records.get("<host>") if isinstance(records, dict) else None
    roles = build.get("host_call_roles")
    if (not isinstance(entry, dict) or entry.get("dll_sha256") != host_digest
            or not isinstance(roles, dict) or not 1 <= len(roles) <= 64):
        raise ValueError("No verified call roles for this host and build.")
    sites = _parse_sites("<host>", entry.get("sites"))
    calls = {site.rva: site for site in sites if site.kind == "hook_call"}
    if len(calls) != sum(site.kind == "hook_call" for site in sites):
        raise ValueError("Ambiguous host call address.")
    by_role = {}
    for role, pair in roles.items():
        if (not re.fullmatch(r"[a-z][a-z0-9_]{0,63}", role) or not isinstance(pair, list) or len(pair) != 2
                or type(pair[0]) is not int or pair[0] not in calls
                or not _is_sha256(pair[1]) or calls[pair[0]].signature != pair[1]):
            raise ValueError("A named call differs from its audited target.")
        by_role[role] = calls.pop(pair[0])
    if calls:
        raise ValueError("Incomplete host call roles.")
    return by_role


def _translate_host_calls(catalog: dict, host: Path, from_build: str, exe_sha: str) -> tuple[HostCallTranslation, ...]:
    # A site's rank or proximity to another address does not identify its purpose.
    host_digest = core.sha256_file(host)
    def resolve(build_id: str) -> dict[str, HookSite]:
        hashes = [sha for sha, (known, _) in core.KNOWN_STOCK_BUILDS.items() if known == build_id]
        record = catalog["builds"].get(hashes[0]) if len(hashes) == 1 else None
        if not isinstance(record, dict) or record.get("build_id") != build_id:
            raise ValueError("Expected a supported build with an exact executable record.")
        return _host_calls(record, host_digest)

    if exe_sha not in core.KNOWN_STOCK_BUILDS or catalog["release"] != "v" + core.LOADER_VERSION:
        raise ValueError("Translation requires a stock game and this release's catalog.")
    source = resolve(from_build)
    destination = resolve(core.KNOWN_STOCK_BUILDS[exe_sha][0])
    missing = source.keys() - destination.keys()
    if missing:
        raise ValueError("No verified destination for host call roles: " + ", ".join(sorted(missing)))
    return tuple(HostCallTranslation(key, source[key], destination[key])
                 for key in sorted(source))


def inspect_native_hooks(
    game_dir: Path, mods: Sequence[core.ModPackage], kit_dir: Path, loader_dir: Path,
    *, explicit_chainloads: bool = False, from_build: str | None = None,
) -> NativeHookReport:
    """Compare reviewed sites only when the selected executable and binaries match the catalog."""
    game = game_dir.expanduser().resolve()
    exe = game / "dirttown.exe"
    if not _regular_file(exe):
        raise ValueError(f"dirttown.exe not found in {game}")
    exe_sha = core.sha256_file(exe)
    release = None
    build_id = None
    records = {}
    note = ""
    try:
        catalog = _read_catalog(loader_dir / CATALOG_FILENAME)
        release = catalog["release"]
        build = catalog["builds"].get(exe_sha)
        if (isinstance(build, dict) and isinstance(build.get("build_id"), str)
                and re.fullmatch(r"[0-9]{5,16}", build["build_id"]) and isinstance(build.get("mods"), dict)):
            build_id, records = build["build_id"], build["mods"]
        else:
            note = "The selected executable has no exact match in the native hook catalog."
    except (OSError, ValueError) as error:
        note = str(error)

    coverage = []
    sites: list[HookSite] = []
    host = core.find_host_dll(kit_dir, loader_dir)
    evidence_host, operations = _coverage_for("<host>", "Bundled runtime host", host, records)
    coverage.append(evidence_host)
    sites.extend(operations)
    for mod in mods:
        if mod.is_native:
            evidence, operations = _coverage_for(mod.id, mod.name, mod.plugin_dll, records)
            coverage.append(evidence)
            sites.extend(operations)
        elif mod.kind in ("community", "proxy_version", "proxy_winmm"):
            coverage.append(HookCoverage(mod.id, mod.name, "unverified", "This package is outside the native SDK audit."))
    translations = ()
    if from_build is not None:
        if note or evidence_host.status != "audited" or host is None or core.sha256_file(exe) != exe_sha:
            raise ValueError("Translation requires an audited host and executable.")
        translations = _translate_host_calls(catalog, host, from_build, exe_sha)
    return NativeHookReport(build_id, exe_sha, release, tuple(coverage), _find_overlaps(sites),
                            explicit_chainloads, note, from_build, translations)


def format_native_hooks(report: NativeHookReport) -> str:
    build = report.build_id or "no audited build match"
    lines = [f"Native hook overlaps · {build}"]
    if report.note:
        lines.append(report.note)
    for entry in report.coverage:
        detail = f"{entry.sites} audited site(s)" if entry.status == "audited" else entry.detail
        lines.append(f"[{entry.status}] {entry.name} ({entry.mod_id}) · {detail}")
    if report.from_build is not None:
        lines.append(f"Host calls from {report.from_build} to {build} · preview only")
        for item in report.translations:
            lines.append(f"{item.role}  0x{item.source.rva:X} → 0x{item.destination.rva:X}")
        lines.append("Third-party calls, jumps and byte patches remain unverified.")
    if report.explicit_chainloads:
        lines.append("Explicit chainloads have no native hook evidence.")
    labels = {
        "collision": "conflicting ranges", "chainable": "chainable site",
        "identical-patch": "identical patch", "unverified": "overlap with unknown effect",
    }
    shared: dict[tuple[str, str, str], int] = {}
    for overlap in report.overlaps:
        left, right = overlap.left, overlap.right
        if overlap.status in ("chainable", "identical-patch"):
            pair = overlap.status, left.mod_id, right.mod_id
            shared[pair] = shared.get(pair, 0) + 1
            continue
        lines.append(
            f"[{labels[overlap.status]}] {left.mod_id} {left.kind} [0x{left.rva:X}, 0x{left.end:X}) "
            f"and {right.mod_id} {right.kind} [0x{right.rva:X}, 0x{right.end:X})"
        )
    for (status, left_id, right_id), count in sorted(shared.items()):
        lines.append(f"[{labels[status]}] {left_id} and {right_id} · {count} site(s)")
    if not report.overlaps and any(entry.status == "audited" and entry.sites for entry in report.coverage):
        lines.append("No ranges overlap across the audited sites in this selection.")
    lines.append("The report covers static audited sites. Runtime conditions and external hooks can change what loads.")
    return "\n".join(lines)
