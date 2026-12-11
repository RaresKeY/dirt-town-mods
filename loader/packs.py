"""Offline shareable modlist/preset & drag-and-drop modpack ZIP engine for Dirt Town.

100% offline (zero network calls) and strictly stdlib-only so it runs identically in
the portable Windows x64 tkinter bundle, the Linux PySide6 GUI, and CLI commands.

Supports three portable formats sharing one validated schema (`dirt-town-modpack` v1):
- Share codes (`DTPACK1:...`): compact zlib + URL-safe base64 preset strings.
- Preset JSON files (`*.dtpreset.json`): human-readable modlist + optional scrubbed configs.
- Bundled modpack ZIPs (`*.dtpack.zip`): self-contained archives with unpacked `mods/<id>/`
  subtrees, optional `configs/<target>/...`, `dt-pack.json`, and root `SHA256SUMS`.
"""

from __future__ import annotations

import base64
import binascii
from collections.abc import Collection, Sequence
from dataclasses import dataclass, field
import datetime as dt
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import secrets
import tempfile
from typing import Any, NamedTuple
from urllib.parse import urlsplit
import zipfile
import zlib

from core import (
    HOST_DLL_NAME,
    ID_PATTERN,
    LEGACY_TOW_ID,
    LOADER_VERSION,
    MOD_KIND_LABELS,
    OWN_HOST_SIGNATURE,
    PKG_META_FILENAME,
    PROFILE_NAME_RE,
    ModPackage,
    _is_archive_junk,
    _mods_conflict,
    _safe_relpath,
    atomic_write,
    discover_mod_config_files,
    discover_mods,
    import_mod_zip,
    is_first_party_dll_digest,
    collect_untrusted_dll_entries,
    load_profiles,
    normalize_chainload_name,
    operation_lock,
    read_config_text,
    reconcile_mod_selection,
    save_profile,
    write_config_text,
)
from diagnostics import PrivacyScrubber
from library import install_imported_package
from verify import sha256_bytes, sha256_file


PACK_FORMAT = "dirt-town-modpack"
PACK_SCHEMA_VERSION = 1
PACK_MANIFEST_FILENAME = "dt-pack.json"
PRESET_FILE_SUFFIX = ".dtpreset.json"
PACK_ZIP_SUFFIX = ".dtpack.zip"
SHARE_CODE_PREFIX = "DTPACK1:"
PENDING_SHARE_IMPORTS_FILENAME = "pending-share-imports.json"

ALL_IN_ONE_BUNDLE_URL = "https://github.com/RaresKeY/dirt-town-mods/releases/latest"
GITHUB_RELEASES_URL = "https://github.com/RaresKeY/dirt-town-mods/releases/latest"
FIRST_PARTY_SOURCE_LABEL = "Dirt Town Mods (All-in-One Bundle / GitHub Releases)"
UNKNOWN_SOURCE_LABEL = "Unknown source — ask the pack creator or use a bundled .dtpack.zip"

# Catalog of current first-party packages under mods/.
FIRST_PARTY_MOD_IDS: frozenset[str] = frozenset({
    "asset-overlay",
    "baja-buggy",
    "core-optimizations",
    "dlss",
    "engine-sounds",
    "flowing-water",
    "fsr",
    "heavy-shaders",
    "ingame-control",
    "materials",
    "multiplayer-optimizations",
    "outlines",
    "qh400-helicopter",
    "resolution-picker",
    "ridge10-glider",
    "s70-skidsteer",
    "tx240-trencher",
    "vehicle-framework",
    "vehicle-optimization",
    "visual-overhaul",
})

_SAFE_HTTP_URL_RE = re.compile(r"https?://[^\s<>\"'`]+", re.IGNORECASE)

MAX_PACK_IMPORT_BYTES = 2 << 30  # 2 GiB
MAX_PACK_IMPORT_FILES = 16384
MAX_PACK_MODS = 128
MAX_PRESET_JSON_BYTES = 512 * 1024
MAX_SHARE_CODE_CHARS = 65536
MAX_CONFIG_FILE_BYTES = 64 * 1024
MAX_TOTAL_INLINE_CONFIG_BYTES = 256 * 1024

FORBIDDEN_PACK_BASENAMES: frozenset[str] = frozenset({
    "dirttown.exe",
    "data.pack",
    "nvngx_dlss.dll",
    "_nvngx.dll",
    "nvngx.dll",
    "amd_fidelityfx_upscaler_dx12.dll",
    "amd_fidelityfx_dx12.dll",
    ".dt-mod-state.json",
    "dt_mods.log",
    "dt_dlss.log",
    "dt_materials.log",
    "steam_api64.dll",
    "sdl3.dll",
})

NESTED_ARCHIVE_MAGICS: tuple[bytes, ...] = (
    b"PK\x03\x04",
    b"PK\x05\x06",
    b"7z\xbc\xaf\x27\x1c",
    b"\x1f\x8b",
)

_ALLOWED_PACK_CONFIG_EXTS: frozenset[str] = frozenset({".toml", ".ini", ".cfg"})
_FORBIDDEN_CONFIG_BASENAMES: frozenset[str] = FORBIDDEN_PACK_BASENAMES | frozenset({
    "mod.json",
    PKG_META_FILENAME.lower(),
    "dt_mods.toml",
    "dt_mods.ingame.toml",
})
_VALID_CONFIG_TARGETS: frozenset[str] = frozenset({"game", "profile", "mod"})
_SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
_BASE64_URL_RE = re.compile(r"^[A-Za-z0-9_-]+=*$")
_CHUNK_SIZE = 1 << 20  # 1 MiB streaming buffer
_MAX_SHA256SUMS_BYTES = 4 << 20
_MAX_PACK_CONFIGS = 512
_MAX_NAME_CHARS = 120
_MAX_DESC_CHARS = 2000
_MAX_AUTHOR_CHARS = 120
_MAX_HINT_CHARS = 512
_MAX_NOTE_CHARS = 400
_ALREADY_COMPRESSED_EXTS: frozenset[str] = frozenset({
    ".png", ".jpg", ".jpeg", ".webp", ".gif", ".ogg", ".mp3", ".flac",
})


@dataclass(frozen=True)
class PackModEntry:
    id: str
    name: str
    version: str
    kind: str
    multiplayer_scope: str
    multiplayer_note: str = ""
    content_sha256: str = ""
    bundled: bool = False
    bundled_path: str = ""
    contains_dll: bool = False
    requires: tuple[str, ...] = ()
    conflicts: tuple[str, ...] = ()
    source_hint: str = ""
    needs_provider: bool = False


@dataclass(frozen=True)
class PackConfigEntry:
    mod_id: str
    target: str
    relpath: str
    sha256: str
    bundled_path: str = ""
    text: str | None = None


class ModDownloadSource(NamedTuple):
    label: str
    url: str


@dataclass(frozen=True)
class PackModInspection:
    entry: PackModEntry
    status: str  # "exact_match" | "version_mismatch" | "new_bundled" | "missing"
    local_version: str = ""
    local_sha256: str = ""
    local_from_kit: bool = False
    overwrite_risk: str = "none"  # "none" | "different_version" | "same_version_diff_hash" | "kit_shadow"
    contains_dll: bool = False
    bundled_bytes: int = 0
    is_first_party: bool = False
    source_label: str = ""
    source_url: str = ""
    required_for_coop: bool = False
    local_revision_sha256: str = ""
    retained_requires: tuple[str, ...] = ()
    ambiguous_retained_match: bool = False


PackModStatus = PackModInspection


@dataclass(frozen=True)
class PackInspection:
    source_kind: str  # "pack_zip" | "preset_json" | "share_code"
    source_label: str
    mode: str  # "bundled" | "preset"
    name: str
    description: str
    author: str
    created_utc: str
    loader_version: str
    game_build: str
    steam_branch: str
    scope_filter: str
    overlay_order: tuple[str, ...]
    chainload_dlls: tuple[str, ...]
    mods: tuple[PackModInspection, ...]
    configs: tuple[PackConfigEntry, ...]
    dll_mod_ids: tuple[str, ...]
    untrusted_dll_mod_ids: tuple[str, ...]
    solo_only_ids: tuple[str, ...]
    provider_mod_ids: tuple[str, ...]
    warnings: tuple[str, ...]
    manifest: dict[str, Any] = field(hash=False)
    missing_mods: tuple[PackModInspection, ...] = ()
    missing_first_party_mods: tuple[PackModInspection, ...] = ()
    missing_coop_required_mods: tuple[PackModInspection, ...] = ()
    can_import_partial: bool = True
    requires_partial_confirmation: bool = False
    share_code: str = ""


@dataclass(frozen=True)
class PendingShareResume:
    profile_name: str
    pack_name: str
    share_code: str
    original_missing_ids: tuple[str, ...]
    newly_installed_ids: tuple[str, ...]
    still_missing_ids: tuple[str, ...]
    still_missing_coop_ids: tuple[str, ...]
    still_missing_first_party_ids: tuple[str, ...]
    ready_to_complete: bool
    has_progress: bool
    include_client_only: bool = True
    created_at: str = ""


@dataclass(frozen=True)
class PackExportResult:
    out_path: Path | None
    mode: str
    name: str
    manifest: dict[str, Any] = field(hash=False)
    share_code: str = ""
    mod_count: int = 0
    bundled_mod_count: int = 0
    config_count: int = 0
    total_bytes: int = 0
    excluded_mod_ids: tuple[str, ...] = ()
    warnings: tuple[str, ...] = ()


@dataclass(frozen=True)
class PackImportResult:
    profile_name: str
    mode: str
    imported_mods: tuple[ModPackage, ...]
    skipped_existing_ids: tuple[str, ...]
    exact_match_ids: tuple[str, ...]
    mismatched_ids: tuple[str, ...]
    missing_ids: tuple[str, ...]
    enabled_ids: tuple[str, ...]
    overlay_order: tuple[str, ...]
    chainload_dlls: tuple[str, ...]
    configs_written: tuple[str, ...]
    warnings: tuple[str, ...]
    partial_import: bool = False
    pending_resume_saved: bool = False


def is_first_party_mod(mod_id: str) -> bool:
    """Return True if `mod_id` is in the canonical first-party Dirt Town mods catalog."""
    return str(mod_id or "").strip().lower() in FIRST_PARTY_MOD_IDS


def _extract_safe_http_url(text: str) -> str:
    """Extract a validated http/https URL from display text, or return empty string."""
    raw = str(text or "").strip()
    if not raw:
        return ""
    match = _SAFE_HTTP_URL_RE.search(raw)
    if not match:
        return ""
    cand = match.group(0).rstrip(".,);]")
    if any(ord(ch) < 32 or ord(ch) == 127 for ch in cand):
        return ""
    parsed = urlsplit(cand)
    if parsed.scheme.lower() not in ("http", "https") or not parsed.netloc:
        return ""
    return cand


def resolve_mod_download_source(mod_id: str, explicit_source: str | None = None) -> ModDownloadSource:
    """Resolve a safe display source label and optional clickable http(s) URL for a mod.

    First-party Dirt Town mods always resolve to the canonical official GitHub Releases URL
    so untrusted share codes cannot redirect official mod downloads to third-party sites.
    """
    if is_first_party_mod(mod_id):
        return ModDownloadSource(FIRST_PARTY_SOURCE_LABEL, ALL_IN_ONE_BUNDLE_URL)
    if str(mod_id or "").strip().lower() == LEGACY_TOW_ID:
        return ModDownloadSource("Standalone Tow-Chain Optimization (older GitHub releases)",
                                 GITHUB_RELEASES_URL.removesuffix("/latest"))
    hint = " ".join(str(explicit_source or "").split())[:_MAX_HINT_CHARS]
    if hint:
        return ModDownloadSource(hint, _extract_safe_http_url(hint))
    return ModDownloadSource(UNKNOWN_SOURCE_LABEL, "")


def canonical_mp_scope(scope: str) -> str:
    """Normalize any 8-scope or 3-scope multiplayer value to client_only | solo_only | all_players."""
    norm = str(scope or "").strip().lower()
    if norm == "client_only":
        return "client_only"
    if norm in ("solo_only", "unsynced"):
        return "solo_only"
    return "all_players"


def _strict_relpath(raw: str) -> PurePosixPath:
    if not isinstance(raw, str) or "\x00" in raw:
        raise ValueError(f"Unsafe relative path: {raw!r}")
    rel = _safe_relpath(raw)
    if any(part in ("", ".", "..") for part in rel.parts):
        raise ValueError(f"Unsafe relative path: {raw!r}")
    return rel


def _has_nested_archive_magic(head: bytes) -> bool:
    return any(head.startswith(magic) for magic in NESTED_ARCHIVE_MAGICS)


def _should_skip_mod_content_rel(rel: PurePosixPath) -> bool:
    """Files excluded from deterministic mod content hashes (keeps omit_media parity)."""
    if not rel.parts:
        return True
    if rel.parts[0] == "media":
        return True
    if "__pycache__" in rel.parts:
        return True
    if rel.name in (PKG_META_FILENAME, "SHA256SUMS"):
        return True
    return False


def _hash_content_pairs(pairs: list[tuple[str, str]]) -> str:
    hasher = hashlib.sha256()
    for rel_posix, file_digest in sorted(pairs):
        hasher.update(f"{rel_posix}:{file_digest}\n".encode("utf-8"))
    return hasher.hexdigest()


def compute_mod_content_sha256(mod_root: Path) -> str:
    """Compute a deterministic 64-hex SHA-256 over a mod directory's runtime content.

    Rejects symlinks, ignores `media/`, `__pycache__/`, `.dt-pkg.json`, and `SHA256SUMS`,
    sorts relative POSIX paths, and hashes `f"{rel}:{file_sha256}\\n"`.
    """
    if mod_root.is_symlink() or not mod_root.is_dir():
        raise ValueError(f"Invalid mod directory: {mod_root}")
    root_resolved = mod_root.resolve()
    pairs: list[tuple[str, str]] = []

    for dirpath_str, dirnames, filenames in os.walk(mod_root, followlinks=False):
        cur_dir = Path(dirpath_str)
        # Validate every child directory for symlinks before pruning ignored subtrees.
        kept_dirs: list[str] = []
        for dname in sorted(dirnames):
            dpath = cur_dir / dname
            if dpath.is_symlink():
                raise ValueError(f"Symlink directory rejected inside mod package: {dpath}")
            rel_dir = PurePosixPath(dpath.relative_to(mod_root).as_posix())
            if rel_dir.parts[0] == "media" or "__pycache__" in rel_dir.parts:
                continue
            kept_dirs.append(dname)
        dirnames[:] = kept_dirs

        for fname in sorted(filenames):
            fpath = cur_dir / fname
            if fpath.is_symlink():
                raise ValueError(f"Symlink file rejected inside mod package: {fpath}")
            if not fpath.is_file():
                continue
            rel = PurePosixPath(fpath.relative_to(mod_root).as_posix())
            if _should_skip_mod_content_rel(rel):
                continue
            if not fpath.resolve().is_relative_to(root_resolved):
                raise ValueError(f"Path escapes mod directory: {rel.as_posix()}")
            pairs.append((rel.as_posix(), sha256_file(fpath)))

    return _hash_content_pairs(pairs)


def default_pack_filename(name: str, *, bundled: bool) -> str:
    """Build a filesystem-safe filename for a modpack ZIP or preset JSON."""
    slug = re.sub(r"[^a-z0-9_-]+", "-", (name or "").strip().lower())
    slug = re.sub(r"-{2,}", "-", slug).strip("-_")
    if not slug:
        slug = "dirt-town-pack"
    slug = slug[:64].rstrip("-_") or "dirt-town-pack"
    return f"{slug}{PACK_ZIP_SUFFIX}" if bundled else f"{slug}{PRESET_FILE_SUFFIX}"


def is_share_code(text: str) -> bool:
    """Return True if `text` looks like a Dirt Town `DTPACK1:...` share code."""
    if not isinstance(text, str):
        return False
    cleaned = text.strip()
    return cleaned.startswith(SHARE_CODE_PREFIX) and len(cleaned) > len(SHARE_CODE_PREFIX)


def _find_zip_pack_prefix(archive: zipfile.ZipFile) -> tuple[str, ...] | None:
    """Locate `dt-pack.json` at ZIP root or inside a single top-level wrapper folder."""
    rels: list[PurePosixPath] = []
    for info in archive.infolist():
        if info.is_dir():
            continue
        try:
            rel = _strict_relpath(info.filename)
        except ValueError:
            return None
        if not _is_archive_junk(rel):
            rels.append(rel)
    if not rels:
        return None
    if any(r == PurePosixPath(PACK_MANIFEST_FILENAME) for r in rels):
        return ()
    if all(len(r.parts) >= 2 for r in rels):
        tops = {r.parts[0] for r in rels}
        if len(tops) == 1:
            top = next(iter(tops))
            if any(r == PurePosixPath(top, PACK_MANIFEST_FILENAME) for r in rels):
                return (top,)
    return None


def is_pack_file(path: Path) -> bool:
    """Fast, safe check whether `path` is a Dirt Town preset JSON or modpack ZIP (never raises)."""
    try:
        p = Path(path).expanduser()
        if p.is_symlink() or not p.is_file():
            return False
        low = p.name.lower()
        if low.endswith(PRESET_FILE_SUFFIX) or low.endswith(".dtpack.json"):
            return True
        if low.endswith(".json"):
            if p.stat().st_size > MAX_PRESET_JSON_BYTES:
                return False
            raw = json.loads(p.read_text(encoding="utf-8"))
            return isinstance(raw, dict) and raw.get("format") == PACK_FORMAT
        if low.endswith(".zip"):
            with zipfile.ZipFile(p, "r") as zf:
                return _find_zip_pack_prefix(zf) is not None
        return False
    except Exception:
        return False


def _validate_config_relpath(raw_rel: str) -> PurePosixPath:
    rel = _strict_relpath(raw_rel)
    if rel.suffix.lower() not in _ALLOWED_PACK_CONFIG_EXTS:
        raise ValueError(f"Disallowed config extension in pack: {raw_rel!r}")
    if rel.name.lower() in _FORBIDDEN_CONFIG_BASENAMES:
        raise ValueError(f"Forbidden config filename in pack: {raw_rel!r}")
    return rel


def _validate_manifest(raw: Any, *, require_mode: str | None = None) -> tuple[dict[str, Any], tuple[PackModEntry, ...], tuple[PackConfigEntry, ...]]:
    """Validate and normalize a `dirt-town-modpack` v1 manifest object."""
    if not isinstance(raw, dict):
        raise ValueError("Pack manifest must be a JSON object")
    if raw.get("format") != PACK_FORMAT:
        raise ValueError(f"Unsupported pack format {raw.get('format')!r} (expected {PACK_FORMAT!r})")
    schema = raw.get("schema")
    if type(schema) is not int or schema != PACK_SCHEMA_VERSION:
        raise ValueError(f"Unsupported pack schema {schema!r} (expected {PACK_SCHEMA_VERSION})")
    mode = raw.get("mode")
    if mode not in ("preset", "bundled"):
        raise ValueError(f"Invalid pack mode {mode!r} (expected 'preset' or 'bundled')")
    if require_mode is not None and mode != require_mode:
        raise ValueError(f"Expected pack mode {require_mode!r}, got {mode!r}")

    raw_name = raw.get("name")
    if not isinstance(raw_name, str) or not raw_name.strip():
        raise ValueError("Pack manifest requires a non-empty 'name'")
    name = " ".join(raw_name.split())
    if len(name) > _MAX_NAME_CHARS:
        raise ValueError(f"Pack name exceeds {_MAX_NAME_CHARS} characters")

    raw_desc = raw.get("description", "")
    if raw_desc is None:
        raw_desc = ""
    if not isinstance(raw_desc, str):
        raise ValueError("Pack 'description' must be a string")
    description = raw_desc.strip()
    if len(description) > _MAX_DESC_CHARS:
        raise ValueError(f"Pack description exceeds {_MAX_DESC_CHARS} characters")

    raw_author = raw.get("author", "")
    if raw_author is None:
        raw_author = ""
    if not isinstance(raw_author, str):
        raise ValueError("Pack 'author' must be a string")
    author = " ".join(raw_author.split())
    if len(author) > _MAX_AUTHOR_CHARS:
        raise ValueError(f"Pack author exceeds {_MAX_AUTHOR_CHARS} characters")

    created_utc = str(raw.get("created_utc", "") or "").strip()[:64]
    loader_version = str(raw.get("loader_version", "") or "").strip()[:32]
    game_build = str(raw.get("game_build", "") or "").strip()[:32]
    steam_branch = str(raw.get("steam_branch", "") or "").strip()[:64]

    scope_filter = str(raw.get("scope_filter", "all") or "all").strip()
    if scope_filter not in ("all", "coop_only"):
        raise ValueError(f"Invalid pack scope_filter {scope_filter!r}")

    raw_order = raw.get("overlay_order", [])
    if not isinstance(raw_order, list):
        raise ValueError("Pack 'overlay_order' must be a list")
    overlay_order: list[str] = []
    for oid in raw_order:
        if not isinstance(oid, str) or not ID_PATTERN.fullmatch(oid):
            raise ValueError(f"Invalid overlay mod id in pack overlay_order: {oid!r}")
        if oid not in overlay_order:
            overlay_order.append(oid)

    raw_chain = raw.get("chainload_dlls", [])
    if not isinstance(raw_chain, list):
        raise ValueError("Pack 'chainload_dlls' must be a list")
    chainload_dlls: list[str] = []
    for dll in raw_chain:
        if not isinstance(dll, str):
            raise ValueError(f"Invalid chainload DLL entry: {dll!r}")
        norm_dll = normalize_chainload_name(dll)
        if not any(x.lower() == norm_dll.lower() for x in chainload_dlls):
            chainload_dlls.append(norm_dll)

    raw_mods = raw.get("mods")
    if not isinstance(raw_mods, list):
        raise ValueError("Pack manifest requires a 'mods' list")
    if len(raw_mods) > MAX_PACK_MODS:
        raise ValueError(f"Pack exceeds maximum mod count ({len(raw_mods)} > {MAX_PACK_MODS})")

    mod_entries: list[PackModEntry] = []
    seen_ids: set[str] = set()
    for item in raw_mods:
        if not isinstance(item, dict):
            raise ValueError("Each entry in pack 'mods' must be an object")
        mod_id = item.get("id")
        if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id):
            raise ValueError(f"Invalid mod id in pack: {mod_id!r}")
        if mod_id in seen_ids:
            raise ValueError(f"Duplicate mod id in pack: {mod_id!r}")
        seen_ids.add(mod_id)

        m_name = str(item.get("name", mod_id) or mod_id).strip() or mod_id
        m_ver = str(item.get("version", "") or "").strip()[:64]
        m_kind = str(item.get("kind", "") or "").strip()
        if m_kind and m_kind not in MOD_KIND_LABELS:
            raise ValueError(f"Unsupported mod kind {m_kind!r} for mod {mod_id!r}")

        mp_scope = canonical_mp_scope(str(item.get("multiplayer_scope", "all_players") or "all_players"))
        raw_note = item.get("multiplayer_note", "")
        if raw_note is None:
            raw_note = ""
        if not isinstance(raw_note, str):
            raise ValueError(f"Invalid multiplayer_note for mod {mod_id!r}")
        mp_note = " ".join(raw_note.split())[:_MAX_NOTE_CHARS]

        content_sha = str(item.get("content_sha256", "") or "").strip().lower()
        if content_sha and not _SHA256_RE.fullmatch(content_sha):
            raise ValueError(f"Invalid content_sha256 for mod {mod_id!r}")

        bundled = bool(item.get("bundled", False))
        bundled_path = str(item.get("bundled_path", "") or "").strip()
        if bundled:
            if mode != "bundled":
                raise ValueError(f"Preset-mode pack cannot mark mod {mod_id!r} as bundled")
            expected_bp = f"mods/{mod_id}"
            if bundled_path:
                bp_rel = _strict_relpath(bundled_path)
                if bp_rel.as_posix() != expected_bp:
                    raise ValueError(f"Bundled path {bundled_path!r} must match {expected_bp!r}")
            bundled_path = expected_bp
        else:
            bundled_path = ""

        contains_dll = bool(item.get("contains_dll", False))

        reqs: list[str] = []
        raw_reqs = item.get("requires", [])
        if not isinstance(raw_reqs, list):
            raise ValueError(f"Invalid 'requires' for mod {mod_id!r}")
        for rid in raw_reqs:
            if not isinstance(rid, str) or not ID_PATTERN.fullmatch(rid):
                raise ValueError(f"Invalid required mod id {rid!r} for mod {mod_id!r}")
            if rid != mod_id and rid not in reqs:
                reqs.append(rid)

        confs: list[str] = []
        raw_confs = item.get("conflicts", [])
        if not isinstance(raw_confs, list):
            raise ValueError(f"Invalid 'conflicts' for mod {mod_id!r}")
        for cid in raw_confs:
            if not isinstance(cid, str) or not ID_PATTERN.fullmatch(cid):
                raise ValueError(f"Invalid conflict mod id {cid!r} for mod {mod_id!r}")
            if cid != mod_id and cid not in confs:
                confs.append(cid)

        raw_hint = item.get("source_hint", "")
        if raw_hint is None:
            raw_hint = ""
        if not isinstance(raw_hint, str):
            raise ValueError(f"Invalid source_hint for mod {mod_id!r}")
        source_hint = raw_hint.strip()[:_MAX_HINT_CHARS]
        needs_provider = bool(item.get("needs_provider", False))

        mod_entries.append(
            PackModEntry(
                id=mod_id,
                name=m_name,
                version=m_ver,
                kind=m_kind,
                multiplayer_scope=mp_scope,
                multiplayer_note=mp_note,
                content_sha256=content_sha,
                bundled=bundled,
                bundled_path=bundled_path,
                contains_dll=contains_dll,
                requires=tuple(reqs),
                conflicts=tuple(confs),
                source_hint=source_hint,
                needs_provider=needs_provider,
            )
        )

    raw_configs = raw.get("configs", [])
    if not isinstance(raw_configs, list):
        raise ValueError("Pack 'configs' must be a list")
    if len(raw_configs) > _MAX_PACK_CONFIGS:
        raise ValueError(f"Pack exceeds maximum config count ({len(raw_configs)} > {_MAX_PACK_CONFIGS})")

    config_entries: list[PackConfigEntry] = []
    seen_cfg_keys: set[tuple[str, str, str]] = set()
    total_inline_bytes = 0
    for citem in raw_configs:
        if not isinstance(citem, dict):
            raise ValueError("Each entry in pack 'configs' must be an object")
        c_mod_id = citem.get("mod_id")
        if not isinstance(c_mod_id, str) or not ID_PATTERN.fullmatch(c_mod_id):
            raise ValueError(f"Invalid config mod_id: {c_mod_id!r}")
        target = citem.get("target")
        if target not in _VALID_CONFIG_TARGETS:
            raise ValueError(f"Invalid config target {target!r} (expected game, profile, or mod)")
        raw_rel = citem.get("relpath")
        if not isinstance(raw_rel, str):
            raise ValueError(f"Invalid config relpath: {raw_rel!r}")
        rel_posix = _validate_config_relpath(raw_rel).as_posix()

        c_sha = str(citem.get("sha256", "") or "").strip().lower()
        if not _SHA256_RE.fullmatch(c_sha):
            raise ValueError(f"Invalid config sha256 for {rel_posix!r}")

        dedup_key = (target, c_mod_id if target == "mod" else "", rel_posix.lower())
        if dedup_key in seen_cfg_keys:
            raise ValueError(f"Duplicate config entry in pack: {target}:{rel_posix}")
        seen_cfg_keys.add(dedup_key)

        c_bundled_path = str(citem.get("bundled_path", "") or "").strip()
        c_text = citem.get("text")
        if c_text is not None:
            if not isinstance(c_text, str) or "\x00" in c_text:
                raise ValueError(f"Config text must be valid non-binary text: {rel_posix!r}")
            enc = c_text.encode("utf-8")
            if len(enc) > MAX_CONFIG_FILE_BYTES:
                raise ValueError(f"Inline config exceeds {MAX_CONFIG_FILE_BYTES} B limit: {rel_posix!r}")
            total_inline_bytes += len(enc)
            if total_inline_bytes > MAX_TOTAL_INLINE_CONFIG_BYTES:
                raise ValueError(f"Inline configs exceed {MAX_TOTAL_INLINE_CONFIG_BYTES} B total limit")
            if sha256_bytes(enc) != c_sha:
                raise ValueError(f"Inline config SHA-256 mismatch: {rel_posix!r}")

        if mode == "bundled":
            if not c_bundled_path:
                raise ValueError(f"Bundled pack config requires 'bundled_path': {rel_posix!r}")
            bp = _strict_relpath(c_bundled_path).as_posix()
            allowed_bps = {f"configs/{target}/{rel_posix}"}
            if target == "mod":
                allowed_bps.add(f"configs/mod/{c_mod_id}/{rel_posix}")
            if bp not in allowed_bps:
                raise ValueError(f"Invalid config bundled_path {c_bundled_path!r} for {target}:{rel_posix}")
            c_bundled_path = bp
        else:
            if c_text is None:
                raise ValueError(f"Preset config entry requires inline 'text': {rel_posix!r}")
            c_bundled_path = ""

        config_entries.append(
            PackConfigEntry(
                mod_id=c_mod_id,
                target=target,
                relpath=rel_posix,
                sha256=c_sha,
                bundled_path=c_bundled_path,
                text=c_text,
            )
        )

    normalized: dict[str, Any] = {
        "format": PACK_FORMAT,
        "schema": PACK_SCHEMA_VERSION,
        "mode": mode,
        "name": name,
        "description": description,
        "author": author,
        "created_utc": created_utc,
        "loader_version": loader_version,
        "game_build": game_build,
        "steam_branch": steam_branch,
        "scope_filter": scope_filter,
        "overlay_order": overlay_order,
        "chainload_dlls": chainload_dlls,
        "mods": [_mod_entry_to_dict(m) for m in mod_entries],
        "configs": [_config_entry_to_dict(c) for c in config_entries],
    }
    return normalized, tuple(mod_entries), tuple(config_entries)


def _mod_entry_to_dict(entry: PackModEntry) -> dict[str, Any]:
    return {
        "id": entry.id,
        "name": entry.name,
        "version": entry.version,
        "kind": entry.kind,
        "multiplayer_scope": entry.multiplayer_scope,
        "multiplayer_note": entry.multiplayer_note,
        "content_sha256": entry.content_sha256,
        "bundled": entry.bundled,
        "bundled_path": entry.bundled_path,
        "contains_dll": entry.contains_dll,
        "requires": list(entry.requires),
        "conflicts": list(entry.conflicts),
        "source_hint": entry.source_hint,
        "needs_provider": entry.needs_provider,
    }


def _config_entry_to_dict(entry: PackConfigEntry) -> dict[str, Any]:
    data: dict[str, Any] = {
        "mod_id": entry.mod_id,
        "target": entry.target,
        "relpath": entry.relpath,
        "sha256": entry.sha256,
    }
    if entry.bundled_path:
        data["bundled_path"] = entry.bundled_path
    if entry.text is not None:
        data["text"] = entry.text
    return data


def encode_share_code(manifest: dict[str, Any]) -> str:
    """Encode a validated preset-mode manifest as `DTPACK1:<urlsafe_b64_no_pad_of_zlib_utf8_json>`."""
    normalized, _, _ = _validate_manifest(manifest, require_mode="preset")
    raw_json = json.dumps(normalized, separators=(",", ":"), ensure_ascii=False, sort_keys=True).encode("utf-8")
    if len(raw_json) > MAX_PRESET_JSON_BYTES:
        raise ValueError(f"Preset JSON exceeds {MAX_PRESET_JSON_BYTES} byte limit")
    compressed = zlib.compress(raw_json, level=9)
    b64 = base64.urlsafe_b64encode(compressed).decode("ascii").rstrip("=")
    code = f"{SHARE_CODE_PREFIX}{b64}"
    if len(code) > MAX_SHARE_CODE_CHARS:
        raise ValueError(
            f"Share code exceeds {MAX_SHARE_CODE_CHARS} character limit ({len(code)} chars); "
            "export as a .dtpreset.json file instead"
        )
    return code


def decode_share_code(code: str) -> dict[str, Any]:
    """Decode and strictly validate a `DTPACK1:...` share code with bounded zlib decompression."""
    if not isinstance(code, str):
        raise ValueError("Share code must be a string")
    cleaned = code.strip()
    if len(cleaned) > MAX_SHARE_CODE_CHARS:
        raise ValueError(f"Share code exceeds {MAX_SHARE_CODE_CHARS} character safety limit")
    if not cleaned.startswith(SHARE_CODE_PREFIX):
        raise ValueError(f"Invalid share code prefix (expected {SHARE_CODE_PREFIX!r})")

    # Allow chat/line-wrapped whitespace inside the base64 payload.
    payload = re.sub(r"\s+", "", cleaned[len(SHARE_CODE_PREFIX):])
    if not payload or not _BASE64_URL_RE.fullmatch(payload):
        raise ValueError("Invalid characters in share code payload")

    padded = payload + ("=" * ((-len(payload)) % 4))
    try:
        compressed = base64.urlsafe_b64decode(padded.encode("ascii"))
    except (binascii.Error, ValueError) as exc:
        raise ValueError(f"Invalid base64 in share code: {exc}") from exc

    decomp = zlib.decompressobj()
    try:
        raw = decomp.decompress(compressed, MAX_PRESET_JSON_BYTES + 1)
        if len(raw) > MAX_PRESET_JSON_BYTES or decomp.unconsumed_tail:
            raise ValueError(f"Share code decompressed size exceeds {MAX_PRESET_JSON_BYTES} byte safety limit")
        remaining = (MAX_PRESET_JSON_BYTES + 1) - len(raw)
        tail = decomp.flush(remaining)
        raw += tail
        if len(raw) > MAX_PRESET_JSON_BYTES or not decomp.eof:
            raise ValueError(f"Share code decompressed size exceeds {MAX_PRESET_JSON_BYTES} byte safety limit")
    except zlib.error as exc:
        raise ValueError(f"Corrupt or invalid share code compression: {exc}") from exc

    try:
        parsed = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"Invalid JSON inside share code: {exc}") from exc

    normalized, _, _ = _validate_manifest(parsed, require_mode="preset")
    return normalized


def _mod_contains_dll(mod: ModPackage) -> bool:
    if mod.plugin_dll is not None or mod.kind in ("proxy_version", "proxy_winmm"):
        return True
    if not mod.root_dir.is_dir() or mod.root_dir.is_symlink():
        return False
    for dirpath_str, dirnames, filenames in os.walk(mod.root_dir, followlinks=False):
        cur = Path(dirpath_str)
        kept: list[str] = []
        for dname in dirnames:
            dpath = cur / dname
            if dpath.is_symlink():
                continue
            rel_dir = PurePosixPath(dpath.relative_to(mod.root_dir).as_posix())
            if rel_dir.parts[0] == "media" or "__pycache__" in rel_dir.parts:
                continue
            kept.append(dname)
        dirnames[:] = kept
        for fname in filenames:
            if fname.lower().endswith(".dll"):
                return True
    return False


def _expand_requires_closure(
    seed_ids: list[str],
    by_id: dict[str, ModPackage],
    warnings: list[str],
) -> set[str]:
    selected: set[str] = set()
    stack = list(seed_ids)
    while stack:
        cur = stack.pop()
        if cur in selected:
            continue
        mod = by_id.get(cur)
        if mod is None:
            continue
        selected.add(cur)
        for dep in mod.requires:
            if dep not in by_id:
                warnings.append(f"Required dependency '{dep}' (needed by '{cur}') is not installed locally.")
            elif dep not in selected:
                stack.append(dep)
    return selected


def _collect_export_configs(
    selected_mods: list[ModPackage],
    *,
    bundled: bool,
    game_dir: Path | None,
    profile_dir: Path | None,
    kit_dir: Path | None,
    data_dir: Path | None,
    warnings: list[str],
) -> tuple[list[PackConfigEntry], dict[str, bytes]]:
    """Discover, classify, scrub, and size-check config files for selected mods."""
    scrubber = PrivacyScrubber(
        game_dir=game_dir,
        kit_dir=kit_dir,
        data_dir=data_dir,
        profile_dir=profile_dir,
    )
    game_root = game_dir.expanduser().resolve() if game_dir is not None else None
    profile_root = profile_dir.expanduser().resolve() if profile_dir is not None else None

    entries: list[PackConfigEntry] = []
    zip_payloads: dict[str, bytes] = {}
    seen_keys: set[tuple[str, str, str]] = set()
    total_inline = 0

    for mod in selected_mods:
        mod_root = mod.root_dir.resolve()
        for cfg_path in discover_mod_config_files(mod, game_dir, profile_dir):
            if cfg_path.is_symlink():
                warnings.append(f"Skipped symlinked config file: {cfg_path.name}")
                continue
            if cfg_path.suffix.lower() not in _ALLOWED_PACK_CONFIG_EXTS:
                continue
            if cfg_path.name.lower() in _FORBIDDEN_CONFIG_BASENAMES:
                continue

            resolved = cfg_path.resolve()
            if game_root is not None and resolved.is_relative_to(game_root):
                target = "game"
                relpath = resolved.relative_to(game_root).as_posix()
            elif profile_root is not None and resolved.is_relative_to(profile_root):
                target = "profile"
                relpath = resolved.relative_to(profile_root).as_posix()
            elif resolved.is_relative_to(mod_root):
                target = "mod"
                relpath = resolved.relative_to(mod_root).as_posix()
            else:
                continue

            try:
                rel_posix = _validate_config_relpath(relpath).as_posix()
            except ValueError:
                continue

            dedup_key = (target, mod.id if target == "mod" else "", rel_posix.lower())
            if dedup_key in seen_keys:
                continue

            try:
                size = resolved.stat().st_size
            except OSError:
                continue
            if size > MAX_CONFIG_FILE_BYTES:
                warnings.append(
                    f"Skipped oversized config '{target}:{rel_posix}' ({size} B > {MAX_CONFIG_FILE_BYTES} B limit)."
                )
                continue

            try:
                raw_text = read_config_text(resolved)
            except ValueError as exc:
                warnings.append(f"Skipped unreadable config '{target}:{rel_posix}': {exc}")
                continue

            scrubbed = scrubber.scrub(raw_text)
            encoded = scrubbed.encode("utf-8")
            if len(encoded) > MAX_CONFIG_FILE_BYTES:
                warnings.append(
                    f"Skipped config '{target}:{rel_posix}' exceeding {MAX_CONFIG_FILE_BYTES} B after scrubbing."
                )
                continue

            if not bundled:
                if total_inline + len(encoded) > MAX_TOTAL_INLINE_CONFIG_BYTES:
                    warnings.append(
                        f"Skipped config '{target}:{rel_posix}' (total inline configs reached "
                        f"{MAX_TOTAL_INLINE_CONFIG_BYTES} B limit)."
                    )
                    continue
                total_inline += len(encoded)

            digest = sha256_bytes(encoded)
            if bundled:
                bp = f"configs/mod/{mod.id}/{rel_posix}" if target == "mod" else f"configs/{target}/{rel_posix}"
                zip_payloads[bp] = encoded
                cfg_entry = PackConfigEntry(
                    mod_id=mod.id,
                    target=target,
                    relpath=rel_posix,
                    sha256=digest,
                    bundled_path=bp,
                    text=None,
                )
            else:
                cfg_entry = PackConfigEntry(
                    mod_id=mod.id,
                    target=target,
                    relpath=rel_posix,
                    sha256=digest,
                    bundled_path="",
                    text=scrubbed,
                )

            seen_keys.add(dedup_key)
            entries.append(cfg_entry)
            if len(entries) >= _MAX_PACK_CONFIGS:
                warnings.append(f"Reached maximum pack config limit ({_MAX_PACK_CONFIGS}); remaining configs omitted.")
                return entries, zip_payloads

    return entries, zip_payloads


def _build_export_plan(
    *,
    mode: str,
    name: str,
    mods: list[ModPackage],
    enabled_ids: set[str] | list[str] | tuple[str, ...],
    overlay_order: list[str] | tuple[str, ...] | None,
    chainload_dlls: list[str] | tuple[str, ...] | None,
    coop_only: bool,
    include_configs: bool,
    game_dir: Path | None,
    profile_dir: Path | None,
    kit_dir: Path | None,
    data_dir: Path | None,
    game_build: str,
    steam_branch: str,
    description: str,
    author: str,
    source_hints: dict[str, str] | None,
) -> tuple[dict[str, Any], list[ModPackage], dict[str, bytes], tuple[str, ...], list[str]]:
    clean_name = " ".join((name or "").split())
    if not clean_name:
        raise ValueError("Pack name must not be empty")
    if len(clean_name) > _MAX_NAME_CHARS:
        raise ValueError(f"Pack name exceeds {_MAX_NAME_CHARS} characters")

    warnings: list[str] = []
    by_id = {m.id: m for m in mods}
    requested_ids = list(dict.fromkeys(enabled_ids))
    unknown_ids = [mid for mid in requested_ids if mid not in by_id]
    if unknown_ids:
        warnings.append(f"Ignored unknown enabled mod id(s): {', '.join(unknown_ids)}.")
    enabled_set = {mid for mid in requested_ids if mid in by_id}

    if coop_only:
        all_players_seeds = [
            m.id for m in mods
            if m.id in enabled_set and canonical_mp_scope(m.multiplayer.scope) == "all_players"
        ]
        selected_set = _expand_requires_closure(all_players_seeds, by_id, warnings)
        excluded = [m.id for m in mods if m.id in enabled_set and m.id not in selected_set]
        dropped_solo = [
            mid for mid in excluded if canonical_mp_scope(by_id[mid].multiplayer.scope) == "solo_only"
        ]
        if dropped_solo:
            warnings.append(
                f"Excluded solo-only mod(s) from co-op pack: {', '.join(dropped_solo)}."
            )
    else:
        seeds = [m.id for m in mods if m.id in enabled_set]
        selected_set = _expand_requires_closure(seeds, by_id, warnings)
        excluded = []

    selected_mods = [m for m in mods if m.id in selected_set]
    if len(selected_mods) > MAX_PACK_MODS:
        raise ValueError(f"Selection exceeds maximum pack mod count ({len(selected_mods)} > {MAX_PACK_MODS})")

    if not selected_mods:
        if coop_only and excluded:
            warnings.append("No co-op (all-players) mods were enabled to include in this pack.")
        else:
            warnings.append("Exported an empty modpack (no mods enabled).")

    hints = source_hints or {}
    bundled = mode == "bundled"
    mod_entries: list[PackModEntry] = []
    solo_included: list[str] = []
    provider_included: list[str] = []

    for mod in selected_mods:
        canon_scope = canonical_mp_scope(mod.multiplayer.scope)
        if canon_scope == "solo_only":
            solo_included.append(mod.id)
        if mod.providers:
            provider_included.append(mod.id)

        content_sha = compute_mod_content_sha256(mod.root_dir)
        has_dll = _mod_contains_dll(mod)
        hint_raw = str(hints.get(mod.id, "") or "").strip()[:_MAX_HINT_CHARS]
        mp_note = " ".join((mod.multiplayer.effective_note or "").split())[:_MAX_NOTE_CHARS]

        mod_entries.append(
            PackModEntry(
                id=mod.id,
                name=mod.name,
                version=mod.version,
                kind=mod.kind,
                multiplayer_scope=canon_scope,
                multiplayer_note=mp_note,
                content_sha256=content_sha,
                bundled=bundled,
                bundled_path=f"mods/{mod.id}" if bundled else "",
                contains_dll=has_dll,
                requires=tuple(mod.requires),
                conflicts=tuple(mod.conflicts),
                source_hint=hint_raw,
                needs_provider=bool(mod.providers),
            )
        )

    if solo_included:
        warnings.append(
            f"Includes solo-only / unsynced multiplayer mod(s): {', '.join(solo_included)}."
        )
    if provider_included:
        warnings.append(
            f"Vendor DLLs are never bundled; each player must supply their own local vendor library for: "
            f"{', '.join(provider_included)}."
        )

    selected_overlay_ids = {m.id for m in selected_mods if m.kind == "overlay"}
    clean_overlay_order: list[str] = []
    for oid in overlay_order or ():
        if oid in selected_overlay_ids and oid not in clean_overlay_order:
            clean_overlay_order.append(oid)

    clean_chainload: list[str] = []
    for dll in chainload_dlls or ():
        norm_dll = normalize_chainload_name(str(dll))
        if not any(x.lower() == norm_dll.lower() for x in clean_chainload):
            clean_chainload.append(norm_dll)

    config_entries: list[PackConfigEntry] = []
    config_payloads: dict[str, bytes] = {}
    if include_configs and selected_mods:
        config_entries, config_payloads = _collect_export_configs(
            selected_mods,
            bundled=bundled,
            game_dir=game_dir,
            profile_dir=profile_dir,
            kit_dir=kit_dir,
            data_dir=data_dir,
            warnings=warnings,
        )

    created_utc = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    raw_manifest: dict[str, Any] = {
        "format": PACK_FORMAT,
        "schema": PACK_SCHEMA_VERSION,
        "mode": mode,
        "name": clean_name,
        "description": (description or "").strip()[:_MAX_DESC_CHARS],
        "author": " ".join((author or "").split())[:_MAX_AUTHOR_CHARS],
        "created_utc": created_utc,
        "loader_version": LOADER_VERSION,
        "game_build": (game_build or "").strip()[:32],
        "steam_branch": (steam_branch or "").strip()[:64],
        "scope_filter": "coop_only" if coop_only else "all",
        "overlay_order": clean_overlay_order,
        "chainload_dlls": clean_chainload,
        "mods": [_mod_entry_to_dict(m) for m in mod_entries],
        "configs": [_config_entry_to_dict(c) for c in config_entries],
    }
    normalized, _, _ = _validate_manifest(raw_manifest, require_mode=mode)
    return normalized, selected_mods, config_payloads, tuple(excluded), warnings


def export_preset_json(
    out_path: Path,
    name: str,
    mods: list[ModPackage],
    enabled_ids: set[str] | list[str] | tuple[str, ...],
    *,
    overlay_order: list[str] | tuple[str, ...] | None = None,
    chainload_dlls: list[str] | tuple[str, ...] | None = None,
    coop_only: bool = False,
    include_configs: bool = False,
    game_dir: Path | None = None,
    profile_dir: Path | None = None,
    kit_dir: Path | None = None,
    data_dir: Path | None = None,
    game_build: str = "",
    steam_branch: str = "",
    description: str = "",
    author: str = "",
    source_hints: dict[str, str] | None = None,
) -> PackExportResult:
    """Export a shareable `.dtpreset.json` modlist preset atomically."""
    out_path = Path(out_path).expanduser()
    if out_path.is_symlink():
        raise ValueError(f"Refusing to overwrite symlink: {out_path}")

    manifest, selected_mods, _, excluded, warnings = _build_export_plan(
        mode="preset",
        name=name,
        mods=mods,
        enabled_ids=enabled_ids,
        overlay_order=overlay_order,
        chainload_dlls=chainload_dlls,
        coop_only=coop_only,
        include_configs=include_configs,
        game_dir=game_dir,
        profile_dir=profile_dir,
        kit_dir=kit_dir,
        data_dir=data_dir,
        game_build=game_build,
        steam_branch=steam_branch,
        description=description,
        author=author,
        source_hints=source_hints,
    )
    payload = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
    if len(payload) > MAX_PRESET_JSON_BYTES:
        raise ValueError(f"Preset JSON exceeds {MAX_PRESET_JSON_BYTES} byte safety limit")

    atomic_write(out_path, payload)

    share_code = ""
    try:
        share_code = encode_share_code(manifest)
    except ValueError:
        share_code = ""

    return PackExportResult(
        out_path=out_path.resolve(),
        mode="preset",
        name=manifest["name"],
        manifest=manifest,
        share_code=share_code,
        mod_count=len(selected_mods),
        bundled_mod_count=0,
        config_count=len(manifest["configs"]),
        total_bytes=len(payload),
        excluded_mod_ids=excluded,
        warnings=tuple(warnings),
    )


def export_share_code(
    name: str,
    mods: list[ModPackage],
    enabled_ids: set[str] | list[str] | tuple[str, ...],
    *,
    overlay_order: list[str] | tuple[str, ...] | None = None,
    chainload_dlls: list[str] | tuple[str, ...] | None = None,
    coop_only: bool = False,
    include_configs: bool = False,
    game_dir: Path | None = None,
    profile_dir: Path | None = None,
    kit_dir: Path | None = None,
    data_dir: Path | None = None,
    game_build: str = "",
    steam_branch: str = "",
    description: str = "",
    author: str = "",
    source_hints: dict[str, str] | None = None,
) -> PackExportResult:
    """Export a shareable `DTPACK1:...` preset code string (zero files written)."""
    manifest, selected_mods, _, excluded, warnings = _build_export_plan(
        mode="preset",
        name=name,
        mods=mods,
        enabled_ids=enabled_ids,
        overlay_order=overlay_order,
        chainload_dlls=chainload_dlls,
        coop_only=coop_only,
        include_configs=include_configs,
        game_dir=game_dir,
        profile_dir=profile_dir,
        kit_dir=kit_dir,
        data_dir=data_dir,
        game_build=game_build,
        steam_branch=steam_branch,
        description=description,
        author=author,
        source_hints=source_hints,
    )
    code = encode_share_code(manifest)
    return PackExportResult(
        out_path=None,
        mode="preset",
        name=manifest["name"],
        manifest=manifest,
        share_code=code,
        mod_count=len(selected_mods),
        bundled_mod_count=0,
        config_count=len(manifest["configs"]),
        total_bytes=len(code.encode("utf-8")),
        excluded_mod_ids=excluded,
        warnings=tuple(warnings),
    )


def _zip_info_for(arcname: str, compress_type: int) -> zipfile.ZipInfo:
    zi = zipfile.ZipInfo(arcname)
    zi.compress_type = compress_type
    zi.external_attr = 0o644 << 16
    return zi


def _stream_file_into_zip(
    zf: zipfile.ZipFile,
    src_path: Path,
    arcname: str,
    *,
    check_own_host: bool,
    max_total_bytes: int,
    running_bytes: int,
) -> tuple[str, int]:
    """Stream `src_path` into `zf` in 1 MiB chunks while verifying magic, own-host sig, and SHA-256."""
    ext = src_path.suffix.lower()
    comp = zipfile.ZIP_STORED if ext in _ALREADY_COMPRESSED_EXTS else zipfile.ZIP_DEFLATED
    zinfo = _zip_info_for(arcname, comp)

    hasher = hashlib.sha256()
    sig_overlap = len(OWN_HOST_SIGNATURE) - 1
    sig_tail = b""
    first_chunk = True
    written = 0

    with src_path.open("rb") as fin, zf.open(zinfo, "w") as fout:
        while True:
            chunk = fin.read(_CHUNK_SIZE)
            if not chunk:
                break
            if first_chunk:
                first_chunk = False
                if _has_nested_archive_magic(chunk[:16]):
                    raise ValueError(f"Nested archive rejected while exporting pack: {arcname}")
            if check_own_host:
                window = sig_tail + chunk
                if OWN_HOST_SIGNATURE in window:
                    raise ValueError(
                        f"Refusing to bundle Dirt Town Native Mod Loader's own runtime host ({arcname})"
                    )
                sig_tail = window[-sig_overlap:] if sig_overlap > 0 else b""
            written += len(chunk)
            if running_bytes + written > max_total_bytes:
                raise ValueError(f"Pack export exceeds {max_total_bytes} byte safety limit")
            hasher.update(chunk)
            fout.write(chunk)

    return hasher.hexdigest(), written


def export_pack_zip(
    out_path: Path,
    name: str,
    mods: list[ModPackage],
    enabled_ids: set[str] | list[str] | tuple[str, ...],
    *,
    overlay_order: list[str] | tuple[str, ...] | None = None,
    chainload_dlls: list[str] | tuple[str, ...] | None = None,
    coop_only: bool = False,
    omit_media: bool = True,
    include_configs: bool = False,
    game_dir: Path | None = None,
    profile_dir: Path | None = None,
    kit_dir: Path | None = None,
    data_dir: Path | None = None,
    game_build: str = "",
    steam_branch: str = "",
    description: str = "",
    author: str = "",
    source_hints: dict[str, str] | None = None,
) -> PackExportResult:
    """Export a self-contained `.dtpack.zip` modpack archive atomically (zero nested archives)."""
    out_path = Path(out_path).expanduser()
    if out_path.is_symlink():
        raise ValueError(f"Refusing to overwrite symlink: {out_path}")

    manifest, selected_mods, config_payloads, excluded, warnings = _build_export_plan(
        mode="bundled",
        name=name,
        mods=mods,
        enabled_ids=enabled_ids,
        overlay_order=overlay_order,
        chainload_dlls=chainload_dlls,
        coop_only=coop_only,
        include_configs=include_configs,
        game_dir=game_dir,
        profile_dir=profile_dir,
        kit_dir=kit_dir,
        data_dir=data_dir,
        game_build=game_build,
        steam_branch=steam_branch,
        description=description,
        author=author,
        source_hints=source_hints,
    )

    out_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path = out_path.with_name(f".{out_path.name}.{secrets.token_hex(6)}.dt-tmp")
    sha_entries: dict[str, str] = {}
    file_count = 0
    total_uncompressed = 0

    try:
        with zipfile.ZipFile(tmp_path, "w", compression=zipfile.ZIP_DEFLATED, allowZip64=True) as zf:
            manifest_bytes = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
            if len(manifest_bytes) > MAX_PRESET_JSON_BYTES:
                raise ValueError(f"Pack manifest exceeds {MAX_PRESET_JSON_BYTES} byte safety limit")
            zf.writestr(_zip_info_for(PACK_MANIFEST_FILENAME, zipfile.ZIP_DEFLATED), manifest_bytes)
            sha_entries[PACK_MANIFEST_FILENAME] = sha256_bytes(manifest_bytes)
            file_count += 1
            total_uncompressed += len(manifest_bytes)

            for mod in selected_mods:
                mod_root = mod.root_dir
                if mod_root.is_symlink() or not mod_root.is_dir():
                    raise ValueError(f"Invalid mod directory for '{mod.id}': {mod_root}")
                mod_root_resolved = mod_root.resolve()
                mod_files: list[tuple[PurePosixPath, Path]] = []

                for dirpath_str, dirnames, filenames in os.walk(mod_root, followlinks=False):
                    cur_dir = Path(dirpath_str)
                    kept_dirs: list[str] = []
                    for dname in sorted(dirnames):
                        dpath = cur_dir / dname
                        if dpath.is_symlink():
                            raise ValueError(f"Symlink directory rejected in mod '{mod.id}': {dpath}")
                        rel_dir = PurePosixPath(dpath.relative_to(mod_root).as_posix())
                        if "__pycache__" in rel_dir.parts:
                            continue
                        if omit_media and rel_dir.parts[0] == "media":
                            continue
                        kept_dirs.append(dname)
                    dirnames[:] = kept_dirs

                    for fname in sorted(filenames):
                        fpath = cur_dir / fname
                        if fpath.is_symlink():
                            raise ValueError(f"Symlink file rejected in mod '{mod.id}': {fpath}")
                        if not fpath.is_file():
                            continue
                        rel = PurePosixPath(fpath.relative_to(mod_root).as_posix())
                        if "__pycache__" in rel.parts:
                            continue
                        if omit_media and rel.parts[0] == "media":
                            continue
                        # Omit per-mod sidecar & SHA256SUMS; root SHA256SUMS verifies the whole pack
                        # and skipping per-mod SHA256SUMS keeps omit_media=True re-import clean.
                        if rel.name in (PKG_META_FILENAME, "SHA256SUMS"):
                            continue
                        if rel.name.lower() in FORBIDDEN_PACK_BASENAMES:
                            raise ValueError(
                                f"Forbidden file '{rel.name}' rejected while exporting mod '{mod.id}'"
                            )
                        if not fpath.resolve().is_relative_to(mod_root_resolved):
                            raise ValueError(f"File escapes mod directory in '{mod.id}': {rel.as_posix()}")
                        mod_files.append((rel, fpath))

                if not mod_files:
                    raise ValueError(f"Mod '{mod.id}' has no exportable files")

                for rel, fpath in sorted(mod_files, key=lambda pair: pair[0].as_posix()):
                    file_count += 1
                    if file_count > MAX_PACK_IMPORT_FILES - 1:  # Reserve 1 slot for SHA256SUMS
                        raise ValueError(f"Pack exceeds {MAX_PACK_IMPORT_FILES} file safety limit")
                    arcname = f"mods/{mod.id}/{rel.as_posix()}"
                    digest, written = _stream_file_into_zip(
                        zf,
                        fpath,
                        arcname,
                        check_own_host=(rel.name.lower() == HOST_DLL_NAME),
                        max_total_bytes=MAX_PACK_IMPORT_BYTES,
                        running_bytes=total_uncompressed,
                    )
                    total_uncompressed += written
                    sha_entries[arcname] = digest

            for cfg_arcname in sorted(config_payloads):
                file_count += 1
                if file_count > MAX_PACK_IMPORT_FILES - 1:
                    raise ValueError(f"Pack exceeds {MAX_PACK_IMPORT_FILES} file safety limit")
                data = config_payloads[cfg_arcname]
                if _has_nested_archive_magic(data[:16]):
                    raise ValueError(f"Nested archive rejected in config payload: {cfg_arcname}")
                total_uncompressed += len(data)
                if total_uncompressed > MAX_PACK_IMPORT_BYTES:
                    raise ValueError(f"Pack export exceeds {MAX_PACK_IMPORT_BYTES} byte safety limit")
                zf.writestr(_zip_info_for(cfg_arcname, zipfile.ZIP_DEFLATED), data)
                sha_entries[cfg_arcname] = sha256_bytes(data)

            sums_text = "".join(f"{digest}  {arcname}\n" for arcname, digest in sorted(sha_entries.items()))
            zf.writestr(_zip_info_for("SHA256SUMS", zipfile.ZIP_DEFLATED), sums_text.encode("utf-8"))

        os.replace(tmp_path, out_path)
    except Exception:
        try:
            if tmp_path.exists():
                tmp_path.unlink()
        except OSError:
            pass
        raise

    return PackExportResult(
        out_path=out_path.resolve(),
        mode="bundled",
        name=manifest["name"],
        manifest=manifest,
        share_code="",
        mod_count=len(selected_mods),
        bundled_mod_count=len(selected_mods),
        config_count=len(config_payloads),
        total_bytes=out_path.stat().st_size,
        excluded_mod_ids=excluded,
        warnings=tuple(warnings),
    )


def _parse_checksums_text(text: str, label: str = "SHA256SUMS") -> dict[str, str]:
    entries: dict[str, str] = {}
    for line in text.splitlines():
        if not line.strip():
            continue
        if "  " not in line:
            raise ValueError(f"Invalid checksum line in {label}")
        digest, name = line.split("  ", 1)
        rel = _strict_relpath(name)
        if rel.as_posix() != name or name in entries or not _SHA256_RE.fullmatch(digest):
            raise ValueError(f"Invalid checksum entry in {label}: {name!r}")
        entries[name] = digest
    return entries


def _read_zip_member_bounded(archive: zipfile.ZipFile, info: zipfile.ZipInfo, max_bytes: int, label: str) -> bytes:
    chunks: list[bytes] = []
    total = 0
    with archive.open(info, "r") as stream:
        while True:
            chunk = stream.read(min(_CHUNK_SIZE, max_bytes - total + 1))
            if not chunk:
                break
            total += len(chunk)
            if total > max_bytes:
                raise ValueError(f"Pack entry '{label}' exceeds {max_bytes} byte safety limit")
            chunks.append(chunk)
    return b"".join(chunks)


def _scan_pack_zip(
    zip_path: Path,
) -> tuple[
    dict[str, Any],
    tuple[PackModEntry, ...],
    tuple[PackConfigEntry, ...],
    dict[str, bool],
    set[str],
    dict[str, int],
    dict[str, str],
]:
    """Read-only deep verification of a `.dtpack.zip` in a single streaming pass."""
    try:
        zf_ctx = zipfile.ZipFile(zip_path, "r")
    except zipfile.BadZipFile as exc:
        raise ValueError(f"Not a valid ZIP archive: {zip_path.name}") from exc

    with zf_ctx as zf:
        all_infos = zf.infolist()
        for info in all_infos:
            mode = (info.external_attr >> 16) & 0o170000
            if mode == 0o120000:
                raise ValueError(f"Symlink entry rejected in pack archive: {info.filename}")

        members = [info for info in all_infos if not info.is_dir()]
        if not members or len(members) > MAX_PACK_IMPORT_FILES:
            raise ValueError(f"Pack archive file count is invalid or exceeds {MAX_PACK_IMPORT_FILES}")
        if sum(info.file_size for info in members) > MAX_PACK_IMPORT_BYTES:
            raise ValueError(f"Pack archive exceeds {MAX_PACK_IMPORT_BYTES} byte uncompressed limit")

        # Validate every archive entry path before prefix detection so traversal gets an explicit error.
        for info in members:
            _strict_relpath(info.filename)

        prefix = _find_zip_pack_prefix(zf)
        if prefix is None:
            raise ValueError(f"Not a Dirt Town modpack ZIP (missing {PACK_MANIFEST_FILENAME})")
        strip_len = len(prefix)

        rel_to_info: dict[str, zipfile.ZipInfo] = {}
        seen_lower: set[str] = set()
        for info in members:
            raw_rel = _strict_relpath(info.filename)
            if _is_archive_junk(raw_rel):
                continue
            rel = PurePosixPath(*raw_rel.parts[strip_len:]) if strip_len else raw_rel
            if not rel.parts:
                continue
            rel_posix = rel.as_posix()
            low_posix = rel_posix.lower()
            if low_posix in seen_lower:
                raise ValueError(f"Duplicate or case-colliding path in pack archive: {rel_posix}")
            seen_lower.add(low_posix)
            if rel.name.lower() in FORBIDDEN_PACK_BASENAMES:
                raise ValueError(f"Forbidden file '{rel.name}' rejected in pack archive: {rel_posix}")
            rel_to_info[rel_posix] = info

        if PACK_MANIFEST_FILENAME not in rel_to_info:
            raise ValueError(f"Missing {PACK_MANIFEST_FILENAME} in pack archive")

        manifest_raw = _read_zip_member_bounded(
            zf, rel_to_info[PACK_MANIFEST_FILENAME], MAX_PRESET_JSON_BYTES, PACK_MANIFEST_FILENAME
        )
        try:
            parsed = json.loads(manifest_raw.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise ValueError(f"Invalid JSON in {PACK_MANIFEST_FILENAME}: {exc}") from exc

        manifest, mod_entries, config_entries = _validate_manifest(parsed)

        expected_sums: dict[str, str] | None = None
        if "SHA256SUMS" in rel_to_info:
            sums_raw = _read_zip_member_bounded(zf, rel_to_info["SHA256SUMS"], _MAX_SHA256SUMS_BYTES, "SHA256SUMS")
            try:
                expected_sums = _parse_checksums_text(sums_raw.decode("utf-8"), "SHA256SUMS")
            except UnicodeDecodeError as exc:
                raise ValueError("SHA256SUMS is not valid UTF-8 text") from exc

        bundled_mod_ids = {e.id for e in mod_entries if e.bundled}
        declared_config_paths = {c.bundled_path: c for c in config_entries if c.bundled_path}

        # Reject unlisted mod/config/unexpected payloads so a pack cannot smuggle hidden files.
        for rel_posix in rel_to_info:
            if rel_posix in (PACK_MANIFEST_FILENAME, "SHA256SUMS"):
                continue
            parts = PurePosixPath(rel_posix).parts
            if len(parts) >= 3 and parts[0] == "mods" and parts[1] in bundled_mod_ids:
                continue
            if rel_posix in declared_config_paths:
                continue
            if len(parts) == 1 and parts[0].lower() in ("readme.md", "readme.txt"):
                continue
            raise ValueError(f"Undeclared file rejected in pack archive: {rel_posix}")

        # Single streaming pass over all members to verify size, magic, own-host sig, hashes, and DLLs.
        actual_sums: dict[str, str] = {}
        mod_member_hashes: dict[str, list[tuple[str, str]]] = {mid: [] for mid in bundled_mod_ids}
        untrusted_ids: set[str] = set()
        mod_has_dll: dict[str, bool] = {mid: False for mid in bundled_mod_ids}
        mod_bytes: dict[str, int] = {mid: 0 for mid in bundled_mod_ids}
        total_streamed = 0
        sig_overlap = len(OWN_HOST_SIGNATURE) - 1

        for rel_posix, info in sorted(rel_to_info.items()):
            rel = PurePosixPath(rel_posix)
            is_version_dll = rel.name.lower() == HOST_DLL_NAME
            cfg_meta = declared_config_paths.get(rel_posix)
            hasher = hashlib.sha256()
            member_bytes = 0
            first_chunk = True
            sig_tail = b""
            cfg_chunks: list[bytes] | None = [] if cfg_meta is not None else None

            with zf.open(info, "r") as stream:
                while True:
                    chunk = stream.read(_CHUNK_SIZE)
                    if not chunk:
                        break
                    if first_chunk:
                        first_chunk = False
                        if _has_nested_archive_magic(chunk[:16]):
                            raise ValueError(f"Nested archive rejected in pack: {rel_posix}")
                    if is_version_dll:
                        window = sig_tail + chunk
                        if OWN_HOST_SIGNATURE in window:
                            raise ValueError(
                                f"Pack contains Dirt Town Native Mod Loader's own runtime host ({rel_posix})"
                            )
                        sig_tail = window[-sig_overlap:] if sig_overlap > 0 else b""
                    member_bytes += len(chunk)
                    total_streamed += len(chunk)
                    if total_streamed > MAX_PACK_IMPORT_BYTES:
                        raise ValueError(f"Pack exceeds {MAX_PACK_IMPORT_BYTES} byte uncompressed safety limit")
                    if cfg_chunks is not None:
                        if member_bytes > MAX_CONFIG_FILE_BYTES:
                            raise ValueError(
                                f"Bundled config '{rel_posix}' exceeds {MAX_CONFIG_FILE_BYTES} byte limit"
                            )
                        cfg_chunks.append(chunk)
                    hasher.update(chunk)

            digest = hasher.hexdigest()
            actual_sums[rel_posix] = digest

            if cfg_meta is not None and cfg_chunks is not None:
                cfg_raw = b"".join(cfg_chunks)
                if b"\x00" in cfg_raw:
                    raise ValueError(f"Refusing binary config in pack: {rel_posix}")
                try:
                    cfg_raw.decode("utf-8-sig")
                except UnicodeDecodeError as exc:
                    raise ValueError(f"Bundled config is not valid UTF-8: {rel_posix}") from exc
                if digest != cfg_meta.sha256:
                    raise ValueError(f"Bundled config SHA-256 mismatch: {rel_posix}")

            parts = rel.parts
            if len(parts) >= 3 and parts[0] == "mods" and parts[1] in bundled_mod_ids:
                mid = parts[1]
                sub_rel = PurePosixPath(*parts[2:])
                mod_bytes[mid] += member_bytes
                if sub_rel.suffix.lower() == ".dll":
                    mod_has_dll[mid] = True
                    if not is_first_party_dll_digest(digest):
                        untrusted_ids.add(mid)
                if not _should_skip_mod_content_rel(sub_rel):
                    mod_member_hashes[mid].append((sub_rel.as_posix(), digest))

        if expected_sums is not None:
            for req_name, exp_digest in expected_sums.items():
                got = actual_sums.get(req_name)
                if got is None or got != exp_digest:
                    raise ValueError(f"Pack SHA256SUMS mismatch for {req_name}")
            if PACK_MANIFEST_FILENAME in expected_sums and actual_sums[PACK_MANIFEST_FILENAME] != expected_sums[PACK_MANIFEST_FILENAME]:
                raise ValueError(f"Pack SHA256SUMS mismatch for {PACK_MANIFEST_FILENAME}")

        # Verify every declared config exists in the archive.
        for cfg in config_entries:
            if cfg.bundled_path and cfg.bundled_path not in actual_sums:
                raise ValueError(f"Declared bundled config missing from archive: {cfg.bundled_path}")

        # Verify every bundled mod actually has files and matches its manifest content_sha256.
        computed_mod_hashes: dict[str, str] = {}
        for entry in mod_entries:
            if not entry.bundled:
                continue
            if mod_bytes.get(entry.id, 0) == 0 and not mod_member_hashes.get(entry.id):
                raise ValueError(f"Bundled mod '{entry.id}' has no files under mods/{entry.id}/")
            computed = _hash_content_pairs(mod_member_hashes[entry.id])
            if entry.content_sha256 and computed != entry.content_sha256:
                raise ValueError(
                    f"Bundled mod '{entry.id}' content hash mismatch "
                    f"(manifest {entry.content_sha256[:12]}... vs archive {computed[:12]}...)"
                )
            computed_mod_hashes[entry.id] = computed

    return manifest, mod_entries, config_entries, mod_has_dll, untrusted_ids, mod_bytes, computed_mod_hashes


def _matching_pack_revisions(data_dir: Path, entry: PackModEntry) -> list[tuple[str, ModPackage]]:
    from revisions import list_revisions

    matches = []
    for revision_sha, mod in list_revisions(data_dir, entry.id):
        try:
            if compute_mod_content_sha256(mod.root_dir) == entry.content_sha256:
                matches.append((revision_sha, mod))
                if len(matches) > 1:
                    break
        except (OSError, ValueError):
            continue
    return matches


def _load_retained_pack_revision(data_dir: Path, match: PackModInspection) -> ModPackage:
    from revisions import load_revision

    mid = match.entry.id
    try:
        mod = load_revision(data_dir, mid, match.local_revision_sha256)
        if compute_mod_content_sha256(mod.root_dir) != match.entry.content_sha256:
            raise ValueError("Retained revision no longer matches pack content.")
    except (OSError, ValueError) as exc:
        raise ValueError(f"Retained revision for mod '{mid}' changed or disappeared. Reopen the pack and try again.") from exc
    return mod


def inspect_pack(
    source: Path | str,
    kit_dir: Path,
    data_dir: Path,
    *,
    current_game_build: str = "",
) -> PackInspection:
    """Read-only inspection and trust preview for a pack ZIP, preset JSON, or share code."""
    untrusted_ids: set[str] = set()
    mod_has_dll: dict[str, bool] = {}
    mod_bytes: dict[str, int] = {}
    computed_mod_hashes: dict[str, str] = {}
    normalized_share_code = ""

    if isinstance(source, str) and is_share_code(source):
        source_kind = "share_code"
        source_label = "share code"
        raw_manifest = decode_share_code(source)
        manifest, mod_entries, config_entries = _validate_manifest(raw_manifest, require_mode="preset")
        compact_payload = re.sub(r"\s+", "", source.strip()[len(SHARE_CODE_PREFIX):])
        normalized_share_code = f"{SHARE_CODE_PREFIX}{compact_payload}"
    else:
        src_path = Path(source).expanduser()
        if src_path.is_symlink():
            raise ValueError(f"Refusing to read symlinked pack file: {src_path}")
        if not src_path.is_file():
            raise ValueError(f"Pack file not found: {src_path}")
        src_resolved = src_path.resolve()
        source_label = src_resolved.name

        if src_resolved.suffix.lower() == ".zip" or zipfile.is_zipfile(src_resolved):
            source_kind = "pack_zip"
            manifest, mod_entries, config_entries, mod_has_dll, untrusted_ids, mod_bytes, computed_mod_hashes = _scan_pack_zip(
                src_resolved
            )
        else:
            source_kind = "preset_json"
            size = src_resolved.stat().st_size
            if size > MAX_PRESET_JSON_BYTES:
                raise ValueError(f"Preset JSON exceeds {MAX_PRESET_JSON_BYTES} byte safety limit")
            try:
                parsed = json.loads(src_resolved.read_text(encoding="utf-8"))
            except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
                raise ValueError(f"Invalid preset JSON file '{src_resolved.name}': {exc}") from exc
            manifest, mod_entries, config_entries = _validate_manifest(parsed, require_mode="preset")

    local_mods = discover_mods(kit_dir, data_dir)
    local_by_id = {m.id: m for m in local_mods}
    kit_mods_root = (Path(kit_dir).expanduser() / "mods").resolve()
    data_mods_root = (Path(data_dir).expanduser() / "mods").resolve()

    inspected_mods: list[PackModInspection] = []
    bundled_dll_ids: list[str] = []
    missing_ids: list[str] = []
    mismatched_ids: list[str] = []
    retained_ids: list[str] = []
    ambiguous_revision_ids: list[str] = []

    for entry in mod_entries:
        effective_dll = entry.contains_dll or mod_has_dll.get(entry.id, False)
        effective_sha = entry.content_sha256 or computed_mod_hashes.get(entry.id, "")
        b_bytes = mod_bytes.get(entry.id, 0)
        if entry.bundled and entry.id in untrusted_ids:
            bundled_dll_ids.append(entry.id)

        local = local_by_id.get(entry.id)
        local_sha = compute_mod_content_sha256(local.root_dir) if local is not None else ""
        revision_sha = ""
        ambiguous_retained_match = False
        if entry.content_sha256 and local_sha != entry.content_sha256:
            matches = _matching_pack_revisions(data_dir, entry)
            if len(matches) == 1:
                revision_sha, local = matches[0]
                local_sha = entry.content_sha256
                effective_dll = effective_dll or _mod_contains_dll(local)
                retained_ids.append(entry.id)
            elif matches:
                ambiguous_retained_match = True
                ambiguous_revision_ids.append(entry.id)

        if (not entry.bundled or revision_sha) and effective_dll and (
            local is None or collect_untrusted_dll_entries(enabled_mods=[local])
        ):
            untrusted_ids.add(entry.id)
        if local is not None:
            local_ver = local.version
            local_resolved = local.root_dir.resolve()
            in_kit = local_resolved.is_relative_to(kit_mods_root)
            in_data = local_resolved.is_relative_to(data_mods_root)
            local_from_kit = in_kit and not in_data

            if effective_sha:
                is_exact = local_sha == effective_sha
            else:
                is_exact = bool(entry.version) and local_ver == entry.version

            if is_exact:
                status = "exact_match"
                overwrite_risk = "none"
            else:
                status = "version_mismatch"
                mismatched_ids.append(entry.id)
                if local_from_kit:
                    overwrite_risk = "kit_shadow"
                elif local_ver == entry.version:
                    overwrite_risk = "same_version_diff_hash"
                else:
                    overwrite_risk = "different_version"
        else:
            local_ver = ""
            local_sha = ""
            local_from_kit = False
            overwrite_risk = "none"
            if entry.bundled:
                status = "new_bundled"
            else:
                status = "missing"
                missing_ids.append(entry.id)

        is_fp = is_first_party_mod(entry.id)
        dl_source = resolve_mod_download_source(entry.id, entry.source_hint)
        req_coop = canonical_mp_scope(entry.multiplayer_scope) == "all_players"

        inspected_mods.append(
            PackModInspection(
                entry=entry,
                status=status,
                local_version=local_ver,
                local_sha256=local_sha,
                local_from_kit=local_from_kit,
                overwrite_risk=overwrite_risk,
                contains_dll=effective_dll,
                bundled_bytes=b_bytes,
                is_first_party=is_fp,
                source_label=dl_source.label,
                source_url=dl_source.url,
                required_for_coop=req_coop,
                local_revision_sha256=revision_sha,
                retained_requires=local.requires if revision_sha and local is not None else (),
                ambiguous_retained_match=ambiguous_retained_match,
            )
        )

    dll_mod_ids = tuple(mi.entry.id for mi in inspected_mods if mi.contains_dll)
    solo_only_ids = tuple(
        mi.entry.id for mi in inspected_mods if canonical_mp_scope(mi.entry.multiplayer_scope) == "solo_only"
    )
    provider_mod_ids = tuple(mi.entry.id for mi in inspected_mods if mi.entry.needs_provider)
    missing_mods = tuple(mi for mi in inspected_mods if mi.status == "missing")
    missing_first_party_mods = tuple(mi for mi in missing_mods if mi.is_first_party)
    missing_coop_required_mods = tuple(mi for mi in missing_mods if mi.required_for_coop)
    has_non_missing = any(mi.status != "missing" for mi in inspected_mods)
    can_import_partial = bool(
        has_non_missing
        or config_entries
        or manifest["overlay_order"]
        or manifest["chainload_dlls"]
    )
    requires_partial_confirmation = bool(missing_coop_required_mods)

    warnings: list[str] = []
    if bundled_dll_ids:
        warnings.append(
            f"Contains {len(bundled_dll_ids)} bundled executable DLL mod(s) ({', '.join(bundled_dll_ids)}). "
            "Only import modpacks from people you trust."
        )
    if solo_only_ids:
        warnings.append(
            f"Contains solo-only / unsynced multiplayer mod(s): {', '.join(solo_only_ids)}."
        )
    if provider_mod_ids:
        warnings.append(
            f"Requires local vendor DLL(s) (never bundled) for: {', '.join(provider_mod_ids)}."
        )
    if missing_ids:
        if missing_coop_required_mods:
            coop_ids = ", ".join(mi.entry.id for mi in missing_coop_required_mods)
            warnings.append(
                f"{len(missing_ids)} mod(s) are not installed locally and not bundled "
                f"({len(missing_coop_required_mods)} required for co-op: {coop_ids}): {', '.join(missing_ids)}."
            )
        else:
            warnings.append(
                f"{len(missing_ids)} mod(s) are not installed locally and not bundled: {', '.join(missing_ids)}."
            )
    if missing_first_party_mods:
        fp_ids = ", ".join(mi.entry.id for mi in missing_first_party_mods)
        warnings.append(
            f"Missing first-party Dirt Town mod(s) ({fp_ids}) — download the All-in-One Bundle or "
            f"individual mod releases at {ALL_IN_ONE_BUNDLE_URL}."
        )
    if mismatched_ids:
        warnings.append(
            f"{len(mismatched_ids)} mod(s) differ from your local copy ({', '.join(mismatched_ids)}). "
            "Official 0.2.0+ multiplayer requires matching content hashes across all players."
        )
    if retained_ids:
        warnings.append(f"Exact retained revisions are available for: {', '.join(retained_ids)}.")
    if ambiguous_revision_ids:
        warnings.append(f"Multiple retained revisions match the pack content for: {', '.join(ambiguous_revision_ids)}.")
    pack_build = manifest.get("game_build", "")
    cur_build = (current_game_build or "").strip()
    if cur_build and pack_build and cur_build != pack_build:
        warnings.append(
            f"Pack was created for Dirt Town build {pack_build}, while your local install is build {cur_build}."
        )

    return PackInspection(
        source_kind=source_kind,
        source_label=source_label,
        mode=manifest["mode"],
        name=manifest["name"],
        description=manifest["description"],
        author=manifest["author"],
        created_utc=manifest["created_utc"],
        loader_version=manifest["loader_version"],
        game_build=pack_build,
        steam_branch=manifest["steam_branch"],
        scope_filter=manifest["scope_filter"],
        overlay_order=tuple(manifest["overlay_order"]),
        chainload_dlls=tuple(manifest["chainload_dlls"]),
        mods=tuple(inspected_mods),
        configs=config_entries,
        dll_mod_ids=dll_mod_ids,
        untrusted_dll_mod_ids=tuple(mid for mid in dll_mod_ids if mid in untrusted_ids),
        solo_only_ids=solo_only_ids,
        provider_mod_ids=provider_mod_ids,
        warnings=tuple(warnings),
        manifest=manifest,
        missing_mods=missing_mods,
        missing_first_party_mods=missing_first_party_mods,
        missing_coop_required_mods=missing_coop_required_mods,
        can_import_partial=can_import_partial,
        requires_partial_confirmation=requires_partial_confirmation,
        share_code=normalized_share_code,
    )


def _pending_share_imports_path(data_dir: Path) -> Path:
    return Path(data_dir).expanduser().resolve() / PENDING_SHARE_IMPORTS_FILENAME


def load_pending_share_imports(data_dir: Path) -> dict[str, dict[str, Any]]:
    """Read-only load of pending share-code resume records from `<data_dir>/pending-share-imports.json`."""
    path = _pending_share_imports_path(data_dir)
    if path.is_symlink():
        raise ValueError(f"Pending share imports file must not be a symlink: {path}")
    if not path.is_file():
        return {}
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError):
        return {}
    pending_raw = raw.get("pending", {}) if isinstance(raw, dict) else {}
    if not isinstance(pending_raw, dict):
        return {}

    out: dict[str, dict[str, Any]] = {}
    for prof_name in sorted(pending_raw):
        entry = pending_raw[prof_name]
        if not isinstance(prof_name, str) or not PROFILE_NAME_RE.fullmatch(prof_name) or not isinstance(entry, dict):
            continue
        code = str(entry.get("share_code", "") or "").strip()
        if not is_share_code(code) or len(code) > MAX_SHARE_CODE_CHARS:
            continue
        raw_missing = entry.get("missing_ids", [])
        if not isinstance(raw_missing, list):
            continue
        missing_ids = [
            mid for mid in dict.fromkeys(raw_missing)
            if isinstance(mid, str) and ID_PATTERN.fullmatch(mid)
        ]
        if not missing_ids:
            continue
        missing_set = set(missing_ids)
        raw_coop = entry.get("missing_coop_ids", [])
        missing_coop_ids = [
            mid for mid in dict.fromkeys(raw_coop if isinstance(raw_coop, list) else [])
            if isinstance(mid, str) and mid in missing_set
        ]
        raw_fp = entry.get("missing_first_party_ids")
        if isinstance(raw_fp, list):
            missing_fp_ids = [
                mid for mid in dict.fromkeys(raw_fp)
                if isinstance(mid, str) and mid in missing_set
            ]
        else:
            missing_fp_ids = [mid for mid in missing_ids if is_first_party_mod(mid)]
        pack_name = str(entry.get("pack_name", prof_name) or prof_name).strip()[:_MAX_NAME_CHARS] or prof_name
        created_at = str(entry.get("created_at", "") or "").strip()[:64]
        out[prof_name] = {
            "profile_name": prof_name,
            "pack_name": pack_name,
            "share_code": code,
            "missing_ids": missing_ids,
            "missing_coop_ids": missing_coop_ids,
            "missing_first_party_ids": missing_fp_ids,
            "include_client_only": bool(entry.get("include_client_only", True)),
            "created_at": created_at,
        }
    return out


def save_pending_share_import(
    data_dir: Path,
    profile_name: str,
    share_code: str,
    missing_ids: Sequence[str],
    *,
    pack_name: str = "",
    missing_coop_ids: Sequence[str] = (),
    missing_first_party_ids: Sequence[str] | None = None,
    include_client_only: bool = True,
    created_at: str = "",
) -> dict[str, Any]:
    """Atomically record a pending share-code resume checklist under `<data_dir>/pending-share-imports.json`."""
    clean_name = (profile_name or "").strip()
    if not clean_name or not PROFILE_NAME_RE.fullmatch(clean_name):
        raise ValueError(f"Invalid profile name for pending share import: {profile_name!r}")

    decode_share_code(share_code)
    compact_code = f"{SHARE_CODE_PREFIX}{re.sub(r'\s+', '', share_code.strip()[len(SHARE_CODE_PREFIX):])}"

    clean_missing: list[str] = []
    for mid in missing_ids:
        if not isinstance(mid, str) or not ID_PATTERN.fullmatch(mid):
            raise ValueError(f"Invalid mod id in pending share import: {mid!r}")
        if mid not in clean_missing:
            clean_missing.append(mid)
    if not clean_missing:
        raise ValueError("Pending share import requires at least one missing mod id")

    missing_set = set(clean_missing)
    clean_coop = [
        mid for mid in dict.fromkeys(missing_coop_ids)
        if isinstance(mid, str) and mid in missing_set
    ]
    if missing_first_party_ids is None:
        clean_fp = [mid for mid in clean_missing if is_first_party_mod(mid)]
    else:
        clean_fp = [
            mid for mid in dict.fromkeys(missing_first_party_ids)
            if isinstance(mid, str) and mid in missing_set
        ]

    clean_pack_name = " ".join((pack_name or clean_name).split())[:_MAX_NAME_CHARS] or clean_name
    clean_created = (created_at or "").strip()[:64] or dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    data_dir_resolved = Path(data_dir).expanduser().resolve()
    path = data_dir_resolved / PENDING_SHARE_IMPORTS_FILENAME
    record = {
        "profile_name": clean_name,
        "pack_name": clean_pack_name,
        "share_code": compact_code,
        "missing_ids": clean_missing,
        "missing_coop_ids": clean_coop,
        "missing_first_party_ids": clean_fp,
        "include_client_only": bool(include_client_only),
        "created_at": clean_created,
    }

    with operation_lock(data_dir_resolved):
        existing = load_pending_share_imports(data_dir_resolved)
        existing[clean_name] = record
        payload = (json.dumps({"schema": 1, "pending": existing}, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
        atomic_write(path, payload)
    return dict(record)


def clear_pending_share_import(data_dir: Path, profile_name: str) -> bool:
    """Remove a saved pending share-code resume entry if present; returns True when removed."""
    clean_name = (profile_name or "").strip()
    if not clean_name:
        return False
    data_dir_resolved = Path(data_dir).expanduser().resolve()
    path = data_dir_resolved / PENDING_SHARE_IMPORTS_FILENAME
    if path.is_symlink():
        raise ValueError(f"Pending share imports file must not be a symlink: {path}")
    if not path.is_file():
        return False

    with operation_lock(data_dir_resolved):
        existing = load_pending_share_imports(data_dir_resolved)
        if clean_name not in existing:
            return False
        del existing[clean_name]
        payload = (json.dumps({"schema": 1, "pending": existing}, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
        atomic_write(path, payload)
    return True


def check_pending_share_resumes(
    data_dir: Path,
    available_mods: Sequence[ModPackage] | Sequence[str] | set[str],
) -> list[PendingShareResume]:
    """Compare pending share-code imports against currently installed mods to detect ready resumes."""
    pending = load_pending_share_imports(data_dir)
    if not pending:
        return []
    avail_ids = {m.id if hasattr(m, "id") else str(m) for m in available_mods}
    results: list[PendingShareResume] = []
    for prof_name, entry in pending.items():
        orig = tuple(entry["missing_ids"])
        newly = tuple(mid for mid in orig if mid in avail_ids)
        still = tuple(mid for mid in orig if mid not in avail_ids)
        still_set = set(still)
        still_coop = tuple(mid for mid in entry["missing_coop_ids"] if mid in still_set)
        still_fp = tuple(mid for mid in entry["missing_first_party_ids"] if mid in still_set)
        results.append(
            PendingShareResume(
                profile_name=prof_name,
                pack_name=entry["pack_name"],
                share_code=entry["share_code"],
                original_missing_ids=orig,
                newly_installed_ids=newly,
                still_missing_ids=still,
                still_missing_coop_ids=still_coop,
                still_missing_first_party_ids=still_fp,
                ready_to_complete=(len(still) == 0),
                has_progress=bool(newly),
                include_client_only=bool(entry.get("include_client_only", True)),
                created_at=entry["created_at"],
            )
        )
    results.sort(key=lambda r: (not r.ready_to_complete, not r.has_progress, r.profile_name.lower()))
    return results


def resume_pending_share_import(
    data_dir: Path,
    kit_dir: Path,
    profile_name: str,
    *,
    allow_partial: bool = True,
    overwrite_existing: bool = False,
    import_configs: bool = False,
    preserve_local_client_only: set[str] | tuple[str, ...] | list[str] | None = None,
    game_dir: Path | None = None,
    profile_dir: Path | None = None,
) -> PackImportResult:
    """Re-apply a saved pending share-code import into its profile, clearing the checklist when complete."""
    clean_name = (profile_name or "").strip()
    pending = load_pending_share_imports(data_dir)
    entry = pending.get(clean_name)
    if entry is None:
        raise ValueError(f"No pending share import found for profile '{clean_name}'")
    return apply_pack_import(
        entry["share_code"],
        kit_dir,
        data_dir,
        profile_name=clean_name,
        overwrite_profile=True,
        include_client_only=bool(entry.get("include_client_only", True)),
        preserve_local_client_only=preserve_local_client_only,
        overwrite_existing=overwrite_existing,
        import_configs=import_configs,
        allow_partial=allow_partial,
        game_dir=game_dir,
        profile_dir=profile_dir,
    )


def _sanitize_profile_name(raw: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9 _.-]+", " ", (raw or "").strip())
    cleaned = re.sub(r"\s{2,}", " ", cleaned).strip()
    cleaned = cleaned.lstrip(" _.-")
    if not cleaned:
        cleaned = "Imported Pack"
    cleaned = cleaned[:64].rstrip()
    if not PROFILE_NAME_RE.fullmatch(cleaned):
        cleaned = "Imported Pack"
    return cleaned


def _choose_profile_name(data_dir: Path, raw_name: str, *, overwrite_profile: bool) -> str:
    base = _sanitize_profile_name(raw_name)
    if overwrite_profile:
        return base
    existing = load_profiles(data_dir)
    if base not in existing:
        return base
    for idx in range(2, 10000):
        # Prefer ` (2)` if PROFILE_NAME_RE permits parentheses; otherwise fall back to ` - 2`.
        paren_suffix = f" ({idx})"
        paren_base = base[: 64 - len(paren_suffix)].rstrip(" _.-") or "Pack"
        cand_paren = f"{paren_base}{paren_suffix}"
        if PROFILE_NAME_RE.fullmatch(cand_paren):
            cand = cand_paren
        else:
            dash_suffix = f" - {idx}"
            dash_base = base[: 64 - len(dash_suffix)].rstrip(" _.-") or "Pack"
            cand = f"{dash_base}{dash_suffix}"
        if cand not in existing:
            return cand
    raise ValueError("Unable to find an unused profile name for imported pack")


def _import_single_bundled_mod(
    pack_zf: zipfile.ZipFile,
    prefix: tuple[str, ...],
    entry: PackModEntry,
    data_dir: Path,
) -> ModPackage:
    """Extract one bundled `mods/<id>/` payload, verify via `core.import_mod_zip`, and install atomically."""
    strip_len = len(prefix)
    mod_prefix = ("mods", entry.id)
    members: list[tuple[PurePosixPath, zipfile.ZipInfo]] = []

    for info in pack_zf.infolist():
        if info.is_dir():
            continue
        raw_rel = _strict_relpath(info.filename)
        if _is_archive_junk(raw_rel):
            continue
        rel = PurePosixPath(*raw_rel.parts[strip_len:]) if strip_len else raw_rel
        if len(rel.parts) >= 3 and rel.parts[:2] == mod_prefix:
            sub_rel = PurePosixPath(*rel.parts[2:])
            members.append((sub_rel, info))

    if not members:
        raise ValueError(f"Bundled mod '{entry.id}' has no files in pack archive")

    mods_root = data_dir.expanduser().resolve() / "mods"
    mods_root.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix=".pack-stage-", dir=mods_root) as td:
        td_path = Path(td)
        tmp_zip = td_path / f"{entry.id}.zip"
        with zipfile.ZipFile(tmp_zip, "w", compression=zipfile.ZIP_STORED, allowZip64=True) as out_zf:
            for sub_rel, info in sorted(members, key=lambda pair: pair[0].as_posix()):
                arcname = f"mods/{entry.id}/{sub_rel.as_posix()}"
                zinfo = _zip_info_for(arcname, zipfile.ZIP_STORED)
                with pack_zf.open(info, "r") as fin, out_zf.open(zinfo, "w") as fout:
                    while True:
                        chunk = fin.read(_CHUNK_SIZE)
                        if not chunk:
                            break
                        fout.write(chunk)

        # Stage into an isolated data dir first so a spoofed manifest id/kind cannot clobber real mods.
        stage_data = td_path / "stage_data"
        staged_pkg = import_mod_zip(
            tmp_zip, stage_data, allow_chainload_override=entry.kind == "proxy_version",
        )
        if staged_pkg.id != entry.id:
            raise ValueError(
                f"Pack integrity error: manifest declared mod '{entry.id}', "
                f"but bundled payload resolved to '{staged_pkg.id}'"
            )
        if entry.kind and staged_pkg.kind != entry.kind:
            raise ValueError(
                f"Pack integrity error: manifest declared mod '{entry.id}' as '{entry.kind}', "
                f"but bundled payload classified as '{staged_pkg.kind}'"
            )
        if entry.content_sha256:
            staged_hash = compute_mod_content_sha256(staged_pkg.root_dir)
            if staged_hash != entry.content_sha256:
                raise ValueError(f"Pack integrity error: imported mod '{entry.id}' hash mismatch")

        with operation_lock(data_dir):
            return install_imported_package(staged_pkg, mods_root / staged_pkg.id)


def _write_pack_config_safely(
    cfg: PackConfigEntry,
    *,
    text: str,
    raw_sha256: str | None = None,
    game_dir: Path | None,
    profile_dir: Path | None,
    local_by_id: dict[str, ModPackage],
    retained_mod_ids: Collection[str],
    warnings: list[str],
) -> str | None:
    rel = _validate_config_relpath(cfg.relpath)
    if "\x00" in text:
        raise ValueError(f"Binary NUL bytes rejected in config '{cfg.relpath}'")
    encoded = text.encode("utf-8")
    if len(encoded) > MAX_CONFIG_FILE_BYTES:
        raise ValueError(f"Config '{cfg.relpath}' exceeds {MAX_CONFIG_FILE_BYTES} byte limit")
    actual_sha = raw_sha256 if raw_sha256 is not None else sha256_bytes(encoded)
    if actual_sha != cfg.sha256:
        raise ValueError(f"Config SHA-256 mismatch for '{cfg.relpath}'")

    if cfg.target == "game":
        if game_dir is None:
            warnings.append(f"Skipped game config '{rel.as_posix()}' (no game folder configured).")
            return None
        root = game_dir.expanduser().resolve()
        if root.is_symlink() or not root.is_dir():
            warnings.append(f"Skipped game config '{rel.as_posix()}' (game folder does not exist).")
            return None
        label = f"game:{rel.as_posix()}"
    elif cfg.target == "profile":
        if profile_dir is None:
            warnings.append(f"Skipped profile config '{rel.as_posix()}' (no profile folder configured).")
            return None
        root = profile_dir.expanduser().resolve()
        if root.is_symlink() or not root.is_dir():
            warnings.append(f"Skipped profile config '{rel.as_posix()}' (profile folder does not exist).")
            return None
        label = f"profile:{rel.as_posix()}"
    elif cfg.target == "mod":
        if cfg.mod_id in retained_mod_ids:
            warnings.append(f"Skipped mod config '{cfg.mod_id}/{rel.as_posix()}' for an exact retained revision.")
            return None
        local_mod = local_by_id.get(cfg.mod_id)
        if local_mod is None:
            warnings.append(f"Skipped mod config '{cfg.mod_id}/{rel.as_posix()}' (mod not installed locally).")
            return None
        root = local_mod.root_dir.resolve()
        if root.is_symlink() or not root.is_dir():
            warnings.append(f"Skipped mod config '{cfg.mod_id}/{rel.as_posix()}' (mod folder missing).")
            return None
        label = f"mod:{cfg.mod_id}/{rel.as_posix()}"
    else:
        return None

    # Reject symlinks along every path segment between root and target file.
    cur = root
    for part in rel.parts:
        cur = cur / part
        if cur.is_symlink():
            raise ValueError(f"Refusing to write config through symlink: {cur}")
    dest = root / rel
    if not dest.resolve().is_relative_to(root):
        raise ValueError(f"Config path escapes target root: {rel.as_posix()}")

    write_config_text(dest, text)
    return label


def apply_pack_import(
    source: Path | str,
    kit_dir: Path,
    data_dir: Path,
    *,
    profile_name: str | None = None,
    overwrite_profile: bool = False,
    include_client_only: bool = True,
    preserve_local_client_only: set[str] | tuple[str, ...] | list[str] | None = None,
    overwrite_existing: bool = False,
    import_configs: bool = False,
    selected_mod_ids: set[str] | tuple[str, ...] | list[str] | None = None,
    allow_partial: bool = True,
    game_dir: Path | None = None,
    profile_dir: Path | None = None,
) -> PackImportResult:
    """Safely import a preset, share code, or modpack ZIP into `data_dir` and save a named profile."""
    inspection = inspect_pack(source, kit_dir, data_dir)
    data_dir_resolved = Path(data_dir).expanduser().resolve()
    warnings: list[str] = []

    entry_by_id = {mi.entry.id: mi.entry for mi in inspection.mods}
    requires_by_id = {
        mi.entry.id: mi.retained_requires if mi.local_revision_sha256 else mi.entry.requires
        for mi in inspection.mods
    }
    selected_filter = set(selected_mod_ids) if selected_mod_ids is not None else None
    base_ids = [
        mi.entry.id for mi in inspection.mods
        if selected_filter is None or mi.entry.id in selected_filter
    ]

    if include_client_only:
        desired_set = set(base_ids)
        scope_missing_ids = {mi.entry.id for mi in inspection.missing_mods}
    else:
        # Keep non-client-only mods plus any transitive requires dependency they need (e.g. asset-overlay).
        allowed_pool = set(base_ids) if selected_filter is not None else set(entry_by_id)
        desired_set: set[str] = set()
        stack = [
            mid for mid in base_ids
            if canonical_mp_scope(entry_by_id[mid].multiplayer_scope) != "client_only"
        ]
        while stack:
            cur = stack.pop()
            if cur in desired_set:
                continue
            desired_set.add(cur)
            for dep in requires_by_id[cur]:
                if dep in allowed_pool and dep not in desired_set:
                    stack.append(dep)

        full_scope_set: set[str] = set()
        full_stack = [
            mi.entry.id for mi in inspection.mods
            if canonical_mp_scope(mi.entry.multiplayer_scope) != "client_only"
        ]
        while full_stack:
            cur = full_stack.pop()
            if cur in full_scope_set:
                continue
            full_scope_set.add(cur)
            for dep in requires_by_id[cur]:
                if dep in entry_by_id and dep not in full_scope_set:
                    full_stack.append(dep)
        scope_missing_ids = {mi.entry.id for mi in inspection.missing_mods if mi.entry.id in full_scope_set}

    imported_mods: list[ModPackage] = []
    skipped_existing_ids: list[str] = []
    exact_match_ids: list[str] = []
    mismatched_ids: list[str] = []
    missing_ids: list[str] = []
    to_extract: list[PackModEntry] = []

    for mi in inspection.mods:
        mid = mi.entry.id
        if mid not in desired_set:
            continue
        if mi.ambiguous_retained_match:
            warnings.append(f"Multiple retained revisions match the pack content for '{mid}'.")
        if mi.status == "exact_match":
            exact_match_ids.append(mid)
        elif mi.status == "version_mismatch":
            mismatched_ids.append(mid)
            if mi.entry.bundled and overwrite_existing:
                to_extract.append(mi.entry)
            else:
                skipped_existing_ids.append(mid)
                warnings.append(
                    f"Kept existing local mod '{mid}' ({mi.local_version}); pack has {mi.entry.version or 'different content'}."
                )
        elif mi.status == "new_bundled":
            to_extract.append(mi.entry)
        elif mi.status == "missing":
            missing_ids.append(mid)
            warnings.append(f"Mod '{mid}' is not installed locally and not bundled in this preset.")

    if not allow_partial and missing_ids:
        missing_desc = ", ".join(
            f"{mid} (co-op required)"
            if canonical_mp_scope(entry_by_id[mid].multiplayer_scope) == "all_players"
            else mid
            for mid in missing_ids
        )
        raise ValueError(
            f"Cannot import pack '{inspection.name}' while mods are missing (allow_partial=False): {missing_desc}"
        )

    retained_matches = {
        mi.entry.id: mi for mi in inspection.mods
        if mi.entry.id in desired_set and mi.local_revision_sha256
    }
    retained_mods = {
        mid: _load_retained_pack_revision(data_dir_resolved, mi)
        for mid, mi in retained_matches.items()
    }

    pack_zip_path: Path | None = None
    pack_zip_prefix: tuple[str, ...] = ()
    if inspection.source_kind == "pack_zip":
        pack_zip_path = Path(source).expanduser().resolve()
        if to_extract:
            with zipfile.ZipFile(pack_zip_path, "r") as pack_zf:
                found_prefix = _find_zip_pack_prefix(pack_zf)
                if found_prefix is None:
                    raise ValueError(f"Pack archive is missing {PACK_MANIFEST_FILENAME}")
                pack_zip_prefix = found_prefix
                for entry in to_extract:
                    imported_pkg = _import_single_bundled_mod(pack_zf, pack_zip_prefix, entry, data_dir_resolved)
                    imported_mods.append(imported_pkg)

    # Re-discover local mods after any bundled extractions.
    all_local_mods = discover_mods(kit_dir, data_dir_resolved)
    local_by_id = {m.id: m for m in all_local_mods}
    if retained_mods:
        local_by_id.update(retained_mods)
        all_local_mods = sorted(local_by_id.values(), key=lambda m: (-m.default_priority, m.name.lower(), m.id))

    pack_enabled_set = {mid for mid in desired_set if mid in local_by_id}
    # Pull in already-installed local transitive requires unless explicitly excluded by selected_mod_ids.
    stack_req = list(pack_enabled_set)
    while stack_req:
        cur = stack_req.pop()
        for dep in local_by_id[cur].requires:
            if dep in local_by_id and dep not in pack_enabled_set:
                if selected_filter is None or dep in selected_filter:
                    if not any(_mods_conflict(local_by_id[dep], local_by_id[p]) for p in pack_enabled_set):
                        pack_enabled_set.add(dep)
                        stack_req.append(dep)

    combined_enabled = set(pack_enabled_set)
    if not include_client_only and preserve_local_client_only:
        for cid in preserve_local_client_only:
            if cid in combined_enabled or cid not in local_by_id:
                continue
            cmod = local_by_id[cid]
            if canonical_mp_scope(cmod.multiplayer.scope) != "client_only":
                continue
            if any(_mods_conflict(cmod, local_by_id[pid]) for pid in pack_enabled_set):
                warnings.append(
                    f"Did not preserve local client-only mod '{cid}' (conflicts with pack selection)."
                )
                continue
            combined_enabled.add(cid)

    final_enabled_set, rec_notes = reconcile_mod_selection(all_local_mods, combined_enabled)
    warnings.extend(rec_notes)
    enabled_ids = tuple(m.id for m in all_local_mods if m.id in final_enabled_set)

    avail_overlays = {m.id for m in all_local_mods if m.kind == "overlay"}
    final_overlay_order = tuple(oid for oid in inspection.overlay_order if oid in avail_overlays)
    final_chainload = tuple(normalize_chainload_name(c) for c in inspection.chainload_dlls)

    target_profile_name = _choose_profile_name(
        data_dir_resolved,
        profile_name if profile_name is not None and profile_name.strip() else inspection.name,
        overwrite_profile=overwrite_profile,
    )
    revision_pins = {
        mid: {"default": retained_matches[mid].local_revision_sha256, "builds": {}}
        for mid in enabled_ids if mid in retained_matches
    }
    if revision_pins:
        with operation_lock(data_dir_resolved):
            for mid in revision_pins:
                _load_retained_pack_revision(data_dir_resolved, retained_matches[mid])
        warnings.append(f"Pinned exact retained revisions for: {', '.join(revision_pins)}.")
    save_profile(
        data_dir_resolved,
        target_profile_name,
        list(enabled_ids),
        overlay_order=list(final_overlay_order),
        chainload_dlls=list(final_chainload),
        revision_pins=revision_pins,
    )

    # Track or clear pending share-code resume state for partial preset/share-code imports.
    if missing_ids:
        pending_missing_entries = [mi for mi in inspection.missing_mods if mi.entry.id in missing_ids]
    elif (
        selected_filter is not None
        and inspection.mode == "preset"
        and scope_missing_ids
        and not any(mid in selected_filter for mid in scope_missing_ids)
    ):
        # Preview dialogs disable checkboxes for missing mods so selected_mod_ids omits them;
        # still persist the share-code resume checklist so the player can finish after installing.
        pending_missing_entries = [mi for mi in inspection.missing_mods if mi.entry.id in scope_missing_ids]
    else:
        pending_missing_entries = []

    resume_code = inspection.share_code
    if not resume_code and inspection.mode == "preset":
        try:
            resume_code = encode_share_code(inspection.manifest)
        except ValueError:
            resume_code = ""

    pending_resume_saved = False
    if pending_missing_entries and resume_code:
        save_pending_share_import(
            data_dir_resolved,
            target_profile_name,
            resume_code,
            [mi.entry.id for mi in pending_missing_entries],
            pack_name=inspection.name,
            missing_coop_ids=[mi.entry.id for mi in pending_missing_entries if mi.required_for_coop],
            missing_first_party_ids=[mi.entry.id for mi in pending_missing_entries if mi.is_first_party],
            include_client_only=include_client_only,
        )
        pending_resume_saved = True
        miss_csv = ", ".join(mi.entry.id for mi in pending_missing_entries)
        warnings.append(
            f"Saved pending resume checklist for profile '{target_profile_name}' "
            f"({len(pending_missing_entries)} missing mod(s): {miss_csv}); "
            "re-import or resume after installing them."
        )
    elif not pending_missing_entries:
        clear_pending_share_import(data_dir_resolved, target_profile_name)

    configs_written: list[str] = []
    if import_configs and inspection.configs:
        if inspection.source_kind == "pack_zip" and pack_zip_path is not None:
            with zipfile.ZipFile(pack_zip_path, "r") as pack_zf:
                found_prefix = _find_zip_pack_prefix(pack_zf)
                if found_prefix is None:
                    raise ValueError(f"Pack archive is missing {PACK_MANIFEST_FILENAME}")
                strip_len = len(found_prefix)
                member_map: dict[str, zipfile.ZipInfo] = {}
                for info in pack_zf.infolist():
                    if info.is_dir():
                        continue
                    rel = _strict_relpath(info.filename)
                    if _is_archive_junk(rel):
                        continue
                    stripped = PurePosixPath(*rel.parts[strip_len:]) if strip_len else rel
                    if stripped.parts:
                        member_map[stripped.as_posix()] = info

                for cfg in inspection.configs:
                    if cfg.mod_id not in desired_set:
                        continue
                    info = member_map.get(cfg.bundled_path)
                    if info is None:
                        warnings.append(f"Skipped missing bundled config '{cfg.bundled_path}'.")
                        continue
                    raw_bytes = _read_zip_member_bounded(pack_zf, info, MAX_CONFIG_FILE_BYTES, cfg.bundled_path)
                    if b"\x00" in raw_bytes:
                        raise ValueError(f"Binary NUL bytes rejected in config '{cfg.bundled_path}'")
                    raw_digest = sha256_bytes(raw_bytes)
                    text = raw_bytes.decode("utf-8-sig")
                    written_lbl = _write_pack_config_safely(
                        cfg,
                        text=text,
                        raw_sha256=raw_digest,
                        game_dir=game_dir,
                        profile_dir=profile_dir,
                        local_by_id=local_by_id,
                        retained_mod_ids=retained_mods.keys(),
                        warnings=warnings,
                    )
                    if written_lbl is not None:
                        configs_written.append(written_lbl)
        else:
            for cfg in inspection.configs:
                if cfg.mod_id not in desired_set:
                    continue
                if cfg.text is None:
                    warnings.append(f"Skipped config '{cfg.relpath}' (no inline text).")
                    continue
                written_lbl = _write_pack_config_safely(
                    cfg,
                    text=cfg.text,
                    game_dir=game_dir,
                    profile_dir=profile_dir,
                    local_by_id=local_by_id,
                    retained_mod_ids=retained_mods.keys(),
                    warnings=warnings,
                )
                if written_lbl is not None:
                    configs_written.append(written_lbl)

    active_solo = [mid for mid in enabled_ids if canonical_mp_scope(local_by_id[mid].multiplayer.scope) == "solo_only"]
    if active_solo:
        warnings.append(f"Enabled solo-only / unsynced multiplayer mod(s): {', '.join(active_solo)}.")
    active_providers = [mid for mid in enabled_ids if local_by_id[mid].providers]
    if active_providers:
        warnings.append(
            f"Supply local vendor DLL(s) before deploying: {', '.join(active_providers)}."
        )

    return PackImportResult(
        profile_name=target_profile_name,
        mode=inspection.mode,
        imported_mods=tuple(imported_mods),
        skipped_existing_ids=tuple(skipped_existing_ids),
        exact_match_ids=tuple(exact_match_ids),
        mismatched_ids=tuple(mismatched_ids),
        missing_ids=tuple(missing_ids),
        enabled_ids=enabled_ids,
        overlay_order=final_overlay_order,
        chainload_dlls=final_chainload,
        configs_written=tuple(configs_written),
        warnings=tuple(warnings),
        partial_import=bool(missing_ids or pending_missing_entries),
        pending_resume_saved=pending_resume_saved,
    )
