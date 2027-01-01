"""Core operations for the Dirt Town Native Mod Loader (v0.7.10 desktop and CLI loader).

Manages the version.dll runtime plugin host and multiple simultaneous standalone
plugin DLLs under <game_dir>/mods/<id>/ without ever modifying dirttown.exe on disk.
"""

from __future__ import annotations

from contextlib import ExitStack, contextmanager
from contextvars import ContextVar
from dataclasses import dataclass, field, replace
from functools import lru_cache
import hashlib
import json
import ntpath
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import secrets
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any, Callable, Collection, Iterable, Iterator, NamedTuple, Sequence
import zipfile

try:
    import tomllib  # Python 3.11+
except ImportError:  # pragma: no cover - Python 3.10 fallback
    tomllib = None  # type: ignore[assignment]

import steam
import dxilpatch
import saves
from deployment_journal import (
    DeploymentJournal,
    _PROTECTED_GAME_ROOTS,
    _file_digest,
    _read_file,
    _sync_directory,
    _write_record,
    pending_deployment,
    recover_deployment,
    validate_offline_profile,
)
from saves import (
    GameBackupInfo,
    LoaderBackupRecord,
    RefusedSaveNotice,
    SaveFileInfo,
    SaveImpact,
    SaveOverview,
    UninstallSavePlan,
    classify_mod_save_impact,
    create_save_backup,
    ensure_vanilla_baseline_backup,
    inspect_save_overview,
    inspect_uninstall_save_plan,
    is_dirt_town_running,
    restore_game_backup,
    restore_loader_backup,
)
from verify import (
    BUILD_ID,
    KNOWN_BUILD_LABELS,
    KNOWN_STOCK_BUILDS,
    PREV_BUILD_27140130,
    STAGING_BUILD_27267753,
    STOCK_EXE_27140130_SHA256,
    STOCK_EXE_27267753_SHA256,
    STOCK_EXE_27700264_SHA256,
    STOCK_EXE_27634278_SHA256,
    STOCK_EXE_27601761_SHA256,
    STOCK_EXE_27535554_SHA256,
    STOCK_EXE_27489676_SHA256,
    STOCK_EXE_27427751_SHA256,
    STOCK_EXE_27397682_SHA256,
    STOCK_EXE_27366926_SHA256,
    STOCK_EXE_27314317_SHA256,
    STOCK_EXE_27290801_SHA256,
    STOCK_EXE_SHA256,
    format_build_label,
    read_verified_provider,
    sha256_bytes,
    sha256_file,
    verify_win64_dll,
)


LOADER_VERSION = "0.7.10"
STOCK_MANIFEST = "stock-files.sha256"
STATE_FILENAME = ".dt-mod-state.json"
FOREIGN_RESTORE_FILENAME = ".dt-foreign-proxy-restore.json"
PKG_META_FILENAME = ".dt-pkg.json"
CHAINLOAD_MANIFEST_FILENAME = "dt-chainload.json"
CHAINLOAD_ADAPTER_SOURCE_FORMAT = "chainload_adapter_v1"
PROFILES_FILENAME = "profiles.json"
OVERLAY_ORDER_FILENAME = "overlay-order.json"
TRUST_PREFS_FILENAME = "trust-prefs.json"
HASH_CACHE_FILENAME = "sha256-cache.json"
MAX_TRUST_HASHES = 512
MAX_HASH_CACHE_ENTRIES = 512
OFFICIAL_MOD_FORMATS: tuple[int, ...] = (1, 2)
CONFIG_FILENAME = "dt_mods.toml"
HOST_CONFIG_MAX_BYTES = 65536
MAX_ACTIVE_CHAINLOADS = 16
MAX_CHAINLOAD_INVENTORY = 32
MATERIALS_CONFIG_FILENAME = "dt_materials.toml"
HEAVY_SHADERS_CONFIG_FILENAME = "dt_heavy_shaders.toml"
VISUAL_OVERHAUL_CONFIG_FILENAME = "dt_visual_overhaul.toml"
FLOWING_WATER_CONFIG_FILENAME = "dt_flowing_water.toml"
VEHICLE_OPT_CONFIG_FILENAME = "dt_vehicle_opt.toml"
INGAME_CONFIG_FILENAME = "dt_mods.ingame.toml"
INGAME_CONFIG_MAX_BYTES = 16384
INGAME_CONTROL_ID = "ingame-control"
ASSET_OVERLAY_ID = "asset-overlay"
CORE_OPTIMIZATIONS_ID = "core-optimizations"
LEGACY_TOW_ID = "tow-optimization"
INGAME_HEADER = "# Base SHA-256: "
HOST_DLL_NAME = "version.dll"
WINMM_DLL_NAME = "winmm.dll"
# Older QH-400, Vehicle Framework and RIDGE 10 releases can corrupt avatar
# state or omit the terrain normal. Check exact bytes even for renamed copies.
_EXPANDED_AVATAR_EXES = frozenset((STOCK_EXE_27267753_SHA256, STOCK_EXE_27290801_SHA256, STOCK_EXE_27314317_SHA256, STOCK_EXE_27366926_SHA256, STOCK_EXE_27397682_SHA256, STOCK_EXE_27427751_SHA256, STOCK_EXE_27489676_SHA256, STOCK_EXE_27535554_SHA256, STOCK_EXE_27601761_SHA256, STOCK_EXE_27634278_SHA256, STOCK_EXE_27700264_SHA256))
_AVATAR_CRASH_DLLS = {
    193024: "688c468b77ece96456433a44855b62feda194f1ef841e44f23464c12ed6cc1e3",
    193536: "be322ae8b4e32b85fc98554d36e0db92c202d2f42bc7f9e442fd2c2b743f0561",
    367616: "cd0d5832a2babace5d34cdde4f7975cefad6f037b599be389d5c829249204579",
    368128: "73382757ab00c9ab08ad8f260302fa7b3f118e1a3251138ebcc85d285eba6ebe",
    369152: "9941276e87f0c37c714e5eb136e2a694a2771614cacc76e8bfb3b86610941360",
    915968: "cd78d252b53a0135e551549e36708f42bf67d08cadec806bdd8687ddac7656f0",
    916992: "14366a6d97633a100969c22a64e32f99543fb939184ec3b237222747aa46e48a",
    934912: "eb1012580ff2d3dfe549138b79345b858236ca8ebfaf88115b2773f9d2b3f783",
    967680: "7ea69ca235ed854b64ff1358b3bfbb7a2804ddecbaff75ee1f2efccb4e3bd830",
}
_AVATAR_UPDATE = "Update this plugin before playing. This DLL can crash during avatar or terrain updates on this build."

# Hold the exact Resolution Picker artifact under Nexus review, including renamed copies.
_HELD_DLLS = {23552: "128e5c0169e4b060379019e261c6a6d71fcde27eb198793d0422e4011c4aab06"}
_HELD_MESSAGE = "This Resolution Picker file is under Nexus quarantine. Disable it pending review."
_PROFILE_UPDATE = ("Update this graphics pack before playing. Early settings reads can select the local "
                   "profile. If saves appear missing, restart through Steam before changing any saves.")
_PROFILE_DLLS = {
    139776: "346e2f404b2eb49ae00c22433243acdcbf399bba31b671f036ab9e457e09efa9",
    73728: "70b955908bf317aa78d0760ab207b42631e109589acbfa0f5d861e688b247247",
    206848: "90a1f9d42de763ebbbaee2f854233b27fba5f72af63c36bbe794fcf6a7296781",
}

_INSTALLED_PLUGIN_FILES = {
    "resolution-picker": "resolution_picker.dll",
    "visual-overhaul": "visual_overhaul.dll",
    "materials": "materials.dll",
    "heavy-shaders": "heavy_shaders.dll",
    "qh400-helicopter": "qh400_heli.dll",
    "vehicle-framework": "vehicle_framework.dll",
    "ridge10-glider": "ridge10_glider.dll",
    "multiplayer-optimizations": "multiplayer_optimizations.dll",
    "engine-sounds": "engine_sounds.dll",
}
_RELEASE_ADVICE = {
    81408: ("5af48ebbd8f5ec1ac8fbf46bb35effae9b1745213f1666821395424b5f0bef6d",
            "For 5–16 players, update Multiplayer Optimizations and enable Core Optimizations on the host "
            "and every client. This build lacks the expanded client slot checks."),
    214528: ("77bbf5e359c569073ab4fb43319409ab23af4e59eb99083182e08e108ac1ad40",
             "Update RIDGE 10 to detect Jump and show the deploy prompt on this build."),
    215040: ("4aea14097481c33b13d33f9d84e9ca712e070fe537db54f2d801132f74b81baf",
             "Update Engine Sounds for the stock audio fallback when replacement audio is unavailable."),
    246272: ("fb689a5ad23137867f849a8641fba43d7c34570c27297b3a5429db8de5d22e97",
             "Update Engine Sounds for bank worker recovery and synchronized playback readiness."),
}

_DTML_240_DLL_SHA256 = "4a2563fe027e668fec244db45d37be26f2847be96d38b2cd0392b3ca8ff88898"
_DTML_STARTUP_VERIFIED_BUILD = "27290801"
_DTML_COMPANION_ROOT = PurePosixPath("mods/mod_loader")
_DTML_UPDATE_DLL = _DTML_COMPANION_ROOT / "loader/version.dll"
_DTML_240_COMPANIONS = {
    _DTML_UPDATE_DLL: _DTML_240_DLL_SHA256,
    _DTML_COMPANION_ROOT / "INSPECTOR.txt": "dc8f23a4313ef3310440174ad8c505c753afd55112ece8f8b0a18f38029d46ee",
    _DTML_COMPANION_ROOT / "LUAU.txt": "4d9d387dd48c8820cb2712100f39d601ed9491a6646acc2bf8e248f81d7dca27",
    _DTML_COMPANION_ROOT / "MODDER_MODE.txt": "036ef61eb03c3b4f52e83c16edfc9410cdb19f6e157d7135fda27f7cc3716f75",
    _DTML_COMPANION_ROOT / "MOD_FORMAT.txt": "c1b5e8da9c20a33ebd7ff96a7be1df0bd0676848e33597f0e8d93e06558ec0c5",
    _DTML_COMPANION_ROOT / "README.txt": "8e75f5c4b2bd6e7307518a8ae527e13f1a9fc6fad44d856c2ae2fe7bd4bc4ffe",
    _DTML_COMPANION_ROOT / "sdk/modloader.h": "f51233417b8ae58f9961a2e16b4d2ddf2763454963a57512d2f8bbd07f92e795",
}
PRESERVED_FOREIGN_HOST_NAME = "dt_chainload_version.dll"
RESTORE_ONLY_FOREIGN_HOST_NAME = "dt_backup_version.dll"
PRESERVED_FOREIGN_WINMM_NAME = "dt_backup_winmm.dll"
OWN_HOST_SIGNATURE = b"Dirt Town Native Mod Loader runtime host"
NATIVE_ISOLATED_MODS_DIR = "dt_mods"
LOADER_ISOLATED_MODS_ROOT = "dt_loader_mods"
OVERLAYS_DIR_NAME = "dt_overlays"
_ISOLATED_MODS_RESERVED_ROOTS = frozenset({"mods", NATIVE_ISOLATED_MODS_DIR, OVERLAYS_DIR_NAME})
_ISOLATED_MODS_SEG_RE = re.compile(r"^[A-Za-z0-9_-](?:[A-Za-z0-9._-]{0,61}[A-Za-z0-9_-])?$")
_WIN_RESERVED_STEMS = frozenset({
    "con", "prn", "aux", "nul",
    *(f"com{i}" for i in range(1, 10)),
    *(f"lpt{i}" for i in range(1, 10)),
})
LOG_FILENAME = "dt_mod_loader.log"
EXE_HASH_CACHE_FILENAME = ".dt_exe_hash.cache"
RACILY_CLEAN_WINDOW_NS = 2_000_000_000  # Classic git/make 2s racily-clean guard for stock stat cache
SOFT_STOCK_FILES = frozenset({"data.pack"})
NON_RUNTIME_STOCK_FILES = frozenset({"THIRD-PARTY-LICENSES.md"})
CHAINLOAD_FILENAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,122}\.dll$", re.IGNORECASE)
_HASH_CACHE: dict[tuple[str, int, int, int], str] = {}
_HASH_CACHE_LOCK = threading.Lock()
_HASH_CACHE_DIRTY: bool = False
_HASH_CACHE_VERSION: int = 0
_HASH_CACHE_FILE_SIGS: dict[Path, tuple[int, int]] = {}
PROTON_DLL_OVERRIDES_RE = re.compile(r"^\[Software\\\\Wine\\\\DllOverrides\](?:\s+\d+)?\s*$", re.IGNORECASE)
PROTON_VERSION_KEY_RE = re.compile(r'^"version"\s*=\s*"([^"]*)"\s*$', re.IGNORECASE)
PROTON_VERSION_OVERRIDE_VALUE = "native,builtin"
PROTON_VERSION_OVERRIDE_LINE = f'"version"="{PROTON_VERSION_OVERRIDE_VALUE}"'
ID_PATTERN = re.compile(r"^[a-z0-9][a-z0-9_-]{0,47}$")
NATIVE_VERSION_RE = re.compile(r"(?:0|[1-9][0-9]{0,4})(?:\.(?:0|[1-9][0-9]{0,4})){2}")
SERVICE_NAME_RE = re.compile(r"[a-z][a-z0-9_.-]{0,62}")
MAX_VERSION_REQUIREMENTS = 16
MAX_VERSIONED_REQUIRES_BYTES = 1023
MAX_DECLARED_SERVICES = 16
HOST_SAFE_ID_RE = re.compile(r"^[A-Za-z0-9_-][A-Za-z0-9_.-]{0,62}$")
PROFILE_NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9 _.-]{0,63}$")
SAFE_DIRNAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9 _.-]{0,63}$")
PATCH_STEM_PATTERN = re.compile(r"^([a-z0-9][a-z0-9_-]{0,47})(?:\.([0-9]{5,12}))?$")
MAX_IMPORT_BYTES = 512 << 20
MAX_IMPORT_FILES = 2048
DIRECT_ARCHIVE_SUFFIXES = frozenset({".7z", ".rar"})
MAX_CONFIG_BYTES = 1 << 20
HOST_ABI_VERSION = 1
DTMAT_MAGIC = b"DTMT"
FORBIDDEN_ASSET_EXTENSIONS = {
    ".exe", ".dll", ".pyd", ".so", ".dylib", ".bat", ".cmd", ".ps1",
    ".sh", ".vbs", ".msi", ".scr", ".com", ".zip", ".7z", ".rar", ".dxil",
}
ALLOWED_CONFIG_EXTENSIONS = frozenset({".toml", ".ini", ".cfg", ".json", ".txt"})
ALLOWED_MEDIA_EXTENSIONS = frozenset({".png", ".jpg", ".jpeg", ".webp", ".gif"})
MAX_MEDIA_FILE_BYTES = 16 << 20
MOD_KIND_LABELS: dict[str, str] = {
    "plugin": "Native",
    "shader_pack": "Native Shaders",
    "official": "Official 0.2.0",
    "map": "Map",
    "overlay": "Overlay / TOML",
    "community": "Community",
    "proxy_version": "Chainload DLL",
    "proxy_winmm": "Proxy DLL",
}
MULTIPLAYER_SCOPES: tuple[str, ...] = (
    "client_only",
    "all_players",
    "solo_only",
)
MULTIPLAYER_SHORT_LABELS: dict[str, str] = {
    "client_only": "Client Only",
    "all_players": "All Players",
    "solo_only": "Solo Only",
}
MULTIPLAYER_LABELS: dict[str, str] = {
    "client_only": "Client Only",
    "all_players": "All Players Required",
    "solo_only": "Solo Only (Not Synced in Co-op)",
}
MULTIPLAYER_DEFAULT_NOTES: dict[str, str] = {
    "client_only": "Works locally on your PC alone — safe in vanilla or modded lobbies without anyone else installing it.",
    "all_players": "Host and every joining player should install this mod so multiplayer stays synchronized.",
    "solo_only": "Works solo, but does not sync across players in co-op even if others install it — uncheck for clean multiplayer.",
}
# Legacy v0.6.x scope values accepted on read and normalized into the three canonical scopes so
# already-imported mods in data_dir/mods/ load seamlessly after upgrading the loader.
LEGACY_MULTIPLAYER_SCOPE_MAP: dict[str, str] = {
    "host_only": "all_players",
    "host_or_all": "all_players",
    "may_desync": "all_players",
    "unsynced": "solo_only",
    "depends": "all_players",
    "unknown": "all_players",
}
_CLIENT_ONLY_OVERLAY_ROOTS = frozenset({"ui", "textures", "materials", "sounds", "audio", "fonts", "locales", "shaders"})
MAX_MP_NOTE_CHARS = 400
# Built-in fallback metadata for known first-party Dirt Town native mods when loading older
# already-imported mod.json copies from data_dir/mods/ that predate the "multiplayer" field.
KNOWN_MOD_MULTIPLAYER: dict[str, tuple[str, str]] = {
    "asset-overlay": (
        "client_only",
        "Client-side on its own and with UI, texture, or audio overlays; gameplay, economy, or site-edit overlays should match on all players.",
    ),
    "baja-buggy": (
        "all_players",
        "Host and all players need this mod (plus Vehicle Framework) to see, collide with, and drive the Baja Buggy in co-op.",
    ),
    "core-optimizations": (
        "client_only",
        "Local GPU, PSO cache, and bit-exact CPU optimizations only; safe to run client-side in vanilla or modded lobbies.",
    ),
    "dlss": (
        "client_only",
        "Client-side NVIDIA DLSS/DLAA upscaling and swapchain tweaks only; safe in any vanilla or modded lobby.",
    ),
    "engine-sounds": (
        "client_only",
        "Client-side 3D engine sound synthesis and stock audio replacement only; safe in any lobby.",
    ),
    "flowing-water": (
        "client_only",
        "Client-side flowing water shader and procedural wave textures only; safe in any lobby.",
    ),
    "fsr": (
        "client_only",
        "Client-side AMD FSR upscaling and swapchain tweaks only; safe in any vanilla or modded lobby.",
    ),
    "heavy-shaders": (
        "client_only",
        "Client-side surface wear shaders, GTAO, and bounce lighting only; safe in any lobby.",
    ),
    "ingame-control": (
        "client_only",
        "Local title-screen and F6 mod toggle menu only; safe in any lobby.",
    ),
    "materials": (
        "client_only",
        "Client-side 1K PBR shaders and material atlas only; safe in any lobby.",
    ),
    "multiplayer-optimizations": (
        "all_players",
        "All players must install this mod for 5–16 player co-op; in standard 2–4 player lobbies it also works host-only or client-side with a stock-safe wire format (live 9–16p Steam sessions still pending full playtest).",
    ),
    "outlines": (
        "client_only",
        "Client-side outline post-process toggle and shader optimization only; safe in any lobby.",
    ),
    "qh400-helicopter": (
        "all_players",
        "All players need this mod plus Vehicle Framework for synced co-op helicopters and co-pilot seats; running standalone without Vehicle Framework is local-only and will appear unsynced to others.",
    ),
    "resolution-picker": (
        "client_only",
        "Local display resolution and refresh-rate selector only; safe in any lobby.",
    ),
    "ridge10-glider": (
        "all_players",
        "Fully synchronized for up to 16 players over stock-safe opcodes 0xF9/0xFA with Host relay, late-join snapshots, per-player prone posing, and 3D spatial audio; all players need this mod to see and hear each other's gliders.",
    ),
    "s70-skidsteer": (
        "all_players",
        "Host and all players need this mod (plus Vehicle Framework) to see, dig with, and operate the S70 skid-steer in co-op.",
    ),
    "tow-optimization": (
        "all_players",
        "Best when all players install it so tow-chain physics stay matched; it can run client-side, but AVX2/FMA solver tolerances are not bit-identical to stock and mismatched peers pulling the same chain may see minor drift.",
    ),
    "tx240-trencher": (
        "all_players",
        "Host and all players need this mod (plus Vehicle Framework) to see, collide with, and sync the TX240 rock trencher in co-op.",
    ),
    "vehicle-framework": (
        "all_players",
        "Host and all players need this mod to see, collide with, paint, and ride custom framework vehicles in co-op (uses custom sync opcodes 0xF3–0xF8).",
    ),
    "vehicle-optimization": (
        "client_only",
        "Client-side stock vehicle mesh LOD scaling and baked surface-detail streaming only; safe in any lobby.",
    ),
    "visual-overhaul": (
        "client_only",
        "Client-side PBR/clean/procedural shaders, grass modes, and GTAO presets only; safe in any lobby.",
    ),
}
_NON_NATIVE_KINDS = frozenset({"official", "map", "overlay", "community", "proxy_version", "proxy_winmm"})
_DATA_PACK_ROOT_DIRS = frozenset({
    "data", "machines", "ui", "sounds", "textures", "materials", "models",
    "audio", "vehicles", "attachments", "trailers", "locales", "fonts",
    "shaders", "config", "configs",
})
_SEMANTIC_ARCHIVE_ROOTS = _DATA_PACK_ROOT_DIRS | frozenset({
    "override", "sites", "official", "mod_tools", "assets", "levels", "scripts",
})
_DOC_OR_SCRIPT_EXTENSIONS = frozenset({
    ".py", ".pyw", ".exe", ".bat", ".cmd", ".ps1", ".sh", ".command",
    ".vbs", ".msi", ".url", ".lnk", ".md", ".txt", ".rtf", ".pdf",
})
_TOOL_EXEC_EXTENSIONS = frozenset({".exe", ".pyw", ".py"})
_SITE_AUX_TOML_NAMES = frozenset({"objects.toml", "terrain.toml", "spawns.toml", "props.toml", "nodes.toml", "roads.toml"})
_SITE_BINARY_EXTENSIONS = frozenset({".bin", ".dig", ".height", ".raw"})
_PROTECTED_GAME_FILES = frozenset({"dirttown.exe", "version.dll", "data.pack", "steam_api64.dll"})


@dataclass(frozen=True)
class ProviderSpec:
    id: str
    filename: str
    label: str
    sha256: str
    required: bool
    source_url: str


@dataclass(frozen=True)
class ShaderPackSpec:
    patches_dir: str
    mod_toml: str | None
    atlas: str | None
    patch_files: tuple[str, ...]
    priority: int
    procedural_patches_dir: str | None = None
    procedural_patch_files: tuple[str, ...] = ()
    clean_patches_dir: str | None = None
    clean_patch_files: tuple[str, ...] = ()
    presets_dir: str | None = None
    preset_files: tuple[str, ...] = ()


@dataclass(frozen=True)
class GalleryImage:
    path: Path
    rel_path: str
    caption: str = ""


@dataclass(frozen=True)
class ComparisonPair:
    title: str
    before_path: Path
    after_path: Path
    before_rel: str
    after_rel: str
    before_label: str = "Before"
    after_label: str = "After"


@dataclass(frozen=True)
class ModMedia:
    banner: Path | None = None
    cover: Path | None = None
    gallery: tuple[GalleryImage, ...] = ()
    comparisons: tuple[ComparisonPair, ...] = ()

    @property
    def has_any(self) -> bool:
        return bool(self.banner or self.cover or self.gallery or self.comparisons)

    def gallery_with_cover(self) -> tuple[GalleryImage, ...]:
        items: list[GalleryImage] = []
        seen: set[Path] = set()
        if self.cover is not None:
            resolved = self.cover.resolve()
            seen.add(resolved)
            items.append(GalleryImage(path=self.cover, rel_path=self.cover.name, caption="Cover"))
        for img in self.gallery:
            resolved = img.path.resolve()
            if resolved not in seen:
                seen.add(resolved)
                items.append(img)
        return tuple(items)


@dataclass(frozen=True)
class MultiplayerCompat:
    scope: str = "all_players"
    note: str = ""
    declared: bool = False

    @property
    def short_label(self) -> str:
        return MULTIPLAYER_SHORT_LABELS.get(self.scope, self.scope)

    @property
    def label(self) -> str:
        return MULTIPLAYER_LABELS.get(self.scope, self.scope)

    @property
    def effective_note(self) -> str:
        return self.note or MULTIPLAYER_DEFAULT_NOTES.get(self.scope, "")


@dataclass(frozen=True)
class ModPackage:
    id: str
    name: str
    version: str
    summary: str
    steam_app_id: str
    steam_build_id: str
    stock_exe_sha256: str
    plugin_dll: Path | None
    plugin_dll_name: str
    abi_version: int
    default_priority: int
    conflicts: tuple[str, ...]
    providers: tuple[ProviderSpec, ...]
    root_dir: Path
    requires: tuple[str, ...] = ()
    recommended: tuple[str, ...] = ()
    assets: tuple[str, ...] = ()
    shader_pack: ShaderPackSpec | None = None
    supported_exe_sha256: tuple[str, ...] = ()
    supported_builds: tuple[str, ...] = ()
    allow_unknown_build: bool = False
    kind: str = "plugin"
    author: str = ""
    source_format: str = "native_v2"
    deploy_meta: dict[str, Any] = field(default_factory=dict, hash=False)
    media: ModMedia | None = None
    multiplayer: MultiplayerCompat = field(default_factory=lambda: MultiplayerCompat(scope="all_players", declared=False))
    declared_version: tuple[int, int, int] | None = None
    requires_versions: tuple[tuple[str, str], ...] = ()
    provides_services: tuple[tuple[str, int], ...] = ()
    requires_services: tuple[tuple[str, str, int], ...] = ()
    revision_sha256: str | None = None

    @property
    def is_plugin(self) -> bool:
        return self.plugin_dll is not None

    @property
    def is_shader_pack(self) -> bool:
        return self.shader_pack is not None

    @property
    def is_native(self) -> bool:
        return self.kind in ("plugin", "shader_pack")

    @property
    def save_impact(self) -> SaveImpact:
        return classify_mod_save_impact(self)

    def has_avatar_crash(self, exe_sha: str) -> bool:
        if exe_sha not in _EXPANDED_AVATAR_EXES or self.plugin_dll is None:
            return False
        expected = _AVATAR_CRASH_DLLS.get(self.plugin_dll.stat().st_size)
        return expected is not None and _file_digest(self.plugin_dll) == expected

    def held_for_review(self) -> bool:
        if self.plugin_dll is None:
            return False
        expected = _HELD_DLLS.get(self.plugin_dll.stat().st_size)
        return expected is not None and _file_digest(self.plugin_dll) == expected

    def supports_exe(self, exe_sha: str) -> bool:
        if self.held_for_review() or self.has_avatar_crash(exe_sha):
            return False
        return self.manifest_supports_exe(exe_sha)

    def manifest_supports_exe(self, exe_sha: str) -> bool:
        # A data-only delta has its own exact input and output checks. A hybrid
        # DLL must independently qualify before any part of its pack is staged.
        if self.allow_unknown_build or not self.is_native or (self.is_shader_pack and not self.is_plugin):
            return True
        return exe_sha == self.stock_exe_sha256 or exe_sha in self.supported_exe_sha256


@dataclass(frozen=True)
class GameHealthIssue:
    severity: str
    code: str
    title: str
    detail: str
    action: str = ""


@dataclass(frozen=True)
class ModBuildCompatibility:
    mod_id: str
    name: str
    status: str
    detail: str

    @property
    def excluded(self) -> bool:
        return self.status in (
            "Plugin update required", "Author port required", "Unsupported executable", "Incompatible format", "Blocked by dependency",
        )


@dataclass(frozen=True)
class LoadoutRecoveryPreview:
    available: bool = False
    build_changed: bool = False
    applied_build: str = "unknown"
    current_build: str = "unknown"
    current_exe_sha256: str = ""
    applied_ids: tuple[str, ...] = ()
    recent_ids: tuple[str, ...] | None = None
    safe_ids: tuple[str, ...] = ()
    omitted_ids: tuple[str, ...] = ()
    compatibility: tuple[ModBuildCompatibility, ...] = ()
    overlay_order: tuple[str, ...] = ()
    chainload_dlls: tuple[str, ...] = ()
    chainload_mods_dirs: tuple[tuple[str, str], ...] = ()
    profile_dir: Path | None = None
    blockers: tuple[str, ...] = ()
    notes: tuple[str, ...] = ()
    revision_pins: tuple[tuple[str, str], ...] = ()

    @property
    def can_stage(self) -> bool:
        return self.available and self.build_changed and bool(self.recent_ids) and not self.blockers


@dataclass(frozen=True)
class UntrustedDllEntry:
    filename: str
    classification: str
    source: str
    sha256: str = ""

    @property
    def short_sha256(self) -> str:
        return self.sha256[:12] if self.sha256 else "unknown"


class _UnrecognizedModArchive(ValueError):
    """A validated archive that the normal importer could not classify."""


class ModImportCancelled(Exception):
    """The user declined to import the DLL payload."""


@dataclass(frozen=True)
class GameStatus:
    game_dir: Path
    exe_sha256: str
    exe_is_stock: bool
    host_installed: bool
    host_up_to_date: bool
    active_mods: tuple[str, ...]  # Recorded selection; retained name is not runtime proof.
    has_log: bool
    missing_stock_files: tuple[str, ...]
    build_id: str = "unknown"
    foreign_host_dll: bool = False
    data_pack_modified: bool = False
    chainload_dlls: tuple[str, ...] = ()
    third_party_items: tuple[str, ...] = ()
    preserved_foreign_host: str | None = None
    steam_branch: str | None = None
    steam_manifest_build: str | None = None
    profile_dir: Path | None = None
    foreign_host_kind: str | None = None
    health_issues: tuple[GameHealthIssue, ...] = ()
    active_non_native: tuple[str, ...] = ()
    chainload_mods_dirs: tuple[tuple[str, str], ...] = ()
    load_preserved_chainload: bool = True
    managed_chainload_dlls: tuple[str, ...] = ()
    manual_chainload_dlls: tuple[str, ...] = ()
    native_mods_on_disk: tuple[str, ...] = ()


def format_chainload_sources(status: GameStatus) -> str:
    """Summarize the root and configured chainloads without assuming a runtime load."""
    lines = []
    if status.host_installed:
        lines.append("version.dll · Dirt Town Native Mod Loader host")
    elif status.foreign_host_dll:
        lines.append("version.dll · Third-party loader")

    managed = {name.casefold() for name in status.managed_chainload_dlls}
    manual = {name.casefold() for name in status.manual_chainload_dlls}
    preserved = status.preserved_foreign_host
    if preserved is not None:
        active = any(name.casefold() == preserved.casefold() for name in status.chainload_dlls)
        role = "Configured" if active else "Retained for restore"
        lines.append(f"{preserved} · Preserved · {role}")
    for name in status.chainload_dlls:
        key = name.casefold()
        if preserved is not None and key == preserved.casefold():
            continue
        source = "Library" if key in managed else ("Manual" if key in manual else "Detected")
        lines.append(f"{name} · {source} · Configured")
    return "\n".join(lines)


def _stat_is_settled(st: os.stat_result, now_ns: int) -> bool:
    """Return True when a file's mtime is strictly outside the 2-second racily-clean window."""
    return st.st_mtime_ns <= (now_ns - RACILY_CLEAN_WINDOW_NS)


def _atomic_write_unique(path: Path, data: bytes | bytearray) -> None:
    """Atomic file write safe for concurrent threads/processes using a unique sibling temp name."""
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(f"{path.name}.{os.getpid()}.{secrets.token_hex(4)}.dt-tmp")
    try:
        tmp.write_bytes(data)
        os.replace(tmp, path)
    except Exception:
        try:
            tmp.unlink(missing_ok=True)
        except OSError:
            pass
        raise


def load_persistent_hash_cache(data_dir: Path | None) -> int:
    """Load persisted stat-keyed SHA-256 digests from `<data_dir>/sha256-cache.json` into `_HASH_CACHE`."""
    if data_dir is None:
        return 0
    resolved_dir = data_dir.expanduser().resolve()
    cache_path = resolved_dir / HASH_CACHE_FILENAME
    try:
        st = os.lstat(cache_path)
    except OSError:
        return 0
    if stat.S_ISLNK(st.st_mode) or not stat.S_ISREG(st.st_mode):
        return 0
    try:
        raw = json.loads(cache_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return 0
    if not isinstance(raw, dict) or raw.get("schema") != 1:
        return 0
    entries = raw.get("entries")
    if not isinstance(entries, dict):
        return 0

    parsed: list[tuple[tuple[str, int, int, int], str]] = []
    for raw_path, rec in entries.items():
        if not isinstance(raw_path, str) or not raw_path:
            continue
        if not isinstance(rec, list) or len(rec) != 4:
            continue
        size, mtime_ns, ino, digest = rec
        if (
            isinstance(size, bool)
            or not isinstance(size, int)
            or size < 0
            or isinstance(mtime_ns, bool)
            or not isinstance(mtime_ns, int)
            or isinstance(ino, bool)
            or not isinstance(ino, int)
            or not isinstance(digest, str)
            or not re.fullmatch(r"[0-9a-f]{64}", digest)
        ):
            continue
        parsed.append(((raw_path, mtime_ns, size, ino), digest))

    if len(parsed) > MAX_HASH_CACHE_ENTRIES:
        parsed = parsed[-MAX_HASH_CACHE_ENTRIES:]

    with _HASH_CACHE_LOCK:
        for key, digest in parsed:
            if key not in _HASH_CACHE:
                if len(_HASH_CACHE) >= MAX_HASH_CACHE_ENTRIES:
                    evict_n = max(1, MAX_HASH_CACHE_ENTRIES // 2)
                    for old_k in list(_HASH_CACHE)[:evict_n]:
                        _HASH_CACHE.pop(old_k, None)
                _HASH_CACHE[key] = digest
        _HASH_CACHE_FILE_SIGS[resolved_dir] = (st.st_mtime_ns, st.st_size)
    return len(parsed)


def _ensure_persistent_hash_cache_loaded(data_dir: Path | None) -> None:
    if data_dir is None:
        return
    resolved_dir = data_dir.expanduser().resolve()
    cache_path = resolved_dir / HASH_CACHE_FILENAME
    try:
        st = os.lstat(cache_path)
    except OSError:
        return
    if stat.S_ISLNK(st.st_mode) or not stat.S_ISREG(st.st_mode):
        return
    with _HASH_CACHE_LOCK:
        if _HASH_CACHE and _HASH_CACHE_FILE_SIGS.get(resolved_dir) == (st.st_mtime_ns, st.st_size):
            return
    load_persistent_hash_cache(resolved_dir)


def save_persistent_hash_cache(data_dir: Path | None, *, force: bool = False) -> bool:
    """Atomically persist stat-keyed SHA-256 digests to `<data_dir>/sha256-cache.json`."""
    global _HASH_CACHE_DIRTY
    if data_dir is None:
        return False
    resolved_dir = data_dir.expanduser().resolve()
    cache_path = resolved_dir / HASH_CACHE_FILENAME
    if cache_path.is_symlink():
        raise ValueError(f"Hash cache file must not be a symlink: {cache_path}")
    with _HASH_CACHE_LOCK:
        if not force and not _HASH_CACHE_DIRTY:
            return False
        version_snapshot = _HASH_CACHE_VERSION
        by_path: dict[str, list[Any]] = {}
        for (p_str, mtime_ns, size, ino), digest in _HASH_CACHE.items():
            if p_str in by_path:
                del by_path[p_str]
            by_path[p_str] = [size, mtime_ns, ino, digest]
        if len(by_path) > MAX_HASH_CACHE_ENTRIES:
            overflow = len(by_path) - MAX_HASH_CACHE_ENTRIES
            for old_p in list(by_path)[:overflow]:
                del by_path[old_p]
        payload = {"schema": 1, "entries": by_path}
    encoded = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")
    _atomic_write_unique(cache_path, encoded)
    try:
        st = os.lstat(cache_path)
        sig = (st.st_mtime_ns, st.st_size)
    except OSError:
        sig = None
    with _HASH_CACHE_LOCK:
        if sig is not None:
            _HASH_CACHE_FILE_SIGS[resolved_dir] = sig
        if _HASH_CACHE_VERSION == version_snapshot:
            _HASH_CACHE_DIRTY = False
    return True


def cached_sha256_file(path: Path, *, now_ns: int | None = None, full_verify: bool = False) -> str:
    """Stat-keyed SHA-256 helper with a racily-clean guard so repeated launches don't re-hash 300 MiB data.pack."""
    global _HASH_CACHE_DIRTY, _HASH_CACHE_VERSION
    if full_verify:
        return sha256_file(path)
    st = path.stat()
    eff_now = time.time_ns() if now_ns is None else now_ns
    if not _stat_is_settled(st, eff_now):
        return sha256_file(path)
    key = (str(path.resolve()), st.st_mtime_ns, st.st_size, st.st_ino)
    with _HASH_CACHE_LOCK:
        cached = _HASH_CACHE.get(key)
    if cached is not None:
        return cached
    digest = sha256_file(path)
    with _HASH_CACHE_LOCK:
        if len(_HASH_CACHE) >= MAX_HASH_CACHE_ENTRIES:
            # Evict oldest half (insertion-ordered dict) so hot entries stay warm.
            evict_n = max(1, MAX_HASH_CACHE_ENTRIES // 2)
            for old_k in list(_HASH_CACHE)[:evict_n]:
                _HASH_CACHE.pop(old_k, None)
        _HASH_CACHE[key] = digest
        _HASH_CACHE_DIRTY = True
        _HASH_CACHE_VERSION += 1
    return digest


def _lstat_regular(path: Path) -> os.stat_result | None:
    """Single-syscall lstat: returns stat_result for a regular non-symlink file, None if missing/non-regular, raises on symlink."""
    try:
        st = os.lstat(path)
    except OSError:
        return None
    if stat.S_ISLNK(st.st_mode):
        raise ValueError(f"Refusing to overwrite symlink: {path}")
    return st if stat.S_ISREG(st.st_mode) else None


def _resolve_stock_file_sha256(
    path: Path,
    rel_name: str,
    prev_stock_fps: dict[str, Any] | None,
    out_stock_fps: dict[str, list[Any]] | None,
    *,
    now_ns: int,
    full_verify: bool = False,
    st: os.stat_result | None = None,
) -> str:
    """Resolve a stock depot file's SHA-256 using persistent stat fingerprints when outside the racily-clean window."""
    if st is None:
        st = path.stat()
    settled = _stat_is_settled(st, now_ns)
    if not full_verify and settled and isinstance(prev_stock_fps, dict):
        rec = prev_stock_fps.get(rel_name)
        if (
            isinstance(rec, list)
            and len(rec) == 4
            and rec[0] == st.st_size
            and rec[1] == st.st_mtime_ns
            and rec[2] == st.st_ino
            and isinstance(rec[3], str)
            and len(rec[3]) == 64
        ):
            digest = rec[3]
            if out_stock_fps is not None:
                out_stock_fps[rel_name] = [st.st_size, st.st_mtime_ns, st.st_ino, digest]
            return digest
    digest = sha256_file(path) if (full_verify or not settled) else cached_sha256_file(path, now_ns=now_ns)
    if settled and out_stock_fps is not None:
        out_stock_fps[rel_name] = [st.st_size, st.st_mtime_ns, st.st_ino, digest]
    return digest


def normalize_chainload_name(raw: str) -> str:
    """Validate a top-level sibling DLL filename for [chainload] in dt_mods.toml."""
    name = raw.strip()
    if not name or not CHAINLOAD_FILENAME_RE.fullmatch(name) or ".." in name:
        raise ValueError(f"Invalid chainload DLL filename (must be a top-level *.dll beside dirttown.exe): {raw!r}")
    if name.lower() == HOST_DLL_NAME:
        raise ValueError("Cannot chainload version.dll itself (would recurse infinitely)")
    return name


def parse_chainload_csv(raw: str) -> list[str]:
    """Split a comma- or semicolon-separated GUI chainload input into deduplicated DLL filenames."""
    out: list[str] = []
    for part in re.split(r"[,;]", raw or ""):
        token = part.strip()
        if not token:
            continue
        norm = normalize_chainload_name(token)
        if not any(x.lower() == norm.lower() for x in out):
            out.append(norm)
    return out


def parse_chainload_toml_ex(text: str) -> tuple[tuple[str, ...], frozenset[str], bool]:
    """Read `[chainload]` entries into (enabled_names, disabled_lower_names, auto_discover)."""
    in_chain = False
    items: list[str] = []
    disabled: set[str] = set()
    auto_discover = True
    for raw_line in text.splitlines():
        line = raw_line.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            in_chain = line[1:-1].strip() == "chainload"
            continue
        if not in_chain or "=" not in line:
            continue
        left, right = line.split("=", 1)
        key = left.strip().strip('"')
        val = right.strip().lower()
        if key.lower() == "auto_discover":
            if val == "true":
                auto_discover = True
            elif val == "false":
                auto_discover = False
            continue
        try:
            norm = normalize_chainload_name(key)
        except ValueError:
            continue
        if val == "true":
            disabled.discard(norm.lower())
            if len(items) < MAX_ACTIVE_CHAINLOADS and not any(x.lower() == norm.lower() for x in items):
                items.append(norm)
        elif val == "false":
            items = [x for x in items if x.lower() != norm.lower()]
            if len(disabled) < MAX_CHAINLOAD_INVENTORY:
                disabled.add(norm.lower())
    return tuple(items), frozenset(disabled), auto_discover


def parse_chainload_toml(text: str) -> tuple[str, ...]:
    """Read enabled sibling DLL names from a [chainload] section in dt_mods.toml."""
    enabled, _, _ = parse_chainload_toml_ex(text)
    return enabled


def default_isolated_mods_dir(dll_name: str) -> str:
    """Derive the default relative isolated mods directory (`dt_loader_mods/<slug>`) for a chainload DLL."""
    norm = normalize_chainload_name(dll_name)
    stem = norm[:-4] if norm.lower().endswith(".dll") else norm
    if stem.lower().startswith("dt_chainload_"):
        stem = stem[len("dt_chainload_"):]
    slug = re.sub(r"[^a-z0-9_-]+", "_", stem.lower()).strip("._-") or "loader"
    slug = slug[:48]
    if slug in _WIN_RESERVED_STEMS or re.search(r"\d{15,}", slug):
        slug = f"loader_{slug}"[:48]
    return f"{LOADER_ISOLATED_MODS_ROOT}/{slug}"


def normalize_chainload_mods_dir(raw: str) -> str:
    """Validate and normalize a safe relative subdirectory under game_dir for opt-in IAT `mods/` isolation."""
    text = (raw or "").strip()
    if not text or len(text) >= 128 or ":" in text:
        raise ValueError(f"Invalid isolated mods directory (must be a safe relative path under game_dir): {raw!r}")
    if text.startswith(("/", "\\")) or text.endswith(("/", "\\")):
        raise ValueError(f"Isolated mods directory must not start or end with a slash: {raw!r}")
    if re.search(r"\d{15,}", text):
        raise ValueError(f"Isolated mods directory must not contain 15+ digit IDs: {raw!r}")
    segs = re.split(r"[/\\]", text)
    if not segs or len(segs) > 4:
        raise ValueError(f"Isolated mods directory must have 1 to 4 path segments: {raw!r}")
    for seg in segs:
        if not seg or seg in (".", "..") or not _ISOLATED_MODS_SEG_RE.fullmatch(seg):
            raise ValueError(f"Invalid path segment {seg!r} in isolated mods directory: {raw!r}")
        stem = seg.split(".", 1)[0].lower()
        if stem in _WIN_RESERVED_STEMS:
            raise ValueError(f"Reserved Windows name {seg!r} not allowed in isolated mods directory: {raw!r}")
    if segs[0].lower() in _ISOLATED_MODS_RESERVED_ROOTS or segs[0].lower() in _PROTECTED_GAME_ROOTS:
        raise ValueError(
            f"Isolated mods directory cannot target reserved folder '{segs[0]}' "
            f"(use e.g. '{LOADER_ISOLATED_MODS_ROOT}/<loader>'): {raw!r}"
        )
    return "/".join(segs)


def parse_chainload_mods_dir_toml(text: str) -> dict[str, str]:
    """Read `[chainload_mods_dir]` relative folder mappings from dt_mods.toml."""
    in_sec = False
    out: dict[str, str] = {}
    seen_lower: dict[str, str] = {}
    for raw_line in text.splitlines():
        line = raw_line.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            in_sec = line[1:-1].strip() == "chainload_mods_dir"
            continue
        if not in_sec or "=" not in line:
            continue
        left, right = line.split("=", 1)
        key = left.strip().strip('"').strip("'")
        val = right.strip().strip('"').strip("'")
        try:
            dll = normalize_chainload_name(key)
            rel_dir = normalize_chainload_mods_dir(val)
        except ValueError:
            continue
        low = dll.lower()
        if low in seen_lower:
            out.pop(seen_lower[low], None)
        seen_lower[low] = dll
        out[dll] = rel_dir
    return out


def parse_chainload_mods_dir_specs(
    raw: dict[str, str] | Sequence[str] | None,
) -> dict[str, str]:
    """Normalize opt-in per-DLL IAT `mods/` isolation mappings from a dict or `DLL[=DIR]` specs."""
    if not raw:
        return {}
    out: dict[str, str] = {}
    seen_lower: dict[str, str] = {}
    if isinstance(raw, dict):
        pairs = list(raw.items())
    else:
        pairs = []
        for item in raw:
            token = str(item).strip()
            if not token:
                continue
            if "=" in token:
                k, v = token.split("=", 1)
                pairs.append((k.strip(), v.strip()))
            else:
                pairs.append((token, default_isolated_mods_dir(token)))
    for raw_dll, raw_dir in pairs:
        dll = normalize_chainload_name(str(raw_dll))
        rel_dir = normalize_chainload_mods_dir(str(raw_dir)) if str(raw_dir).strip() else default_isolated_mods_dir(dll)
        low = dll.lower()
        if low in seen_lower:
            out.pop(seen_lower[low], None)
        seen_lower[low] = dll
        out[dll] = rel_dir
    return out


def parse_chainload_mods_dir_csv(raw: str) -> dict[str, str]:
    """Parse comma- or semicolon-separated GUI `DLL=DIR` (or `DLL`) IAT isolation specs."""
    tokens = [part.strip() for part in re.split(r"[,;]", raw or "") if part.strip()]
    return parse_chainload_mods_dir_specs(tokens)


def format_chainload_mods_dir_csv(
    mapping: dict[str, str] | Sequence[tuple[str, str]] | None,
) -> str:
    """Format isolated `mods/` mappings as a compact comma-separated `dll=dir` string."""
    if not mapping:
        return ""
    items = list(mapping.items()) if isinstance(mapping, dict) else list(mapping)
    return ", ".join(f"{dll}={rel}" for dll, rel in items)


def _discover_auto_chainloads(
    game_dir: Path,
    existing: tuple[str, ...],
    disabled_lower: frozenset[str] = frozenset(),
    *,
    auto_discover: bool = True,
) -> tuple[str, ...]:
    """Append standalone Runtime-Only `dt_chainload_*.dll` files in deterministic order."""
    if not auto_discover:
        return existing
    items = list(existing)
    seen = {x.lower() for x in items}
    try:
        entries = sorted(game_dir.iterdir(), key=lambda p: p.name.lower())
    except OSError:
        return tuple(items)
    for cand in entries:
        if len(items) >= MAX_ACTIVE_CHAINLOADS:
            break
        if cand.is_symlink() or not cand.is_file():
            continue
        cname = cand.name
        clow = cname.lower()
        if not (clow.startswith("dt_chainload_") and clow.endswith(".dll") and len(cname) > len("dt_chainload_.dll")):
            continue
        if clow in disabled_lower or clow in seen:
            continue
        try:
            norm = normalize_chainload_name(cname)
        except ValueError:
            continue
        items.append(norm)
        seen.add(clow)
    return tuple(items)


def detect_third_party_items(
    game_dir: Path,
    managed_mods: set[str] | None = None,
    *,
    managed_winmm: bool = False,
) -> tuple[str, ...]:
    """Non-destructively detect coexisting third-party Dirt Town loaders/mods in game_dir."""
    managed = managed_mods or set()
    found: list[str] = []
    if not managed_winmm and (game_dir / WINMM_DLL_NAME).is_file() and not (game_dir / WINMM_DLL_NAME).is_symlink():
        found.append(WINMM_DLL_NAME)
    if (game_dir / "modloader_dt.exe").is_file() and not (game_dir / "modloader_dt.exe").is_symlink():
        found.append("modloader_dt.exe")
    if (game_dir / "DirtTownLauncher.exe").is_file() and not (game_dir / "DirtTownLauncher.exe").is_symlink():
        found.append("DirtTownLauncher.exe")
    if (game_dir / "dxgi.dll").is_file() and not (game_dir / "dxgi.dll").is_symlink():
        found.append("dxgi.dll")
    if (game_dir / "vrprobe.dll").is_file() and not (game_dir / "vrprobe.dll").is_symlink():
        found.append("vrprobe.dll")
    mods_dir = game_dir / "mods"
    if mods_dir.is_dir() and not mods_dir.is_symlink():
        try:
            children = sorted(mods_dir.iterdir(), key=lambda p: p.name.lower())
        except OSError:
            children = []
        for child in children:
            if child.is_symlink():
                continue
            if child.is_file() and child.suffix.lower() == ".zip":
                found.append(f"mods/{child.name}")
            elif child.is_dir() and child.name not in managed and not (child / "mod.json").is_file():
                if (child / "mod.toml").is_file():
                    found.append(f"mods/{child.name} (mod.toml)")
                elif any(child.iterdir()):
                    found.append(f"mods/{child.name}/")
    return tuple(found)


def format_game_status(st: GameStatus) -> str:
    """Format a compact compatibility-aware status summary shared by Qt and Tk GUIs."""
    if st.exe_is_stock:
        exe_txt = f"Stock {format_build_label(st.build_id, st.steam_branch)}"
    elif st.steam_manifest_build and st.steam_manifest_build not in {b for b, _ in KNOWN_STOCK_BUILDS.values()}:
        exe_txt = f"Different/modified exe ({format_build_label(st.steam_manifest_build, st.steam_branch)})"
    else:
        branch_tag = f" [{st.steam_branch}]" if st.steam_branch and st.steam_branch != "public" else ""
        exe_txt = f"Different/modified exe{branch_tag}"
    parts: list[str] = [exe_txt]
    if st.host_installed:
        parts.append("Host installed")
        if st.active_mods:
            shown = ", ".join(st.active_mods[:3])
            extra = f" +{len(st.active_mods) - 3}" if len(st.active_mods) > 3 else ""
            parts.append(f"Recorded selection ({shown}{extra})")
    elif st.foreign_host_dll:
        kind_note = f" [{st.foreign_host_kind}]" if st.foreign_host_kind else ""
        parts.append(f"Third-party version.dll detected{kind_note}")
    elif st.active_non_native:
        shown = ", ".join(st.active_non_native[:3])
        extra = f" +{len(st.active_non_native) - 3}" if len(st.active_non_native) > 3 else ""
        parts.append(f"Recorded non-native selection ({shown}{extra})")
    else:
        parts.append("Runtime host not installed" if st.native_mods_on_disk else "Vanilla (host not installed)")
    unrecorded = tuple(mid for mid in st.native_mods_on_disk if mid not in st.active_mods)
    if unrecorded:
        shown = ", ".join(unrecorded[:3])
        extra = f" +{len(unrecorded) - 3}" if len(unrecorded) > 3 else ""
        parts.append(f"Native manifests on disk ({shown}{extra})")
    if st.host_installed or st.native_mods_on_disk or st.active_non_native:
        parts.append("Runtime activation unverified")
    if st.chainload_dlls:
        parts.append(f"Chainload: {', '.join(st.chainload_dlls)}")
    if st.chainload_mods_dirs:
        iso_preview = ", ".join(f"{dll} -> {rel}" for dll, rel in st.chainload_mods_dirs)
        parts.append(f"IAT mods/ isolation: {iso_preview}")
    if st.data_pack_modified:
        parts.append("Modified data.pack (compatible)")
    if st.third_party_items:
        shown = ", ".join(st.third_party_items[:3])
        extra = f" +{len(st.third_party_items) - 3}" if len(st.third_party_items) > 3 else ""
        parts.append(f"Coexisting: {shown}{extra}")
    return " · ".join(parts)


def _toml_quote(value: str) -> str:
    """Encode a Python string as a valid TOML basic string literal."""
    return json.dumps(value, ensure_ascii=False)


def _strip_toml_comment(line: str) -> str:
    """Strip an unquoted TOML `#` comment from a single line."""
    in_double = False
    in_single = False
    escaped = False
    for idx, ch in enumerate(line):
        if escaped:
            escaped = False
            continue
        if in_double:
            if ch == "\\":
                escaped = True
            elif ch == '"':
                in_double = False
        elif in_single:
            if ch == "'":
                in_single = False
        else:
            if ch == '"':
                in_double = True
            elif ch == "'":
                in_single = True
            elif ch == "#":
                return line[:idx]
    return line


def _parse_toml_scalar(raw: str) -> Any:
    val = raw.strip()
    if not val:
        return ""
    if (val.startswith('"') and val.endswith('"')) or (val.startswith("'") and val.endswith("'")):
        if val.startswith('"'):
            try:
                return json.loads(val)
            except json.JSONDecodeError:
                return val[1:-1]
        return val[1:-1]
    low = val.lower()
    if low == "true":
        return True
    if low == "false":
        return False
    if re.fullmatch(r"[+-]?[0-9_]+", val):
        try:
            return int(val.replace("_", ""))
        except ValueError:
            pass
    if re.fullmatch(r"[+-]?(?:[0-9]+\.[0-9]*|\.[0-9]+)(?:[eE][+-]?[0-9]+)?", val):
        try:
            return float(val)
        except ValueError:
            pass
    if val.startswith("[") and val.endswith("]"):
        inner = val[1:-1].strip()
        if not inner:
            return []
        return [_parse_toml_scalar(part) for part in inner.split(",") if part.strip()]
    return val


def _parse_toml_tolerant(text: str) -> dict[str, Any]:
    """Parse TOML using stdlib tomllib when available, falling back to a safe line parser."""
    cleaned = text.lstrip("\ufeff")
    if tomllib is not None:
        try:
            parsed = tomllib.loads(cleaned)
            if isinstance(parsed, dict):
                return parsed
        except Exception:
            pass

    root: dict[str, Any] = {}
    current: dict[str, Any] = root
    for raw_line in cleaned.splitlines():
        line = _strip_toml_comment(raw_line).strip()
        if not line:
            continue
        if line.startswith("[[") and line.endswith("]]"):
            sec_name = line[2:-2].strip().strip('"').strip("'")
            if not sec_name:
                continue
            target = root
            parts = [p.strip().strip('"').strip("'") for p in sec_name.split(".") if p.strip()]
            if not parts:
                continue
            for part in parts[:-1]:
                nxt = target.setdefault(part, {})
                if not isinstance(nxt, dict):
                    nxt = {}
                    target[part] = nxt
                target = nxt
            arr = target.setdefault(parts[-1], [])
            if not isinstance(arr, list):
                arr = []
                target[parts[-1]] = arr
            entry: dict[str, Any] = {}
            arr.append(entry)
            current = entry
            continue
        if line.startswith("[") and line.endswith("]"):
            sec_name = line[1:-1].strip()
            parts = [p.strip().strip('"').strip("'") for p in sec_name.split(".") if p.strip()]
            target = root
            for part in parts:
                nxt = target.setdefault(part, {})
                if isinstance(nxt, list) and nxt and isinstance(nxt[-1], dict):
                    nxt = nxt[-1]
                elif not isinstance(nxt, dict):
                    nxt = {}
                    target[part] = nxt
                target = nxt
            current = target
            continue
        if "=" in line:
            left, right = line.split("=", 1)
            key = left.strip().strip('"').strip("'")
            if key:
                current[key] = _parse_toml_scalar(right)
    return root


def _extract_toml_keys(text: str) -> dict[tuple[str, str], str]:
    """Extract {(section_path, key): normalized_value} pairs from a TOML document."""
    cleaned = text.lstrip("\ufeff")
    keys: dict[tuple[str, str], str] = {}
    section = ""
    in_array_table = False
    for raw_line in cleaned.splitlines():
        line = _strip_toml_comment(raw_line).strip()
        if not line:
            continue
        if line.startswith("[[") and line.endswith("]]"):
            section = line[2:-2].strip()
            in_array_table = True
            continue
        if line.startswith("[") and line.endswith("]"):
            section = line[1:-1].strip()
            in_array_table = False
            continue
        if in_array_table or "=" not in line:
            continue
        left, right = line.split("=", 1)
        key = left.strip().strip('"').strip("'")
        if key:
            keys[(section, key)] = right.strip()
    return keys


def _slugify_id(raw: str, fallback: str = "mod") -> str:
    """Normalize any human name or archive stem into a valid ID_PATTERN slug."""
    cleaned = re.sub(r"-\d+-[0-9A-Za-z._-]+-\d{9,11}$", "", (raw or "").strip())
    slug = re.sub(r"[^a-z0-9_-]+", "-", cleaned.lower())
    slug = re.sub(r"-{2,}", "-", slug).strip("-_")
    if not slug:
        slug = fallback
    if not re.match(r"^[a-z0-9]", slug):
        slug = f"mod-{slug}"
    slug = slug[:48].rstrip("-_")
    if not slug or not ID_PATTERN.fullmatch(slug):
        return fallback
    return slug


def is_our_runtime_host_dll(path: Path) -> bool:
    """Return True if path is any build of Dirt Town Native Mod Loader's own runtime host DLL."""
    try:
        if not path.is_file() or path.is_symlink():
            return False
        with path.open("rb") as stream:
            tail = b""
            for chunk in iter(lambda: stream.read(1 << 20), b""):
                sample = tail + chunk
                if OWN_HOST_SIGNATURE in sample:
                    return True
                tail = sample[-(len(OWN_HOST_SIGNATURE) - 1):]
        return False
    except OSError:
        return False


def _inspect_foreign_host_bytes(raw: bytes) -> tuple[str, str | None]:
    """Classify raw Win64 version.dll bytes without executing them."""
    if OWN_HOST_SIGNATURE in raw:
        return "own-runtime-host", None
    has_api = (b"ModLoaderApi" in raw) or (b"ModLoaderMachineDisplay" in raw)
    ver_marker: str | None = None
    marker = b"DT-MOD-LOADER-VERSION="
    pos = raw.find(marker)
    if pos != -1:
        tail = raw[pos + len(marker):pos + len(marker) + 32]
        chars: list[str] = []
        for b in tail:
            if 0x21 <= b <= 0x7E and b != ord(";"):
                chars.append(chr(b))
            else:
                break
        if chars:
            ver_marker = "".join(chars)
    if has_api or ver_marker is not None:
        return "modloader-api", ver_marker
    if b"DT_PROTECTED_PACKS" in raw:
        return "componentopierce-sideloader", None
    if b"Mod Menu Files" in raw or b"mod-menu-settings.ini" in raw:
        return "jewaldt-mod-menu", None
    return "foreign-version-dll", None


def _inspect_foreign_host_dll(path: Path) -> tuple[str | None, str | None]:
    """Safely inspect a Win64 version.dll binary for known community loader markers."""
    try:
        if not path.is_file() or path.is_symlink():
            return None, None
        size = path.stat().st_size
        if size <= 0 or size > (64 << 20):
            return "foreign-version-dll", None
        raw = path.read_bytes()
    except OSError:
        return None, None
    return _inspect_foreign_host_bytes(raw)


def _mods_conflict(a: ModPackage, b: ModPackage) -> bool:
    """Return True if two ModPackage instances cannot be enabled simultaneously."""
    if a.id == b.id:
        return False
    if b.id in a.conflicts or a.id in b.conflicts:
        return True
    if a.kind == "proxy_winmm" and b.kind == "proxy_winmm":
        return True
    return False


def _remove_empty_parents(start_dir: Path, stop_at: Path) -> None:
    """Remove empty directories walking upward from start_dir until stop_at (exclusive)."""
    cur = start_dir
    stop_resolved = stop_at.resolve()
    while True:
        try:
            if cur.resolve() == stop_resolved or not cur.resolve().is_relative_to(stop_resolved):
                break
            if cur.is_dir() and not cur.is_symlink():
                _deployment_rmdir(cur)
                cur = cur.parent
            else:
                break
        except OSError:
            break


def _sync_directory_atomic(
    src_dir: Path,
    dst_dir: Path,
    *,
    exclude_names: frozenset[str] = frozenset(),
    prev_fps: dict[str, Any] | None = None,
    out_fps: dict[str, list[Any]] | None = None,
    key_prefix: str = "",
    preserve_paths: frozenset[str] = frozenset(),
    full_verify: bool = False,
) -> None:
    """Atomically mirror regular files from src_dir to dst_dir without clobbering symlinks."""
    if dst_dir.is_symlink():
        raise ValueError(f"Refusing to overwrite symlink directory: {dst_dir}")
    src_resolved = src_dir.resolve()
    _deployment_mkdir(dst_dir, parents=True, exist_ok=True)
    desired: set[PurePosixPath] = set()
    for path in sorted(src_dir.rglob("*")):
        if path.is_symlink():
            raise ValueError(f"Refusing to deploy symlink inside mod package: {path}")
        if not path.is_file():
            continue
        rel = PurePosixPath(path.relative_to(src_dir).as_posix())
        if rel.name in exclude_names:
            continue
        if not path.resolve().is_relative_to(src_resolved):
            raise ValueError(f"Unsafe file path inside mod package: {rel.as_posix()}")
        desired.add(rel)
        if rel.as_posix() in preserve_paths:
            continue
        target = dst_dir / rel
        if target.is_symlink():
            raise ValueError(f"Refusing to overwrite symlink: {target}")
        if prev_fps is not None or out_fps is not None:
            _copy_file_incremental(
                path,
                target,
                f"{key_prefix}{rel.as_posix()}",
                prev_fps,
                out_fps,
                full_verify=full_verify,
                tag="sync",
            )
        else:
            atomic_copy_file(path, target, force_rewrite=full_verify)

    # Remove stale files left from a prior version of this same managed directory.
    for existing in sorted(dst_dir.rglob("*"), reverse=True):
        if existing.is_symlink():
            continue
        rel = PurePosixPath(existing.relative_to(dst_dir).as_posix())
        if existing.is_file() and rel not in desired and rel.as_posix() not in preserve_paths:
            _deployment_unlink(existing)
        elif existing.is_dir():
            try:
                _deployment_rmdir(existing)
            except OSError:
                pass


def default_data_dir() -> Path:
    if sys.platform == "win32":
        return Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData/Local")) / "DirtTownNativeModLoader"
    return Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "dirt-town-native-mod-loader"


def find_host_dll(kit_dir: Path, loader_dir: Path) -> Path | None:
    """Locate the bundled version.dll runtime host binary."""
    for candidate in (
        kit_dir / "runtime" / HOST_DLL_NAME,
        loader_dir / "runtime" / HOST_DLL_NAME,
        kit_dir / ".local/build" / HOST_DLL_NAME,
    ):
        if candidate.is_file() and not candidate.is_symlink():
            return candidate.resolve()
    return None


def read_checksums(receipt: Path) -> dict[str, str]:
    entries: dict[str, str] = {}
    seen: set[str] = set()
    for line in receipt.read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        digest, _, name = line.partition("  ")
        relative = PurePosixPath(name)
        if (not relative.parts or relative.is_absolute() or ".." in relative.parts
                or any(mark in name for mark in "\\:") or relative.as_posix() != name
                or name.casefold() in seen or not re.fullmatch(r"[0-9a-f]{64}", digest)):
            raise ValueError(f"Invalid checksum entry in {receipt.name}")
        seen.add(name.casefold())
        entries[name] = digest
    return entries


def detect_stock_build(exe_sha: str, loader_dir: Path | None = None) -> tuple[str | None, str | None]:
    """Identify a known stock Dirt Town executable digest and its depot manifest filename."""
    if exe_sha == STOCK_EXE_SHA256:
        return BUILD_ID, STOCK_MANIFEST
    known = KNOWN_STOCK_BUILDS.get(exe_sha)
    if known is not None:
        bid, manifest_name = known
        if loader_dir is None or (loader_dir / manifest_name).is_file():
            return bid, manifest_name
        return bid, None
    return None, None


def load_stock_manifest(loader_dir: Path, manifest_name: str = STOCK_MANIFEST) -> dict[str, str]:
    manifest = loader_dir / manifest_name
    if not manifest.is_file():
        raise ValueError(f"Missing stock file checksum manifest: {manifest}")
    return read_checksums(manifest)


@contextmanager
def operation_lock(data_dir: Path):
    """Cross-platform non-blocking file lock preventing concurrent mutations."""
    data_dir.mkdir(parents=True, exist_ok=True)
    lock = data_dir / "loader.lock"
    if lock.is_symlink():
        raise ValueError("Loader lock must be a regular local file")
    with lock.open("a+b") as stream:
        if not stream.tell():
            stream.write(b"\0")
            stream.flush()
        stream.seek(0)
        try:
            if os.name == "nt":
                import msvcrt

                msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl

                fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise ValueError("Another loader operation is already running") from error
        try:
            yield
        finally:
            if os.name == "nt":
                import msvcrt

                stream.seek(0)
                msvcrt.locking(stream.fileno(), msvcrt.LK_UNLCK, 1)


_active_deployment: ContextVar[DeploymentJournal | None] = ContextVar("active_deployment", default=None)
_deployment_profile: ContextVar[Path | None] = ContextVar("deployment_profile", default=None)


@contextmanager
def _profile_deployment(profile: Path) -> Iterator[None]:
    scope = _deployment_profile.set(profile)
    try:
        yield
    finally:
        _deployment_profile.reset(scope)


def _remember_deployment_path(path: Path, *, recursive: bool = False) -> None:
    journal = _active_deployment.get()
    if journal is not None:
        journal.remember(path, recursive=recursive, profile_root=_deployment_profile.get())


def _deployment_mkdir(path: Path, *, parents: bool = False, exist_ok: bool = False) -> None:
    if not path.is_dir():
        _remember_deployment_path(path)
    path.mkdir(parents=parents, exist_ok=exist_ok)


def _deployment_unlink(path: Path) -> None:
    _remember_deployment_path(path)
    path.unlink()


def _deployment_rmdir(path: Path) -> None:
    _remember_deployment_path(path)
    path.rmdir()


def _deployment_rmtree(path: Path) -> None:
    _remember_deployment_path(path, recursive=True)
    shutil.rmtree(path)


def _deployment_replace(source: Path, destination: Path) -> None:
    _remember_deployment_path(source)
    _remember_deployment_path(destination)
    os.replace(source, destination)


def _atomic_stage(path: Path) -> tuple[Path, str]:
    journal = _active_deployment.get()
    if journal is None:
        path.parent.mkdir(parents=True, exist_ok=True)
        return path.with_name(path.name + ".dt-tmp"), "wb"
    _remember_deployment_path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f".dt-apply-{secrets.token_hex(12)}.tmp")
    _remember_deployment_path(temporary)
    return temporary, "xb"


def atomic_write(path: Path, data: bytes | bytearray) -> None:
    tmp, mode = _atomic_stage(path)
    with tmp.open(mode) as stream:
        stream.write(data)
        if mode == "xb":
            stream.flush()
            os.fsync(stream.fileno())
    os.replace(tmp, path)


def _safe_relpath(name: str) -> PurePosixPath:
    rel = PurePosixPath(name)
    if (not rel.parts or rel.is_absolute() or ".." in rel.parts
            or any(ch in name for ch in ("\\", ":"))):
        raise ValueError(f"Unsafe relative path: {name}")
    return rel


def find_proton_user_reg(game_dir: Path, *, search_steam_roots: bool = True) -> Path | None:
    """Locate Dirt Town's Proton prefix user.reg for a Steam installation, if present."""
    resolved = game_dir.expanduser().resolve()
    if resolved.parent.name != "common" or resolved.parent.parent.name != "steamapps":
        return None
    sibling = resolved.parent.parent / "compatdata" / steam.APP_ID / "pfx" / "user.reg"
    if sibling.is_file() and not sibling.is_symlink():
        return sibling
    if search_steam_roots:
        candidates = [root / "pfx/user.reg" for root in steam.primary_prefixes_for_game(resolved)]
        matches = {p.resolve() for p in candidates if p.is_file() and not p.is_symlink()}
        if len(matches) == 1:
            return matches.pop()
    return None


def _update_wine_user_reg_text(text: str, enabled: bool) -> tuple[str, bool]:
    """Add or remove the Wine native,builtin override for version.dll in user.reg text."""
    if not text.startswith("WINE REGISTRY Version 2"):
        raise ValueError("Unexpected Wine registry header in user.reg")
    newline = "\r\n" if "\r\n" in text else "\n"
    lines = text.splitlines()

    sec_start: int | None = None
    for idx, line in enumerate(lines):
        if PROTON_DLL_OVERRIDES_RE.match(line):
            sec_start = idx
            break

    if sec_start is not None:
        sec_end = len(lines)
        for idx in range(sec_start + 1, len(lines)):
            if lines[idx].startswith("["):
                sec_end = idx
                break

        existing_idx: int | None = None
        existing_val: str | None = None
        for idx in range(sec_start + 1, sec_end):
            match = PROTON_VERSION_KEY_RE.match(lines[idx].strip())
            if match:
                existing_idx = idx
                existing_val = match.group(1)
                break

        if enabled:
            if existing_idx is not None:
                if (existing_val or "").lower() == PROTON_VERSION_OVERRIDE_VALUE:
                    return text, False
                lines[existing_idx] = PROTON_VERSION_OVERRIDE_LINE
                return newline.join(lines) + newline, True
            insert_at = sec_start + 1
            for idx in range(sec_start + 1, sec_end):
                if lines[idx].strip():
                    insert_at = idx + 1
            lines.insert(insert_at, PROTON_VERSION_OVERRIDE_LINE)
            return newline.join(lines) + newline, True

        if existing_idx is not None and (existing_val or "").lower() == PROTON_VERSION_OVERRIDE_VALUE:
            del lines[existing_idx]
            return newline.join(lines) + newline, True
        return text, False

    if not enabled:
        return text, False
    while lines and not lines[-1].strip():
        lines.pop()
    lines.extend(["", r"[Software\\Wine\\DllOverrides]", PROTON_VERSION_OVERRIDE_LINE])
    return newline.join(lines) + newline, True


def set_proton_version_override(user_reg: Path, enabled: bool) -> bool:
    """Atomically set or remove version=native,builtin in a Proton prefix user.reg."""
    if user_reg.is_symlink() or not user_reg.is_file():
        raise ValueError(f"Refusing to modify missing or symlinked Proton registry: {user_reg}")
    raw = user_reg.read_bytes()
    text = raw.decode("utf-8", errors="surrogateescape")
    updated, changed = _update_wine_user_reg_text(text, enabled=enabled)
    if changed:
        atomic_write(user_reg, updated.encode("utf-8", errors="surrogateescape"))
    return changed


def ensure_proton_dll_override(game_dir: Path, *, search_steam_roots: bool = True) -> Path | None:
    """Ensure Dirt Town's Proton prefix loads local version.dll without manual Launch Options."""
    if not sys.platform.startswith("linux"):
        return None
    user_reg = find_proton_user_reg(game_dir, search_steam_roots=search_steam_roots)
    if user_reg is None:
        return None
    set_proton_version_override(user_reg, enabled=True)
    return user_reg


def remove_proton_dll_override(game_dir: Path, *, search_steam_roots: bool = True) -> Path | None:
    """Remove the loader's version=native,builtin entry from Dirt Town's Proton prefix on uninstall."""
    if not sys.platform.startswith("linux"):
        return None
    user_reg = find_proton_user_reg(game_dir, search_steam_roots=search_steam_roots)
    if user_reg is None:
        return None
    set_proton_version_override(user_reg, enabled=False)
    return user_reg


def atomic_copy_file(src: Path, dst: Path, *, force_rewrite: bool = False) -> None:
    """Stream-copy a large file (e.g. 214 MiB materials.dtmat) atomically, skipping if already identical."""
    if dst.is_symlink():
        raise ValueError(f"Refusing to overwrite symlink: {dst}")
    src_size = src.stat().st_size
    if not force_rewrite and dst.is_file() and dst.stat().st_size == src_size and sha256_file(dst) == sha256_file(src):
        return
    tmp, mode = _atomic_stage(dst)
    with src.open("rb") as fin, tmp.open(mode) as fout:
        shutil.copyfileobj(fin, fout, length=4 * 1024 * 1024)
        if mode == "xb":
            fout.flush()
            os.fsync(fout.fileno())
    os.replace(tmp, dst)


def _copy_file_incremental(
    src: Path,
    dst: Path,
    rel_key: str,
    prev_fps: dict[str, Any] | None,
    out_fps: dict[str, list[Any]] | None,
    *,
    full_verify: bool = False,
    tag: str = "",
    src_id: str | None = None,
    expected_sha256: str | None = None,
) -> bool:
    """Copy one file atomically and reuse an unchanged deployment.

    A stat hit avoids copying only after current content is verified. A supplied
    digest describes an already-validated source; otherwise read both files.
    Returns True if dst was copied/verified on disk, False if skipped via fingerprint hit.
    """
    dst_st = _lstat_regular(dst)
    try:
        src_st = os.lstat(src)
    except OSError as exc:
        raise ValueError(f"Missing or invalid source file: {src}") from exc
    if stat.S_ISLNK(src_st.st_mode) or not stat.S_ISREG(src_st.st_mode):
        raise ValueError(f"Missing or invalid source file: {src}")
    src_key = src_id if src_id is not None else str(src)
    extra_tag = f"{tag}|{src_key}" if tag else src_key
    if not full_verify and dst_st is not None and isinstance(prev_fps, dict):
        prev = prev_fps.get(rel_key)
        if (
            isinstance(prev, list)
            and len(prev) == 7
            and prev[0] == src_st.st_size
            and prev[1] == src_st.st_mtime_ns
            and prev[2] == src_st.st_ino
            and prev[3] == dst_st.st_size
            and prev[4] == dst_st.st_mtime_ns
            and prev[5] == dst_st.st_ino
            and prev[6] == extra_tag
            and _file_digest(dst) == (expected_sha256 if expected_sha256 is not None else _file_digest(src))
        ):
            if out_fps is not None:
                out_fps[rel_key] = list(prev)
            return False
    atomic_copy_file(src, dst, force_rewrite=full_verify)
    if expected_sha256 is not None and _file_digest(dst) != expected_sha256:
        raise ValueError(f"Native DLL content changed during deployment: {rel_key}")
    if out_fps is not None:
        after_st = os.lstat(dst)
        out_fps[rel_key] = [
            src_st.st_size,
            src_st.st_mtime_ns,
            src_st.st_ino,
            after_st.st_size,
            after_st.st_mtime_ns,
            after_st.st_ino,
            extra_tag,
        ]
    return True


def _validate_dtmat_file(path: Path) -> None:
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"Missing or invalid GPU material atlas: {path}")
    size = path.stat().st_size
    if size < 32:
        raise ValueError(f"GPU material atlas is truncated: {path}")
    with path.open("rb") as stream:
        hdr = stream.read(32)
    if hdr[:4] != DTMAT_MAGIC:
        raise ValueError(f"Invalid GPU material atlas magic in {path.name}")
    _, version, width, height, layers, mips, arrays, data_bytes = struct.unpack("<8I", hdr)
    if version not in (1, 2) or width != height or width < 16 or width > 2048 or (width & (width - 1)) != 0:
        raise ValueError(f"Invalid GPU material atlas dimensions in {path.name}")
    if not (16 <= layers <= 32) or not (1 <= mips <= 12) or arrays != 2 or data_bytes + 32 != size:
        raise ValueError(f"Corrupt GPU material atlas header in {path.name}")
    expected_per_layer = 0
    for m in range(mips):
        mw = max(1, width >> m)
        mh = max(1, height >> m)
        if version == 2:
            expected_per_layer += ((mw + 3) // 4) * ((mh + 3) // 4) * 16
        else:
            expected_per_layer += mw * mh * 4
    if expected_per_layer * layers * arrays != data_bytes:
        raise ValueError(f"Corrupt GPU material atlas payload size in {path.name}")


def _is_valid_image_header(head: bytes, ext: str) -> bool:
    if ext == ".png":
        return head.startswith(b"\x89PNG\r\n\x1a\n")
    if ext in (".jpg", ".jpeg"):
        return head.startswith(b"\xff\xd8\xff")
    if ext == ".gif":
        return head.startswith((b"GIF87a", b"GIF89a"))
    if ext == ".webp":
        return len(head) >= 12 and head[:4] == b"RIFF" and head[8:12] == b"WEBP"
    return False


def _validate_media_relpath(
    raw_rel: Any,
    base_dir: Path,
    base_resolved: Path,
    label: str,
    *,
    resolved_parents: dict[Path, Path] | None = None,
) -> tuple[Path | None, str]:
    """Validate a declared relative image path strictly within base_dir (rejecting traversal/symlinks/non-images)."""
    if not isinstance(raw_rel, str) or not raw_rel.strip():
        raise ValueError(f"Invalid media path {raw_rel!r} in {label}")
    rel = _safe_relpath(raw_rel)
    ext = rel.suffix.lower()
    if ext not in ALLOWED_MEDIA_EXTENSIONS:
        raise ValueError(f"Unsupported media file extension {ext!r} in {label}: {raw_rel!r}")
    candidate = base_dir / rel
    parent_dir = candidate.parent
    if resolved_parents is not None:
        parent_resolved = resolved_parents.get(parent_dir)
        if parent_resolved is None:
            parent_resolved = parent_dir.resolve()
            resolved_parents[parent_dir] = parent_resolved
    else:
        parent_resolved = parent_dir.resolve()
    if not parent_resolved.is_relative_to(base_resolved):
        raise ValueError(f"Media path escapes package directory in {label}: {raw_rel!r}")
    try:
        st = os.lstat(candidate)
    except FileNotFoundError:
        return None, rel.as_posix()
    if stat.S_ISLNK(st.st_mode):
        raise ValueError(f"Media symlink rejected in {label}: {raw_rel!r}")
    if not stat.S_ISREG(st.st_mode):
        raise ValueError(f"Media path is not a regular file in {label}: {raw_rel!r}")
    size = st.st_size
    if size <= 0 or size > MAX_MEDIA_FILE_BYTES:
        raise ValueError(f"Media file size out of bounds ({size} B) in {label}: {raw_rel!r}")
    with candidate.open("rb") as fh:
        head = fh.read(16)
    if not _is_valid_image_header(head, ext):
        raise ValueError(f"Invalid image header for {raw_rel!r} in {label}")
    return parent_resolved / candidate.name, rel.as_posix()


def _parse_mod_media(
    raw_media: Any,
    base_dir: Path,
    base_resolved: Path,
    label: str,
) -> ModMedia | None:
    """Parse optional offline `media` metadata (banner, cover, gallery, before/after comparisons)."""
    if raw_media is None:
        return None
    if not isinstance(raw_media, dict):
        raise ValueError(f"Invalid media section in {label} (expected JSON object)")

    resolved_parents: dict[Path, Path] = {}
    banner_path: Path | None = None
    if raw_media.get("banner") is not None:
        banner_path, _ = _validate_media_relpath(
            raw_media["banner"], base_dir, base_resolved, label, resolved_parents=resolved_parents,
        )

    cover_path: Path | None = None
    if raw_media.get("cover") is not None:
        cover_path, _ = _validate_media_relpath(
            raw_media["cover"], base_dir, base_resolved, label, resolved_parents=resolved_parents,
        )

    gallery_items: list[GalleryImage] = []
    raw_gallery = raw_media.get("gallery", [])
    if raw_gallery is not None:
        if not isinstance(raw_gallery, list):
            raise ValueError(f"Invalid media.gallery in {label} (expected list)")
        for entry in raw_gallery:
            if isinstance(entry, str):
                img_path, rel_str = _validate_media_relpath(
                    entry, base_dir, base_resolved, label, resolved_parents=resolved_parents,
                )
                caption = ""
            elif isinstance(entry, dict):
                img_path, rel_str = _validate_media_relpath(
                    entry.get("path"), base_dir, base_resolved, label, resolved_parents=resolved_parents,
                )
                caption = str(entry.get("caption", "")).strip()
            else:
                raise ValueError(f"Invalid media.gallery entry in {label}: {entry!r}")
            if img_path is not None:
                gallery_items.append(GalleryImage(path=img_path, rel_path=rel_str, caption=caption))

    comparisons: list[ComparisonPair] = []
    raw_comps = raw_media.get("comparisons", [])
    if raw_comps is not None:
        if not isinstance(raw_comps, list):
            raise ValueError(f"Invalid media.comparisons in {label} (expected list)")
        for entry in raw_comps:
            if not isinstance(entry, dict):
                raise ValueError(f"Invalid media.comparisons entry in {label}: {entry!r}")
            before_path, before_rel = _validate_media_relpath(
                entry.get("before"), base_dir, base_resolved, label, resolved_parents=resolved_parents,
            )
            after_path, after_rel = _validate_media_relpath(
                entry.get("after"), base_dir, base_resolved, label, resolved_parents=resolved_parents,
            )
            if before_path is not None and after_path is not None:
                title = str(entry.get("title", "Before / After")).strip() or "Before / After"
                before_label = str(entry.get("before_label", "Before")).strip() or "Before"
                after_label = str(entry.get("after_label", "After")).strip() or "After"
                comparisons.append(ComparisonPair(
                    title=title,
                    before_path=before_path,
                    after_path=after_path,
                    before_rel=before_rel,
                    after_rel=after_rel,
                    before_label=before_label,
                    after_label=after_label,
                ))

    media = ModMedia(
        banner=banner_path,
        cover=cover_path,
        gallery=tuple(gallery_items),
        comparisons=tuple(comparisons),
    )
    return media if media.has_any else None


def load_loader_media(loader_dir: Path) -> ModMedia | None:
    """Load the loader's own offline banner/cover/gallery from loader/media/media.json."""
    media_json = loader_dir / "media" / "media.json"
    if not media_json.is_file() or media_json.is_symlink():
        return None
    try:
        raw = json.loads(media_json.read_text(encoding="utf-8"))
        media_cfg = raw.get("media") if isinstance(raw, dict) else None
        return _parse_mod_media(media_cfg, loader_dir, loader_dir.resolve(), str(media_json))
    except (OSError, ValueError, json.JSONDecodeError):
        return None


def infer_multiplayer_compat(kind: str, deploy_meta: dict[str, Any] | None = None) -> MultiplayerCompat:
    """Derive a conservative, honest multiplayer compatibility classification when a package omits explicit metadata."""
    meta = deploy_meta or {}
    if kind == "shader_pack":
        return MultiplayerCompat(
            scope="client_only",
            note="Client-side shader and material replacement only; safe in any vanilla or modded lobby.",
            declared=False,
        )
    if kind == "official":
        return MultiplayerCompat(
            scope="all_players",
            note="Dirt Town 0.2.0+ hashes Official mods and refuses mismatched joins; host and all players need matching Official mods.",
            declared=False,
        )
    if kind == "map":
        return MultiplayerCompat(
            scope="all_players",
            note="All players need the same custom site map installed to play together on it.",
            declared=False,
        )
    if kind == "overlay":
        if meta.get("site_edits"):
            return MultiplayerCompat(
                scope="all_players",
                note="Applies [[site_edit]] patches to shared site data; all players should match to avoid map desync.",
                declared=False,
            )
        ov_files = [str(f).strip() for f in meta.get("overlay_files", ()) if str(f).strip()]
        if ov_files and all(
            "/" in f
            and f.split("/", 1)[0].lower() in _CLIENT_ONLY_OVERLAY_ROOTS
            and not f.lower().endswith((".toml", ".toml.patch"))
            for f in ov_files
        ):
            return MultiplayerCompat(
                scope="client_only",
                note="Overrides only client-side presentation assets (UI, textures, audio, or shaders); likely safe client-side.",
                declared=False,
            )
        return MultiplayerCompat(
            scope="all_players",
            note="Overrides game data or TOML files — visual/UI tweaks work client-side, while gameplay, economy, or vehicle edits should match on all players.",
            declared=False,
        )
    if kind == "community":
        if meta.get("has_catalog") or meta.get("has_official_subdir") or meta.get("site_names"):
            return MultiplayerCompat(
                scope="all_players",
                note="Adds shared catalog vehicles, official content, or maps; all players typically need this mod installed.",
                declared=False,
            )
        return MultiplayerCompat(
            scope="all_players",
            note="Third-party community mod with custom code or patches; multiplayer compatibility was not declared — assume all players should match and check its mod page.",
            declared=False,
        )
    if kind in ("proxy_version", "proxy_winmm"):
        return MultiplayerCompat(
            scope="all_players",
            note="Third-party proxy/chainload DLL; multiplayer compatibility was not declared — assume all players should match and check its mod page.",
            declared=False,
        )
    return MultiplayerCompat(
        scope="all_players",
        note="Multiplayer compatibility was not declared in this mod's manifest; assume all players should match and check its mod page before playing co-op.",
        declared=False,
    )


def _normalize_multiplayer_scope(raw_scope: Any, *, mod_id: str, context: str, field_name: str = "multiplayer scope") -> str:
    if not isinstance(raw_scope, str):
        raise ValueError(
            f"Invalid {field_name} {raw_scope!r} in {context} (expected one of {', '.join(MULTIPLAYER_SCOPES)})"
        )
    scope = raw_scope.strip()
    if scope in MULTIPLAYER_SCOPES:
        return scope
    if scope == "depends" and mod_id == "asset-overlay":
        return "client_only"
    if scope in LEGACY_MULTIPLAYER_SCOPE_MAP:
        return LEGACY_MULTIPLAYER_SCOPE_MAP[scope]
    raise ValueError(
        f"Invalid {field_name} {raw_scope!r} in {context} (expected one of {', '.join(MULTIPLAYER_SCOPES)})"
    )


def _parse_multiplayer_compat(
    raw_mp: Any,
    *,
    kind: str,
    deploy_meta: dict[str, Any] | None,
    context: str,
    mod_id: str = "",
) -> MultiplayerCompat:
    """Validate optional manifest `multiplayer` metadata or fall back to built-in/kind inference."""
    if raw_mp is None:
        if kind in ("plugin", "shader_pack") and mod_id in KNOWN_MOD_MULTIPLAYER:
            k_scope, k_note = KNOWN_MOD_MULTIPLAYER[mod_id]
            return MultiplayerCompat(scope=k_scope, note=k_note, declared=False)
        return infer_multiplayer_compat(kind, deploy_meta)
    if isinstance(raw_mp, str):
        scope = _normalize_multiplayer_scope(raw_mp, mod_id=mod_id, context=context)
        return MultiplayerCompat(scope=scope, note="", declared=True)
    if isinstance(raw_mp, dict):
        scope = _normalize_multiplayer_scope(
            raw_mp.get("scope"), mod_id=mod_id, context=context, field_name="multiplayer.scope"
        )
        raw_note = raw_mp.get("note", "")
        if raw_note is None:
            raw_note = ""
        if not isinstance(raw_note, str):
            raise ValueError(f"Invalid multiplayer.note in {context} (expected string)")
        note = " ".join(raw_note.split())
        if len(note) > MAX_MP_NOTE_CHARS:
            raise ValueError(f"multiplayer.note exceeds {MAX_MP_NOTE_CHARS} characters in {context}")
        return MultiplayerCompat(scope=scope, note=note, declared=True)
    raise ValueError(f"Invalid multiplayer section in {context} (expected object or scope string)")


def mod_matches_mp_filter(mod: ModPackage, filter_key: str) -> bool:
    """Return True when `mod` belongs to the active sidebar multiplayer filter bucket."""
    if not filter_key or filter_key == "all":
        return True
    return mod.multiplayer.scope == filter_key


def mod_matches_search_query(mod: ModPackage, query: str) -> bool:
    """Return True when `mod` matches all whitespace-separated terms in `query` (case-insensitive)."""
    terms = (query or "").strip().lower().split()
    if not terms:
        return True
    haystack = " ".join(
        part for part in (mod.name, mod.id, mod.author, mod.summary) if part
    ).lower()
    return all(term in haystack for term in terms)


def mod_matches_sidebar_filters(mod: ModPackage, filter_key: str, query: str) -> bool:
    """Return True when `mod` satisfies both the multiplayer scope filter and search query."""
    return mod_matches_mp_filter(mod, filter_key) and mod_matches_search_query(mod, query)


def build_mp_filter_choices(mods: list[ModPackage]) -> list[tuple[str, str]]:
    """Build ordered `(filter_key, label)` choices for Qt and Tk multiplayer filter dropdowns."""
    total = len(mods)
    client_cnt = sum(1 for m in mods if m.multiplayer.scope == "client_only")
    all_players_cnt = sum(1 for m in mods if m.multiplayer.scope == "all_players")
    solo_cnt = sum(1 for m in mods if m.multiplayer.scope == "solo_only")
    return [
        ("all", f"Co-op: All mods ({total})"),
        ("client_only", f"Client Only ({client_cnt})"),
        ("all_players", f"All Players ({all_players_cnt})"),
        ("solo_only", f"Solo Only ({solo_cnt})"),
    ]


def summarize_selection_multiplayer(enabled_mods: list[ModPackage]) -> dict[str, Any]:
    """Summarize multiplayer compatibility across the currently enabled mod selection."""
    by_scope: dict[str, list[ModPackage]] = {}
    for mod in enabled_mods:
        by_scope.setdefault(mod.multiplayer.scope, []).append(mod)
    counts: dict[str, int] = {scope: len(items) for scope, items in by_scope.items()}

    if not enabled_mods:
        return {
            "level": "vanilla",
            "headline": "Co-op: Vanilla (no mods enabled)",
            "tooltip": "No mods are currently enabled. Safe to join any vanilla Dirt Town lobby.",
            "counts": counts,
            "by_scope": by_scope,
            "notes": [],
        }

    enabled_ids = {m.id for m in enabled_mods}
    extra_notes: list[str] = []
    if "qh400-helicopter" in enabled_ids and "vehicle-framework" not in enabled_ids:
        extra_notes.append(
            "Quartz QH-400 Utility Helicopter is enabled without Vehicle Framework — it will run local-only without co-op sync."
        )

    tooltip_lines: list[str] = ["Active selection multiplayer breakdown:"]
    for scope in ("all_players", "solo_only", "client_only"):
        items = by_scope.get(scope)
        if not items:
            continue
        names = ", ".join(m.name for m in items[:6])
        if len(items) > 6:
            names += f", +{len(items) - 6} more"
        tooltip_lines.append(f"• {MULTIPLAYER_SHORT_LABELS[scope]} ({len(items)}): {names}")
    if extra_notes:
        tooltip_lines.append("")
        for note in extra_notes:
            tooltip_lines.append(f"Note: {note}")

    all_cnt = counts.get("all_players", 0)
    solo_cnt = counts.get("solo_only", 0)
    if all_cnt == 0 and solo_cnt == 0:
        return {
            "level": "client_only",
            "headline": f"Co-op: Client-only safe ({len(enabled_mods)} enabled)",
            "tooltip": "\n".join(tooltip_lines),
            "counts": counts,
            "by_scope": by_scope,
            "notes": extra_notes,
        }

    tokens: list[str] = []
    if all_cnt > 0:
        tokens.append(f"{all_cnt} all-players")
    if solo_cnt > 0:
        tokens.append(f"{solo_cnt} solo-only")

    if extra_notes:
        level = "warn"
    elif all_cnt > 0:
        level = "all_players"
    else:
        level = "solo_only"

    return {
        "level": level,
        "headline": "Co-op: " + " · ".join(tokens),
        "tooltip": "\n".join(tooltip_lines),
        "counts": counts,
        "by_scope": by_scope,
        "notes": extra_notes,
    }


def parse_native_version(value: Any) -> tuple[int, int, int] | None:
    if not isinstance(value, str) or NATIVE_VERSION_RE.fullmatch(value) is None:
        return None
    major, minor, patch = map(int, value.split("."))
    if max(major, minor, patch) > 65535:
        return None
    return major, minor, patch


def _bounded_hard_dependency_ids(requires: Collection[str], context: str) -> set[str]:
    if any(not isinstance(dep, str) or not ID_PATTERN.fullmatch(dep) for dep in requires):
        raise ValueError(f"Versioned dependencies require valid mod IDs in requires in {context}")
    required_ids = set(requires)
    encoded_size = sum(len(dep) + 2 for dep in required_ids) + max(0, len(required_ids) - 1)
    if encoded_size > MAX_VERSIONED_REQUIRES_BYTES:
        raise ValueError(f"Versioned requires exceeds the {MAX_VERSIONED_REQUIRES_BYTES}-byte host limit in {context}")
    return required_ids


def parse_requirement_versions(raw: Any, requires: Collection[str], context: str) -> tuple[tuple[str, str], ...]:
    if not isinstance(raw, dict) or len(raw) > MAX_VERSION_REQUIREMENTS:
        raise ValueError(f"Expected up to {MAX_VERSION_REQUIREMENTS} entries in requires_versions in {context}")
    required_ids = _bounded_hard_dependency_ids(requires, context)
    for mod_id, minimum in raw.items():
        if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id) or mod_id not in required_ids:
            raise ValueError(f"Version requirement {mod_id!r} must name a mod in requires in {context}")
        if parse_native_version(minimum) is None:
            raise ValueError(f"Invalid minimum version {minimum!r} for {mod_id} in {context}. Use MAJOR.MINOR.PATCH.")
    return tuple(raw.items())


def _parse_service_versions(raw: Any, field: str, context: str) -> tuple[tuple[str, int], ...]:
    if not isinstance(raw, dict) or len(raw) > MAX_DECLARED_SERVICES:
        raise ValueError(f"Expected up to {MAX_DECLARED_SERVICES} service entries in {field} in {context}")
    for name, version in raw.items():
        if not isinstance(name, str) or SERVICE_NAME_RE.fullmatch(name) is None:
            raise ValueError(f"Invalid service name {name!r} in {field} in {context}")
        if type(version) is not int or not 1 <= version <= 0xFFFFFFFF:
            raise ValueError(f"Expected a positive 32-bit service version for {name!r} in {field} in {context}")
    return tuple(raw.items())


def parse_service_declarations(
    manifest: dict[str, Any], requires: Collection[str], context: str,
) -> tuple[tuple[tuple[str, int], ...], tuple[tuple[str, str, int], ...]]:
    """Validate the native plugin's advertised services and required service versions."""
    if "provides_services" not in manifest and "requires_services" not in manifest:
        return (), ()
    plugin = manifest.get("plugin")
    if not isinstance(plugin, dict) or not isinstance(plugin.get("dll"), str) or not plugin["dll"]:
        raise ValueError(f"Service declarations require a native plugin DLL in {context}")
    required_ids = _bounded_hard_dependency_ids(requires, context)
    providers = manifest.get("requires_services", {})
    if not isinstance(providers, dict) or len(providers) > MAX_DECLARED_SERVICES:
        raise ValueError(f"Expected up to {MAX_DECLARED_SERVICES} providers in requires_services in {context}")
    required = []
    for provider, services in providers.items():
        if provider not in required_ids:
            raise ValueError(f"Service provider {provider!r} must name a mod in requires in {context}")
        versions = _parse_service_versions(services, "requires_services", context)
        if not versions:
            raise ValueError(f"Service provider {provider!r} must name at least one service in {context}")
        required.extend((provider, name, version) for name, version in versions)
    if len(required) > MAX_DECLARED_SERVICES:
        raise ValueError(f"Expected at most {MAX_DECLARED_SERVICES} total required services in {context}")
    if len({name for _, name, _ in required}) != len(required):
        raise ValueError(f"A required service must name only one provider in {context}")
    provided = _parse_service_versions(manifest.get("provides_services", {}), "provides_services", context)
    return provided, tuple(required)


def _below_minimum_version(version: tuple[int, int, int] | None, minimum: str) -> bool:
    floor = parse_native_version(minimum)
    return version is None or floor is None or version < floor


def mod_requirement_label(consumer: ModPackage, dependency_id: str, provider: ModPackage | None) -> str | None:
    """Describe one unmet hard requirement from the selected package metadata."""
    floor = dict(consumer.requires_versions).get(dependency_id)
    if floor is not None:
        label = f"{dependency_id} >= {floor}"
        if provider is None:
            return label
        if consumer.is_plugin and not provider.is_plugin:
            return f"{label} (a native DLL provider is required)"
        if provider.declared_version is None:
            return f"{label} (installed version is unknown)"
        if _below_minimum_version(provider.declared_version, floor):
            return f"{label} (found {provider.version})"
    advertisements = dict(provider.provides_services) if provider is not None and provider.is_plugin else {}
    for service_provider, name, minimum in consumer.requires_services:
        if service_provider != dependency_id:
            continue
        actual = advertisements.get(name, 0)
        if actual < minimum:
            label = f"{dependency_id} service {name} >= {minimum}"
            if provider is None:
                return label
            evidence = f"advertises {actual}" if actual else "no service version advertised"
            return f"{label} ({evidence})"
    return dependency_id if provider is None else None


def _unmet_mod_requirements(
    mod: ModPackage, by_id: dict[str, ModPackage], enabled_ids: Collection[str],
) -> tuple[str, ...]:
    missing = []
    for dep in mod.requires:
        issue = mod_requirement_label(mod, dep, by_id.get(dep) if dep in enabled_ids else None)
        if issue is not None:
            missing.append(issue)
    return tuple(missing)


def _unique_manifest_members(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("Duplicate fields in mod manifest")
    return result


def parse_native_manifest_json(text: str, context: str | Path) -> dict[str, Any]:
    raw = json.loads(text, object_pairs_hook=_unique_manifest_members)
    if not isinstance(raw, dict):
        raise ValueError(f"Expected a native mod manifest object in {context}")
    schema = raw.get("schema")
    if any(field in raw for field in ("requires_versions", "requires_services", "provides_services")):
        if type(schema) is not int or schema != 2:
            raise ValueError(f"Dependency and service declarations require native mod manifest schema 2 in {context}")
        if not isinstance(raw.get("requires", []), list):
            raise ValueError(f"Dependency and service declarations require a list in requires in {context}")
    return raw


def load_mod_manifest(mod_dir: Path) -> ModPackage:
    manifest_path = mod_dir / "mod.json"
    if not manifest_path.is_file() or manifest_path.is_symlink():
        raise ValueError(f"Missing mod.json in {mod_dir}")
    raw = parse_native_manifest_json(manifest_path.read_text(encoding="utf-8"), manifest_path)
    if raw.get("schema") != 2:
        raise ValueError(f"Unsupported mod.json schema {raw.get('schema')!r} (expected 2) in {manifest_path}")
    mod_id = raw.get("id", "")
    if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id):
        raise ValueError(f"Invalid mod id {mod_id!r}")

    mod_root_resolved = mod_dir.resolve()
    plugin_cfg = raw.get("plugin")
    sp_cfg = raw.get("shader_pack")
    if not isinstance(plugin_cfg, dict) and not isinstance(sp_cfg, dict):
        raise ValueError(f"Missing plugin or shader_pack section in {manifest_path}")

    dll_path: Path | None = None
    dll_name = ""
    abi_ver = HOST_ABI_VERSION
    shader_pack: ShaderPackSpec | None = None
    default_prio = 50

    if isinstance(plugin_cfg, dict):
        dll_name = plugin_cfg.get("dll", "")
        dll_rel = _safe_relpath(dll_name)
        if len(dll_rel.parts) != 1 or not dll_name.lower().endswith(".dll"):
            raise ValueError(f"Plugin dll must be a top-level .dll filename: {dll_name!r}")
        dll_path = (mod_dir / dll_rel).resolve()
        if not dll_path.is_relative_to(mod_root_resolved):
            raise ValueError(f"Unsafe plugin path for {mod_id}")
        verify_win64_dll(dll_path)

        abi_ver = int(plugin_cfg.get("abi_version", 1))
        if abi_ver != HOST_ABI_VERSION:
            raise ValueError(f"Plugin {mod_id} targets ABI v{abi_ver}; this host supports ABI v{HOST_ABI_VERSION}")
        default_prio = int(plugin_cfg.get("priority", 50))

    if isinstance(sp_cfg, dict):
        def _load_patches_dir(rel_spec: str) -> tuple[PurePosixPath, list[str]]:
            p_rel = _safe_relpath(rel_spec)
            p_dir = (mod_dir / p_rel).resolve()
            if p_dir.is_symlink() or not p_dir.is_dir() or not p_dir.is_relative_to(mod_root_resolved):
                raise ValueError(f"Missing or invalid shader patches directory in {manifest_path}")
            if any(p.suffix.lower() == ".dxil" for p in p_dir.iterdir() if p.is_file()):
                raise ValueError(f"Raw .dxil shader files are forbidden in shader packs ({manifest_path}); use .dxilpatch")
            files: list[str] = []
            for candidate in sorted(p_dir.iterdir()):
                if not candidate.is_file() or candidate.is_symlink() or candidate.suffix.lower() != ".dxilpatch":
                    continue
                stem = candidate.stem
                if not PATCH_STEM_PATTERN.fullmatch(stem):
                    raise ValueError(f"Invalid shader patch stem {stem!r} in {manifest_path}")
                dxilpatch.inspect_dxil_patch(candidate.read_bytes())
                files.append((p_rel / candidate.name).as_posix())
            if not files:
                raise ValueError(f"Shader pack declares no valid .dxilpatch files in {manifest_path}")
            return p_rel, files

        patches_rel, patch_files = _load_patches_dir(str(sp_cfg.get("patches_dir", "patches")))

        clean_rel_str: str | None = None
        clean_patch_files: list[str] = []
        if sp_cfg.get("clean_patches_dir"):
            clean_rel, clean_patch_files = _load_patches_dir(str(sp_cfg["clean_patches_dir"]))
            clean_rel_str = clean_rel.as_posix()

        proc_rel_str: str | None = None
        proc_patch_files: list[str] = []
        if sp_cfg.get("procedural_patches_dir"):
            proc_rel, proc_patch_files = _load_patches_dir(str(sp_cfg["procedural_patches_dir"]))
            proc_rel_str = proc_rel.as_posix()

        presets_rel_str: str | None = None
        preset_files: list[str] = []
        if sp_cfg.get("presets_dir"):
            pr_rel = _safe_relpath(str(sp_cfg["presets_dir"]))
            pr_dir = (mod_dir / pr_rel).resolve()
            if pr_dir.is_symlink() or not pr_dir.is_dir() or not pr_dir.is_relative_to(mod_root_resolved):
                raise ValueError(f"Missing or invalid shader presets directory in {manifest_path}")
            for candidate in sorted(pr_dir.iterdir()):
                if not candidate.is_file() or candidate.is_symlink() or candidate.suffix.lower() != ".toml":
                    continue
                if not HOST_SAFE_ID_RE.fullmatch(candidate.stem):
                    raise ValueError(f"Invalid preset filename {candidate.name!r} in {manifest_path}")
                preset_files.append((pr_rel / candidate.name).as_posix())
            presets_rel_str = pr_rel.as_posix()

        mod_toml_str: str | None = None
        if sp_cfg.get("mod_toml") is not None or not isinstance(plugin_cfg, dict):
            mod_toml_rel = _safe_relpath(str(sp_cfg.get("mod_toml", "mod.toml")))
            mod_toml_path = (mod_dir / mod_toml_rel).resolve()
            if mod_toml_path.is_symlink() or not mod_toml_path.is_file() or not mod_toml_path.is_relative_to(mod_root_resolved):
                raise ValueError(f"Missing or invalid mod.toml in {manifest_path}")
            mod_toml_str = mod_toml_rel.as_posix()

        atlas_rel_str: str | None = None
        if sp_cfg.get("atlas"):
            atlas_rel = _safe_relpath(str(sp_cfg["atlas"]))
            atlas_path = (mod_dir / atlas_rel).resolve()
            if not atlas_path.is_relative_to(mod_root_resolved):
                raise ValueError(f"Unsafe atlas path in {manifest_path}")
            _validate_dtmat_file(atlas_path)
            atlas_rel_str = atlas_rel.as_posix()

        sp_prio = int(sp_cfg.get("priority", default_prio))
        if not isinstance(plugin_cfg, dict):
            default_prio = sp_prio
        shader_pack = ShaderPackSpec(
            patches_dir=patches_rel.as_posix(),
            mod_toml=mod_toml_str,
            atlas=atlas_rel_str,
            patch_files=tuple(patch_files),
            priority=sp_prio,
            procedural_patches_dir=proc_rel_str,
            procedural_patch_files=tuple(proc_patch_files),
            clean_patches_dir=clean_rel_str,
            clean_patch_files=tuple(clean_patch_files),
            presets_dir=presets_rel_str,
            preset_files=tuple(preset_files),
        )

    conflicts: list[str] = []
    for cid in raw.get("conflicts", []):
        if not isinstance(cid, str) or not ID_PATTERN.fullmatch(cid):
            raise ValueError(f"Invalid conflict mod id {cid!r} in {manifest_path}")
        if cid != mod_id and cid not in conflicts:
            conflicts.append(cid)

    requires: list[str] = []
    for rid in raw.get("requires", []):
        if not isinstance(rid, str) or not ID_PATTERN.fullmatch(rid):
            raise ValueError(f"Invalid required mod id {rid!r} in {manifest_path}")
        if rid != mod_id and rid not in requires:
            requires.append(rid)
    requires_versions = ()
    if "requires_versions" in raw:
        requires_versions = parse_requirement_versions(raw["requires_versions"], requires, str(manifest_path))
    provides_services, requires_services = parse_service_declarations(raw, requires, str(manifest_path))

    recommended: list[str] = []
    for recid in raw.get("recommended", []):
        if not isinstance(recid, str) or not ID_PATTERN.fullmatch(recid):
            raise ValueError(f"Invalid recommended mod id {recid!r} in {manifest_path}")
        if recid != mod_id and recid not in recommended:
            recommended.append(recid)

    providers: list[ProviderSpec] = []
    for item in raw.get("providers", []):
        fname = item.get("filename", "")
        _safe_relpath(fname)
        if "/" in fname:
            raise ValueError(f"Provider filename must not contain folders: {fname}")
        digest = item.get("sha256", "")
        if not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise ValueError(f"Invalid provider SHA-256 in {manifest_path}")
        providers.append(ProviderSpec(
            id=str(item["id"]),
            filename=fname,
            label=str(item.get("label", fname)),
            sha256=digest,
            required=bool(item.get("required", True)),
            source_url=str(item.get("source_url", "")),
        ))

    assets: list[str] = []
    resolved_asset_parents: dict[Path, Path] = {}
    for asset_entry in raw.get("assets", []):
        if not isinstance(asset_entry, str):
            raise ValueError(f"Invalid asset entry {asset_entry!r} in {manifest_path}")
        asset_rel = _safe_relpath(asset_entry)
        if asset_rel.suffix.lower() in FORBIDDEN_ASSET_EXTENSIONS:
            raise ValueError(f"Forbidden runtime asset extension in {manifest_path}: {asset_entry!r}")
        asset_path = mod_dir / asset_rel
        try:
            asset_st = os.lstat(asset_path)
        except OSError:
            raise ValueError(f"Missing or invalid declared asset in {manifest_path}: {asset_entry!r}")
        if stat.S_ISLNK(asset_st.st_mode) or not stat.S_ISREG(asset_st.st_mode):
            raise ValueError(f"Missing or invalid declared asset in {manifest_path}: {asset_entry!r}")
        parent_dir = asset_path.parent
        parent_resolved = resolved_asset_parents.get(parent_dir)
        if parent_resolved is None:
            parent_resolved = parent_dir.resolve()
            resolved_asset_parents[parent_dir] = parent_resolved
        if not parent_resolved.is_relative_to(mod_root_resolved):
            raise ValueError(f"Asset path escapes mod directory in {manifest_path}: {asset_entry!r}")
        rel_str = asset_rel.as_posix()
        if rel_str not in assets:
            assets.append(rel_str)

    primary_build = str(raw.get("steam_build_id", BUILD_ID))
    primary_sha = raw.get("stock_exe_sha256", STOCK_EXE_SHA256)
    if not isinstance(primary_sha, str) or not re.fullmatch(r"[0-9a-f]{64}", primary_sha):
        raise ValueError(f"Invalid stock_exe_sha256 in {manifest_path}")
    for field in ("supported_exe_sha256", "supported_steam_builds"):
        if not isinstance(raw.get(field, []), list):
            raise ValueError(f"Invalid {field} list in {manifest_path}")
    allow_unknown = raw.get("allow_unknown_build", False)
    if not isinstance(allow_unknown, bool):
        raise ValueError(f"Expected a boolean allow_unknown_build in {manifest_path}")
    supported_shas: list[str] = [primary_sha]
    for sha in raw.get("supported_exe_sha256", []):
        if not isinstance(sha, str) or not re.fullmatch(r"[0-9a-f]{64}", sha):
            raise ValueError(f"Invalid supported_exe_sha256 entry in {manifest_path}")
        if sha not in supported_shas:
            supported_shas.append(sha)
    supported_builds: list[str] = [primary_build]
    for bid in raw.get("supported_steam_builds", []):
        if not isinstance(bid, str) or not re.fullmatch(r"[0-9]{5,12}", bid):
            raise ValueError(f"Invalid supported_steam_builds entry in {manifest_path}")
        if bid not in supported_builds:
            supported_builds.append(bid)
    media = _parse_mod_media(raw.get("media"), mod_dir, mod_root_resolved, str(manifest_path))

    pkg_kind = "plugin" if dll_path is not None else "shader_pack"
    multiplayer = _parse_multiplayer_compat(
        raw.get("multiplayer"),
        kind=pkg_kind,
        deploy_meta={},
        context=str(manifest_path),
        mod_id=mod_id,
    )

    return ModPackage(
        id=mod_id,
        name=str(raw.get("name", mod_id)),
        version=str(raw.get("version", "0.0.0")),
        summary=str(raw.get("summary", "")),
        steam_app_id=str(raw.get("steam_app_id", steam.APP_ID)),
        steam_build_id=primary_build,
        stock_exe_sha256=primary_sha,
        plugin_dll=dll_path,
        plugin_dll_name=dll_name,
        abi_version=abi_ver,
        default_priority=default_prio,
        conflicts=tuple(conflicts),
        providers=tuple(providers),
        root_dir=mod_root_resolved,
        requires=tuple(requires),
        recommended=tuple(recommended),
        assets=tuple(assets),
        shader_pack=shader_pack,
        supported_exe_sha256=tuple(supported_shas),
        supported_builds=tuple(supported_builds),
        allow_unknown_build=allow_unknown,
        kind=pkg_kind,
        author=str(raw.get("author", "")),
        source_format="native_v2",
        deploy_meta={},
        media=media,
        multiplayer=multiplayer,
        declared_version=parse_native_version(raw.get("version")),
        requires_versions=requires_versions,
        provides_services=provides_services,
        requires_services=requires_services,
    )


def load_pkg_metadata(mod_dir: Path) -> ModPackage:
    """Load a normalized non-native Dirt Town package described by `.dt-pkg.json`."""
    meta_path = mod_dir / PKG_META_FILENAME
    if not meta_path.is_file() or meta_path.is_symlink():
        raise ValueError(f"Missing {PKG_META_FILENAME} in {mod_dir}")
    raw = json.loads(meta_path.read_text(encoding="utf-8"))
    if raw.get("schema") != 1:
        raise ValueError(f"Unsupported {PKG_META_FILENAME} schema {raw.get('schema')!r}")
    mod_id = raw.get("id", "")
    if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id):
        raise ValueError(f"Invalid mod id {mod_id!r} in {meta_path}")
    kind = raw.get("kind", "")
    if kind not in _NON_NATIVE_KINDS:
        raise ValueError(f"Unsupported package kind {kind!r} in {meta_path}")

    mod_root_resolved = mod_dir.resolve()
    deploy_meta = raw.get("deploy_meta", {})
    if not isinstance(deploy_meta, dict):
        raise ValueError(f"Invalid deploy_meta in {meta_path}")
    deploy_meta = dict(deploy_meta)
    source_format = str(raw.get("source_format", kind))
    if source_format == CHAINLOAD_ADAPTER_SOURCE_FORMAT and kind != "proxy_version":
        raise ValueError(f"Expected a version.dll proxy for the chainload descriptor in {meta_path}")
    if kind == "official":
        raw_fmt = deploy_meta.get("format")
        if isinstance(raw_fmt, bool) or raw_fmt not in OFFICIAL_MOD_FORMATS:
            if isinstance(raw_fmt, str) and raw_fmt.strip() in ("1", "2"):
                deploy_meta["format"] = int(raw_fmt.strip())
            else:
                deploy_meta["format"] = 2 if source_format == "official_v2" else 1
    elif kind == "community":
        raw_subs = deploy_meta.get("official_subdirs", [])
        raw_fmts = deploy_meta.get("official_subdir_formats")
        if isinstance(raw_subs, list) and raw_subs and not isinstance(raw_fmts, dict):
            deploy_meta["official_subdir_formats"] = {str(s): 1 for s in raw_subs}

    # Re-validate binary/path invariants on load so tampered staged packages are rejected.
    if kind in ("proxy_version", "proxy_winmm"):
        dll_rel = _safe_relpath(str(deploy_meta.get("dll_rel", "")))
        if source_format == CHAINLOAD_ADAPTER_SOURCE_FORMAT:
            adapter = read_chainload_companions(mod_dir)
            if (adapter is None or adapter[0] != mod_id
                    or len(dll_rel.parts) != 1 or dll_rel.name.casefold() != HOST_DLL_NAME):
                raise ValueError(f"Chainload descriptor does not match package metadata in {meta_path}")
            _chainload_companion_source_info(mod_dir, dll_rel)
            for source in adapter[1]:
                if source.suffix.casefold() == ".dll":
                    companion = mod_dir / source
                    verify_win64_dll(companion)
                    if is_our_runtime_host_dll(companion):
                        raise ValueError(f"A chainload companion cannot be the loader's own runtime host: {source}")
        dll_path = (mod_dir / dll_rel).resolve()
        if not dll_path.is_relative_to(mod_root_resolved):
            raise ValueError(f"Unsafe proxy DLL path in {meta_path}")
        verify_win64_dll(dll_path)
    elif kind == "community":
        for raw_dll in deploy_meta.get("code_dlls", []):
            dll_rel = _safe_relpath(str(raw_dll))
            dll_path = (mod_dir / dll_rel).resolve()
            if not dll_path.is_relative_to(mod_root_resolved):
                raise ValueError(f"Unsafe community DLL path in {meta_path}")
            verify_win64_dll(dll_path)

    conflicts: list[str] = []
    for cid in raw.get("conflicts", []):
        if not isinstance(cid, str) or not ID_PATTERN.fullmatch(cid):
            raise ValueError(f"Invalid conflict mod id {cid!r} in {meta_path}")
        if cid != mod_id and cid not in conflicts:
            conflicts.append(cid)

    requires: list[str] = []
    for rid in raw.get("requires", []):
        if not isinstance(rid, str) or not ID_PATTERN.fullmatch(rid):
            raise ValueError(f"Invalid required mod id {rid!r} in {meta_path}")
        if rid != mod_id and rid not in requires:
            requires.append(rid)

    media = _parse_mod_media(raw.get("media"), mod_dir, mod_root_resolved, str(meta_path))
    multiplayer = _parse_multiplayer_compat(
        raw.get("multiplayer"),
        kind=kind,
        deploy_meta=deploy_meta,
        context=str(meta_path),
    )

    return ModPackage(
        id=mod_id,
        name=str(raw.get("name", mod_id)),
        version=str(raw.get("version", "1.0.0")),
        summary=str(raw.get("summary", "")),
        steam_app_id=str(raw.get("steam_app_id", steam.APP_ID)),
        steam_build_id=str(raw.get("steam_build_id", "any")),
        stock_exe_sha256="",
        plugin_dll=None,
        plugin_dll_name="",
        abi_version=0,
        default_priority=int(raw.get("default_priority", 50)),
        conflicts=tuple(conflicts),
        providers=(),
        root_dir=mod_root_resolved,
        requires=tuple(requires),
        recommended=(),
        assets=(),
        shader_pack=None,
        supported_exe_sha256=(),
        supported_builds=(),
        allow_unknown_build=bool(raw.get("allow_unknown_build", True)),
        kind=kind,
        author=str(raw.get("author", "")),
        source_format=source_format,
        deploy_meta=deploy_meta,
        media=media,
        multiplayer=multiplayer,
        declared_version=parse_native_version(raw.get("version")),
    )


def iter_mod_packages(root: Path) -> Iterator[ModPackage]:
    """Read all valid packages directly under one library directory."""
    if not root.is_dir() or root.is_symlink():
        return
    for child in sorted(root.iterdir()):
        if not child.is_dir() or child.is_symlink():
            continue
        try:
            if (child / "mod.json").is_file():
                yield load_mod_manifest(child)
            elif (child / PKG_META_FILENAME).is_file():
                yield load_pkg_metadata(child)
        except (OSError, ValueError, KeyError, json.JSONDecodeError):
            continue


def discover_mods(kit_dir: Path, data_dir: Path) -> list[ModPackage]:
    """Discover valid native (`mod.json`) and universal (`.dt-pkg.json`) mod packages."""
    found: dict[str, ModPackage] = {}
    for root in (kit_dir / "mods", data_dir / "mods"):
        for pkg in iter_mod_packages(root):
            found[pkg.id] = pkg
    return sorted(found.values(), key=lambda m: (-m.default_priority, m.name.lower(), m.id))


def symmetric_conflict_ids(mod_id: str, mods: list[ModPackage]) -> list[str]:
    """Return all mod IDs that conflict with `mod_id` symmetrically in canonical `mods` order."""
    by_id = {m.id: m for m in mods}
    target = by_id.get(mod_id)
    if target is None:
        return []
    return [other.id for other in mods if _mods_conflict(target, other)]


def active_conflicts_for(mod_id: str, mods: list[ModPackage], enabled_ids: set[str]) -> list[ModPackage]:
    """Return currently enabled ModPackage entries that conflict with `mod_id`."""
    by_id = {m.id: m for m in mods}
    return [by_id[cid] for cid in symmetric_conflict_ids(mod_id, mods) if cid in enabled_ids and cid in by_id]


def _unique_patch_stem_count(patch_files: tuple[str, ...]) -> int:
    stems: set[str] = set()
    for p in patch_files:
        raw_stem = PurePosixPath(p).stem
        match = PATCH_STEM_PATTERN.fullmatch(raw_stem)
        stems.add(match.group(1) if match else raw_stem)
    return len(stems)


def format_mod_summary(
    mod: ModPackage,
    mods: list[ModPackage] | None = None,
    enabled_ids: set[str] | None = None,
) -> str:
    """Format a uniform multi-line mod details summary shared by Qt and Tk UIs."""
    minimums = dict(mod.requires_versions)
    requires_text = [f"{dep} >= {minimums[dep]}" if dep in minimums else dep for dep in mod.requires]
    req_txt = f" · Requires: {', '.join(requires_text)}" if requires_text else ""
    rec_txt = f" · Recommended: {', '.join(mod.recommended)}" if mod.recommended else ""
    author_txt = f" · by {mod.author}" if mod.author else ""
    if mod.kind in ("plugin", "shader_pack"):
        if mod.is_plugin and mod.shader_pack:
            atlas_txt = " + 1K GPU atlas" if mod.shader_pack.atlas else ""
            total_sh = _unique_patch_stem_count(mod.shader_pack.patch_files)
            clean_sh = _unique_patch_stem_count(mod.shader_pack.clean_patch_files)
            proc_sh = _unique_patch_stem_count(mod.shader_pack.procedural_patch_files)
            extra_clean = f" + {clean_sh} clean" if clean_sh else ""
            extra_proc = f" + {proc_sh} procedural" if proc_sh else ""
            kind_txt = f"Plugin + Shaders: mods/{mod.id}/{mod.plugin_dll_name} ({total_sh} PBR{extra_clean}{extra_proc}{atlas_txt})"
        elif mod.shader_pack:
            atlas_txt = " + 1K GPU atlas" if mod.shader_pack.atlas else ""
            total_sh = _unique_patch_stem_count(mod.shader_pack.patch_files)
            clean_sh = _unique_patch_stem_count(mod.shader_pack.clean_patch_files)
            proc_sh = _unique_patch_stem_count(mod.shader_pack.procedural_patch_files)
            extra_clean = f" + {clean_sh} clean" if clean_sh else ""
            extra_proc = f" + {proc_sh} procedural" if proc_sh else ""
            kind_txt = f"Shader pack: mods/{mod.id}/ ({total_sh} shaders{extra_clean}{extra_proc}{atlas_txt})"
        else:
            kind_txt = f"Plugin: mods/{mod.id}/{mod.plugin_dll_name}"
        builds_txt = ", ".join(mod.supported_builds) if mod.supported_builds else mod.steam_build_id
        build_lbl = "Target builds" if len(mod.supported_builds) > 1 else "Target build"
        meta_line = f"{kind_txt} · {build_lbl} {builds_txt}{author_txt}{req_txt}{rec_txt}."
    elif mod.kind == "official":
        official_id = str(mod.deploy_meta.get("official_id", mod.id))
        fmt = official_mod_format(mod)
        meta_line = f"Official 0.2.0 mod: <profile>/mods/{official_id}/ (format = {fmt}){author_txt}{req_txt}{rec_txt}."
    elif mod.kind == "map":
        sites = ", ".join(mod.deploy_meta.get("site_names", [mod.id]))
        meta_line = f"Custom site map: <profile>/sites/{sites}/{author_txt}{req_txt}{rec_txt}."
    elif mod.kind == "overlay":
        n_files = len(mod.deploy_meta.get("overlay_files", ()))
        n_edits = len(mod.deploy_meta.get("site_edits", ()))
        parts_ov = []
        if n_files:
            parts_ov.append(f"{n_files} file(s)")
        if n_edits:
            parts_ov.append(f"{n_edits} site edit(s)")
        detail_ov = ", ".join(parts_ov) or "empty"
        meta_line = f"Overlay / TOML: dt_overlays/{mod.id}/ ({detail_ov}, key-merged){author_txt}{req_txt}{rec_txt}."
    elif mod.kind == "community":
        extras = []
        if floor := _community_loader_floor(mod.deploy_meta.get("loader_minimum")):
            extras.append(f"community loader >= {floor}")
        if mod.deploy_meta.get("has_code_dll"):
            extras.append("code DLL")
        if mod.deploy_meta.get("has_catalog"):
            extras.append("catalog")
        if mod.deploy_meta.get("has_official_subdir"):
            sub_fmts = mod.deploy_meta.get("official_subdir_formats", {})
            fmts = sorted({
                int(v) for v in (sub_fmts.values() if isinstance(sub_fmts, dict) else ())
                if isinstance(v, int) and not isinstance(v, bool) and v in OFFICIAL_MOD_FORMATS
            })
            if fmts:
                fmt_txt = "/".join(str(f) for f in fmts)
                extras.append(f"0.2.0 official/ hybrid (format = {fmt_txt})")
            else:
                extras.append("0.2.0 official/ hybrid")
        extra_txt = f" ({', '.join(extras)})" if extras else ""
        meta_line = f"Community mod: mods/{mod.id}/{extra_txt}{author_txt}{req_txt}{rec_txt}."
    elif mod.kind == "proxy_version":
        fkind = mod.deploy_meta.get("foreign_kind", "foreign-version-dll")
        meta_line = f"Chainload DLL: dt_chainload_{mod.id}.dll ({fkind}){author_txt}{req_txt}{rec_txt}."
    elif mod.kind == "proxy_winmm":
        companions = len(mod.deploy_meta.get("companion_files", ()))
        comp_txt = f" + {companions} companion file(s)" if companions else ""
        meta_line = f"Proxy DLL: winmm.dll{comp_txt}{author_txt}{req_txt}{rec_txt}."
    else:
        meta_line = f"{MOD_KIND_LABELS.get(mod.kind, mod.kind)}: {mod.id}{author_txt}{req_txt}{rec_txt}."

    conflict_line = ""
    if mods is not None:
        by_id = {m.id: m for m in mods}
        cids = symmetric_conflict_ids(mod.id, mods)
        if cids:
            active_set = enabled_ids or set()
            parts: list[str] = []
            for cid in cids:
                other = by_id.get(cid)
                label = f"{other.name} ({cid})" if other else cid
                if cid in active_set:
                    label += " [active — enabling this turns it off]"
                parts.append(label)
            conflict_line = "\nConflicts with: " + ", ".join(parts)
    elif mod.conflicts:
        conflict_line = f"\nConflicts with: {', '.join(mod.conflicts)}"

    required_services = [f"{name} >= {minimum} from {provider}" for provider, name, minimum in mod.requires_services]
    service_line = f"\nRequired services · {', '.join(required_services)}" if required_services else ""
    save_line = f"\nSaves: {mod.save_impact.label} — {mod.save_impact.note}"
    return f"{mod.summary}\n{meta_line}{service_line}{save_line}{conflict_line}"


def reconcile_mod_selection(
    mods: list[ModPackage],
    enabled_ids: set[str],
    toggled_id: str | None = None,
    toggled_state: bool | None = None,
) -> tuple[set[str], list[str]]:
    """Inductively maintain a conflict-free, transitively requires-closed mod selection.

    Returns (updated_enabled_ids, log_messages).
    - When `toggled_id` is enabled: enables its transitive `requires` closure (rejecting
      cleanly if any required mod is missing, incompatible or internally conflicts), then unchecks any
      mod conflicting with the enabled closure and prunes orphaned dependents.
    - When `toggled_id` is disabled: unchecks `toggled_id` and transitively unchecks every
      enabled mod whose `requires` chain depends on it.
    - When `toggled_id is None`: resolves conflicts in canonical `mods` priority order and
      prunes any mod with unsatisfied `requires` (e.g. after merging `saved_ingame_choices`).
    """
    by_id: dict[str, ModPackage] = {m.id: m for m in mods}
    result: set[str] = {mid for mid in enabled_ids if mid in by_id}
    notes: list[str] = []

    def conflicts(a_id: str, b_id: str) -> bool:
        return _mods_conflict(by_id[a_id], by_id[b_id])

    def prune_unsatisfied(reason_fmt: str) -> None:
        changed = True
        while changed:
            changed = False
            for m in mods:
                if m.id not in result:
                    continue
                missing = _unmet_mod_requirements(m, by_id, result)
                if missing:
                    result.remove(m.id)
                    notes.append(reason_fmt.format(mod=m.name, deps=", ".join(missing)))
                    changed = True

    if toggled_id is not None and toggled_id in by_id:
        chosen = by_id[toggled_id]
        if toggled_state:
            # Compute full transitive requires closure of `chosen`.
            closure: list[str] = []
            seen: set[str] = set()
            stack = [chosen.id]

            def reject(detail: str) -> tuple[set[str], list[str]]:
                notes.append(f"Cannot enable {chosen.name}: {detail}")
                result.discard(chosen.id)
                prune_unsatisfied("Unchecked {mod} (missing required {deps}).")
                return result, notes

            while stack:
                cur = stack.pop()
                if cur in seen:
                    continue
                if cur not in by_id:
                    return reject(f"required mod '{cur}' is not imported.")
                seen.add(cur)
                closure.append(cur)
                for dep in by_id[cur].requires:
                    problem = mod_requirement_label(by_id[cur], dep, by_id.get(dep))
                    if problem is not None and problem != dep:
                        return reject(f"{by_id[cur].name} requires {problem}.")
                    if dep not in seen:
                        stack.append(dep)

            # Reject internally contradictory requirement chains (A requires B and A conflicts with B).
            for idx, a_id in enumerate(closure):
                for b_id in closure[idx + 1:]:
                    if conflicts(a_id, b_id):
                        return reject(f"dependency {by_id[a_id].name} conflicts with {by_id[b_id].name}.")

            for cid in closure:
                if cid not in result:
                    result.add(cid)
                    if cid != chosen.id:
                        notes.append(f"Auto-enabled {by_id[cid].name} (required by {chosen.name}).")

            # Symmetrically uncheck any previously enabled mod conflicting with the new closure.
            for other in mods:
                if other.id in seen or other.id not in result:
                    continue
                hit = next((cid for cid in closure if conflicts(other.id, cid)), None)
                if hit is not None:
                    result.remove(other.id)
                    notes.append(f"Unchecked {other.name} (conflicts with {by_id[hit].name}).")

            # Prune any mod whose dependency was unchecked by conflict resolution.
            prune_unsatisfied("Unchecked {mod} (required {deps} was disabled).")
            return result, notes

        # Unchecking `chosen`: remove it and transitively uncheck all dependents.
        result.discard(chosen.id)
        prune_unsatisfied("Unchecked {mod} (requires {deps}).")
        return result, notes

    # Startup / reload reconciliation: higher-priority mods win conflicts, then prune requires.
    kept: set[str] = set()
    for m in mods:
        if m.id not in result:
            continue
        blocker = next((k for k in kept if conflicts(m.id, k)), None)
        if blocker is not None:
            notes.append(f"Unchecked {m.name} (conflicts with {by_id[blocker].name}).")
            continue
        kept.add(m.id)
    result = kept
    prune_unsatisfied("Unchecked {mod} (missing required {deps}).")
    return result, notes


def default_enabled_for_mod(
    mod: ModPackage,
    kit_dir: Path,
    enabled_so_far: list[ModPackage] | None = None,
    available_mods: list[ModPackage] | None = None,
) -> bool:
    """Choose a safe initial enabled state for newly discovered mods.

    Bundled all-in-one kit mods that conflict with another mod actually present
    in `available_mods` (e.g. DLSS vs FSR) or require a user-supplied vendor DLL
    start unchecked so players can choose an installable set. When
    `available_mods` is omitted, declared conflicts provide the fallback.
    The merged solver takes precedence over leftover standalone Tow for defaults.
    """
    if mod.id == INGAME_CONTROL_ID or mod.held_for_review():
        return False
    if enabled_so_far and any(_mods_conflict(mod, other) for other in enabled_so_far):
        return False
    try:
        bundled_in_kit = mod.root_dir.resolve().is_relative_to((kit_dir / "mods").resolve())
    except OSError:
        bundled_in_kit = False
    integrated_tow = _includes_tow_optimizer(mod)
    if available_mods is not None:
        if mod.id == LEGACY_TOW_ID and any(_includes_tow_optimizer(other) for other in available_mods):
            return False
        has_present_conflict = any(
            _mods_conflict(mod, other) and not (integrated_tow and other.id == LEGACY_TOW_ID)
            for other in available_mods
        )
    else:
        has_present_conflict = any(not (integrated_tow and mid == LEGACY_TOW_ID) for mid in mod.conflicts)
    if bundled_in_kit and (has_present_conflict or mod.providers):
        return False
    return True


def _includes_tow_optimizer(mod: ModPackage) -> bool:
    return mod.id == CORE_OPTIMIZATIONS_ID and LEGACY_TOW_ID in mod.conflicts


def migrate_tow_profile_selection(
    mods: Sequence[ModPackage], requested_ids: list[str],
) -> tuple[list[str], str | None]:
    """Apply the Tow consolidation to a loaded profile while preserving its saved IDs."""
    if LEGACY_TOW_ID not in requested_ids or not any(_includes_tow_optimizer(mod) for mod in mods):
        return requested_ids, None
    if any(mod.id in (LEGACY_TOW_ID, CORE_OPTIMIZATIONS_ID) and mod.revision_sha256 for mod in mods):
        return requested_ids, None
    remaining = [mid for mid in requested_ids if mid != LEGACY_TOW_ID]
    if CORE_OPTIMIZATIONS_ID in requested_ids:
        return remaining, "The profile now uses the tow-chain solver in Core Optimizations."
    if not any(mod.id == LEGACY_TOW_ID for mod in mods):
        return remaining, "The profile skipped standalone Tow-Chain Optimization. Select Core Optimizations to enable tow-chain optimization."
    return requested_ids, None


def _is_archive_junk(rel: PurePosixPath) -> bool:
    parts_low = [p.lower() for p in rel.parts]
    if not parts_low:
        return True
    if parts_low[0] == "__macosx":
        return True
    if parts_low[-1] in (".ds_store", "thumbs.db", "desktop.ini"):
        return True
    return False


def _is_doc_file(rel: PurePosixPath) -> bool:
    stem_low = rel.stem.lower()
    if stem_low in ("readme", "license", "licence", "changelog", "credits", "notice"):
        return True
    return rel.suffix.lower() in (".md", ".rtf", ".pdf", ".url", ".lnk")


def _extract_toml_meta(mt: dict[str, Any]) -> tuple[str, str, str, str, str]:
    """Extract (id, name, version, author, summary) from a parsed mod.toml mapping."""
    sub = {}
    for sec in ("mod", "meta", "metadata", "info"):
        if isinstance(mt.get(sec), dict):
            sub = mt[sec]
            break

    def pick(*keys: str) -> str:
        for container in (mt, sub):
            for k in keys:
                val = container.get(k)
                if isinstance(val, str) and val.strip():
                    return val.strip()
                if k == "version" and type(val) is int and 0 <= val <= 2_147_483_647:
                    return str(val)
                if isinstance(val, list) and val and all(isinstance(x, str) for x in val):
                    return ", ".join(x.strip() for x in val if x.strip())
        return ""

    return (
        pick("id", "slug"),
        pick("name", "title"),
        pick("version"),
        pick("author", "authors", "creator"),
        pick("summary", "description"),
    )


def _extract_site_edits(mt: dict[str, Any]) -> list[dict[str, str]]:
    """Extract normalized [[site_edit]] records from parsed mod.toml."""
    raw_list = mt.get("site_edit")
    if not isinstance(raw_list, list):
        return []
    edits: list[dict[str, str]] = []
    for item in raw_list:
        if not isinstance(item, dict):
            continue
        file_val = str(item.get("file", "")).strip()
        if not file_val:
            continue
        _safe_relpath(file_val)
        rec: dict[str, str] = {"file": PurePosixPath(file_val).as_posix()}
        if "find" in item and isinstance(item["find"], str):
            rec["find"] = item["find"]
        if "replace" in item and isinstance(item["replace"], str):
            rec["replace"] = item["replace"]
        if "append" in item and isinstance(item["append"], str):
            rec["append"] = item["append"]
        if "find" in rec or "append" in rec:
            edits.append(rec)
    return edits


def _parse_official_format(mt: dict[str, Any]) -> int | None:
    """Parse an Official Dirt Town 0.2.0+ mod.toml `format` field (1 or 2), or return None."""
    raw_fmt = mt.get("format")
    if raw_fmt is None and isinstance(mt.get("mod"), dict):
        raw_fmt = mt["mod"].get("format")
    if isinstance(raw_fmt, bool) or raw_fmt is None:
        return None
    if isinstance(raw_fmt, int) and raw_fmt in OFFICIAL_MOD_FORMATS:
        return raw_fmt
    if isinstance(raw_fmt, str) and raw_fmt.strip() in ("1", "2"):
        return int(raw_fmt.strip())
    return None


def official_mod_format(mod_or_meta: ModPackage | dict[str, Any]) -> int:
    """Return the normalized Official mod format version (1 or 2), defaulting to 1 for legacy packages."""
    if isinstance(mod_or_meta, ModPackage):
        meta = mod_or_meta.deploy_meta
        src_fmt = mod_or_meta.source_format
    else:
        meta = mod_or_meta
        src_fmt = ""
    raw_fmt = meta.get("format") if isinstance(meta, dict) else None
    if not isinstance(raw_fmt, bool):
        if isinstance(raw_fmt, int) and raw_fmt in OFFICIAL_MOD_FORMATS:
            return raw_fmt
        if isinstance(raw_fmt, str) and raw_fmt.strip() in ("1", "2"):
            return int(raw_fmt.strip())
    return 2 if src_fmt == "official_v2" else 1


def expected_official_format_for_build(
    build_id: str | None,
    steam_branch: str | None = None,
) -> int | None:
    """Return expected Official 0.2.0 mod format for a Dirt Town build: 0=unsupported (0.1.0), 1, 2, or None."""
    bid = (build_id or "").strip()
    branch = (steam_branch or "").strip().lower()
    if bid in (BUILD_ID, PREV_BUILD_27140130):
        return 0
    if bid.isdigit():
        num = int(bid)
        if num >= int(STAGING_BUILD_27267753):
            return 2
        if branch == "staging":
            return 1
    return None


def _find_official_subdirs(root: Path) -> dict[str, int]:
    """Return `{subdir_name: format_version}` for valid `official/<child>/mod.toml` folders."""
    off_dir = root / "official"
    if not off_dir.is_dir() or off_dir.is_symlink():
        return {}
    found: dict[str, int] = {}
    for child in sorted(off_dir.iterdir(), key=lambda p: p.name.lower()):
        if not child.is_dir() or child.is_symlink():
            continue
        if not SAFE_DIRNAME_RE.fullmatch(child.name) or ".." in child.name:
            continue
        toml_path = child / "mod.toml"
        if toml_path.is_file() and not toml_path.is_symlink():
            try:
                parsed = _parse_toml_tolerant(toml_path.read_text(encoding="utf-8", errors="replace"))
            except OSError:
                parsed = {}
            fmt = _parse_official_format(parsed)
            found[child.name] = fmt if fmt is not None else 1
    return found


def _find_site_names_in_sites_dir(root: Path) -> list[str]:
    sites_dir = root / "sites"
    if not sites_dir.is_dir() or sites_dir.is_symlink():
        return []
    found: list[str] = []
    for child in sorted(sites_dir.iterdir(), key=lambda p: p.name.lower()):
        if not child.is_dir() or child.is_symlink():
            continue
        if not SAFE_DIRNAME_RE.fullmatch(child.name) or ".." in child.name:
            continue
        has_matching_toml = (child / f"{child.name}.toml").is_file()
        has_site_payload = any(
            p.is_file() and p.suffix.lower() in (".toml", ".bin", ".dig")
            for p in child.iterdir()
        )
        if has_matching_toml or has_site_payload:
            found.append(child.name)
    return found


def _toml_looks_like_site_map(path: Path) -> bool:
    try:
        text = path.read_text(encoding="utf-8", errors="replace")[:32768]
    except OSError:
        return False
    parsed = _parse_toml_tolerant(text)
    if isinstance(parsed.get("site"), dict):
        return True
    keys_low = {k.lower() for k in parsed}
    if keys_low & {"heightmap", "terrain_size", "site_name", "world_size", "spawn_pos", "grid_size"}:
        return True
    return False


def _looks_like_demo_archive(staged: Path, rel_files: list[PurePosixPath], has_ea_payload: bool) -> bool:
    lower_names = {p.name.lower() for p in rel_files}
    if "install_fps_mod.py" in lower_names or "install.command" in lower_names:
        if not has_ea_payload:
            return True
        # Explicit legacy Demo installer scripts are always rejected unless a full EA mod.toml/DLL accompanies them.
        if not any(n in lower_names for n in ("mod.toml", "version.dll", "winmm.dll")):
            return True
    if has_ea_payload:
        return False
    for rel in rel_files:
        low_name = rel.name.lower()
        if "demo" in low_name and rel.suffix.lower() in (".py", ".bat", ".cmd", ".ps1", ".sh", ".command", ".exe"):
            return True
        if rel.suffix.lower() in (".py", ".bat", ".cmd", ".ps1", ".sh", ".command", ".txt", ".md"):
            try:
                sample = (staged / rel).read_bytes()[:65536].decode("utf-8", errors="ignore").lower()
            except OSError:
                continue
            if "dirt town demo" in sample or "dirttown demo" in sample or "dirttown_demo" in sample:
                return True
    return False


def _write_pkg_meta(staged: Path, meta: dict[str, Any]) -> None:
    atomic_write(staged / PKG_META_FILENAME, (json.dumps(meta, indent=2) + "\n").encode("utf-8"))


def _classify_and_normalize_staged(
    staged: Path,
    rel_files: list[PurePosixPath],
    zip_stem: str,
    wrapper_hint: str,
) -> ModPackage:
    """Classify a staged non-`mod.json` archive into one of the universal Dirt Town mod kinds."""
    # 2a. Locked .dtenc rejection guard.
    if any(p.suffix.lower() == ".dtenc" for p in rel_files):
        raise ValueError("Encrypted .dtenc packs require their proprietary launcher and cannot be imported.")

    lower_by_name: dict[str, list[PurePosixPath]] = {}
    for p in rel_files:
        lower_by_name.setdefault(p.name.lower(), []).append(p)

    has_version_dll = HOST_DLL_NAME in lower_by_name
    has_winmm_dll = WINMM_DLL_NAME in lower_by_name
    has_mod_toml = (staged / "mod.toml").is_file()
    official_subdir_formats = _find_official_subdirs(staged)
    official_subdirs = list(official_subdir_formats.keys())
    sites_in_dir = _find_site_names_in_sites_dir(staged)
    has_override_dir = any(len(p.parts) > 1 and p.parts[0].lower() == "override" for p in rel_files)
    has_sites_dir = bool(sites_in_dir)
    has_data_tree = any(len(p.parts) > 1 and p.parts[0].lower() in _DATA_PACK_ROOT_DIRS for p in rel_files)
    has_game_data = any(p.suffix.lower() in (".toml", ".bin", ".dig", ".luau", ".glb") for p in rel_files)
    has_ea_payload = (
        has_version_dll or has_winmm_dll or has_mod_toml or bool(official_subdirs)
        or has_override_dir or has_sites_dir or has_data_tree or has_game_data
    )

    # 2b. Demo-only installer rejection guard.
    if _looks_like_demo_archive(staged, rel_files, has_ea_payload):
        raise ValueError("This archive appears to be for the legacy Dirt Town Demo, not the Steam Early Access version.")

    # 2c. Standalone external tool rejection guard.
    has_tool_exec = any(p.suffix.lower() in _TOOL_EXEC_EXTENSIONS for p in rel_files)
    if has_tool_exec and not has_ea_payload:
        raise ValueError("Standalone external tool detected — run it separately rather than importing it into Dirt Town.")

    fallback_name = (wrapper_hint or zip_stem or "Imported Mod").replace("_", " ").strip()

    # 3. Foreign version.dll proxy (no mod.json).
    adapter = read_chainload_companions(staged)
    if adapter is not None:
        primary_dlls = lower_by_name.get(HOST_DLL_NAME, ())
        if len(primary_dlls) != 1 or len(primary_dlls[0].parts) != 1 or has_winmm_dll:
            raise ValueError(f"{CHAINLOAD_MANIFEST_FILENAME} requires one root {HOST_DLL_NAME} and no second proxy")
    if has_version_dll:
        ver_rel = sorted(lower_by_name[HOST_DLL_NAME], key=lambda p: (len(p.parts), p.as_posix()))[0]
        ver_path = staged / ver_rel
        verify_win64_dll(ver_path)
        dll_sha = sha256_file(ver_path)
        foreign_kind, ver_marker = _inspect_foreign_host_dll(ver_path)
        if foreign_kind == "own-runtime-host" or (adapter is not None and is_our_runtime_host_dll(ver_path)):
            raise ValueError(
                f"This {HOST_DLL_NAME} is Dirt Town Native Mod Loader's own runtime host and is deployed "
                "automatically; do not import or chainload it as a third-party mod."
            )
        mod_id = adapter[0] if adapter is not None else _slugify_id(wrapper_hint or zip_stem, fallback="proxy-version")
        name = fallback_name
        if adapter is None and ver_rel.as_posix() == HOST_DLL_NAME and dll_sha == _DTML_240_DLL_SHA256:
            _reviewed_dtml_companions(staged, dll_sha)
            name, ver_marker = "Dirt Town Mod Loader (DTML)", "2.4.0"
        elif foreign_kind == "modloader-api" and not wrapper_hint and mod_id in ("version", "proxy-version"):
            name = "Community Mod Loader (version.dll)"
        summary = (
            f"Chainloaded {HOST_DLL_NAME} runtime ({foreign_kind})"
            + (f" v{ver_marker}" if ver_marker else "")
            + "."
        )
        _write_pkg_meta(staged, {
            "schema": 1,
            "id": mod_id,
            "name": name,
            "version": ver_marker or "1.0.0",
            "summary": summary,
            "author": "",
            "kind": "proxy_version",
            "source_format": CHAINLOAD_ADAPTER_SOURCE_FORMAT if adapter is not None else "proxy_version_dll",
            "default_priority": 65,
            "requires": [],
            "conflicts": [],
            "allow_unknown_build": True,
            "deploy_meta": {
                "dll_rel": ver_rel.as_posix(),
                "foreign_kind": foreign_kind or "foreign-version-dll",
                "has_modloader_api": foreign_kind == "modloader-api",
                "loader_version_marker": ver_marker or "",
                "dll_sha256": dll_sha,
            },
        })
        return load_pkg_metadata(staged)

    # 4. Foreign winmm.dll proxy.
    if has_winmm_dll:
        winmm_rel = sorted(lower_by_name[WINMM_DLL_NAME], key=lambda p: (len(p.parts), p.as_posix()))[0]
        winmm_path = staged / winmm_rel
        verify_win64_dll(winmm_path)
        companions: list[str] = []
        for p in rel_files:
            if p == winmm_rel or _is_doc_file(p) or p.name in (PKG_META_FILENAME, "SHA256SUMS"):
                continue
            if p.name.lower() in _PROTECTED_GAME_FILES:
                raise ValueError(f"Refusing to import archive overwriting protected game file: {p.as_posix()}")
            if p.suffix.lower() == ".dll":
                verify_win64_dll(staged / p)
            if len(p.parts) > 1 or p.suffix.lower() in (".toml", ".ini", ".cfg", ".json", ".dll"):
                companions.append(p.as_posix())
        mod_id = _slugify_id(wrapper_hint or zip_stem, fallback="proxy-winmm")
        _write_pkg_meta(staged, {
            "schema": 1,
            "id": mod_id,
            "name": fallback_name,
            "version": "1.0.0",
            "summary": f"Sibling {WINMM_DLL_NAME} proxy mod" + (f" with {len(companions)} companion file(s)." if companions else "."),
            "author": "",
            "kind": "proxy_winmm",
            "source_format": "proxy_winmm_dll",
            "default_priority": 60,
            "requires": [],
            "conflicts": [],
            "allow_unknown_build": True,
            "deploy_meta": {
                "dll_rel": winmm_rel.as_posix(),
                "companion_files": sorted(companions),
                "dll_sha256": sha256_file(winmm_path),
            },
        })
        return load_pkg_metadata(staged)

    # Parse mod.toml if present so Rules 5, 7, and 8 share exact parsed metadata.
    mt: dict[str, Any] = {}
    mt_id = mt_name = mt_ver = mt_author = mt_summary = ""
    site_edits: list[dict[str, str]] = []
    has_catalog = has_events = has_byte_patch = False
    dll_files = [p for p in rel_files if p.suffix.lower() == ".dll"]
    has_code_dll = bool(dll_files)
    has_luau = any(p.suffix.lower() == ".luau" and p.parts[0].lower() != "official" for p in rel_files)
    official_format: int | None = None
    if has_mod_toml:
        mt_text = (staged / "mod.toml").read_text(encoding="utf-8", errors="replace")
        mt = _parse_toml_tolerant(mt_text)
        if has_code_dll and (
            (mt.get("schema") == 2 and isinstance(mt.get("plugin"), dict))
            or any(is_first_party_dll_digest(sha256_file(staged / dll)) for dll in dll_files)
        ):
            raise ValueError(
                "Native DLL package missing mod.json. Import the original ZIP into Universal Mod Loader. "
                "Converting the manifest to mod.toml does not load the native plugin."
            )
        mt_id, mt_name, mt_ver, mt_author, mt_summary = _extract_toml_meta(mt)
        site_edits = _extract_site_edits(mt)
        has_catalog = bool(mt.get("catalog"))
        has_events = "events" in mt and bool(mt.get("events"))
        has_byte_patch = bool(mt.get("byte_patch"))
        official_format = _parse_official_format(mt)

        if _requires_external_launcher(mt):
            raise ValueError("This package declares an external launcher version or capability contract. "
                             "It cannot be installed as a native, official or DTML mod.")

    # 5. Official Dirt Town 0.2.0+ Mod (`mod.toml` with `format = 1` or `format = 2` and no community/overlay/DLL payload,
    #    or standalone `official/<subid>/mod.toml` with `format = 1` or `format = 2`).
    if has_mod_toml and official_format in OFFICIAL_MOD_FORMATS and not (has_catalog or has_events or has_byte_patch or has_code_dll or has_override_dir or site_edits or (has_luau and "loader" in mt)):
        mod_id = _slugify_id(mt_id or mt_name or wrapper_hint or zip_stem, fallback="official-mod")
        official_id = mt_id if (mt_id and SAFE_DIRNAME_RE.fullmatch(mt_id)) else mod_id
        _write_pkg_meta(staged, {
            "schema": 1,
            "id": mod_id,
            "name": mt_name or fallback_name,
            "version": mt_ver or "1.0.0",
            "summary": mt_summary or f"Official Dirt Town 0.2.0+ mod ({official_id}, format = {official_format}).",
            "author": mt_author,
            "kind": "official",
            "source_format": f"official_v{official_format}",
            "default_priority": 50,
            "requires": [],
            "conflicts": [],
            "allow_unknown_build": True,
            "deploy_meta": {
                "official_id": official_id,
                "format": official_format,
            },
        })
        return load_pkg_metadata(staged)

    if not has_mod_toml and len(official_subdirs) == 1 and not (has_override_dir or has_sites_dir or has_data_tree or has_code_dll):
        subid = official_subdirs[0]
        sub_mt = _parse_toml_tolerant((staged / "official" / subid / "mod.toml").read_text(encoding="utf-8", errors="replace"))
        s_id, s_name, s_ver, s_author, s_summary = _extract_toml_meta(sub_mt)
        sub_fmt = _parse_official_format(sub_mt)
        if sub_fmt in OFFICIAL_MOD_FORMATS:
            mod_id = _slugify_id(s_id or subid or wrapper_hint or zip_stem, fallback="official-mod")
            _write_pkg_meta(staged, {
                "schema": 1,
                "id": mod_id,
                "name": s_name or subid,
                "version": s_ver or "1.0.0",
                "summary": s_summary or f"Official Dirt Town 0.2.0+ mod ({subid}, format = {sub_fmt}).",
                "author": s_author,
                "kind": "official",
                "source_format": f"official_v{sub_fmt}",
                "default_priority": 50,
                "requires": [],
                "conflicts": [],
                "allow_unknown_build": True,
                "deploy_meta": {
                    "official_id": subid,
                    "official_source_subdir": f"official/{subid}",
                    "format": sub_fmt,
                },
            })
            return load_pkg_metadata(staged)

    # 6. Custom Site Map (`sites/<name>/<name>.toml` OR root `<name>.toml` alongside site terrain/data files,
    #    without `mod.toml` / `override/` / loose `.dll` payloads).
    if not has_mod_toml and not has_override_dir and not has_code_dll:
        if sites_in_dir:
            mod_id = _slugify_id(wrapper_hint or (sites_in_dir[0] if len(sites_in_dir) == 1 else zip_stem), fallback="custom-map")
            _write_pkg_meta(staged, {
                "schema": 1,
                "id": mod_id,
                "name": fallback_name if wrapper_hint else ", ".join(sites_in_dir),
                "version": "1.0.0",
                "summary": f"Custom Dirt Town site map: {', '.join(sites_in_dir)}.",
                "author": "",
                "kind": "map",
                "source_format": "site_map",
                "default_priority": 45,
                "requires": [],
                "conflicts": [],
                "allow_unknown_build": True,
                "deploy_meta": {
                    "site_names": sites_in_dir,
                    "layout": "sites_dir",
                },
            })
            return load_pkg_metadata(staged)

        root_tomls = [p for p in rel_files if len(p.parts) == 1 and p.suffix.lower() == ".toml"]
        has_site_bins = any(p.suffix.lower() in _SITE_BINARY_EXTENSIONS for p in rel_files)
        has_site_aux = any(p.name.lower() in _SITE_AUX_TOML_NAMES for p in rel_files)
        if root_tomls and not has_data_tree and (
            has_site_bins or has_site_aux or any(_toml_looks_like_site_map(staged / p) for p in root_tomls)
        ):
            primary_toml = next(
                (p for p in root_tomls if wrapper_hint and p.stem.lower() == wrapper_hint.lower()),
                next(
                    (p for p in root_tomls if p.name.lower() not in _SITE_AUX_TOML_NAMES and _toml_looks_like_site_map(staged / p)),
                    next((p for p in root_tomls if p.name.lower() not in _SITE_AUX_TOML_NAMES), root_tomls[0]),
                ),
            )
            site_name = primary_toml.stem
            if not SAFE_DIRNAME_RE.fullmatch(site_name) or ".." in site_name:
                site_name = _slugify_id(site_name, fallback="custom-site")
            mod_id = _slugify_id(wrapper_hint or site_name or zip_stem, fallback="custom-map")
            _write_pkg_meta(staged, {
                "schema": 1,
                "id": mod_id,
                "name": fallback_name if wrapper_hint else site_name,
                "version": "1.0.0",
                "summary": f"Custom Dirt Town site map: {site_name}.",
                "author": "",
                "kind": "map",
                "source_format": "site_map",
                "default_priority": 45,
                "requires": [],
                "conflicts": [],
                "allow_unknown_build": True,
                "deploy_meta": {
                    "site_names": [site_name],
                    "layout": "root",
                },
            })
            return load_pkg_metadata(staged)

    # 7. Community `mod.toml` Mod (`[[catalog]]`, `events`, `[[byte_patch]]`, or `*.dll`).
    if has_mod_toml and (has_catalog or has_events or has_byte_patch or has_code_dll
                         or has_luau or official_subdirs):
        for dll_rel in dll_files:
            verify_win64_dll(staged / dll_rel)
        mod_id = _slugify_id(mt_id or mt_name or wrapper_hint or zip_stem, fallback="community-mod")
        _write_pkg_meta(staged, {
            "schema": 1,
            "id": mod_id,
            "name": mt_name or fallback_name,
            "version": mt_ver or "1.0.0",
            "summary": mt_summary or f"Community mod.toml package ({mod_id}).",
            "author": mt_author,
            "kind": "community",
            "source_format": "community_mod_toml",
            "default_priority": 50,
            "requires": [],
            "conflicts": [],
            "allow_unknown_build": True,
            "deploy_meta": {
                "has_official_subdir": bool(official_subdirs),
                "official_subdirs": official_subdirs,
                "official_subdir_formats": official_subdir_formats,
                "has_code_dll": has_code_dll,
                "code_dlls": [p.as_posix() for p in dll_files],
                "has_catalog": has_catalog,
                "loader_minimum": _community_loader_floor(mt.get("loader")),
                "has_events": has_events,
                "has_luau": has_luau,
                "has_byte_patch": has_byte_patch,
                "site_names": sites_in_dir,
            },
        })
        return load_pkg_metadata(staged)

    # 8. Non-Destructive Data / TOML Overlay (`override/`, `[[site_edit]]`, `#54`-style mirrored `data.pack` tree/TOMLs).
    # Archives carrying loose `.dll` files without `mod.json`, `mod.toml`, `version.dll`, or `winmm.dll` are never
    # pure data overlays; leave them unrecognized so standalone-DLL override or fail-closed rejection applies cleanly.
    if not has_code_dll:
        overlay_source_subdir = ""
        overlay_files: list[str] = []
        if has_override_dir:
            overlay_source_subdir = "override"
            for p in rel_files:
                if len(p.parts) > 1 and p.parts[0].lower() == "override":
                    sub = PurePosixPath(*p.parts[1:])
                    if sub.parts and not _is_doc_file(sub):
                        overlay_files.append(sub.as_posix())
        else:
            non_meta_files = [
                p for p in rel_files
                if p.name.lower() not in ("mod.toml", PKG_META_FILENAME, "sha256sums")
                and not _is_doc_file(p)
                and p.suffix.lower() not in _DOC_OR_SCRIPT_EXTENSIONS
            ]
            if non_meta_files and all(len(p.parts) > 1 and p.parts[0].lower() == "data" for p in non_meta_files):
                overlay_source_subdir = "data"
                overlay_files = [PurePosixPath(*p.parts[1:]).as_posix() for p in non_meta_files]
            else:
                overlay_files = [p.as_posix() for p in non_meta_files]

        if overlay_files or site_edits:
            mod_id = _slugify_id(mt_id or mt_name or wrapper_hint or zip_stem, fallback="overlay-mod")
            _write_pkg_meta(staged, {
                "schema": 1,
                "id": mod_id,
                "name": mt_name or fallback_name,
                "version": mt_ver or "1.0.0",
                "summary": mt_summary or f"Non-destructive data/TOML overlay ({len(overlay_files)} file(s)" + (
                    f", {len(site_edits)} site edit(s)" if site_edits else ""
                ) + ").",
                "author": mt_author,
                "kind": "overlay",
                "source_format": "overlay_pack",
                "default_priority": 40,
                "requires": [ASSET_OVERLAY_ID],
                "conflicts": [],
                "allow_unknown_build": True,
                "deploy_meta": {
                    "merge_toml": True,
                    "overlay_source_subdir": overlay_source_subdir,
                    "overlay_files": sorted(set(overlay_files)),
                    "site_edits": site_edits,
                },
            })
            return load_pkg_metadata(staged)

    raise _UnrecognizedModArchive("Unrecognized archive format: no supported Dirt Town mod payload found.")


def _normalize_chainload_override(
    staged: Path, rel_files: list[PurePosixPath], zip_name: str, wrapper_hint: str,
    *, loose_dll: bool = False,
) -> UntrustedDllEntry | None:
    dll_files = [rel for rel in rel_files if rel.suffix.lower() == ".dll"]
    if len(dll_files) != 1:
        return None
    dll_rel = dll_files[0]
    dll_name = dll_rel.name.lower()
    if dll_name in _PROTECTED_GAME_FILES and not (loose_dll and dll_name == HOST_DLL_NAME):
        return None
    for rel in rel_files:
        if rel == dll_rel or rel == PurePosixPath("SHA256SUMS"):
            continue
        suffix = rel.suffix.lower()
        if suffix in (".txt", ".md", ".rtf", ".pdf") or (not suffix and _is_doc_file(rel)):
            continue
        return None

    dll_path = staged / dll_rel
    verify_win64_dll(dll_path)
    if is_our_runtime_host_dll(dll_path):
        raise ValueError(f"Refusing to chainload {dll_rel.name}: it is Dirt Town Native Mod Loader's own runtime host.")

    zip_stem = Path(zip_name).stem
    label = wrapper_hint or zip_stem or dll_rel.stem
    mod_id = _slugify_id(zip_stem, fallback="dll")
    if not mod_id.startswith("dll-"):
        mod_id = f"dll-{mod_id[:44].rstrip('-_')}"
    digest = sha256_file(dll_path)
    _write_pkg_meta(staged, {
        "schema": 1,
        "id": mod_id,
        "name": label.replace("_", " "),
        "summary": f"Manually imported {dll_rel.name} for chainloading. Game compatibility is unverified.",
        "kind": "proxy_version",
        "source_format": "chainload_dll_override",
        "default_priority": 65,
        "deploy_meta": {
            "dll_rel": dll_rel.as_posix(),
            "foreign_kind": "manual-chainload",
            "dll_sha256": digest,
        },
    })
    return UntrustedDllEntry(dll_rel.as_posix(), "Chainload DLL", zip_name, digest)


_InboxCommit = Callable[[ModPackage, Path, Callable[[], ModPackage]], ModPackage]


def import_mod_zip(
    zip_path: Path,
    data_dir: Path,
    *,
    confirm_dlls: Callable[[list[UntrustedDllEntry], bool], bool] | None = None,
    allow_chainload_override: bool = False,
    _loose_dll: bool = False,
    _source_name: str | None = None,
    _commit_inbox: _InboxCommit | None = None,
) -> ModPackage:
    """Import a Dirt Town ZIP, optionally asking for trust approval before installing staged files.

    The confirmation receives the DLLs to approve and whether normal classification failed.
    Modpacks can opt into the fallback through an explicit chainload package declaration.
    """
    from library import install_imported_package

    zip_path = zip_path.expanduser().resolve()
    if not zip_path.is_file():
        raise ValueError(f"Mod archive not found: {zip_path}")
    source_name = _source_name or zip_path.name

    with zipfile.ZipFile(zip_path, "r") as archive:
        all_infos = archive.infolist()
        for info in all_infos:
            mode = (info.external_attr >> 16) & 0o170000
            if mode == 0o120000:
                raise ValueError(f"Symlink entry rejected in archive: {info.filename}")

        members = [info for info in all_infos if not info.is_dir()]
        if not members or len(members) > MAX_IMPORT_FILES:
            raise ValueError("Archive file count is invalid or too large")
        if sum(info.file_size for info in members) > MAX_IMPORT_BYTES:
            raise ValueError("Archive exceeds maximum uncompressed size limit")
        if _commit_inbox is not None:
            _require_single_mod_direct_archive(archive, inbox=True)

        normalized: list[tuple[zipfile.ZipInfo, PurePosixPath]] = []
        seen_paths: dict[str, PurePosixPath] = {}
        file_paths: set[str] = set()
        for info in members:
            rel = _safe_relpath(info.filename)
            if _is_archive_junk(rel):
                continue
            for part in rel.parts:
                _local_source_name(part)
            for parent in rel.parents:
                key = parent.as_posix().casefold()
                if key in file_paths or seen_paths.setdefault(key, parent) != parent:
                    raise ValueError(f"Conflicting archive paths: {info.filename}")
            key = rel.as_posix().casefold()
            if key in seen_paths:
                raise ValueError(f"Conflicting archive paths: {info.filename}")
            seen_paths[key] = rel
            file_paths.add(key)
            normalized.append((info, rel))
        if not normalized:
            raise ValueError("Archive contains no importable files")

        # Determine safe prefix stripping (top-level wrapper folders and `mods/<slug>/...` wrappers).
        strip_parts = 0
        wrapper_hint = ""
        rels = [rel for _, rel in normalized]

        # Native `mod.json` shortcut: root, `<top>/mod.json`, `mods/<slug>/mod.json`, or `<top>/mods/<slug>/mod.json`.
        native_prefix: tuple[str, ...] | None = None
        if any(rel.as_posix().casefold() == "mod.json" for rel in rels):
            native_prefix = ()
        else:
            for rel in rels:
                if rel.name.casefold() == "mod.json" and len(rel.parts) in (2, 3, 4):
                    pref = rel.parts[:-1]
                    if all(r.parts[:len(pref)] == pref for r in rels):
                        if len(pref) == 1 or (len(pref) == 2 and pref[0].lower() == "mods") or (len(pref) == 3 and pref[1].lower() == "mods"):
                            native_prefix = pref
                            break

        if native_prefix is not None:
            strip_parts = len(native_prefix)
            if native_prefix:
                wrapper_hint = native_prefix[-1]
        else:
            cur_rels = list(rels)
            while True:
                if not all(len(r.parts) > 1 for r in cur_rels):
                    break
                top_dirs = {r.parts[0] for r in cur_rels}
                if len(top_dirs) != 1:
                    break
                only = next(iter(top_dirs))
                only_low = only.lower()
                if only_low == "mods":
                    if all(len(r.parts) > 2 for r in cur_rels):
                        sub_dirs = {r.parts[1] for r in cur_rels}
                        if len(sub_dirs) == 1:
                            slug_dir = next(iter(sub_dirs))
                            wrapper_hint = slug_dir
                            strip_parts += 2
                            cur_rels = [PurePosixPath(*r.parts[2:]) for r in cur_rels]
                    break
                if only_low in _SEMANTIC_ARCHIVE_ROOTS:
                    break
                if not wrapper_hint:
                    wrapper_hint = only
                strip_parts += 1
                cur_rels = [PurePosixPath(*r.parts[1:]) for r in cur_rels]

        mods_root = data_dir / "mods"
        mods_root.mkdir(parents=True, exist_ok=True)
        if _commit_inbox is not None and not stat.S_ISDIR(_local_source_info(mods_root).st_mode):
            raise ValueError("The loader mod library must be an ordinary directory.")
        with tempfile.TemporaryDirectory(prefix=".import-", dir=mods_root) as td:
            staged = Path(td) / "pkg"
            staged.mkdir()
            total_written = 0
            staged_rels: list[PurePosixPath] = []
            for info, rel in normalized:
                out_rel = PurePosixPath(*rel.parts[strip_parts:]) if strip_parts else rel
                if not out_rel.parts:
                    continue
                dest = staged / out_rel
                with archive.open(info, "r") as stream:
                    header = stream.read(8)
                    if header.startswith((b"PK\x03\x04", b"PK\x05\x06", b"7z\xbc\xaf\x27\x1c", b"Rar!\x1a\x07")):
                        raise ValueError(f"Nested archive rejected: {out_rel.as_posix()}")
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    with dest.open("wb") as output:
                        output.write(header)
                        total_written += len(header)
                        for chunk in iter(lambda: stream.read(1 << 20), b""):
                            total_written += len(chunk)
                            if total_written > MAX_IMPORT_BYTES:
                                raise ValueError("Archive exceeds maximum uncompressed size limit")
                            output.write(chunk)
                staged_rels.append(out_rel)

            # Case collisions were rejected above. Verify original member names
            # before canonicalizing only root markers for case-sensitive hosts.
            markers = {"mod.json": "mod.json", "mod.toml": "mod.toml", "sha256sums": "SHA256SUMS"}
            renamed = {rel.as_posix(): markers[rel.as_posix().casefold()] for rel in staged_rels
                       if rel.as_posix().casefold() in markers and rel.name != markers[rel.name.casefold()]}
            receipt = next((staged / rel for rel in staged_rels if rel.as_posix().casefold() == "sha256sums"), None)
            if receipt is not None:
                sums = read_checksums(receipt)
                original_names = {rel.as_posix() for rel in staged_rels}
                for rel_name, expected in sums.items():
                    target = staged / rel_name
                    if rel_name not in original_names or not target.is_file() or sha256_file(target) != expected:
                        raise ValueError(f"Archive checksum mismatch for {rel_name}")

            if renamed:
                for original, canonical in renamed.items():
                    # A same-directory, case-only rename is not portable.
                    intermediate = Path(td) / "marker"
                    (staged / original).rename(intermediate)
                    intermediate.rename(staged / canonical)
                staged_rels = [PurePosixPath(renamed.get(rel.as_posix(), rel.as_posix())) for rel in staged_rels]
                if receipt is not None and renamed.keys() & sums.keys():
                    (staged / "SHA256SUMS").write_text(
                        "".join(f"{digest}  {renamed.get(name, name)}\n" for name, digest in sums.items()), encoding="utf-8",
                    )
            is_native = (staged / "mod.json").is_file()
            adapters = [rel for rel in staged_rels if rel.name.casefold() == CHAINLOAD_MANIFEST_FILENAME]
            if adapters and (is_native or adapters != [PurePosixPath(CHAINLOAD_MANIFEST_FILENAME)]):
                raise ValueError(f"{CHAINLOAD_MANIFEST_FILENAME} must be at the package root and cannot accompany mod.json")
            chainload_entry = None
            if _loose_dll:
                chainload_entry = _normalize_chainload_override(
                    staged, staged_rels, source_name, wrapper_hint, loose_dll=True,
                )
                if chainload_entry is None:
                    raise ValueError("This loose DLL cannot be used as a standalone chainload mod.")
                pkg = load_pkg_metadata(staged)
            elif is_native:
                pkg = load_mod_manifest(staged)
            else:
                try:
                    pkg = _classify_and_normalize_staged(
                        staged, sorted(set(staged_rels)), Path(source_name).stem, wrapper_hint,
                    )
                except _UnrecognizedModArchive:
                    if confirm_dlls is None and not allow_chainload_override:
                        raise
                    chainload_entry = _normalize_chainload_override(staged, staged_rels, source_name, wrapper_hint)
                    if chainload_entry is None:
                        raise
                    pkg = load_pkg_metadata(staged)

            if confirm_dlls is not None:
                entries = (
                    [chainload_entry] if chainload_entry is not None
                    else _archive_untrusted_dlls(archive, source_name)
                )
                if entries and not confirm_dlls(entries, chainload_entry is not None):
                    raise ModImportCancelled

            with operation_lock(data_dir):
                dest_dir = mods_root / pkg.id

                def install() -> ModPackage:
                    if dest_dir.is_dir() and not dest_dir.is_symlink():
                        if chainload_entry is not None:
                            if (dest_dir / "mod.json").exists() or not (dest_dir / PKG_META_FILENAME).is_file():
                                raise ValueError(f"A different mod already uses '{pkg.id}'. Rename the source and try again.")
                            if load_pkg_metadata(dest_dir).source_format != pkg.source_format:
                                raise ValueError(f"A different mod already uses '{pkg.id}'. Rename the source and try again.")
                        if pkg.source_format == CHAINLOAD_ADAPTER_SOURCE_FORMAT:
                            if ((dest_dir / "mod.json").exists() or not (dest_dir / PKG_META_FILENAME).is_file()
                                    or load_pkg_metadata(dest_dir).source_format not in {
                                        CHAINLOAD_ADAPTER_SOURCE_FORMAT, "proxy_version_dll",
                                    }):
                                raise ValueError(f"A different mod already uses '{pkg.id}'. Choose another adapter ID.")
                    return install_imported_package(pkg, dest_dir)

                if _commit_inbox is not None:
                    _local_source_info(mods_root)
                    return _commit_inbox(pkg, dest_dir, install)
                return install()


def expand_windows_short_path(path: Path) -> Path:
    """Expand 8.3 names without resolving a junction before directory validation."""
    if sys.platform != "win32" or "~" not in str(path) or ".." in path.parts:
        return path
    import ctypes

    buffer = ctypes.create_unicode_buffer(32768)
    length = ctypes.windll.kernel32.GetLongPathNameW(str(path), buffer, len(buffer))
    return Path(buffer.value) if 0 < length < len(buffer) else path


def _local_source_info(path: Path) -> os.stat_result:
    info = path.lstat()
    if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f"Links and junctions cannot be imported: {path.name}")
    if not (stat.S_ISREG(info.st_mode) or stat.S_ISDIR(info.st_mode)):
        raise ValueError(f"Only regular files and folders can be imported: {path.name}")
    return info


_is_reserved_import_name = getattr(ntpath, "isreserved", lambda name: PureWindowsPath(name).is_reserved())


def _local_source_name(name: str) -> str:
    if (not name or name.endswith((".", " ")) or _is_reserved_import_name(name)
            or any(ord(char) < 32 or char in '<>:"/\\|?*' for char in name)):
        raise ValueError(f"Unsafe import name: {name!r}")
    return name


def _chainload_companion_path(raw: object) -> PurePosixPath:
    if not isinstance(raw, str):
        raise ValueError(f"Expected a relative path in {CHAINLOAD_MANIFEST_FILENAME}")
    try:
        raw.encode("utf-8")
    except UnicodeError as error:
        raise ValueError(f"Invalid UTF-8 path in {CHAINLOAD_MANIFEST_FILENAME}") from error
    relative = _safe_relpath(raw)
    if relative.as_posix() != raw:
        raise ValueError(f"Noncanonical path in {CHAINLOAD_MANIFEST_FILENAME}: {raw!r}")
    for part in relative.parts:
        _local_source_name(part)
    return relative


def _chainload_companion_source_info(root: Path, relative: PurePosixPath) -> os.stat_result:
    try:
        for parent in reversed(relative.parents):
            if not stat.S_ISDIR(_local_source_info(root / parent).st_mode):
                raise ValueError(f"Expected an ordinary companion directory: {parent}")
        info = _local_source_info(root / relative)
    except OSError as error:
        raise ValueError(f"Missing or unreadable chainload companion: {relative}") from error
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f"Expected a regular chainload companion file: {relative}")
    return info


def _reviewed_dtml_companions(root: Path, primary_digest: str) -> dict[PurePosixPath, str]:
    if primary_digest != _DTML_240_DLL_SHA256 or not os.path.lexists(root / _DTML_COMPANION_ROOT):
        return {}
    for path, digest in _DTML_240_COMPANIONS.items():
        try:
            _chainload_companion_source_info(root, path)
            if _file_digest(root / path) != digest:
                raise ValueError("SHA-256 mismatch")
        except (OSError, ValueError) as error:
            raise ValueError(
                f"DTML 2.4.0 companion {path} is missing, unsafe, or changed. "
                "Reimport the complete upstream DTML 2.4.0 archive."
            ) from error
    return _DTML_240_COMPANIONS


def _check_chainload_companion_aliases(paths: Collection[PurePosixPath]) -> None:
    seen: dict[str, PurePosixPath] = {}
    files: set[str] = set()
    for relative in paths:
        for parent in relative.parents:
            key = parent.as_posix().casefold()
            if key in files or seen.setdefault(key, parent) != parent:
                raise ValueError(f"Conflicting path in {CHAINLOAD_MANIFEST_FILENAME}: {relative}")
        key = relative.as_posix().casefold()
        if key in seen:
            raise ValueError(f"Conflicting path in {CHAINLOAD_MANIFEST_FILENAME}: {relative}")
        seen[key] = relative
        files.add(key)


def _chainload_descriptor(root: Path) -> dict[str, Any] | None:
    descriptor = root / CHAINLOAD_MANIFEST_FILENAME
    try:
        info = _local_source_info(descriptor)
    except FileNotFoundError:
        return None
    if not stat.S_ISREG(info.st_mode) or info.st_size > MAX_CONFIG_BYTES:
        raise ValueError(f"Expected a small regular {CHAINLOAD_MANIFEST_FILENAME} file")
    if not stat.S_ISDIR(_local_source_info(root).st_mode):
        raise ValueError(f"Expected an ordinary chainload package directory: {root}")
    with descriptor.open("rb") as stream:
        contents = stream.read(MAX_CONFIG_BYTES + 1)
    if len(contents) > MAX_CONFIG_BYTES:
        raise ValueError(f"{CHAINLOAD_MANIFEST_FILENAME} exceeds its size limit")
    try:
        raw = json.loads(contents.decode("utf-8"), object_pairs_hook=_unique_manifest_members)
    except (ValueError, RecursionError) as error:
        raise ValueError(f"Invalid {CHAINLOAD_MANIFEST_FILENAME}: {error}") from error
    schema = raw.get("schema") if isinstance(raw, dict) else None
    fields = {"schema", "id", "companions"}
    if type(schema) is not int or schema not in (1, 2) or set(raw) != (
        fields if schema == 1 else fields | {"load_after", "priority"}
    ):
        raise ValueError(f"Expected schema 1 or 2 with id and companions in {CHAINLOAD_MANIFEST_FILENAME}")
    if schema == 2:
        after = raw["load_after"]
        if (not isinstance(after, list) or len(after) >= MAX_ACTIVE_CHAINLOADS
                or not all(isinstance(key, str) and ID_PATTERN.fullmatch(key) for key in after)
                or raw["id"] in after or len(set(after)) != len(after)):
            raise ValueError(f"Invalid load_after in {CHAINLOAD_MANIFEST_FILENAME}")
        if type(raw["priority"]) is not int or not 0 <= raw["priority"] <= 100:
            raise ValueError(f"Invalid priority in {CHAINLOAD_MANIFEST_FILENAME}")
    mod_id = raw["id"]
    entries = raw["companions"]
    if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id):
        raise ValueError(f"Invalid id in {CHAINLOAD_MANIFEST_FILENAME}: {mod_id!r}")
    _local_source_name(mod_id)
    if not isinstance(entries, dict) or len(entries) > MAX_IMPORT_FILES:
        raise ValueError(f"Expected a bounded companion file map in {CHAINLOAD_MANIFEST_FILENAME}")

    return raw


def _order_chainload_proxies(proxies: list[ModPackage], priorities: dict[str, int]) -> list[ModPackage]:
    # Only order already selected library proxies. Never implicitly enable another DLL.
    pending = {m.id: m for m in proxies}
    if len(pending) != len(proxies):
        raise ValueError("Multiple selected version proxies target the same package ID.")
    required: dict[str, set[str]] = {}
    rank = {}
    for mod in proxies:
        descriptor = _chainload_descriptor(mod.root_dir) if mod.source_format == CHAINLOAD_ADAPTER_SOURCE_FORMAT else None
        if descriptor and descriptor["id"] != mod.id:
            raise ValueError(f"Chainload descriptor does not match {mod.id}")
        required[mod.id] = set((descriptor or {}).get("load_after", ()))
        missing = required[mod.id] - pending.keys()
        if missing:
            raise ValueError(f"{mod.id} requires selected chainload providers: {', '.join(sorted(missing))}")
        rank[mod.id] = priorities.get(mod.id, (descriptor or {}).get("priority", mod.default_priority))
    ordered = []
    while pending:
        ready = [key for key in pending if required[key].isdisjoint(pending)]
        if not ready:
            raise ValueError(f"Chainload dependency cycle involving {', '.join(sorted(pending))}")
        ordered.append(pending.pop(max(ready, key=rank.get)))
    return ordered


def read_chainload_companions(root: Path) -> tuple[str, dict[PurePosixPath, PurePosixPath]] | None:
    """Read an authored chainload descriptor and its package-relative to game-relative file map."""
    raw = _chainload_descriptor(root)
    if raw is None:
        return None
    mod_id, entries = raw["id"], raw["companions"]
    metadata_files = {CHAINLOAD_MANIFEST_FILENAME, PKG_META_FILENAME, "sha256sums", "mod.json"}
    reserved_names = _PROTECTED_GAME_FILES | metadata_files | {
        WINMM_DLL_NAME, PRESERVED_FOREIGN_WINMM_NAME, RESTORE_ONLY_FOREIGN_HOST_NAME,
    }
    loader_files = {
        STATE_FILENAME, CONFIG_FILENAME, INGAME_CONFIG_FILENAME, MATERIALS_CONFIG_FILENAME,
        HEAVY_SHADERS_CONFIG_FILENAME, VISUAL_OVERHAUL_CONFIG_FILENAME, FLOWING_WATER_CONFIG_FILENAME,
        VEHICLE_OPT_CONFIG_FILENAME, LOG_FILENAME, EXE_HASH_CACHE_FILENAME,
    }
    excluded_extensions = (FORBIDDEN_ASSET_EXTENSIONS - {".dll", ".dxil"}) | _TOOL_EXEC_EXTENSIONS | {".lnk", ".url", ".command"}
    companions: dict[PurePosixPath, PurePosixPath] = {}
    total_bytes = 0
    for raw_source, raw_target in entries.items():
        source = _chainload_companion_path(raw_source)
        target = _chainload_companion_path(raw_target)
        source_parts = tuple(part.casefold() for part in source.parts)
        if source.name.casefold() in reserved_names or source_parts[0] == "media" or "__pycache__" in source_parts:
            raise ValueError(f"Reserved chainload companion source: {source}")
        target_name = target.name.casefold()
        target_suffix = target.suffix.casefold()
        protected_roots = {NATIVE_ISOLATED_MODS_DIR, OVERLAYS_DIR_NAME, FOREIGN_RESTORE_FILENAME}
        if (target_name in reserved_names or target.parts[0].casefold().removesuffix(".tmp") in protected_roots
                or (len(target.parts) == 1 and target_name.removesuffix(".tmp") in loader_files)
                or (target_name.startswith("dt_chainload_") and target_suffix == ".dll")):
            raise ValueError(f"Protected chainload companion destination: {target}")
        source_suffix = source.suffix.casefold()
        if source_suffix in excluded_extensions or target_suffix in excluded_extensions:
            raise ValueError(f"Unsupported chainload companion file type: {source} -> {target}")
        if (source_suffix == ".dll") != (target_suffix == ".dll"):
            raise ValueError(f"Chainload companion source and destination must both be DLLs: {source} -> {target}")
        companions[source] = target
        total_bytes += _chainload_companion_source_info(root, source).st_size
        if total_bytes > MAX_IMPORT_BYTES:
            raise ValueError("Chainload companions exceed the total size limit")
    _check_chainload_companion_aliases(companions.keys())
    _check_chainload_companion_aliases(companions.values())
    return mod_id, companions


def _archive_reader_command() -> list[str]:
    worker = Path(__file__).resolve().with_name("archive_reader.py")
    return [
        "/usr/bin/bwrap", "--unshare-all", "--new-session", "--die-with-parent",
        "--clearenv", "--setenv", "LC_ALL", "C.UTF-8",
        "--ro-bind", "/usr", "/usr",
        "--ro-bind-try", "/lib", "/lib",
        "--ro-bind-try", "/lib64", "/lib64",
        "--ro-bind", str(worker), "/archive-reader.py",
        "--remount-ro", "/", "--chdir", "/",
        "/usr/bin/python3", "-I", "-S", "-B", "/archive-reader.py",
    ]


@lru_cache(maxsize=1)
def can_import_direct_archives() -> bool:
    if not sys.platform.startswith("linux"):
        return False
    try:
        result = subprocess.run(
            [*_archive_reader_command(), "--probe"], stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=5,
        )
    except (OSError, subprocess.TimeoutExpired):
        return False
    return result.returncode == 0


def _require_single_mod_direct_archive(archive: zipfile.ZipFile, *, inbox: bool = False) -> None:
    from packs import (
        MAX_PRESET_JSON_BYTES,
        PACK_FORMAT,
        PACK_MANIFEST_FILENAME,
        _find_zip_pack_prefix,
        _read_zip_member_bounded,
    )

    names = set(archive.namelist())
    if not inbox and {"loader/main.py", "runtime/version.dll"} <= names:
        raise ValueError("Bundles require their original ZIP archive")
    if inbox:
        folded = {name.casefold() for name in names}
        for name in folded:
            relative = PurePosixPath(name)
            if relative.parts[-2:] == ("loader", "main.py"):
                runtime = PurePosixPath(*relative.parts[:-2], "runtime", HOST_DLL_NAME)
                if runtime.as_posix() in folded:
                    raise ValueError("All-in-One bundles must be extracted and opened separately from the Mod Inbox.")
    prefix = _find_zip_pack_prefix(archive)
    if prefix is None:
        return
    if inbox:
        raise ValueError("Use Import Mod / Pack to review this modpack separately from the Mod Inbox.")
    entry = archive.getinfo(PurePosixPath(*prefix, PACK_MANIFEST_FILENAME).as_posix())
    if entry.file_size > MAX_PRESET_JSON_BYTES:
        return
    try:
        manifest = json.loads(_read_zip_member_bounded(archive, entry, MAX_PRESET_JSON_BYTES, entry.filename))
    except (ValueError, RecursionError):
        return
    if isinstance(manifest, dict) and manifest.get("format") == PACK_FORMAT:
        raise ValueError("Modpacks require their original ZIP archive")


@contextmanager
def open_mod_archive_as_zip(source: Path) -> Iterator[Path]:
    """Yield the original ZIP or a temporary ZIP decoded in an isolated process."""
    source = source.expanduser()
    suffix = source.suffix.lower()
    if suffix not in DIRECT_ARCHIVE_SUFFIXES:
        yield source
        return
    if not can_import_direct_archives():
        raise ValueError(
            "Extract this archive first and import its mod folder. "
            "Direct .7z and .rar import requires Bubblewrap and libarchive 3.8.11 or later on Linux."
        )
    info = _local_source_info(source)
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f"Mod archive must be a regular file: {source.name}")
    if info.st_size > MAX_IMPORT_BYTES + (16 << 20):
        raise ValueError("Compressed archive exceeds the import size limit")

    name = _local_source_name(source.stem)
    with tempfile.TemporaryDirectory(prefix="dirttown-archive-") as directory:
        snapshot = Path(directory) / f"{name}.zip"
        flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
        with os.fdopen(os.open(source, flags), "rb") as stream, \
                snapshot.open("xb") as output, tempfile.TemporaryFile() as errors:
            opened = os.fstat(stream.fileno())
            if not stat.S_ISREG(opened.st_mode) or not os.path.samestat(info, opened):
                raise ValueError(f"Import source changed while opening: {source.name}")
            if (opened.st_size, opened.st_mtime_ns, opened.st_ctime_ns) != (
                info.st_size, info.st_mtime_ns, info.st_ctime_ns
            ):
                raise ValueError(f"Import source changed while opening: {source.name}")
            try:
                result = subprocess.run(
                    [*_archive_reader_command(), suffix, str(MAX_IMPORT_BYTES), str(MAX_IMPORT_FILES)],
                    stdin=stream, stdout=output, stderr=errors, timeout=90,
                )
            except subprocess.TimeoutExpired as error:
                raise ValueError("Archive decoding exceeded the time limit") from error
            checked = os.fstat(stream.fileno())
            if (checked.st_size, checked.st_mtime_ns, checked.st_ctime_ns) != (
                opened.st_size, opened.st_mtime_ns, opened.st_ctime_ns
            ):
                raise ValueError(f"Import source changed while reading: {source.name}")
            if result.returncode:
                errors.seek(0)
                detail = errors.readline(512).decode("utf-8", errors="replace").strip()
                detail = "".join(char for char in detail if char.isprintable())
                raise ValueError(f"Cannot decode {source.name}. {detail or 'The archive reader stopped.'}")
        try:
            with zipfile.ZipFile(snapshot) as archive:
                _require_single_mod_direct_archive(archive)
        except zipfile.BadZipFile as error:
            raise ValueError("The archive reader produced an invalid ZIP") from error
        yield snapshot


def _walk_local_source(source: Path, loose_dll: bool) -> Iterator[tuple[Path, str, os.stat_result]]:
    if loose_dll:
        yield source, _local_source_name(source.name), _local_source_info(source)
        return

    def raise_walk_error(error: OSError) -> None:
        raise error

    count = 0
    for folder, dirs, files in os.walk(source, onerror=raise_walk_error):
        parent = Path(folder)
        _local_source_info(parent)
        names: set[str] = set()
        dirs.sort()
        for name in (*dirs, *sorted(files)):
            path = parent / _local_source_name(name)
            key = name.casefold()
            if key in names:
                raise ValueError(f"Conflicting case-insensitive import paths in {parent.name}: {name}")
            names.add(key)
            count += 1
            if count > MAX_IMPORT_FILES:
                raise ValueError("Folder file count is too large")
            info = _local_source_info(path)
            if stat.S_ISREG(info.st_mode):
                yield path, path.relative_to(source).as_posix(), info


def import_mod_source(
    source: Path,
    data_dir: Path,
    *,
    confirm_dlls: Callable[[list[UntrustedDllEntry], bool], bool] | None = None,
    allow_chainload_override: bool = False,
    _commit_inbox: _InboxCommit | None = None,
) -> ModPackage:
    """Import an archive or snapshot local files through shared classification and trust checks."""
    source = source.expanduser()
    is_folder = source.is_dir()
    suffix = source.suffix.lower()
    inbox_options = {"_commit_inbox": _commit_inbox} if _commit_inbox is not None else {}
    if not is_folder and suffix != ".dll":
        with open_mod_archive_as_zip(source) as snapshot:
            return import_mod_zip(snapshot, data_dir, confirm_dlls=confirm_dlls,
                                  allow_chainload_override=allow_chainload_override,
                                  _source_name=source.name if suffix in DIRECT_ARCHIVE_SUFFIXES else None,
                                  **inbox_options)

    _local_source_info(source)
    source = source.absolute()
    loose_dll = not is_folder
    if loose_dll and confirm_dlls is None and not allow_chainload_override:
        raise ValueError("A loose DLL needs explicit approval before it can be imported for chainloading.")

    name = _local_source_name(source.stem if loose_dll else source.name)
    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
    with tempfile.TemporaryDirectory(prefix="dirttown-import-") as temp:
        snapshot = Path(temp) / f"{name}.zip"
        total = 0
        with zipfile.ZipFile(snapshot, "w") as archive:
            for path, rel, info in _walk_local_source(source, loose_dll):
                total += info.st_size
                if total > MAX_IMPORT_BYTES:
                    raise ValueError("Local mod exceeds maximum import size limit")
                with os.fdopen(os.open(path, flags), "rb") as stream:
                    opened = os.fstat(stream.fileno())
                    if not stat.S_ISREG(opened.st_mode) or not os.path.samestat(info, opened):
                        raise ValueError(f"Import source changed while reading: {rel}")
                    with archive.open(rel, "w") as member:
                        remaining = info.st_size
                        while remaining:
                            chunk = stream.read(min(remaining, 1 << 20))
                            if not chunk:
                                break
                            member.write(chunk)
                            remaining -= len(chunk)
                    if remaining or stream.read(1) or os.fstat(stream.fileno()).st_mtime_ns != info.st_mtime_ns:
                        raise ValueError(f"Import source changed while reading: {rel}")

        def confirm_source(entries: list[UntrustedDllEntry], override: bool) -> bool:
            return confirm_dlls is not None and confirm_dlls(
                [replace(entry, source=source.name) for entry in entries], override,
            )

        return import_mod_zip(snapshot, data_dir, confirm_dlls=confirm_source if confirm_dlls else None,
                              allow_chainload_override=allow_chainload_override, _loose_dll=loose_dll,
                              **inbox_options)


def import_foreign_dll_from_game(game_dir: Path, data_dir: Path, dll_name: str = HOST_DLL_NAME) -> ModPackage:
    """Import an existing unmanaged foreign version.dll or winmm.dll from game_dir into a managed mod."""
    from library import install_imported_package

    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    norm_name = dll_name.strip()
    low = norm_name.lower()
    if low in (HOST_DLL_NAME, PRESERVED_FOREIGN_HOST_NAME):
        kind = "proxy_version"
        stored_dll_name = HOST_DLL_NAME
    elif low == WINMM_DLL_NAME:
        kind = "proxy_winmm"
        stored_dll_name = WINMM_DLL_NAME
    else:
        raise ValueError(f"Only {HOST_DLL_NAME} or {WINMM_DLL_NAME} can be imported directly from the game folder: {dll_name!r}")

    src = game_dir / norm_name
    if not src.is_file() or src.is_symlink():
        raise ValueError(f"Foreign DLL not found in game folder: {src}")
    verify_win64_dll(src)
    if kind == "proxy_version" and is_our_runtime_host_dll(src):
        raise ValueError(
            f"{norm_name} is Dirt Town Native Mod Loader's own runtime host and is deployed automatically; "
            "do not import or chainload it as a third-party mod."
        )
    dll_bytes = src.read_bytes()
    dll_sha = sha256_bytes(dll_bytes)

    mods_root = data_dir / "mods"
    mods_root.mkdir(parents=True, exist_ok=True)
    with operation_lock(data_dir):
        with tempfile.TemporaryDirectory(prefix=".import-dll-", dir=mods_root) as td:
            staged = Path(td) / "pkg"
            staged.mkdir()
            (staged / stored_dll_name).write_bytes(dll_bytes)

            if kind == "proxy_version":
                foreign_kind, ver_marker = _inspect_foreign_host_dll(staged / stored_dll_name)
                if foreign_kind == "modloader-api":
                    mod_id = "community-modloader"
                    name = "Community Mod Loader (version.dll)"
                else:
                    mod_id = "foreign-version-proxy"
                    name = "Third-Party version.dll Proxy"
                _write_pkg_meta(staged, {
                    "schema": 1,
                    "id": mod_id,
                    "name": name,
                    "version": ver_marker or "1.0.0",
                    "summary": f"Imported third-party {HOST_DLL_NAME} ({foreign_kind}) for managed chainloading.",
                    "author": "",
                    "kind": "proxy_version",
                    "source_format": "proxy_version_dll",
                    "default_priority": 65,
                    "requires": [],
                    "conflicts": [],
                    "allow_unknown_build": True,
                    "deploy_meta": {
                        "dll_rel": stored_dll_name,
                        "foreign_kind": foreign_kind or "foreign-version-dll",
                        "has_modloader_api": foreign_kind == "modloader-api",
                        "loader_version_marker": ver_marker or "",
                        "dll_sha256": dll_sha,
                        "imported_from_game": True,
                    },
                })
            else:
                mod_id = "foreign-winmm-proxy"
                companions: list[str] = []
                mod_tools_src = game_dir / "mod_tools"
                if mod_tools_src.is_dir() and not mod_tools_src.is_symlink():
                    copied_bytes = 0
                    for p in sorted(mod_tools_src.rglob("*")):
                        if p.is_symlink() or not p.is_file():
                            continue
                        sz = p.stat().st_size
                        if copied_bytes + sz > (32 << 20):
                            break
                        rel = PurePosixPath("mod_tools") / PurePosixPath(p.relative_to(mod_tools_src).as_posix())
                        dst_p = staged / rel
                        dst_p.parent.mkdir(parents=True, exist_ok=True)
                        dst_p.write_bytes(p.read_bytes())
                        copied_bytes += sz
                        companions.append(rel.as_posix())
                _write_pkg_meta(staged, {
                    "schema": 1,
                    "id": mod_id,
                    "name": "Third-Party winmm.dll Proxy",
                    "version": "1.0.0",
                    "summary": f"Imported third-party {WINMM_DLL_NAME} proxy" + (
                        f" with {len(companions)} companion file(s)." if companions else "."
                    ),
                    "author": "",
                    "kind": "proxy_winmm",
                    "source_format": "proxy_winmm_dll",
                    "default_priority": 60,
                    "requires": [],
                    "conflicts": [],
                    "allow_unknown_build": True,
                    "deploy_meta": {
                        "dll_rel": stored_dll_name,
                        "companion_files": sorted(companions),
                        "dll_sha256": dll_sha,
                        "imported_from_game": True,
                    },
                })

            pkg = load_pkg_metadata(staged)
            return install_imported_package(pkg, mods_root / pkg.id)


def _check_stock_files(
    game_dir: Path,
    stock_files: dict[str, str],
    *,
    prev_stock_fps: dict[str, Any] | None = None,
    out_stock_fps: dict[str, list[Any]] | None = None,
    known_hashes: dict[str, str] | None = None,
    out_digests: dict[str, str] | None = None,
    now_ns: int | None = None,
    full_verify: bool = False,
) -> list[str]:
    bad: list[str] = []
    eff_now = time.time_ns() if now_ns is None else now_ns
    for name, digest in stock_files.items():
        target = game_dir / name
        try:
            st = os.lstat(target)
        except OSError:
            bad.append(name)
            continue
        if stat.S_ISLNK(st.st_mode) or not stat.S_ISREG(st.st_mode):
            bad.append(name)
            continue
        if known_hashes is not None and name in known_hashes:
            actual = known_hashes[name]
        else:
            actual = _resolve_stock_file_sha256(
                target,
                name,
                prev_stock_fps,
                out_stock_fps,
                now_ns=eff_now,
                full_verify=full_verify,
                st=st,
            )
        if out_digests is not None:
            out_digests[name] = actual
        if actual != digest:
            bad.append(name)
    return bad


@dataclass(frozen=True)
class _InstalledModRelations:
    requires: tuple[str, ...] = ()
    conflicts: tuple[str, ...] = ()
    version: tuple[int, int, int] | None = None
    version_floors: tuple[tuple[str, str], ...] = ()
    has_plugin: bool = False
    valid: bool = True
    provides_services: tuple[tuple[str, int], ...] = ()
    requires_services: tuple[tuple[str, str, int], ...] = ()


def _read_installed_mod_manifest_relations(
    game_dir: Path,
    mod_id: str,
    preferred_roots: tuple[str, ...] = (NATIVE_ISOLATED_MODS_DIR, "mods"),
) -> _InstalledModRelations:
    """Read dependency facts from the installed manifest, independent of the library."""
    if not HOST_SAFE_ID_RE.fullmatch(mod_id) or ".." in mod_id:
        return _InstalledModRelations(valid=False)
    for root_name in preferred_roots:
        mpath = game_dir / root_name / mod_id / "mod.json"
        if mpath.is_file() and not mpath.is_symlink():
            try:
                raw_m = parse_native_manifest_json(mpath.read_text(encoding="utf-8"), mpath)
                reqs = tuple(r for r in raw_m.get("requires", []) if isinstance(r, str))
                confs = tuple(c for c in raw_m.get("conflicts", []) if isinstance(c, str))
                declared_requires = [dep for dep in raw_m.get("requires", []) if dep != mod_id]
                floors = ()
                if "requires_versions" in raw_m:
                    floors = parse_requirement_versions(raw_m["requires_versions"], declared_requires, str(mpath))
                provided, required = parse_service_declarations(raw_m, declared_requires, str(mpath))
                plugin = raw_m.get("plugin")
                return _InstalledModRelations(
                    requires=reqs, conflicts=confs, version=parse_native_version(raw_m.get("version")),
                    version_floors=floors, has_plugin=isinstance(plugin, dict) and bool(plugin.get("dll")),
                    provides_services=provided, requires_services=required,
                )
            except (OSError, ValueError, TypeError):
                return _InstalledModRelations(valid=False)
    return _InstalledModRelations()



def _installed_native_manifest_ids(game_dir: Path) -> tuple[str, ...]:
    """Find native manifest candidates on disk; neither configure nor claim runtime activation."""
    found: dict[str, str] = {}
    for root_name in (NATIVE_ISOLATED_MODS_DIR, "mods"):
        root = game_dir / root_name
        try:
            if not stat.S_ISDIR(_local_source_info(root).st_mode):
                continue
            children = sorted(root.iterdir(), key=lambda path: (path.name.casefold(), path.name))
        except (OSError, ValueError):
            continue
        for child in children:
            mod_id = child.name
            if not HOST_SAFE_ID_RE.fullmatch(mod_id) or ".." in mod_id or mod_id.casefold() in found:
                continue
            try:
                if not stat.S_ISDIR(_local_source_info(child).st_mode):
                    continue
                manifest_path = child / "mod.json"
                raw = _read_host_config(manifest_path, HOST_CONFIG_MAX_BYTES)
                if not raw:
                    continue
                manifest = parse_native_manifest_json(raw.decode("utf-8"), manifest_path)
                plugin = manifest.get("plugin")
                if isinstance(plugin, dict) and isinstance(plugin.get("dll"), str) and plugin["dll"]:
                    found[mod_id.casefold()] = mod_id
            except (OSError, ValueError):
                continue
    return tuple(found[key] for key in sorted(found))


def _installed_requirements_met(
    mod: _InstalledModRelations, selected: set[str], relations: dict[str, _InstalledModRelations],
) -> bool:
    if not mod.valid or not selected.issuperset(mod.requires):
        return False
    if any(not relations[dep].has_plugin or _below_minimum_version(relations[dep].version, floor)
           for dep, floor in mod.version_floors):
        return False
    return all(dict(relations[provider].provides_services).get(name, 0) >= minimum
               for provider, name, minimum in mod.requires_services)


def _preserved_ui_preferences(game_dir: Path) -> list[str]:
    cfg = game_dir / CONFIG_FILENAME
    base = cfg.read_bytes() if cfg.is_file() and not cfg.is_symlink() else b""
    ui = _parse_toml_tolerant(base.decode("utf-8", errors="replace")).get("ui", {})
    ui = dict(ui) if isinstance(ui, dict) else {}
    overlay = game_dir / INGAME_CONFIG_FILENAME
    if overlay.is_file() and not overlay.is_symlink() and overlay.stat().st_size < INGAME_CONFIG_MAX_BYTES:
        text = overlay.read_text(encoding="utf-8", errors="replace")
        header, _, body = text.partition("\n")
        if header == INGAME_HEADER + sha256_bytes(base):
            override = _parse_toml_tolerant(body).get("ui", {})
            if isinstance(override, dict):
                ui.update(override)
    lines = []
    for key in ("mods_menu", "hotkey", "suppress_trust_warning"):
        value = ui.get(key)
        if key == "hotkey" and isinstance(value, str) and value.lower() in ("auto", "f6", "f7", "f8", "none", "off", "disabled"):
            lines.append(f'{key} = "{value.lower()}"')
        elif key != "hotkey" and isinstance(value, bool):
            lines.append(f"{key} = {str(value).lower()}")
    return lines


def _read_host_config(path: Path, capacity: int) -> bytes | None:
    try:
        if not os.path.lexists(path):
            return b""
        with _read_file(path) as stream:
            raw = stream.read(capacity - 1)
        return raw if len(raw) < capacity - 1 else None
    except (OSError, ValueError):
        return None


def _matching_ingame_config(game_dir: Path, base_config: bytes | None) -> str:
    if base_config is None:
        return ""
    raw = _read_host_config(game_dir / INGAME_CONFIG_FILENAME, INGAME_CONFIG_MAX_BYTES)
    if not raw:
        return ""
    header, _, body = raw.partition(b"\n")
    if header.rstrip(b"\r") != (INGAME_HEADER + sha256_bytes(base_config)).encode("ascii"):
        return ""
    try:
        return body.decode("utf-8")
    except UnicodeDecodeError:
        return ""


def saved_ingame_choices(game_dir: Path) -> dict[str, bool]:
    """Read the choices for this deployment, ignoring a previous game's stale or conflicting overlay."""
    base = _read_host_config(game_dir / CONFIG_FILENAME, HOST_CONFIG_MAX_BYTES)
    return _saved_ingame_enabled(game_dir, _matching_ingame_config(game_dir, base))


def _saved_ingame_enabled(game_dir: Path, ingame_config: str) -> dict[str, bool]:
    section, _, choices = ingame_config.partition("\n")
    if section.rstrip("\r") != "[enabled]":
        return {}
    enabled: dict[str, bool] = {}
    for line in choices.splitlines():
        if not line.strip():
            continue
        if line in ("[chainload]", "[chainload_disabled]", "[chainload_mods_dir]", "[ui]"):
            break
        match = re.fullmatch(r'"([^"]+)" = (true|false)', line)
        if not match:
            return {}
        mod_id = match[1]
        if not HOST_SAFE_ID_RE.fullmatch(mod_id) or ".." in mod_id:
            return {}
        enabled[mod_id] = match[2] == "true"

    # Match host.cpp::apply_ingame_choices(): reject overlays that enable mutually conflicting mods.
    active_ids = {mid for mid, is_on in enabled.items() if is_on}
    if len(active_ids) >= 2:
        for mid in active_ids:
            relations = _read_installed_mod_manifest_relations(game_dir, mid)
            if any(cid != mid and cid in active_ids for cid in relations.conflicts):
                return {}
    return enabled


def _receipt_mod_ids(raw: Any) -> tuple[str, ...] | None:
    if not isinstance(raw, list) or any(not isinstance(item, str) or not ID_PATTERN.fullmatch(item) for item in raw):
        return None
    return tuple(dict.fromkeys(raw))


def _loadout_build(state: dict[str, Any]) -> str:
    build = state.get("build_id")
    return build if isinstance(build, str) and re.fullmatch(r"[0-9]{1,16}", build) else "unknown"


def _loadout_build_changed(state: dict[str, Any], exe_sha: str, detected_build: str | None) -> bool:
    if state.get("installer") != "dirt-town-native-mod-loader" or _receipt_mod_ids(state.get("enabled_mods")) is None:
        return False
    applied_sha = state.get("exe_sha256")
    if applied_sha is None:
        fingerprints = state.get("stock_fingerprints")
        fingerprint = fingerprints.get("dirttown.exe") if isinstance(fingerprints, dict) else None
        if isinstance(fingerprint, list) and len(fingerprint) == 4:
            applied_sha = fingerprint[3]
    if isinstance(applied_sha, str) and re.fullmatch(r"[0-9a-f]{64}", applied_sha):
        return applied_sha != exe_sha
    # An older receipt may have skipped recording the fingerprint of a freshly written executable.
    applied_build = _loadout_build(state)
    return (not state.get("survival_mode") and applied_build in {build for build, _ in KNOWN_STOCK_BUILDS.values()}
            and applied_build != detected_build)


def _latest_added_mods(old: dict[str, Any], enabled_ids: list[str], profile_dir: Path | None) -> list[str] | None:
    previous = _receipt_mod_ids(old.get("enabled_mods"))
    recorded_profile = old.get("profile_dir")
    recorded_identity = os.path.normcase(recorded_profile) if isinstance(recorded_profile, str) else None
    current_identity = os.path.normcase(str(profile_dir)) if profile_dir is not None else None
    if previous is None or recorded_identity != current_identity or old.get("installer") != "dirt-town-native-mod-loader":
        return None
    previous_ids = set(previous)
    if previous_ids != set(enabled_ids):
        return [mod_id for mod_id in enabled_ids if mod_id not in previous_ids]
    recent = _receipt_mod_ids(old.get("recently_added_mods"))
    if recent is not None:
        return [mod_id for mod_id in recent if mod_id in previous_ids]
    return None


def _installed_plugin_advice(game: Path, exe_sha: str) -> list[GameHealthIssue]:
    expanded = exe_sha in _EXPANDED_AVATAR_EXES
    issues = []
    for folder in ("mods", NATIVE_ISOLATED_MODS_DIR):
        for mod_id, filename in _INSTALLED_PLUGIN_FILES.items():
            rel = PurePosixPath(folder, mod_id, filename)
            try:
                size = _chainload_companion_source_info(game, rel).st_size
                if (size not in _HELD_DLLS and size not in _PROFILE_DLLS
                        and not (expanded and (size in _AVATAR_CRASH_DLLS or size in _RELEASE_ADVICE))):
                    continue
                digest = _file_digest(game / rel)
            except (OSError, ValueError):
                continue
            if digest == _HELD_DLLS.get(size):
                issues.append(GameHealthIssue("warn", "installed_plugin_held",
                                              f"Disable {mod_id}", f"{rel} · {_HELD_MESSAGE}"))
            elif digest == _PROFILE_DLLS.get(size):
                issues.append(GameHealthIssue("warn", "installed_profile_update",
                                              f"Update {mod_id} before playing", f"{rel} · {_PROFILE_UPDATE}"))
            elif expanded and digest == _AVATAR_CRASH_DLLS.get(size):
                issues.append(GameHealthIssue("warn", "installed_avatar_crash",
                                              f"Crash-prone {mod_id} installed", f"{rel} · {_AVATAR_UPDATE}"))
            elif expanded and size in _RELEASE_ADVICE and digest == _RELEASE_ADVICE[size][0]:
                issues.append(GameHealthIssue("warn", "installed_plugin_update",
                                              f"Update available for {mod_id}", f"{rel} · {_RELEASE_ADVICE[size][1]}"))
    return issues


def _dtml_file_digest(game_dir: Path, relative: PurePosixPath) -> str | None:
    if _chainload_destination_info(game_dir, relative) is None:
        return None
    return _file_digest(game_dir / relative)


def _dtml_updater_issue(game_dir: Path) -> GameHealthIssue | None:
    try:
        digest = _dtml_file_digest(game_dir, _DTML_UPDATE_DLL)
    except (OSError, ValueError):
        digest = ""
    if digest is None:
        return GameHealthIssue(
            severity="info",
            code="dtml_updater_missing",
            title="DTML 2.4.0 optional updater copy is missing",
            detail=f"Import the full upstream archive to install {_DTML_UPDATE_DLL}.",
        )
    if digest != _DTML_240_DLL_SHA256:
        return GameHealthIssue(
            severity="warn",
            code="dtml_updater_changed",
            title="DTML 2.4.0 updater copy differs from the reviewed archive",
            detail=(
                f"Check {_DTML_UPDATE_DLL}. The loader could not verify the expected bytes at that path. "
                "A newer local updater can change the DTML DLL during startup."
            ),
        )
    return None


def _dtml_startup_build_issue(exe_sha256: str) -> GameHealthIssue | None:
    if exe_sha256 == STOCK_EXE_27290801_SHA256:
        return None
    return GameHealthIssue(
        severity="info",
        code="dtml_startup_unverified",
        title="DTML 2.4.0 startup is unverified on this executable",
        detail=f"Standalone and chainloaded startup were verified on stock Staging {_DTML_STARTUP_VERIFIED_BUILD}.",
    )


def _has_external_mods_scanner(game_dir: Path) -> bool:
    return any(
        path.is_file() and not path.is_symlink()
        for path in (game_dir / "modloader_dt.exe", game_dir / "DirtTownLauncher.exe")
    )


def _requires_external_launcher(manifest: dict[str, Any]) -> bool:
    contract = manifest.get("compatibility")
    return isinstance(contract, dict) and any(
        field in contract for field in ("min_loader_version", "max_loader_version", "required_capabilities")
    )


def _community_loader_floor(value: object) -> str | None:
    if isinstance(value, str) and re.fullmatch(r"[0-9]{1,5}\.[0-9]{1,5}(?:\.[0-9]{1,5})?", value):
        return value
    return None


_GAME_COMMITS = {
    STOCK_EXE_27140130_SHA256: "32f1c090b71d",
    STOCK_EXE_SHA256: "9b728dc85f75",
    STOCK_EXE_27267753_SHA256: "48a77946f76f",
    STOCK_EXE_27700264_SHA256: "d92831bb5c11",
    STOCK_EXE_27634278_SHA256: "778e4f870e24",
    STOCK_EXE_27601761_SHA256: "c0b48cb517ec",
    STOCK_EXE_27535554_SHA256: "8bc760ee0dcf",
    STOCK_EXE_27489676_SHA256: "6b14b4017d86",
    STOCK_EXE_27427751_SHA256: "a6b08be93651",
    STOCK_EXE_27397682_SHA256: "2d4db417ddf2",
    STOCK_EXE_27366926_SHA256: "25c710534b58",
    STOCK_EXE_27314317_SHA256: "4b79ec0bbdee",
    STOCK_EXE_27290801_SHA256: "5c25db8fe242",
}


def _community_manifest(root: Path, path: PurePosixPath = PurePosixPath("mod.toml")) -> dict[str, Any]:
    info = _chainload_companion_source_info(root, path)
    if info.st_size > 1024 * 1024:
        raise ValueError("Community manifest exceeds 1 MiB.")
    return _parse_toml_tolerant((root / path).read_text(encoding="utf-8-sig"))


def _community_game_issue(value: object, exe_sha: str) -> str:
    if value is None or value == []:
        return ""
    games = value if isinstance(value, list) else [value]
    if len(games) > 64 or not all(isinstance(g, str) and re.fullmatch(r"any|[a-f0-9]{7,12}", g.lower()) for g in games):
        return "Cannot verify the game IDs declared in mod.toml."
    if any(g.lower() == "any" for g in games):
        return ""
    commit = _GAME_COMMITS.get(exe_sha)
    if not commit:
        return "Cannot verify the game requirement on an unknown executable."
    if any(commit.startswith(g.lower()) for g in games):
        return ""
    return f"Game {commit} is outside the mod.toml game list. Check for a compatible version."


def _shared_loader_access(
    known: Sequence[str], configured: Sequence[str], isolated: dict[str, str], external: bool,
) -> tuple[bool, bool]:
    redirected = {name.casefold() for name in isolated}
    shared = {name.casefold() for name in configured} - redirected
    return any(name.casefold() not in redirected for name in known), bool(shared or external)


def _community_preview(mod: ModPackage, exe_sha: str, expected_format: int | None,
                       reviewed: bool, other: bool) -> tuple[str, str]:
    try:
        candidates = _select_hybrid_official_payloads(mod, expected_format, [], verified=exe_sha in KNOWN_STOCK_BUILDS)
    except (OSError, ValueError, RecursionError) as error:
        return "Unverified", f"Cannot verify the official payload. {error}"
    if candidates and exe_sha in KNOWN_STOCK_BUILDS and expected_format in OFFICIAL_MOD_FORMATS:
        names = ", ".join(key for key, _ in candidates)
        problems = _community_loader_issues(
            mod.root_dir, mod.id, reviewed_provider=reviewed, other_provider=other, official=True, exe_sha=exe_sha,
        )
        detail = (f"Game format {expected_format} can install {names} in the selected profile. "
                  f"Community code is unverified. To omit it, use --official-only {mod.id} with Apply.")
        return "Official payload", " ".join([detail, *(problem.detail for problem in problems)])
    issues = _community_loader_issues(
        mod.root_dir, mod.id, reviewed_provider=reviewed, other_provider=other, official=False, exe_sha=exe_sha,
    )
    if issues:
        return "Unverified", " ".join(i.detail for i in issues)
    kinds = [label for key, label in (
        ("has_catalog", "catalog"), ("has_events", "events"), ("has_byte_patch", "byte patches"),
        ("has_code_dll", "native DLL"), ("has_luau", "Luau"),
    ) if mod.deploy_meta.get(key)]
    requirements = ", ".join(kinds) or "community content"
    provider = "DTML 2.4.0 selected" if reviewed else "Check the community loader"
    return "Unverified", f"{provider} for {requirements} in mods/{mod.id}/. Startup and hooks are unverified."


def _selected_dtml(mod: ModPackage) -> bool:
    try:
        rel = _chainload_companion_path(mod.deploy_meta.get("dll_rel"))
        _chainload_companion_source_info(mod.root_dir, rel)
        return _file_digest(mod.root_dir / rel) == _DTML_240_DLL_SHA256
    except (ValueError, OSError):
        return False


def _community_loader_issues(
    root: Path, mod_id: str, *, reviewed_provider: bool, other_provider: bool, official: bool, exe_sha: str,
) -> list[GameHealthIssue]:
    try:
        manifest = _community_manifest(root)
    except (OSError, ValueError, RecursionError):
        return [GameHealthIssue("warn", "community_manifest_invalid", f"Cannot verify {mod_id}",
                               "Check that mod.toml is readable, safe and within 1 MiB.")]
    floor = _community_loader_floor(manifest.get("loader"))
    issues: list[GameHealthIssue] = []

    def warn(code: str, detail: str) -> None:
        issues.append(GameHealthIssue("warn", code, f"{mod_id} needs a community loader", detail))

    if manifest.get("enabled") is False:
        warn("community_disabled", "The package has enabled = false in mod.toml.")
        return issues

    if _requires_external_launcher(manifest):
        warn("community_external_launcher", "An external launcher contract cannot be satisfied by a chainloaded proxy.")
        return issues

    if official:
        # A matching machine pack can replace a legacy catalog, never a script or DLL.
        try:
            extra = bool(manifest.get("events") or manifest.get("byte_patch")) or any(
                Path(name).suffix.lower() in {".dll", ".luau", ".lua"} and name.split("/")[0].casefold() != "official"
                for _, name, _ in _walk_local_source(root, False)
            )
        except (ValueError, OSError):
            warn("community_files_invalid", "Cannot check the additional community files.")
            return issues
        if not extra:
            return issues
        warn("community_partial", "The official payload covers game content only. Community code may be skipped.")

    if problem := _community_game_issue(manifest.get("game"), exe_sha):
        warn("community_game", problem)
    if "loader" in manifest and floor is None:
        warn("community_loader_invalid", "Cannot verify the loader version declared in mod.toml.")
    if "loader" not in manifest and not reviewed_provider:
        if other_provider:
            warn("community_loader_unverified", f"Verify that the configured loader scans mods/{mod_id}/.")
        else:
            warn("community_loader_missing", f"No community loader configured for mods/{mod_id}/.")
    if floor:
        version = tuple(int(part) for part in floor.split("."))
        if reviewed_provider:
            if version > (2, 4, 0):
                warn("community_loader_old", f"mod.toml requires loader {floor} or newer. Configured DTML is 2.4.0.")
        elif other_provider:
            warn("community_loader_unverified", f"Verify that the configured loader supports {floor} and scans mods/{mod_id}/.")
        else:
            warn("community_loader_missing", f"No community loader configured for mods/{mod_id}/. The package requests loader {floor} or newer.")

    needs = manifest.get("needs", [])
    if not isinstance(needs, list) or len(needs) > 256:
        warn("community_needs_invalid", "Cannot verify the required file list in mod.toml.")
        return issues
    base = PurePosixPath("override") if os.path.lexists(root / "override") else PurePosixPath()
    for item in needs:
        try:
            if not isinstance(item, str) or len(item) > 512:
                raise ValueError
            rel = _chainload_companion_path(item.replace("\\", "/"))
        except ValueError:
            warn("community_needs_invalid", "Unsafe or invalid required file path in mod.toml.")
            break
        try:
            _chainload_companion_source_info(root, base / rel)
        except ValueError:
            warn("community_file_missing", f"Required file {base / rel} is missing or unsafe. Check the original package.")
            break
    return issues


def _inspect_dtml_deployment(
    game_dir: Path, meta: dict[str, Any], configured: tuple[str, ...],
    disabled: frozenset[str], host_confirmed: bool, root_sha256: str | None, exe_sha256: str,
    isolated: dict[str, str], profile: Path | None,
) -> list[GameHealthIssue]:
    primary_digests = _recorded_file_digests(meta, "proxy_version_alias_sha256")
    recorded = {
        alias.casefold(): alias for alias in _recorded_proxy_version_aliases(meta)
        if primary_digests.get(alias) == _DTML_240_DLL_SHA256
    }
    backup = meta.get("preserved_foreign_host")
    if (backup in (PRESERVED_FOREIGN_HOST_NAME, RESTORE_ONLY_FOREIGN_HOST_NAME)
            and meta.get("preserved_foreign_host_sha256") == _DTML_240_DLL_SHA256):
        recorded[backup] = backup

    configured_paths = {name.casefold(): name for name in configured}
    active = [HOST_DLL_NAME] if root_sha256 == _DTML_240_DLL_SHA256 else []
    changed: list[str] = []
    inactive: list[str] = []
    candidates = {**{name: name for name in sorted(disabled)}, **recorded, **configured_paths}
    for key, name in candidates.items():
        try:
            digest = _dtml_file_digest(game_dir, PurePosixPath(name))
        except (OSError, ValueError):
            digest = None
        if host_confirmed and key in configured_paths:
            if digest == _DTML_240_DLL_SHA256:
                active.append(name)
            elif key in recorded:
                changed.append(name)
        elif digest == _DTML_240_DLL_SHA256:
            inactive.append(name)

    issues: list[GameHealthIssue] = []
    if changed:
        issues.append(GameHealthIssue(
            severity="warn",
            code="dtml_chainload_changed",
            title="Configured DTML 2.4.0 DLL is missing or changed",
            detail=f"Check {', '.join(changed)} against the recorded deployment before launching.",
        ))
    if inactive:
        issues.append(GameHealthIssue(
            severity="info",
            code="dtml_chainload_inactive",
            title="A DTML 2.4.0 copy is outside the launch configuration",
            detail=f"Inactive files in the game folder include {', '.join(inactive)}.",
        ))
    if len(active) > 1:
        issues.append(GameHealthIssue(
            severity="warn",
            code="dtml_chainload_duplicate",
            title="DTML 2.4.0 is configured more than once",
            detail=f"Keep one source enabled. Configured copies include {', '.join(active)}.",
        ))
    managed = meta.get("managed_community_mods")
    official = meta.get("community_official_providers") if meta.get("exe_sha256") == exe_sha256 else None
    only = _receipt_mod_ids(meta.get("official_only", [])) or ()
    for key in only:
        if not _installed_official_route(meta, profile, key, exe_sha256):
            issues.append(GameHealthIssue("warn", "community_official_missing", f"Check {key}",
                                          "Reapply matching official content with --official-only."))
    if isinstance(managed, list):
        reviewed, other_provider = _shared_loader_access(
            active, configured if host_confirmed else (), isolated if host_confirmed else {},
            bool((root_sha256 and not host_confirmed) or _has_external_mods_scanner(game_dir)),
        )
        for mod_id in managed:
            if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id):
                continue
            try:
                _chainload_companion_source_info(game_dir, PurePosixPath("mods", mod_id, "mod.toml"))
            except (OSError, ValueError):
                issues.append(GameHealthIssue("warn", "community_manifest_invalid", f"Cannot verify {mod_id}",
                                              "The installed community manifest is missing or unsafe."))
                continue
            has_content = isinstance(official, list) and mod_id in official
            if has_content and not _installed_official_route(meta, profile, mod_id, exe_sha256):
                issues.append(GameHealthIssue("warn", "community_official_missing", f"Check {mod_id}",
                                              "Reapply the matching official payload to the selected profile."))
                has_content = False
            issues.extend(_community_loader_issues(
                game_dir / "mods" / mod_id, mod_id, reviewed_provider=reviewed,
                other_provider=other_provider, official=has_content, exe_sha=exe_sha256,
            ))
    if active:
        issues.extend(
            issue for issue in (_dtml_updater_issue(game_dir), _dtml_startup_build_issue(exe_sha256))
            if issue is not None
        )
    return issues


def inspect_game(
    game_dir: Path,
    kit_dir: Path,
    loader_dir: Path,
    check_all_files: bool = False,
    profile_dir: Path | None = None,
    *,
    data_dir: Path | None = None,
    full_verify: bool = False,
) -> GameStatus:
    """Inspect a Dirt Town Steam installation, branch/profile, runtime host, mods, and health."""
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file() or exe.is_symlink():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    eff_full_verify = bool(full_verify or check_all_files)
    if not eff_full_verify and data_dir is not None:
        _ensure_persistent_hash_cache_loaded(data_dir)
    exe_hash = cached_sha256_file(exe, full_verify=eff_full_verify)
    detected_build, manifest_name = detect_stock_build(exe_hash, loader_dir)
    is_stock = detected_build is not None
    build_id = detected_build or "unknown"

    steam_branch, steam_manifest_build = steam.detect_steam_branch(game_dir)
    resolved_profile: Path | None = None
    discovered_profiles: list[Path] = []
    if profile_dir is not None:
        raw_profile = profile_dir.expanduser()
        if saves._is_plain_directory(raw_profile):
            resolved_profile = raw_profile.resolve()
    else:
        discovered_profiles = steam.discover_profile_dirs(game_dir)
        if discovered_profiles:
            resolved_profile = discovered_profiles[0]

    active: list[str] = []
    active_non_native: list[str] = []
    base_config = _read_host_config(game_dir / CONFIG_FILENAME, HOST_CONFIG_MAX_BYTES)
    ingame_config = _matching_ingame_config(game_dir, base_config)
    managed_mods: list[str] = []
    managed_community_mods: list[str] = []
    managed_winmm_files: list[str] = []
    state_host_sha: str | None = None
    state_chainloads: list[str] = []
    preserved_foreign: str | None = None
    native_mods_dir_name = "mods"
    state_path = game_dir / STATE_FILENAME
    meta = {}
    if state_path.is_file() and not state_path.is_symlink():
        try:
            parsed = json.loads(state_path.read_text(encoding="utf-8"))
            meta = parsed if isinstance(parsed, dict) else {}
            active = list(meta.get("enabled_mods", []))
            active_non_native = [m for m in meta.get("enabled_non_native", []) if isinstance(m, str)]
            managed_mods = list(meta.get("managed_mods", active))
            managed_community_mods = [m for m in meta.get("managed_community_mods", []) if isinstance(m, str)]
            managed_winmm_files = [f for f in meta.get("managed_winmm_files", []) if isinstance(f, str)]
            state_host_sha = meta.get("host_sha256")
            state_chainloads = [c for c in meta.get("chainload_dlls", []) if isinstance(c, str)]
            nmd = meta.get("native_mods_dir")
            if nmd in ("mods", NATIVE_ISOLATED_MODS_DIR):
                native_mods_dir_name = nmd
            pf = meta.get("preserved_foreign_host")
            if pf in (PRESERVED_FOREIGN_HOST_NAME, RESTORE_ONLY_FOREIGN_HOST_NAME) and os.path.lexists(game_dir / pf):
                preserved_foreign = pf
            if profile_dir is None and isinstance(meta.get("profile_dir"), str) and meta["profile_dir"]:
                raw_saved = Path(meta["profile_dir"]).expanduser()
                if saves._is_plain_directory(raw_saved):
                    saved_resolved = raw_saved.resolve()
                    if saved_resolved in discovered_profiles or resolved_profile is None:
                        resolved_profile = saved_resolved
            overrides = _saved_ingame_enabled(game_dir, ingame_config)
            if overrides:
                non_native_set = set(active_non_native)
                baseline_native = {m for m in active if m not in non_native_set}
                active_native = [
                    mod_id for mod_id in managed_mods
                    if mod_id not in non_native_set and overrides.get(mod_id, mod_id in baseline_native)
                ]
                # Cross-domain consistency: validate symmetric conflicts and transitive requires
                # across merged in-game choices so inspect_game() matches host startup resolution.
                roots_order = (native_mods_dir_name, NATIVE_ISOLATED_MODS_DIR, "mods")
                relations = {mid: _read_installed_mod_manifest_relations(game_dir, mid, roots_order)
                             for mid in active_native}
                has_conflict = any(
                    (b in relations[a].conflicts or a in relations[b].conflicts)
                    for idx, a in enumerate(active_native)
                    for b in active_native[idx + 1:]
                )
                if has_conflict:
                    active_native = [mid for mid in active if mid not in non_native_set]
                    relations = {mid: _read_installed_mod_manifest_relations(game_dir, mid, roots_order)
                                 for mid in active_native}
                active_set = set(active_native)
                changed = True
                while changed:
                    changed = False
                    for mid in list(active_set):
                        if not _installed_requirements_met(relations[mid], active_set, relations):
                            active_set.remove(mid)
                            changed = True
                active = [mid for mid in active_native if mid in active_set] + [
                    mid for mid in active_non_native if mid not in active_set
                ]
        except (OSError, json.JSONDecodeError):
            pass

    installed_host = game_dir / HOST_DLL_NAME
    host_present = installed_host.is_file() and not installed_host.is_symlink()
    bundled_host = find_host_dll(kit_dir, loader_dir)
    foreign_host = False
    foreign_host_kind: str | None = None
    host_installed = False
    host_current = False
    host_confirmed = False
    installed_sha = None
    if host_present:
        installed_sha = cached_sha256_file(installed_host, full_verify=eff_full_verify)
        bundled_sha = cached_sha256_file(bundled_host, full_verify=eff_full_verify) if bundled_host is not None else None
        if installed_sha == _DTML_240_DLL_SHA256:
            foreign_host = True
            foreign_host_kind = "modloader-api"
        elif bundled_sha is not None and installed_sha == bundled_sha:
            host_installed = True
            host_current = True
            host_confirmed = True
        elif state_host_sha is not None and installed_sha == state_host_sha:
            host_installed = True
            host_current = bundled_sha is None
            host_confirmed = True
        elif is_our_runtime_host_dll(installed_host):
            host_installed = True
            host_current = bundled_sha is None
            host_confirmed = True
        elif bundled_sha is None and state_host_sha is None:
            host_installed = True
            host_current = True
        else:
            foreign_host = True
            foreign_host_kind, _ = _inspect_foreign_host_dll(installed_host)

    # The host starts a fresh section parser for the hash-matched overlay.
    launch_config = (base_config or b"").decode("utf-8", errors="replace") + "\n[enabled]\n" + ingame_config
    chainloads, disabled_cl, auto_cl = parse_chainload_toml_ex(launch_config)
    chainloads = _discover_auto_chainloads(game_dir, chainloads, disabled_cl, auto_discover=auto_cl)
    chainload_mods_dirs_map = parse_chainload_mods_dir_toml(launch_config)

    data_pack_modified = False
    missing: list[str] = []
    if manifest_name is not None:
        stock_manifest = load_stock_manifest(loader_dir, manifest_name)
        dp_expected = stock_manifest.get("data.pack")
        dp_path = game_dir / "data.pack"
        if dp_expected and dp_path.is_file() and not dp_path.is_symlink():
            data_pack_modified = cached_sha256_file(dp_path, full_verify=eff_full_verify) != dp_expected
        if check_all_files:
            missing = _check_stock_files(game_dir, stock_manifest, full_verify=True)
    elif check_all_files:
        missing = _check_stock_files(game_dir, load_stock_manifest(loader_dir, STOCK_MANIFEST), full_verify=True)

    if not eff_full_verify and data_dir is not None:
        try:
            save_persistent_hash_cache(data_dir)
        except (OSError, ValueError):
            pass

    all_managed_in_mods = set(managed_mods) | set(managed_community_mods)
    has_managed_winmm = any(f.lower() == WINMM_DLL_NAME for f in managed_winmm_files)
    third_party = detect_third_party_items(game_dir, all_managed_in_mods, managed_winmm=has_managed_winmm)

    # Build contextual install health & migration report.
    health_issues: list[GameHealthIssue] = []
    try:
        needs_recovery = pending_deployment(data_dir if data_dir is not None else default_data_dir(), game_dir)
    except (OSError, ValueError) as error:
        health_issues.append(GameHealthIssue(
            severity="error",
            code="invalid_apply_recovery_storage",
            title="Apply recovery storage is unavailable",
            detail=str(error),
            action="Check the selected loader data folder before changing this installation.",
        ))
        needs_recovery = False
    if needs_recovery:
        health_issues.append(GameHealthIssue(
            severity="error",
            code="pending_apply_recovery",
            title="Apply recovery data is present",
            detail="If Apply was interrupted, recover its recorded changes before applying or uninstalling mods.",
            action="Use recover-apply with this game and the affected profile paths.",
        ))
    elif _loadout_build_changed(meta, exe_hash, detected_build):
        health_issues.append(GameHealthIssue(
            severity="info",
            code="game_build_changed",
            title="Game executable changed since Apply",
            detail="Review the last applied loadout and its compatibility with the current game.",
            action="Open Review Loadout to prepare a selection with recent additions disabled.",
        ))
    known_build_ids = {b for b, _ in KNOWN_STOCK_BUILDS.values()}
    if not is_stock:
        if steam_manifest_build in known_build_ids:
            health_issues.append(GameHealthIssue(
                severity="error",
                code="modified_exe",
                title="dirttown.exe was modified on disk",
                detail=(
                    f"Steam manifest reports build {steam_manifest_build}, but dirttown.exe does not match "
                    "its stock SHA-256 (likely modified by a legacy disk patcher). Run 'Verify integrity of "
                    "game files' in Steam before enabling pinned native plugins."
                ),
                action="verify_steam_files",
            ))
        else:
            branch_desc = format_build_label(steam_manifest_build, steam_branch)
            exp_fmt = expected_official_format_for_build(steam_manifest_build, steam_branch)
            fmt_hint = (
                f" Staging 0.2.0 ({steam_manifest_build}) reads format = 2 official packs and rejects format = 1."
                if exp_fmt == 2
                else ""
            )
            health_issues.append(GameHealthIssue(
                severity="warn",
                code="unknown_build",
                title=f"Newer or unrecognized Dirt Town build ({branch_desc})",
                detail=(
                    "Pinned native plugins will be skipped safely in survival mode while official 0.2.0 mods, "
                    "maps, overlays, community mods, and chainloaded proxies continue working."
                    f"{fmt_hint} "
                    "If you previously used a disk patcher, verify game files in Steam."
                ),
                action="survival_mode",
            ))

    # Non-blocking Official 0.2.0 format compatibility guidance for installed profile mods.
    eff_build_for_fmt = build_id if is_stock else steam_manifest_build
    expected_off_fmt = expected_official_format_for_build(eff_build_for_fmt, steam_branch)
    if resolved_profile is not None and expected_off_fmt is not None:
        prof_mods_dir = resolved_profile / "mods"
        if prof_mods_dir.is_dir() and not prof_mods_dir.is_symlink():
            found_v1: list[str] = []
            found_v2: list[str] = []
            try:
                children = sorted(prof_mods_dir.iterdir(), key=lambda p: p.name.lower())
            except OSError:
                children = []
            for child in children:
                if not child.is_dir() or child.is_symlink():
                    continue
                mt_path = child / "mod.toml"
                if not mt_path.is_file() or mt_path.is_symlink():
                    continue
                try:
                    parsed = _parse_toml_tolerant(mt_path.read_text(encoding="utf-8", errors="replace"))
                except OSError:
                    continue
                fmt = _parse_official_format(parsed)
                if fmt == 1:
                    found_v1.append(child.name)
                elif fmt == 2:
                    found_v2.append(child.name)
            if expected_off_fmt == 0 and (found_v1 or found_v2):
                all_off = found_v1 + found_v2
                preview = ", ".join(all_off[:4]) + (f" (+{len(all_off) - 4} more)" if len(all_off) > 4 else "")
                health_issues.append(GameHealthIssue(
                    severity="info",
                    code="official_format_guidance",
                    title=f"Official 0.2.0 pack(s) inactive on {format_build_label(eff_build_for_fmt, steam_branch)}",
                    detail=(
                        f"Public 0.1.0 ({eff_build_for_fmt}) does not read official format = 1/2 packs in "
                        f"<profile>/mods/ ({preview}). Switch to Steam Staging 0.2.0 to load them."
                    ),
                    action="",
                ))
            elif expected_off_fmt == 2 and found_v1:
                preview = ", ".join(found_v1[:4]) + (f" (+{len(found_v1) - 4} more)" if len(found_v1) > 4 else "")
                health_issues.append(GameHealthIssue(
                    severity="info",
                    code="official_format_guidance",
                    title=f"Official format = 1 pack(s) incompatible with {format_build_label(eff_build_for_fmt, steam_branch)}",
                    detail=(
                        f"Staging 0.2.0 ({eff_build_for_fmt}) reads format = 2 and rejects format = 1 packs "
                        f"({preview}). Update those mods to format = 2."
                    ),
                    action="",
                ))
            elif expected_off_fmt == 1 and found_v2:
                preview = ", ".join(found_v2[:4]) + (f" (+{len(found_v2) - 4} more)" if len(found_v2) > 4 else "")
                health_issues.append(GameHealthIssue(
                    severity="info",
                    code="official_format_guidance",
                    title=f"Official format = 2 pack(s) require Staging {STAGING_BUILD_27267753}+",
                    detail=(
                        f"Detected {format_build_label(eff_build_for_fmt, steam_branch)} reads format = 1, "
                        f"while ({preview}) target format = 2 (Staging {STAGING_BUILD_27267753}+)."
                    ),
                    action="",
                ))

    if data_pack_modified:
        health_issues.append(GameHealthIssue(
            severity="info",
            code="modified_data_pack",
            title="Modified data.pack detected",
            detail=(
                "data.pack differs from stock (likely modified by another mod manager). "
                "Compatible with this loader; non-destructive overlays can replace disk patching."
            ),
            action="",
        ))

    if foreign_host:
        kind_desc = "DTML 2.4.0" if installed_sha == _DTML_240_DLL_SHA256 else foreign_host_kind or "foreign-version-dll"
        health_issues.append(GameHealthIssue(
            severity="warn",
            code="foreign_version_dll",
            title=f"Unmanaged third-party version.dll detected ({kind_desc})",
            detail=(
                "Import it to manage it as a library proxy, or use Apply to preserve the original DLL. "
                "Advanced controls whether the preserved copy loads."
            ),
            action="import_foreign_version_dll",
        ))
    health_issues.extend(_installed_plugin_advice(game_dir, exe_hash))
    health_issues.extend(_inspect_dtml_deployment(
        game_dir, meta, chainloads, disabled_cl, host_confirmed, installed_sha, exe_hash,
        chainload_mods_dirs_map, resolved_profile,
    ))

    self_chainload_names: list[str] = []
    for cand_name in ([preserved_foreign] if preserved_foreign else []) + list(chainloads):
        if not cand_name:
            continue
        if any(x.lower() == cand_name.lower() for x in self_chainload_names):
            continue
        try:
            cand_rel = _safe_relpath(cand_name)
        except ValueError:
            continue
        if is_our_runtime_host_dll(game_dir / cand_rel):
            self_chainload_names.append(cand_name)
    if self_chainload_names:
        joined = ", ".join(self_chainload_names)
        health_issues.append(GameHealthIssue(
            severity="warn",
            code="self_chainload_host",
            title=f"Duplicate runtime host in chainload ({joined})",
            detail=(
                "Another build of Dirt Town Native Mod Loader's own version.dll is configured for [chainload], "
                "which would bootstrap plugins twice. Click Apply to remove it automatically."
            ),
            action="",
        ))

    if WINMM_DLL_NAME in third_party:
        health_issues.append(GameHealthIssue(
            severity="info",
            code="coexisting_winmm",
            title="Coexisting unmanaged winmm.dll detected",
            detail=(
                "An unmanaged winmm.dll proxy is present beside dirttown.exe and will be left untouched "
                "(or import it into the loader for clean toggling)."
            ),
            action="import_foreign_winmm_dll",
        ))

    if "modloader_dt.exe" in third_party:
        health_issues.append(GameHealthIssue(
            severity="info",
            code="coexisting_modloader_dt",
            title="Coexisting modloader_dt.exe detected",
            detail=(
                "A separate custom launcher (modloader_dt.exe) was detected; native plugins will isolate "
                "into dt_mods/ automatically to avoid mods/ directory conflicts."
            ),
            action="",
        ))

    if "DirtTownLauncher.exe" in third_party:
        health_issues.append(GameHealthIssue(
            severity="warn",
            code="coexisting_dirttown_launcher",
            title="Coexisting DirtTownLauncher.exe detected",
            detail=(
                "Launching Dirt Town through DirtTownLauncher.exe can overwrite version.dll unless "
                "keep_installed_sideloader is enabled. Launch via Steam or this loader once chainloading is configured."
            ),
            action="",
        ))

    if "dxgi.dll" in third_party:
        health_issues.append(GameHealthIssue(
            severity="info",
            code="coexisting_dxgi",
            title="Coexisting dxgi.dll proxy detected",
            detail=(
                "A third-party dxgi.dll proxy is present beside dirttown.exe and coexists cleanly with "
                "this loader's version.dll host."
            ),
            action="",
        ))

    if "vrprobe.dll" in third_party:
        health_issues.append(GameHealthIssue(
            severity="info",
            code="coexisting_vr_shim",
            title="Coexisting VR shim detected (vrprobe.dll)",
            detail=(
                "An SDL3_DYNAMIC_API VR shim (vrprobe.dll) was detected alongside dirttown.exe. "
                "It coexists with version.dll; launch through your VR launcher or keep SDL3_DYNAMIC_API set."
            ),
            action="",
        ))

    has_cp_sideloader = (foreign_host_kind == "componentopierce-sideloader")
    chainload_kinds: dict[str, str | None] = {}
    for cand_name in ([preserved_foreign] if preserved_foreign else []) + list(chainloads):
        if not cand_name:
            continue
        low_cand = cand_name.lower()
        if low_cand in chainload_kinds:
            continue
        try:
            cand_rel = _safe_relpath(cand_name)
        except ValueError:
            continue
        ckind, _ = _inspect_foreign_host_dll(game_dir / cand_rel)
        chainload_kinds[low_cand] = ckind
        if ckind == "componentopierce-sideloader":
            has_cp_sideloader = True
    if has_cp_sideloader and data_pack_modified:
        health_issues.append(GameHealthIssue(
            severity="warn",
            code="componentopierce_requires_stock_datapack",
            title="Chainloaded sideloader requires unmodified stock data.pack",
            detail=(
                "A detected third-party sideloader checks the SHA-256 of data.pack on disk and refuses to load "
                "when data.pack has been modified. Restore stock data.pack via Steam verification and use "
                "non-destructive overlays instead."
            ),
            action="verify_steam_files",
        ))

    iso_lower_map = {k.lower(): (k, v) for k, v in chainload_mods_dirs_map.items()}
    mods_scanners = [
        name for name in chainloads
        if chainload_kinds.get(name.lower()) in ("modloader-api", "componentopierce-sideloader")
    ]
    unisolated_scanners = [name for name in mods_scanners if name.lower() not in iso_lower_map]
    if len(unisolated_scanners) >= 2:
        joined_scanners = ", ".join(unisolated_scanners[:4])
        health_issues.append(GameHealthIssue(
            severity="info",
            code="multi_loader_mods_collision",
            title=f"Multiple mods/-scanning chainload loaders share mods/ ({len(unisolated_scanners)})",
            detail=(
                f"{joined_scanners} all scan <game_dir>/mods/. Configure opt-in per-DLL IAT mods/ isolation "
                "([chainload_mods_dir] / --chainload-mods-dir) for EP-hooking loaders (such as "
                "componentopierce-sideloader) while keeping DllMain-sync loaders on default mods/."
            ),
            action="",
        ))
    for iso_low, (iso_dll, iso_dir) in sorted(iso_lower_map.items()):
        if chainload_kinds.get(iso_low) == "modloader-api":
            health_issues.append(GameHealthIssue(
                severity="warn",
                code="iat_isolation_dllmain_sync",
                title=f"IAT mods/ isolation targets DllMain-sync loader ({iso_dll})",
                detail=(
                    f"{iso_dll} -> {iso_dir}: this loader exports ModLoaderApi and scans mods/ synchronously "
                    "during DllMain before post-load IAT patching takes effect. Keep DllMain-sync loaders on "
                    "default mods/ and isolate EP-hooking loaders instead."
                ),
                action="",
            ))

    unmanaged_mods_items = [item for item in third_party if item.startswith("mods/")]
    if unmanaged_mods_items:
        preview = ", ".join(unmanaged_mods_items[:4])
        extra = f" (+{len(unmanaged_mods_items) - 4} more)" if len(unmanaged_mods_items) > 4 else ""
        health_issues.append(GameHealthIssue(
            severity="info",
            code="unmanaged_mods",
            title=f"Unmanaged items in mods/ ({len(unmanaged_mods_items)})",
            detail=f"Third-party items preserved in mods/: {preview}{extra}.",
            action="",
        ))

    if resolved_profile is not None:
        refused = saves.discover_refused_saves(resolved_profile)
        if refused:
            names = [r.save_name or r.backup_name or "save" for r in refused]
            preview = ", ".join(names[:3])
            extra = f" (+{len(names) - 3} more)" if len(names) > 3 else ""
            health_issues.append(GameHealthIssue(
                severity="warn",
                code="refused_saves",
                title=f"Dirt Town set aside {len(refused)} save(s) in backup/",
                detail=(
                    f"Nothing was deleted — Dirt Town moved {preview}{extra} into your profile backup/ folder "
                    "after a map or site mismatch. Use Saves & Backups to restore it safely."
                ),
                action="open_saves",
            ))

    managed_chainloads = _recorded_proxy_version_aliases(meta)
    recorded_aliases = {name.casefold() for name in managed_chainloads}
    if preserved_foreign:
        recorded_aliases.add(preserved_foreign.casefold())
    manual_chainloads = tuple(name for name in state_chainloads if name.casefold() not in recorded_aliases)
    return GameStatus(
        game_dir=game_dir,
        exe_sha256=exe_hash,
        exe_is_stock=is_stock,
        host_installed=host_installed,
        host_up_to_date=host_current,
        active_mods=tuple(active),
        has_log=(game_dir / LOG_FILENAME).is_file(),
        missing_stock_files=tuple(missing),
        build_id=build_id,
        foreign_host_dll=foreign_host,
        data_pack_modified=data_pack_modified,
        chainload_dlls=chainloads,
        third_party_items=third_party,
        preserved_foreign_host=preserved_foreign,
        steam_branch=steam_branch,
        steam_manifest_build=steam_manifest_build,
        profile_dir=resolved_profile,
        foreign_host_kind=foreign_host_kind,
        health_issues=tuple(health_issues),
        active_non_native=tuple(active_non_native),
        chainload_mods_dirs=tuple(sorted(chainload_mods_dirs_map.items(), key=lambda kv: kv[0].lower())),
        load_preserved_chainload=meta.get("load_preserved_chainload") is not False,
        managed_chainload_dlls=managed_chainloads,
        manual_chainload_dlls=manual_chainloads,
        native_mods_on_disk=_installed_native_manifest_ids(game_dir),
    )


def _format_dt_mods_toml(
    mods: list[ModPackage],
    enabled_ids: set[str],
    priorities: dict[str, int],
    chainload_dlls: tuple[str, ...] | list[str] = (),
    disabled_chainload_dlls: tuple[str, ...] | list[str] = (),
    chainload_mods_dirs: dict[str, str] | None = None,
) -> str:
    # Invalidate choices made from a game session that predates this deployment.
    lines = ["# Dirt Town Native Mod Loader plugin configuration",
             f"# Deployment: {secrets.token_hex(16)}", "", "[enabled]"]
    for mod in mods:
        checked = "true" if mod.id in enabled_ids else "false"
        lines.append(f'"{mod.id}" = {checked}')
    lines.extend(["", "[priority]"])
    for mod in mods:
        lines.append(f'"{mod.id}" = {priorities.get(mod.id, mod.default_priority)}')
    if chainload_dlls or disabled_chainload_dlls:
        lines.extend(["", "[chainload]"])
        for dll_name in chainload_dlls:
            lines.append(f'"{dll_name}" = true')
        for dll_name in disabled_chainload_dlls:
            lines.append(f'"{dll_name}" = false')
    if chainload_mods_dirs:
        lines.extend(["", "[chainload_mods_dir]"])
        for dll_name in sorted(chainload_mods_dirs, key=str.lower):
            rel_dir = chainload_mods_dirs[dll_name]
            lines.append(f'"{dll_name}" = "{rel_dir}"')
    lines.append("")
    return "\n".join(lines)


def _extract_materials_toggles_block(text: str) -> str:
    """Extract an existing `[toggles]` section from dt_materials.toml so user toggles survive re-apply."""
    out: list[str] = []
    in_toggles = False
    for raw_line in text.splitlines():
        stripped = raw_line.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            if stripped == "[toggles]":
                in_toggles = True
                out.append("[toggles]")
            else:
                in_toggles = False
            continue
        if in_toggles and stripped:
            out.append(stripped)
    return "\n".join(out)


def _format_dt_materials_toml(
    packs: list[ModPackage],
    enabled_ids: set[str],
    priorities: dict[str, int],
    *,
    toggles_block: str = "",
) -> str:
    lines = ["# Dirt Town Material & Shader Runtime configuration", ""]
    if toggles_block:
        lines.extend([toggles_block, ""])
    lines.append("[enabled]")
    for pack in packs:
        checked = "true" if pack.id in enabled_ids else "false"
        lines.append(f'"{pack.id}" = {checked}')
    lines.extend(["", "[priority]"])
    for pack in packs:
        lines.append(f'"{pack.id}" = {priorities.get(pack.id, pack.default_priority)}')
    lines.append("")
    return "\n".join(lines)


def _order_overlay_mods(overlays: list[ModPackage], overlay_order: list[str] | None) -> list[ModPackage]:
    if not overlay_order:
        return sorted(overlays, key=lambda m: (-m.default_priority, m.id))
    rank = {mid: idx for idx, mid in enumerate(overlay_order)}
    return sorted(
        overlays,
        key=lambda m: (0, rank[m.id], m.id) if m.id in rank else (1, -m.default_priority, m.id),
    )


def _format_overlay_order_toml(ordered_overlays: list[ModPackage]) -> str:
    lines = [
        "# Dirt Town Asset & TOML Overlay load order (generated by Dirt Town Native Mod Loader)",
        "# Applied in ascending priority order (higher priority overrides earlier keys/files).",
        "",
    ]
    for idx, mod in enumerate(ordered_overlays, start=1):
        merge_toml = "true" if bool(mod.deploy_meta.get("merge_toml", True)) else "false"
        lines.extend([
            "[[overlay]]",
            f"id = {_toml_quote(mod.id)}",
            f"path = {_toml_quote(f'{OVERLAYS_DIR_NAME}/{mod.id}')}",
            f"priority = {idx * 10}",
            f"merge_toml = {merge_toml}",
            "",
        ])
    return "\n".join(lines)


def _format_site_edits_toml(ordered_overlays: list[ModPackage]) -> str:
    entries: list[tuple[str, dict[str, str]]] = []
    for mod in ordered_overlays:
        for edit in mod.deploy_meta.get("site_edits", []):
            if isinstance(edit, dict) and edit.get("file"):
                entries.append((mod.id, edit))
    if not entries:
        return ""
    lines = [
        "# Dirt Town in-memory [[site_edit]] patches (generated by Dirt Town Native Mod Loader)",
        "",
    ]
    for mod_id, edit in entries:
        lines.extend([
            "[[site_edit]]",
            f"mod = {_toml_quote(mod_id)}",
            f"file = {_toml_quote(str(edit['file']))}",
        ])
        if "find" in edit:
            lines.append(f"find = {_toml_quote(str(edit['find']))}")
        if "replace" in edit:
            lines.append(f"replace = {_toml_quote(str(edit['replace']))}")
        if "append" in edit:
            lines.append(f"append = {_toml_quote(str(edit['append']))}")
        lines.append("")
    return "\n".join(lines)


def _inspect_dxil_patch_file_header(path: Path) -> dict[str, object]:
    """Read and validate only the 80-byte DTDP0001 header from a .dxilpatch file."""
    st_size = path.stat().st_size
    if st_size < dxilpatch._HEADER_SIZE:
        raise ValueError("DXIL patch is truncated")
    with path.open("rb") as fh:
        hdr = fh.read(dxilpatch._HEADER_SIZE)
    magic, stock_sha, target_sha, target_size, comp_len = struct.unpack_from(dxilpatch._HEADER_FMT, hdr, 0)
    if magic != dxilpatch.DXIL_PATCH_MAGIC:
        raise ValueError(f"Unsupported DXIL patch magic: {magic!r}")
    if dxilpatch._HEADER_SIZE + comp_len != st_size:
        raise ValueError("DXIL patch length mismatch")
    if target_size > 16 * 1024 * 1024:
        raise ValueError("DXIL patch target size exceeds 16 MiB safety limit")
    return {
        "stock_sha256": stock_sha.hex(),
        "target_sha256": target_sha.hex(),
        "target_size": target_size,
        "patch_bytes": st_size,
    }


# Stock shaders introduced in newer Steam builds that are absent on older depots.
# Skip their optional .dxilpatch files cleanly when deploying onto those older builds.
OPTIONAL_BUILD_MISSING_SHADERS: dict[str, frozenset[str]] = {
    "27140130": frozenset({"mesh_glass_paint_fs", "mesh_glass_paint_over_fs", "water_pipe_fs"}),
    "27184849": frozenset({"water_pipe_fs"}),
}


def _select_shader_patches_from_list(
    mod: ModPackage,
    rel_patches: tuple[str, ...],
    game_dir: Path,
    build_id: str | None,
    *,
    stock_digests: dict[str, str] | None = None,
    prev_stock_fps: dict[str, Any] | None = None,
    out_stock_fps: dict[str, list[Any]] | None = None,
    now_ns: int | None = None,
    full_verify: bool = False,
) -> dict[str, Path]:
    """Select the matching .dxilpatch per shader stem for the target game build (with hash fallback)."""
    grouped: dict[str, dict[str | None, Path]] = {}
    for rel_patch in rel_patches:
        patch_path = mod.root_dir / PurePosixPath(rel_patch)
        m = PATCH_STEM_PATTERN.fullmatch(patch_path.stem)
        if not m:
            raise ValueError(f"Invalid shader patch filename {patch_path.name} in {mod.name}")
        stem, patch_build = m.group(1), m.group(2)
        grouped.setdefault(stem, {})[patch_build] = patch_path

    stock_shaders_dir = game_dir / "shaders"
    eff_now = time.time_ns() if now_ns is None else now_ns
    selected: dict[str, Path] = {}
    for stem, variants in sorted(grouped.items()):
        stock_shader = stock_shaders_dir / f"{stem}.dxil"
        if not stock_shader.is_file() or stock_shader.is_symlink():
            if build_id and stem in OPTIONAL_BUILD_MISSING_SHADERS.get(build_id, frozenset()):
                continue
            raise ValueError(f"Missing local stock shader {stock_shader.name} needed by {mod.name}")
        chosen = variants.get(build_id) if build_id else None
        if chosen is None:
            chosen = variants.get(None)
        if chosen is None:
            chosen = next(iter(variants.values()))
        # If multiple build deltas exist, prefer any variant whose stock SHA-256 matches the local shader.
        if len(variants) > 1:
            rel_stock = f"shaders/{stem}.dxil"
            stock_digest = stock_digests.get(rel_stock) if stock_digests is not None else None
            if stock_digest is None:
                stock_digest = _resolve_stock_file_sha256(
                    stock_shader,
                    rel_stock,
                    prev_stock_fps,
                    out_stock_fps,
                    now_ns=eff_now,
                    full_verify=full_verify,
                )
                if stock_digests is not None:
                    stock_digests[rel_stock] = stock_digest
            chosen_meta = _inspect_dxil_patch_file_header(chosen)
            if chosen_meta["stock_sha256"] != stock_digest:
                for cand in variants.values():
                    if _inspect_dxil_patch_file_header(cand)["stock_sha256"] == stock_digest:
                        chosen = cand
                        break
        selected[stem] = chosen
    return selected


def _select_shader_patches(
    mod: ModPackage,
    game_dir: Path,
    build_id: str | None,
    *,
    stock_digests: dict[str, str] | None = None,
    prev_stock_fps: dict[str, Any] | None = None,
    out_stock_fps: dict[str, list[Any]] | None = None,
    now_ns: int | None = None,
    full_verify: bool = False,
) -> dict[str, Path]:
    assert mod.shader_pack is not None
    return _select_shader_patches_from_list(
        mod,
        mod.shader_pack.patch_files,
        game_dir,
        build_id,
        stock_digests=stock_digests,
        prev_stock_fps=prev_stock_fps,
        out_stock_fps=out_stock_fps,
        now_ns=now_ns,
        full_verify=full_verify,
    )


@dataclass
class _ShaderWrites:
    directory: Path
    files: dict[str, tuple[bytes, str, str, os.stat_result, os.stat_result]]
    unchanged: dict[str, list[Any]]


def _prepare_shader_writes(
    mod: ModPackage, selected: dict[str, Path], game_dir: Path, shaders_dst: Path,
    prev_map: dict[str, Any], stock_bytes_cache: dict[str, bytes], full_verify: bool,
) -> _ShaderWrites:
    if shaders_dst.is_symlink():
        raise ValueError(f"Refusing to deploy to symlink: {shaders_dst}")
    stock_shaders_dir = game_dir / "shaders"
    skipped_fps: dict[str, list[Any]] = {}
    to_write: dict[str, tuple[bytes, str, str, os.stat_result, os.stat_result]] = {}
    shaders_rel_prefix = shaders_dst.relative_to(game_dir).as_posix()

    for stem, patch_path in selected.items():
        fname = f"{stem}.dxil"
        stock_shader = stock_shaders_dir / fname
        try:
            patch_st = os.lstat(patch_path)
        except OSError as exc:
            raise ValueError(f"Missing or invalid shader patch {patch_path} in {mod.name}") from exc
        if stat.S_ISLNK(patch_st.st_mode) or not stat.S_ISREG(patch_st.st_mode):
            raise ValueError(f"Missing or invalid shader patch {patch_path} in {mod.name}")
        try:
            stock_st = os.lstat(stock_shader)
        except OSError as exc:
            raise ValueError(f"Missing local stock shader {stock_shader.name} needed by {mod.name}") from exc
        if stat.S_ISLNK(stock_st.st_mode) or not stat.S_ISREG(stock_st.st_mode):
            raise ValueError(f"Missing local stock shader {stock_shader.name} needed by {mod.name}")
        dst_file = shaders_dst / fname
        dst_st = _lstat_regular(dst_file)

        rel_key = f"{shaders_rel_prefix}/{fname}"
        patch_id = str(patch_path)
        prev_fp = prev_map.get(rel_key)
        if (
            not full_verify
            and dst_st is not None
            and isinstance(prev_fp, list)
            and len(prev_fp) == 11
            and prev_fp[0] == "dxil"
            and prev_fp[1] == patch_id
            and prev_fp[2] == patch_st.st_size
            and prev_fp[3] == patch_st.st_mtime_ns
            and prev_fp[4] == patch_st.st_ino
            and prev_fp[5] == stock_st.st_size
            and prev_fp[6] == stock_st.st_mtime_ns
            and prev_fp[7] == stock_st.st_ino
            and prev_fp[8] == dst_st.st_size
            and prev_fp[9] == dst_st.st_mtime_ns
            and prev_fp[10] == dst_st.st_ino
        ):
            skipped_fps[rel_key] = list(prev_fp)
            continue

        stock_bytes = stock_bytes_cache.get(fname)
        if stock_bytes is None:
            stock_bytes = stock_shader.read_bytes()
            stock_bytes_cache[fname] = stock_bytes
        reconstructed_bytes = dxilpatch.apply_dxil_patch(
            stock_bytes, patch_path.read_bytes()
        )
        to_write[fname] = (reconstructed_bytes, rel_key, patch_id, patch_st, stock_st)

    return _ShaderWrites(shaders_dst, to_write, skipped_fps)


def _commit_shader_writes(plan: _ShaderWrites, out_fps: dict[str, list[Any]]) -> None:
    shaders_dst = plan.directory
    _deployment_mkdir(shaders_dst, parents=True, exist_ok=True)
    out_fps.update(plan.unchanged)
    for fname, (dxil_bytes, rel_key, patch_id, patch_st, stock_st) in plan.files.items():
        target = shaders_dst / fname
        atomic_write(target, dxil_bytes)
        after_st = os.lstat(target)
        out_fps[rel_key] = [
            "dxil",
            patch_id,
            patch_st.st_size,
            patch_st.st_mtime_ns,
            patch_st.st_ino,
            stock_st.st_size,
            stock_st.st_mtime_ns,
            stock_st.st_ino,
            after_st.st_size,
            after_st.st_mtime_ns,
            after_st.st_ino,
        ]


def _deploy_shader_pack(
    mod: ModPackage,
    game_dir: Path,
    dst: Path,
    *,
    prev_deployed_fps: dict[str, Any],
    out_deployed_fps: dict[str, list[Any]],
    full_verify: bool,
) -> None:
    sp = mod.shader_pack
    assert sp is not None
    if sp.preset_files:
        presets_dst = dst / "presets"
        if presets_dst.is_symlink():
            raise ValueError(f"Refusing to overwrite symlink directory: {presets_dst}")
        _deployment_mkdir(presets_dst, parents=True, exist_ok=True)
        for preset_rel in sp.preset_files:
            src_preset = mod.root_dir / PurePosixPath(preset_rel)
            target_preset = presets_dst / PurePosixPath(preset_rel).name
            rel_preset = target_preset.relative_to(game_dir).as_posix()
            _copy_file_incremental(
                src_preset,
                target_preset,
                rel_preset,
                prev_deployed_fps,
                out_deployed_fps,
                full_verify=full_verify,
                tag="preset",
            )

    rel_mod_json = (dst / "mod.json").relative_to(game_dir).as_posix()
    _copy_file_incremental(
        mod.root_dir / "mod.json",
        dst / "mod.json",
        rel_mod_json,
        prev_deployed_fps,
        out_deployed_fps,
        full_verify=full_verify,
        tag="manifest",
    )
    if sp.mod_toml:
        rel_mod_toml = (dst / "mod.toml").relative_to(game_dir).as_posix()
        _copy_file_incremental(
            mod.root_dir / PurePosixPath(sp.mod_toml),
            dst / "mod.toml",
            rel_mod_toml,
            prev_deployed_fps,
            out_deployed_fps,
            full_verify=full_verify,
            tag="mod_toml",
        )

    atlas_dst = dst / "materials.dtmat"
    if sp.atlas:
        rel_atlas = atlas_dst.relative_to(game_dir).as_posix()
        _copy_file_incremental(
            mod.root_dir / PurePosixPath(sp.atlas),
            atlas_dst,
            rel_atlas,
            prev_deployed_fps,
            out_deployed_fps,
            full_verify=full_verify,
            tag="atlas",
        )


@dataclass(frozen=True)
class _ProviderPlan:
    filename: str
    expected_sha256: str
    skip_write: bool
    content: bytes | None
    fingerprint: list[Any]  # [src_path, src_size, src_mtime_ns, src_ino, expected_sha256, dst_size, dst_mtime_ns, dst_ino]


def _verified_providers(
    mod: ModPackage,
    game_dir: Path,
    provider_paths: dict[str, Path | None],
    *,
    prev_provider_fps: dict[str, Any] | None = None,
    full_verify: bool = False,
) -> dict[str, _ProviderPlan]:
    providers: dict[str, _ProviderPlan] = {}
    prev_map = prev_provider_fps if isinstance(prev_provider_fps, dict) else {}
    for spec in mod.providers:
        dst = game_dir / spec.filename
        if dst.is_symlink():
            raise ValueError(f"Refusing to overwrite symlink: {dst}")
        dst_st = dst.stat() if dst.is_file() else None
        prev_rec = prev_map.get(spec.filename)
        valid_prev = isinstance(prev_rec, list) and len(prev_rec) == 8

        supplied = provider_paths.get(spec.id)
        if supplied is not None:
            resolved_src = supplied.expanduser().resolve()
            if not resolved_src.is_file():
                raise ValueError(f"Provider DLL not found: {resolved_src}")
            src_st = resolved_src.stat()
            src_str = str(resolved_src)
            if (
                not full_verify
                and dst_st is not None
                and valid_prev
                and prev_rec[0] == src_str
                and prev_rec[1] == src_st.st_size
                and prev_rec[2] == src_st.st_mtime_ns
                and prev_rec[3] == src_st.st_ino
                and prev_rec[4] == spec.sha256
                and prev_rec[5] == dst_st.st_size
                and prev_rec[6] == dst_st.st_mtime_ns
                and prev_rec[7] == dst_st.st_ino
                and _file_digest(resolved_src) == spec.sha256
                and _file_digest(dst) == spec.sha256
            ):
                providers[spec.filename] = _ProviderPlan(
                    filename=spec.filename,
                    expected_sha256=spec.sha256,
                    skip_write=True,
                    content=None,
                    fingerprint=list(prev_rec),
                )
                continue
            name, content = read_verified_provider(
                resolved_src, spec.filename, spec.sha256, spec.label
            )
            providers[name] = _ProviderPlan(
                filename=name,
                expected_sha256=spec.sha256,
                skip_write=False,
                content=content,
                fingerprint=[src_str, src_st.st_size, src_st.st_mtime_ns, src_st.st_ino, spec.sha256, 0, 0, 0],
            )
            continue

        if dst_st is not None:
            if (
                not full_verify
                and valid_prev
                and prev_rec[4] == spec.sha256
                and prev_rec[5] == dst_st.st_size
                and prev_rec[6] == dst_st.st_mtime_ns
                and prev_rec[7] == dst_st.st_ino
                and _file_digest(dst) == spec.sha256
            ):
                providers[spec.filename] = _ProviderPlan(
                    filename=spec.filename,
                    expected_sha256=spec.sha256,
                    skip_write=True,
                    content=None,
                    fingerprint=list(prev_rec),
                )
                continue
            if sha256_file(dst) == spec.sha256:
                if full_verify:
                    providers[spec.filename] = _ProviderPlan(
                        filename=spec.filename,
                        expected_sha256=spec.sha256,
                        skip_write=False,
                        content=dst.read_bytes(),
                        fingerprint=["", 0, 0, 0, spec.sha256, 0, 0, 0],
                    )
                else:
                    providers[spec.filename] = _ProviderPlan(
                        filename=spec.filename,
                        expected_sha256=spec.sha256,
                        skip_write=True,
                        content=None,
                        fingerprint=["", 0, 0, 0, spec.sha256, dst_st.st_size, dst_st.st_mtime_ns, dst_st.st_ino],
                    )
                continue

        if spec.required:
            raise ValueError(
                f"{mod.name} requires {spec.label} ({spec.filename}). "
                f"Download it locally from {spec.source_url or 'the vendor release'} and select it."
            )
    return providers


def check_mod_conflicts(enabled_mods: list[ModPackage]) -> None:
    """Reject enabling mutually exclusive mods simultaneously (e.g. dlss + fsr, or two proxy_winmm)."""
    for idx, mod in enumerate(enabled_mods):
        for other in enabled_mods[idx + 1:]:
            if _mods_conflict(mod, other):
                raise ValueError(
                    f"{mod.name} ({mod.id}) and {other.name} ({other.id}) cannot be enabled "
                    "at the same time. Uncheck one before applying."
                )


def check_mod_requirements(enabled_mods: list[ModPackage]) -> None:
    """Reject a selection with absent or incompatible hard dependencies."""
    by_id = {mod.id: mod for mod in enabled_mods}
    for mod in enabled_mods:
        missing = _unmet_mod_requirements(mod, by_id, by_id.keys())
        if missing:
            needed = ", ".join(missing)
            raise ValueError(
                f"{mod.name} ({mod.id}) requires {needed} to be enabled at the same time. "
                "Install and check the required mod before applying."
            )


def _blocked_mod_requirements(mods: Sequence[ModPackage], excluded_ids: set[str]) -> dict[str, tuple[str, ...]]:
    by_id = {mod.id: mod for mod in mods}
    available = by_id.keys() - excluded_ids
    excluded = {}
    while True:
        blocked = {mod.id: missing for mod in mods if mod.id in available
                   if (missing := _unmet_mod_requirements(mod, by_id, available))}
        if not blocked:
            return excluded
        excluded.update(blocked)
        available.difference_update(blocked)


def _native_profile_gap(mod: ModPackage, build: str | None) -> str:
    builds = sorted(set(mod.supported_builds), key=lambda bid: int(bid) if re.fullmatch(r"[0-9]{5,12}", bid) else 0, reverse=True)
    targets = ", ".join(format_build_label(bid) for bid in builds[:3]) or mod.steam_build_id
    return (
        f"The manifest excludes this executable. No validated native profile for {build or 'this build'} "
        f"in {mod.name} {mod.version}. Latest declared targets: {targets}. "
        "Check for a plugin update or change Steam branch. Editing mod.json cannot port a DLL."
    )


def _shader_input_check(mod: ModPackage, game_dir: Path, build: str | None) -> int:
    sp = mod.shader_pack
    assert sp is not None
    digests: dict[str, str] = {}
    for lane in (sp.patch_files, sp.clean_patch_files, sp.procedural_patch_files):
        selected = _select_shader_patches_from_list(
            mod, lane, game_dir, build, stock_digests=digests, full_verify=True,
        )
        for stem, path in selected.items():
            key = f"shaders/{stem}.dxil"
            if key not in digests:
                digests[key] = sha256_file(game_dir / key)
            if _inspect_dxil_patch_file_header(path)["stock_sha256"] != digests[key]:
                raise ValueError(f"No matching patch for {stem}.dxil.")
    if not digests:
        raise ValueError("No matching stock shaders.")
    return len(digests)


def mod_build_compatibility(
    mods: Sequence[ModPackage], exe_sha: str, detected_build: str | None, steam_branch: str | None,
    *, steam_build: str | None = None, game_dir: Path | None = None,
) -> list[ModBuildCompatibility]:
    expected_format = expected_official_format_for_build(detected_build or steam_build, steam_branch)
    proxies = [mod for mod in mods if mod.kind == "proxy_version"]
    reviewed = any(mod.kind == "community" for mod in mods) and any(_selected_dtml(mod) for mod in proxies)
    results: dict[str, ModBuildCompatibility] = {}
    for mod in mods:
        if mod.id in results:
            raise ValueError(f"Duplicate package selection: {mod.id}")
        if mod.is_native and mod.plugin_dll and (mod.plugin_dll.is_symlink() or not mod.plugin_dll.is_file()):
            results[mod.id] = ModBuildCompatibility(
                mod.id, mod.name, "Plugin update required", "Missing or unsafe plugin DLL. Reimport the original ZIP.",
            )
            continue
        if mod.is_native:
            if mod.held_for_review():
                status, detail = "Plugin update required", _HELD_MESSAGE
            elif mod.has_avatar_crash(exe_sha):
                status, detail = "Plugin update required", _AVATAR_UPDATE
            elif not mod.manifest_supports_exe(exe_sha):
                status = "Author port required" if detected_build else "Unsupported executable"
                detail = _native_profile_gap(mod, detected_build or steam_build)
            elif exe_sha == mod.stock_exe_sha256 or exe_sha in mod.supported_exe_sha256:
                if detected_build:
                    status, detail = "Supported", "The manifest includes this executable SHA-256."
                else:
                    status, detail = "Unverified", "The manifest matches, but the loader has no stock profile for this executable."
            else:
                status, detail = "Unverified", "The plugin opts into runtime checks. Its features may stay disabled."
                if mod.is_shader_pack and not mod.is_plugin:
                    detail = "Shader-only package. Apply requires matching local shader inputs and reconstructed outputs."
                    if game_dir is not None:
                        try:
                            count = _shader_input_check(mod, game_dir, detected_build)
                        except (ValueError, OSError) as exc:
                            status, detail = "Incompatible format", str(exc)
                        else:
                            status = "Unverified build, checks passed"
                            detail = f"Matched {count} shader inputs. Apply also verifies each output."
        elif mod.kind == "community":
            status, detail = _community_preview(mod, exe_sha, expected_format, reviewed, bool(proxies))
        elif mod.kind == "official" and expected_format is not None:
            package_format = official_mod_format(mod)
            if expected_format == 0:
                status, detail = "Incompatible format", "This build does not load official machine packages."
            elif package_format != expected_format:
                status = "Incompatible format"
                detail = f"This build requires official format {expected_format}. This package uses format {package_format}."
            else:
                status, detail = "Supported", f"The package matches official format {expected_format}."
        else:
            status, detail = "Unverified", "The package has no executable compatibility check."
        if status == "Supported" and mod.plugin_dll:
            size = mod.plugin_dll.stat().st_size
            advice = _RELEASE_ADVICE.get(size) if exe_sha in _EXPANDED_AVATAR_EXES else None
            if size in _PROFILE_DLLS and _file_digest(mod.plugin_dll) == _PROFILE_DLLS[size]:
                detail = _PROFILE_UPDATE
            elif advice and _file_digest(mod.plugin_dll) == advice[0]:
                detail = "Update recommended. " + advice[1]
        results[mod.id] = ModBuildCompatibility(mod.id, mod.name, status, detail)

    excluded = {result.mod_id for result in results.values() if result.excluded}
    for mod_id, missing in _blocked_mod_requirements(mods, excluded).items():
        result = results[mod_id]
        results[mod_id] = ModBuildCompatibility(
            mod_id, result.name, "Blocked by dependency", f"Unavailable requirements include {', '.join(missing)}.",
        )
    return list(results.values())


def inspect_mod_build_compatibility(
    game_dir: Path, mods: Sequence[ModPackage], loader_dir: Path,
) -> tuple[str, list[ModBuildCompatibility]]:
    game_dir = game_dir.expanduser().resolve()
    exe = game_dir / "dirttown.exe"
    if not exe.is_file() or exe.is_symlink():
        raise ValueError(f"dirttown.exe not found in {game_dir}")
    exe_sha = cached_sha256_file(exe)
    detected_build, _ = detect_stock_build(exe_sha, loader_dir)
    steam_branch, steam_build = steam.detect_steam_branch(game_dir)
    label = format_build_label(detected_build, steam_branch) if detected_build else "Unrecognized executable"
    if not detected_build and steam_build:
        if steam_build in {bid for bid, _ in KNOWN_STOCK_BUILDS.values()}:
            label = "Executable mismatch. Verify game files in Steam."
        label += f" ({format_build_label(steam_build, steam_branch)})"
    return label, mod_build_compatibility(mods, exe_sha, detected_build, steam_branch, steam_build=steam_build, game_dir=game_dir)


def offer_host_trial(label: str, report: Sequence[ModBuildCompatibility], chainloads: Sequence[str]) -> bool:
    return label.startswith("Unrecognized executable") and not chainloads and all(row.excluded for row in report)


HOST_TRIAL_PROMPT = (
    "Try the runtime host on this unverified game version? No selected plugins will be installed. "
    "Previously applied mods may be removed. The game could crash. Back up your profile first."
)


def format_mod_build_compatibility(label: str, results: Sequence[ModBuildCompatibility]) -> str:
    lines = [f"Build compatibility · {label}"]
    skipped = sum(row.excluded for row in results)
    if 0 < skipped < len(results):
        lines.append(f"Partially compatible. {len(results) - skipped} of {len(results)} selections can proceed to Apply checks.")
    lines.extend(f"[{result.status}] {result.name} ({result.mod_id}) — {result.detail}" for result in results)
    if not results:
        lines.append("No mods selected.")
    lines.append("Apply also validates files, conflicts, and required providers.")
    return "\n".join(lines)


def compatible_mod_subset(
    mods: Sequence[ModPackage], results: Sequence[ModBuildCompatibility],
    *, has_chainloads: bool = False,
) -> tuple[list[ModPackage], set[str]]:
    excluded = {result.mod_id for result in results if result.excluded}
    selected = [mod for mod in mods if mod.id not in excluded]
    if excluded and not selected and not has_chainloads:
        raise ValueError("No selected mods can be used on this build.")
    return selected, excluded


def _recovery_profile(game: Path, state: dict[str, Any], selected: Path | None) -> tuple[Path | None, str | None]:
    try:
        explicit = _resolve_deployment_profile(game, selected, explicit=True) if selected is not None else None
    except (OSError, ValueError) as error:
        return None, str(error)
    recorded = state.get("profile_dir")
    if recorded is not None:
        if not isinstance(recorded, str) or not Path(recorded).is_absolute():
            return None, "The last Apply has an invalid profile folder record."
        try:
            recorded_path = _receipt_deployment_profile(game, recorded, explicit)
        except (OSError, ValueError) as error:
            return None, str(error)
        if recorded_path is None:
            return None, "The profile used by the last Apply is unavailable."
        if explicit is not None and explicit != recorded_path:
            return recorded_path, "Select the profile used by the last Apply before staging this loadout."
        return recorded_path, None
    if selected is None:
        return None, None
    expanded = selected.expanduser()
    if not expanded.is_dir() or expanded.is_symlink():
        return None, "The selected Dirt Town profile folder is unavailable."
    return explicit, None


def _recovery_chainloads(
    game: Path, state: dict[str, Any], kept: Sequence[ModPackage],
) -> tuple[tuple[str, ...], tuple[tuple[str, str], ...], list[str]]:
    # The deployment receipt includes aliases that Apply generates from selected packages.
    managed = state.get("managed_proxy_version_dlls")
    auto = {name.casefold() for name in managed if isinstance(name, str)} if isinstance(managed, list) else set()
    preserved = state.get("preserved_foreign_host")
    if isinstance(preserved, str):
        auto.add(preserved.casefold())
    raw = state.get("chainload_dlls")
    names: dict[str, str] = {}
    notes: list[str] = []
    if isinstance(raw, list):
        for item in raw:
            if not isinstance(item, str) or item.casefold() in auto:
                continue
            try:
                name = normalize_chainload_name(item)
            except ValueError:
                notes.append("An invalid explicit chainload filename was skipped.")
                continue
            path = game / name
            if path.is_file() and not path.is_symlink():
                names.setdefault(name.casefold(), name)
            else:
                notes.append(f"Explicit chainload {name} is unavailable.")
    raw_isolated = state.get("chainload_mods_dirs")
    isolated = {}
    if isinstance(raw_isolated, dict):
        aliases = [_proxy_version_target_name(mod.id) for mod in kept if mod.kind == "proxy_version"]
        if isinstance(preserved, str) and preserved.casefold() == PRESERVED_FOREIGN_HOST_NAME.casefold():
            aliases.append(preserved)
        mapped = {**names, **{name.casefold(): name for name in aliases}}
        try:
            isolated = parse_chainload_mods_dir_specs({
                mapped[name.casefold()]: location for name, location in raw_isolated.items()
                if name.casefold() in mapped
            })
        except ValueError:
            notes.append("Invalid isolated chainload folder mappings were skipped.")
    return tuple(names.values()), tuple(isolated.items()), notes


def inspect_loadout_recovery(
    game_dir: Path, mods: Sequence[ModPackage], loader_dir: Path, *, data_dir: Path, profile_dir: Path | None = None,
) -> LoadoutRecoveryPreview:
    """Preview the last completed Apply against the current executable and mod library."""
    game = game_dir.expanduser().resolve()
    exe = game / "dirttown.exe"
    if not exe.is_file() or exe.is_symlink():
        raise ValueError(f"dirttown.exe not found in {game}")
    if pending_deployment(data_dir, game):
        return LoadoutRecoveryPreview(blockers=("Recover the interrupted Apply before reviewing its loadout.",))

    receipt = game / STATE_FILENAME
    if not receipt.is_file() or receipt.is_symlink():
        return LoadoutRecoveryPreview(blockers=("This installation has no completed Apply receipt.",))
    try:
        state = json.loads(receipt.read_text(encoding="utf-8"))
    except (ValueError, RecursionError):
        state = None
    applied = _receipt_mod_ids(state.get("enabled_mods")) if isinstance(state, dict) else None
    if applied is None or state.get("installer") != "dirt-town-native-mod-loader":
        return LoadoutRecoveryPreview(blockers=("The last Apply receipt could not be verified.",))

    exe_sha = cached_sha256_file(exe)
    detected_build, _ = detect_stock_build(exe_sha, loader_dir)
    branch, _ = steam.detect_steam_branch(game)
    build_changed = _loadout_build_changed(state, exe_sha, detected_build)
    recorded_recent = _receipt_mod_ids(state.get("recently_added_mods"))
    recent = tuple(mod_id for mod_id in recorded_recent if mod_id in applied) if recorded_recent is not None else None
    recent_lookup = set(recent or ())
    target_profile, profile_error = _recovery_profile(game, state, profile_dir)

    packages = {mod.id: mod for mod in mods}
    recorded_revisions = _recorded_file_digests(state, "mod_revisions")
    revision_errors = {}
    if "mod_revisions" in state and recorded_revisions != state["mod_revisions"]:
        return LoadoutRecoveryPreview(blockers=("The last Apply has invalid package revision records.",))
    for mod_id, digest in recorded_revisions.items():
        if mod_id not in applied:
            continue
        try:
            packages[mod_id] = _load_retained_mod(data_dir, mod_id, digest)
        except ValueError as exc:
            packages.pop(mod_id, None)
            revision_errors[mod_id] = str(exc)
    applied_packages = [packages[mod_id] for mod_id in applied if mod_id in packages]
    report = mod_build_compatibility(applied_packages, exe_sha, detected_build, branch, game_dir=game)
    report.extend(ModBuildCompatibility(
        mod_id, mod_id, "Pinned revision unavailable" if mod_id in revision_errors else "Missing from library",
        revision_errors.get(mod_id, "Import this package again to use it."),
    ) for mod_id in applied if mod_id not in packages)

    available = {entry.mod_id for entry in report if not entry.excluded and entry.mod_id in packages}
    # Recovery must never turn a content-only selection into an executable deployment.
    content_only = _receipt_mod_ids(state.get("official_only", []))
    if content_only is None:
        return LoadoutRecoveryPreview(blockers=("Invalid official-only package selection.",))
    reduced, selection_notes = reconcile_mod_selection(
        list(packages.values()), available - recent_lookup - set(content_only),
    )
    if content_only:
        selection_notes = [*selection_notes, "Omitted official-only packages. Reapply them with --official-only."]
    safe_ids = tuple(mod_id for mod_id in applied if mod_id in reduced)
    omitted_ids = tuple(mod_id for mod_id in applied if mod_id not in reduced)
    chainloads, isolation, notes = _recovery_chainloads(game, state, [packages[mod_id] for mod_id in safe_ids])
    notes.extend(selection_notes)
    order = _receipt_mod_ids(state.get("overlay_order")) or ()
    blockers = []
    if not build_changed:
        blockers.append("The last Apply does not show a change to the executable.")
    if recent is None:
        blockers.append("The receipt has no previous selection for comparison in this profile.")
    elif not recent:
        blockers.append("The last change in selection added no mods.")
    if profile_error:
        blockers.append(profile_error)
    if detected_build is None and not (safe_ids or chainloads):
        blockers.append("No eligible mods or explicit chainloads remain for this unrecognized executable. Use Uninstall (Vanilla).")
    return LoadoutRecoveryPreview(
        available=True, build_changed=build_changed, applied_build=_loadout_build(state),
        current_build=detected_build or "unknown", current_exe_sha256=exe_sha, applied_ids=applied, recent_ids=recent,
        safe_ids=safe_ids, omitted_ids=omitted_ids, compatibility=tuple(report),
        overlay_order=tuple(mod_id for mod_id in order if mod_id in reduced),
        chainload_dlls=chainloads, chainload_mods_dirs=isolation, profile_dir=target_profile,
        blockers=tuple(blockers), notes=tuple(notes),
        revision_pins=tuple((mod_id, recorded_revisions[mod_id]) for mod_id in safe_ids if mod_id in recorded_revisions),
    )


def format_loadout_recovery(preview: LoadoutRecoveryPreview) -> str:
    if not preview.available:
        return "\n".join(preview.blockers)
    lines = [f"Last applied build {preview.applied_build} → current build {preview.current_build}", "", "Last applied mods"]
    recent = set(preview.recent_ids or ())
    report = {item.mod_id: item for item in preview.compatibility}
    for mod_id in preview.applied_ids:
        item = report[mod_id]
        added = " · recent addition" if mod_id in recent else ""
        lines.append(f"• {item.name} ({mod_id}) · {item.status}{added}. {item.detail}")
    if not preview.applied_ids:
        lines.append("No mod packages in the last Apply.")
    if preview.can_stage:
        selection = ", ".join(preview.safe_ids) or "none"
        lines.extend(("", f"Reduced selection · {selection}"))
    if preview.chainload_dlls:
        lines.extend(("", "Explicit chainloads · " + ", ".join(preview.chainload_dlls)))
    for message in (*preview.blockers, *preview.notes):
        lines.append(f"\n{message}")
    return "\n".join(lines)


def _proxy_version_target_name(mod_id: str) -> str:
    cand = f"dt_chainload_{mod_id}.dll"
    if cand.lower() == PRESERVED_FOREIGN_HOST_NAME.lower():
        cand = f"dt_chainload_mod_{mod_id}.dll"
    return normalize_chainload_name(cand)


def _recorded_proxy_version_aliases(state: dict) -> tuple[str, ...]:
    raw = state.get("managed_proxy_version_dlls")
    if not isinstance(raw, list):
        return ()
    names = []
    for name in raw:
        if not isinstance(name, str):
            continue
        mod_id = name.removeprefix("dt_chainload_").removesuffix(".dll")
        if ID_PATTERN.fullmatch(mod_id) and name == _proxy_version_target_name(mod_id):
            names.append(name)
    return tuple(names)


def _require_foreign_backup_slot(path: Path) -> None:
    if path.is_symlink():
        raise ValueError(f"Refusing to overwrite symlink: {path}")
    if path.exists():
        raise ValueError(f"A foreign DLL backup already exists at {path}.")


def _overlay_source_path(mod: ModPackage, rel_posix: str) -> Path:
    sub = str(mod.deploy_meta.get("overlay_source_subdir", "") or "")
    rel = _safe_relpath(rel_posix)
    src = (mod.root_dir / PurePosixPath(sub) / rel) if sub else (mod.root_dir / rel)
    resolved = src.resolve()
    if not resolved.is_relative_to(mod.root_dir.resolve()):
        raise ValueError(f"Unsafe overlay path in {mod.id}: {rel_posix}")
    return src


def _install_directory_exists(root: Path, relative: PurePosixPath) -> bool:
    path = root
    for part in relative.parts:
        path /= part
        try:
            info = path.lstat()
        except FileNotFoundError:
            return False
        if (not stat.S_ISDIR(info.st_mode) or stat.S_ISLNK(info.st_mode)
                or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
            raise ValueError(f"Expected a regular installation directory at {path}.")
    return True


def _preflight_install_directories(
    root: Path,
    groups: Sequence[tuple[str, Collection[str], Collection[str]]],
    description: str,
) -> None:
    selected: set[Path] = set()
    for folder, names, owned in groups:
        _install_directory_exists(root, PurePosixPath(folder))
        for name in sorted(names):
            if not SAFE_DIRNAME_RE.fullmatch(name) or ".." in name:
                raise ValueError(f"Invalid {description} directory name: {name!r}")
            _local_source_name(name)
            relative = PurePosixPath(folder, name)
            target = root / relative
            if target in selected:
                raise ValueError(f"Multiple selected mods target the same {description} directory at {target}.")
            selected.add(target)
            if _install_directory_exists(root, relative) and name not in owned:
                raise ValueError(f"An unmanaged {description} directory already exists at {target}.")


def _preflight_profile_payloads(
    root: Path, groups: Sequence[tuple[str, Collection[str]]], *, offline: bool,
) -> None:
    for folder, names in groups:
        if not names or not _install_directory_exists(root, PurePosixPath(folder)):
            continue
        for name in sorted(names):
            if not SAFE_DIRNAME_RE.fullmatch(name) or ".." in name:
                continue
            relative = PurePosixPath(folder, name)
            if not _install_directory_exists(root, relative) or (not offline and folder != "sites"):
                continue
            pending = [root / relative]
            while pending:
                path = pending.pop()
                _local_source_name(path.name)
                info = path.lstat()
                if (stat.S_ISLNK(info.st_mode)
                        or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
                    raise ValueError(f"The profile deployment contains a link: {path}")
                if stat.S_ISDIR(info.st_mode):
                    pending.extend(path.iterdir())
                elif not stat.S_ISREG(info.st_mode) or info.st_nlink > 1:
                    raise ValueError(f"Expected an unlinked regular file in the profile: {path}")
                if path.name.casefold() in saves.STEAM_CLOUD_IGNORED:
                    raise ValueError(f"The profile deployment contains a Steam Cloud marker: {path}")


def _winmm_companion_path(value: str) -> PurePosixPath:
    relative = _safe_relpath(value)
    if relative.as_posix() != value:
        raise ValueError(f"Noncanonical WinMM companion path: {value!r}")
    for part in relative.parts:
        _local_source_name(part)
    first = relative.parts[0].casefold()
    name = relative.name.casefold()
    if first.removesuffix(".tmp") == FOREIGN_RESTORE_FILENAME:
        raise ValueError(f"Refusing to deploy companion overwriting protected file: {value}")
    if first in _PROTECTED_GAME_ROOTS or name in _PROTECTED_GAME_FILES or (
        len(relative.parts) == 1 and name.removesuffix(".tmp") in {
        WINMM_DLL_NAME, PRESERVED_FOREIGN_HOST_NAME, RESTORE_ONLY_FOREIGN_HOST_NAME, PRESERVED_FOREIGN_WINMM_NAME,
        STATE_FILENAME, CONFIG_FILENAME, INGAME_CONFIG_FILENAME, MATERIALS_CONFIG_FILENAME,
        HEAVY_SHADERS_CONFIG_FILENAME, VISUAL_OVERHAUL_CONFIG_FILENAME, FLOWING_WATER_CONFIG_FILENAME,
        VEHICLE_OPT_CONFIG_FILENAME, LOG_FILENAME, EXE_HASH_CACHE_FILENAME,
    }):
        raise ValueError(f"Refusing to deploy companion overwriting protected file: {value}")
    return relative


def _winmm_companion_stat(root: Path, relative: PurePosixPath) -> os.stat_result | None:
    if not _install_directory_exists(root, relative.parent):
        return None
    path = root / relative
    try:
        info = _local_source_info(path)
    except FileNotFoundError:
        return None
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f"Expected a regular WinMM companion file at {path}")
    return info


def _recorded_file_digests(state: dict[str, Any], field: str) -> dict[str, str]:
    digests = state.get(field)
    if not isinstance(digests, dict):
        return {}
    return {name: digest for name, digest in digests.items()
            if isinstance(digest, str) and re.fullmatch(r"[0-9a-f]{64}", digest)}


def _matches_deployed_file(
    path: Path, info: os.stat_result, fingerprint: object, digest: str | None, *, tag: str,
) -> bool:
    if digest is not None:
        return sha256_file(path) == digest
    return (isinstance(fingerprint, list) and len(fingerprint) == 7
            and isinstance(fingerprint[6], str) and fingerprint[6].startswith(f"{tag}|")
            and fingerprint[3:6] == [info.st_size, info.st_mtime_ns, info.st_ino])


def _prune_native_revision_files(
    game_dir: Path, native_dir_name: str, replaced_ids: set[str],
    previous: dict[str, Any], current: dict[str, list[Any]],
) -> list[str]:
    """Remove unchanged files retired by a replacement in the same managed directory."""
    if not replaced_ids:
        return []
    current_paths = {os.path.normcase(key) for key in current}
    copy_tags = {"asset", "atlas", "manifest", "mod_toml", "plugin_dll", "preset", "sync"}
    preserved: list[str] = []
    for key, fingerprint in previous.items():
        if not key.startswith(f"{native_dir_name}/") or os.path.normcase(key) in current_paths:
            continue
        try:
            relative = _safe_relpath(key)
            if len(relative.parts) < 3 or relative.parts[1] not in replaced_ids or relative.as_posix() != key:
                continue
            for part in relative.parts:
                _local_source_name(part)
            if not _install_directory_exists(game_dir, relative.parent):
                continue
            path = game_dir / relative
            info = _local_source_info(path)
        except FileNotFoundError:
            continue
        except (OSError, ValueError):
            preserved.append(key)
            continue

        matches = False
        if stat.S_ISREG(info.st_mode) and isinstance(fingerprint, list):
            if len(fingerprint) == 11 and fingerprint[0] == "dxil":
                matches = fingerprint[8:11] == [info.st_size, info.st_mtime_ns, info.st_ino]
            elif len(fingerprint) == 7 and isinstance(fingerprint[6], str):
                tag = fingerprint[6].partition("|")[0]
                matches = tag in copy_tags and _matches_deployed_file(path, info, fingerprint, None, tag=tag)
        if matches:
            _deployment_unlink(path)
            _remove_empty_parents(path.parent, game_dir / native_dir_name / relative.parts[1])
        else:
            preserved.append(key)
    return preserved


def _read_recorded_digest(value: object) -> str | None:
    return value if isinstance(value, str) and re.fullmatch(r"[0-9a-f]{64}", value) else None


def _proxy_file_stat(path: Path) -> os.stat_result | None:
    try:
        info = _local_source_info(path)
    except FileNotFoundError:
        return None
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f"Expected a regular proxy DLL at {path}.")
    return info


def _winmm_original(path: Path, managed: bool, fingerprint: object, digest: str | None) -> bytes | None:
    info = _proxy_file_stat(path)
    if info is None:
        return None
    if managed:
        if not _matches_deployed_file(path, info, fingerprint, digest, tag="proxy_winmm"):
            raise ValueError(f"An unmanaged or changed WinMM proxy already exists at {path}.")
        return None
    _require_foreign_backup_slot(path.with_name(PRESERVED_FOREIGN_WINMM_NAME))
    return path.read_bytes()


def _remove_winmm_primary(path: Path, fingerprint: object, digest: str | None) -> bool:
    try:
        info = _proxy_file_stat(path)
        if info is None:
            return True
        owned = _matches_deployed_file(path, info, fingerprint, digest, tag="proxy_winmm")
    except (OSError, ValueError):
        return False
    if owned:
        _deployment_unlink(path)
    return owned


def _foreign_backup_matches(path: Path, digest: str | None) -> bool:
    try:
        return digest is not None and _proxy_file_stat(path) is not None and sha256_file(path) == digest
    except (OSError, ValueError):
        return False


def _restore_foreign_proxy(backup: Path, target: Path, digest: str | None) -> bool:
    if not _foreign_backup_matches(backup, digest) or os.path.lexists(target):
        return False
    _deployment_replace(backup, target)
    return True


def _retained_backup_message(name: str) -> str:
    return f"Kept {name} in the game folder. Automatic restoration requires a verified backup and an empty destination."


_FOREIGN_RESTORE_SLOTS = {
    HOST_DLL_NAME: (PRESERVED_FOREIGN_HOST_NAME, RESTORE_ONLY_FOREIGN_HOST_NAME),
    WINMM_DLL_NAME: (PRESERVED_FOREIGN_WINMM_NAME,),
}


class _ForeignRestore(NamedTuple):
    backup: str
    digest: str
    moving: tuple[int, int] | None = None


def _read_foreign_restores(game: Path) -> dict[str, _ForeignRestore]:
    path = game / FOREIGN_RESTORE_FILENAME
    try:
        if _chainload_destination_info(game, PurePosixPath(path.name)) is None:
            return {}
        with _read_file(path) as stream:
            data = stream.read(4097)
        if len(data) > 4096:
            raise ValueError("Recovery receipt exceeds its size limit.")
        record = json.loads(data, object_pairs_hook=_unique_manifest_members)
        if (not isinstance(record, dict) or set(record) != {"schema", "backups"}
                or type(record["schema"]) is not int or record["schema"] != 1
                or not isinstance(record["backups"], dict) or not record["backups"]):
            raise ValueError("Recovery receipt schema is invalid.")
        backups: dict[str, _ForeignRestore] = {}
        for target, entry in record["backups"].items():
            if (not isinstance(entry, list) or len(entry) != 3
                    or entry[0] not in _FOREIGN_RESTORE_SLOTS.get(target, ())
                    or (digest := _read_recorded_digest(entry[1])) is None):
                raise ValueError("Recovery receipt has an invalid backup entry.")
            moving = entry[2]
            if moving is not None and (not isinstance(moving, list) or len(moving) != 2
                                       or any(type(part) is not int or part < 0 for part in moving)):
                raise ValueError("Recovery receipt has an invalid file identity.")
            backups[target] = _ForeignRestore(entry[0], digest, None if moving is None else tuple(moving))
    except (OSError, ValueError, RecursionError) as error:
        raise ValueError(f"Cannot read {path.name}: {error}") from error
    return backups


def _write_foreign_restores(game: Path, backups: dict[str, _ForeignRestore]) -> None:
    path = game / FOREIGN_RESTORE_FILENAME
    if backups:
        _write_record(path, {"schema": 1, "backups": backups})
    else:
        path.unlink(missing_ok=True)
        _sync_directory(game)


def _restore_root_proxy(
    backup: Path, target: Path, entry: _ForeignRestore,
    record_move: Callable[[tuple[int, int]], None],
) -> None:
    game = target.parent
    source = _chainload_destination_info(game, PurePosixPath(backup.name))
    destination = _chainload_destination_info(game, PurePosixPath(target.name))
    if source is None:
        # A retry may follow an interruption between moving the DLL and updating the receipt.
        if (destination is not None and destination.st_ino
                and (destination.st_dev, destination.st_ino) == entry.moving
                and _file_digest(target) == entry.digest):
            return
        raise ValueError(f"{backup.name} is missing.")
    if destination is not None and (
        os.name == "nt" or (source.st_dev, source.st_ino) != entry.moving
        or not os.path.samestat(source, destination)
    ):
        raise ValueError(f"{target.name} is occupied.")
    if _file_digest(backup) != entry.digest:
        raise ValueError(f"{backup.name} no longer matches its recorded SHA-256.")
    checked = _proxy_file_stat(backup)
    if (checked is None or not os.path.samestat(source, checked)
            or (source.st_size, source.st_mtime_ns, source.st_ctime_ns)
            != (checked.st_size, checked.st_mtime_ns, checked.st_ctime_ns)):
        raise ValueError(f"{backup.name} changed during verification.")
    record_move((checked.st_dev, checked.st_ino))
    if os.name == "nt":
        os.rename(backup, target)
    else:
        # Link publishes without replacing an occupied destination. A retry can finish an interrupted move.
        if destination is None:
            os.link(backup, target, follow_symlinks=False)
            _sync_directory(game)
        published = target.lstat()
        remaining = backup.lstat()
        linked_source = os.path.samestat(published, remaining)
        try:
            if (not linked_source or not os.path.samestat(checked, published)
                    or _file_digest(target) != entry.digest):
                raise ValueError(f"{backup.name} or {target.name} changed during restoration.")
        except (OSError, ValueError):
            if destination is None and linked_source and os.path.samestat(published, target.lstat()):
                target.unlink()
                _sync_directory(game)
            raise
        backup.unlink()
    _sync_directory(game)


def _finish_foreign_restores(game: Path, backups: dict[str, _ForeignRestore]) -> dict[str, list[str]]:
    pending = dict(backups)
    restored: list[str] = []
    messages: list[str] = []
    def record_move(name: str, identity: tuple[int, int]) -> None:
        if pending[name].moving == identity:
            return
        updated = dict(pending)
        updated[name] = pending[name]._replace(moving=identity)
        _write_foreign_restores(game, updated)
        pending.update(updated)

    for name, entry in backups.items():
        try:
            _restore_root_proxy(game / entry.backup, game / name, entry,
                                lambda identity: record_move(name, identity))
        except (OSError, ValueError) as error:
            messages.append(f"Cannot restore {name} from {entry.backup}: {error}")
        else:
            restored.append(name)
            del pending[name]
    if restored:
        _write_foreign_restores(game, pending)
    return {"restored": restored, "pending": list(pending), "messages": messages}


def restore_foreign_dlls(game_dir: Path, data_dir: Path) -> dict[str, list[str]]:
    """Retry only the game-root DLL restores recorded by Uninstall."""
    game = game_dir.expanduser().resolve(strict=True)
    data = data_dir.expanduser().resolve()
    if not game.is_dir() or game.is_relative_to(data) or data.is_relative_to(game):
        raise ValueError("Choose a game folder and separate loader storage.")
    with operation_lock(data):
        _check_no_pending_apply(data, game)
        pending = _read_foreign_restores(game)
        if pending and os.path.lexists(game / STATE_FILENAME):
            raise ValueError("Uninstall the current deployment before retrying backed-up DLL restoration.")
        if pending and is_dirt_town_running():
            raise ValueError("Close Dirt Town before retrying backed-up DLL restoration.")
        return _finish_foreign_restores(game, pending)


def _should_copy_winmm_companion(
    game: Path, relative: PurePosixPath, source: Path, fingerprint: object, digest: str | None,
    *, source_digest: str | None = None,
) -> bool:
    installed = _winmm_companion_stat(game, relative)
    destination = game / relative
    if installed is None or _matches_deployed_file(destination, installed, fingerprint, digest, tag="winmm_companion"):
        return True
    if source.stat().st_size == installed.st_size and (source_digest or sha256_file(source)) == sha256_file(destination):
        return False
    raise ValueError(f"An unmanaged or changed WinMM companion already exists at {destination}.")


def _remove_winmm_companions(
    game: Path, paths: Iterable[str], fingerprints: dict[str, Any], digests: dict[str, str],
) -> list[str]:
    preserved: list[str] = []
    for name in paths:
        try:
            relative = _winmm_companion_path(name)
            info = _winmm_companion_stat(game, relative)
            if info is None:
                continue
            path = game / relative
            owned = _matches_deployed_file(path, info, fingerprints.get(name), digests.get(name), tag="winmm_companion")
        except (OSError, ValueError):
            preserved.append(name)
            continue
        if owned:
            _deployment_unlink(path)
        else:
            preserved.append(name)
    return preserved


def _proxy_version_alias_stat(game: Path, name: str) -> os.stat_result | None:
    mod_id = name.removeprefix("dt_chainload_").removesuffix(".dll")
    if not ID_PATTERN.fullmatch(mod_id) or _proxy_version_target_name(mod_id) != name:
        raise ValueError(f"Invalid managed version proxy alias: {name!r}")
    if any(path.name.lower() == name and path.name != name for path in game.iterdir()):
        raise ValueError(f"An unmanaged file with different casing already occupies {name}.")
    try:
        info = _local_source_info(game / name)
    except FileNotFoundError:
        return None
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f"Expected a regular version proxy alias at {game / name}.")
    return info


def _require_proxy_version_destination(
    game: Path, name: str, previous: set[str], fingerprints: dict[str, Any], digests: dict[str, str],
) -> None:
    info = _proxy_version_alias_stat(game, name)
    if info is not None and (
        name not in previous
        or not _matches_deployed_file(game / name, info, fingerprints.get(name), digests.get(name), tag="proxy_version")
    ):
        raise ValueError(f"An unmanaged file or changed version proxy already occupies {name}.")


def _remove_proxy_version_aliases(
    game: Path, names: Iterable[str], fingerprints: dict[str, Any], digests: dict[str, str],
) -> list[str]:
    preserved: list[str] = []
    for name in sorted(names):
        try:
            info = _proxy_version_alias_stat(game, name)
            if info is None:
                continue
            path = game / name
            owned = _matches_deployed_file(path, info, fingerprints.get(name), digests.get(name), tag="proxy_version")
        except (OSError, ValueError):
            preserved.append(name)
            continue
        if owned:
            _deployment_unlink(path)
        else:
            preserved.append(name)
    return preserved


def check_manual_chainload_aliases(
    game: Path, selected: Sequence[ModPackage], requested: Sequence[str],
) -> None:
    """Reject explicit use of a recorded proxy alias that this Apply retires."""
    if not requested:
        return

    game = game.expanduser().resolve()
    receipt = game / STATE_FILENAME
    try:
        if not stat.S_ISREG(_local_source_info(receipt).st_mode):
            return
        state = json.loads(receipt.read_text(encoding="utf-8"))
    except (OSError, ValueError, RecursionError):
        return
    if not isinstance(state, dict) or state.get("installer") != "dirt-town-native-mod-loader":
        return
    recorded = state.get("managed_proxy_version_dlls")
    if not isinstance(recorded, list):
        return

    previous = {name.casefold(): name for name in recorded if isinstance(name, str)}
    selected_aliases = {_proxy_version_target_name(mod.id).casefold() for mod in selected if mod.kind == "proxy_version"}
    digests = _recorded_file_digests(state, "proxy_version_alias_sha256")
    fingerprints = state.get("deployed_fingerprints")
    if not isinstance(fingerprints, dict):
        fingerprints = {}
    preserved = state.get("preserved_foreign_host")
    for entry in requested:
        lookup = entry.casefold()
        name = previous.get(lookup)
        if name is None or lookup in selected_aliases or name == preserved:
            continue

        try:
            info = _proxy_version_alias_stat(game, name)
            digest = digests.get(name)
            fingerprint = fingerprints.get(name)
            if info is None:
                recorded_copy = digest is not None or (
                    isinstance(fingerprint, list) and len(fingerprint) == 7
                    and isinstance(fingerprint[6], str) and fingerprint[6].startswith("proxy_version|")
                )
            else:
                recorded_copy = _matches_deployed_file(game / name, info, fingerprint, digest, tag="proxy_version")
        except (OSError, ValueError):
            continue
        if recorded_copy:
            raise ValueError(
                f"{name} was deployed by a version proxy that is no longer selected. "
                "Remove it from Advanced → Manual chainload or select its mod again."
            )


@dataclass(frozen=True)
class _ChainloadCompanion:
    owner: str
    root: Path
    source: PurePosixPath
    destination: PurePosixPath
    sha256: str


def _chainload_companion_destination(name: str) -> PurePosixPath:
    relative = _winmm_companion_path(name)
    if len(relative.parts) > 1:
        _winmm_companion_path(relative.parts[0])
    first = relative.parts[0].casefold()
    if (first in _PROTECTED_GAME_ROOTS or first in {NATIVE_ISOLATED_MODS_DIR, OVERLAYS_DIR_NAME, RESTORE_ONLY_FOREIGN_HOST_NAME}
            or (first.startswith("dt_chainload_") and first.endswith(".dll"))
            or any(part.casefold() == "steam_autocloud.vdf" for part in relative.parts)):
        raise ValueError(f"Protected chainload companion destination {name!r}.")
    return relative


def _recorded_chainload_companions(state: object) -> dict[PurePosixPath, tuple[str, str]]:
    records = state.get("managed_chainload_companions") if isinstance(state, dict) else None
    if not isinstance(records, dict):
        return {}
    enabled = state.get("enabled_mods")
    aliases = state.get("managed_proxy_version_dlls")
    if not isinstance(enabled, list) or not isinstance(aliases, list):
        return {}
    owners = {owner for owner in enabled if isinstance(owner, str)}
    alias_names = {alias.casefold() for alias in aliases if isinstance(alias, str)}
    alias_digests = _recorded_file_digests(state, "proxy_version_alias_sha256")
    claims = {}
    for name, record in records.items():
        if not isinstance(name, str) or not isinstance(record, dict):
            continue
        owner, digest = record.get("owner"), record.get("sha256")
        if not (isinstance(owner, str) and owner in owners and ID_PATTERN.fullmatch(owner)
                and isinstance(digest, str) and re.fullmatch(r"[0-9a-f]{64}", digest)):
            continue
        try:
            alias = _proxy_version_target_name(owner)
            if alias.casefold() in alias_names:
                if (name == _DTML_UPDATE_DLL.as_posix() and digest == _DTML_240_DLL_SHA256
                        and alias_digests.get(alias) == _DTML_240_DLL_SHA256):
                    target = _DTML_UPDATE_DLL
                else:
                    target = _chainload_companion_destination(name)
                claims[target] = owner, digest
        except ValueError:
            continue
    return claims


def _chainload_game_receipt_paths(state: object) -> Iterator[str]:
    if not isinstance(state, dict):
        return
    for key in ("managed_providers", "managed_proxy_version_dlls", "managed_winmm_files",
                "managed_isolated_mods_dirs", "chainload_dlls"):
        paths = state.get(key)
        if isinstance(paths, list):
            yield from (name for name in paths if isinstance(name, str))
    for key, prefix in (("managed_native_mods", "mods"), ("managed_community_mods", "mods"),
                        ("managed_overlays", OVERLAYS_DIR_NAME)):
        owners = state.get(key, state.get("managed_mods") if key == "managed_native_mods" else None)
        if isinstance(owners, list):
            yield from (f"{prefix}/{owner}" for owner in owners if isinstance(owner, str) and ID_PATTERN.fullmatch(owner))


def _chainload_protected_paths(loader_dir: Path, paths: Iterable[str]) -> set[PurePosixPath]:
    protected = {PurePosixPath(path) for path in paths}
    for manifest in {STOCK_MANIFEST, *(name for _, name in KNOWN_STOCK_BUILDS.values())}:
        for catalog in {loader_dir, Path(__file__).resolve().parent}:
            if (catalog / manifest).is_file():
                protected.update(PurePosixPath(name) for name in load_stock_manifest(catalog, manifest))
    return protected


def _chainload_has_collision(path: PurePosixPath, protected: set[PurePosixPath], parents: set[PurePosixPath]) -> bool:
    folded = PurePosixPath(path.as_posix().casefold())
    return folded in parents or any(parent in protected for parent in (folded, *folded.parents))


def _chainload_destination_info(game: Path, path: PurePosixPath) -> os.stat_result | None:
    info = _winmm_companion_stat(game, path)
    directory = game
    for part in path.parts:
        for child in directory.iterdir():
            if child.name != part and child.name.casefold() == part.casefold():
                raise ValueError(f"Case-colliding chainload companion destination {path}.")
        directory /= part
        if not directory.exists():
            break
    return info


def _should_copy_chainload_companion(
    game: Path, companion: _ChainloadCompanion, previous: tuple[str, str] | None,
) -> bool:
    path = companion.destination
    if _chainload_destination_info(game, path) is None:
        return True
    digest = sha256_file(game / path)
    if previous == (companion.owner, digest):
        return True
    if previous is not None and previous[0] != companion.owner and previous[1] == digest:
        raise ValueError(f"Another chainload adapter owns {path}. Apply without it before selecting the new owner.")
    if companion.sha256 == digest:
        return False
    raise ValueError(f"An unmanaged or changed chainload companion already exists at {path}.")


def _plan_chainload_companions(
    game: Path, adapters: list[ModPackage], reviewed: list[_ChainloadCompanion],
    previous: dict[PurePosixPath, tuple[str, str]],
    protected: set[PurePosixPath],
) -> list[_ChainloadCompanion]:
    claims = {PurePosixPath(path.as_posix().casefold()) for path in protected}
    parents = {parent for path in claims for parent in path.parents}
    spellings = {}
    for path in protected:
        for parent in path.parents:
            spellings.setdefault(parent.as_posix().casefold(), set()).add(parent)
    plan = []
    for mod in adapters:
        declaration = read_chainload_companions(mod.root_dir)
        if declaration is None or declaration[0] != mod.id:
            raise ValueError(f"Chainload adapter declaration no longer matches {mod.id}. Import the package again.")
        for source, destination in declaration[1].items():
            target = _chainload_companion_destination(destination.as_posix())
            source_path = mod.root_dir / source
            if source.suffix.lower() == ".dll":
                verify_win64_dll(source_path)
            plan.append(_ChainloadCompanion(mod.id, mod.root_dir, source, target, sha256_file(source_path)))
    plan.extend(reviewed)
    for companion in plan:
        target = companion.destination
        if _chainload_has_collision(target, claims, parents):
            raise ValueError(f"Chainload companion destination {target} conflicts with another installation path.")
        for parent in target.parents:
            if spellings.setdefault(parent.as_posix().casefold(), {parent}) != {parent}:
                raise ValueError(f"Case-colliding chainload companion destination {target}.")
        folded = PurePosixPath(target.as_posix().casefold())
        claims.add(folded)
        parents.update(folded.parents)
        _should_copy_chainload_companion(game, companion, previous.get(target))
    return plan


def _remove_chainload_companions(
    game: Path, previous: dict[PurePosixPath, tuple[str, str]], retained: set[PurePosixPath],
    protected: set[PurePosixPath],
) -> list[str]:
    protected = {PurePosixPath(path.as_posix().casefold()) for path in protected}
    parents = {parent for path in protected for parent in path.parents}
    preserved = []
    for path, (_, digest) in previous.items():
        if path in retained:
            continue
        try:
            info = _chainload_destination_info(game, path)
            if info is None:
                continue
            owned = not _chainload_has_collision(path, protected, parents) and sha256_file(game / path) == digest
        except (OSError, ValueError):
            owned = False
        if owned:
            _deployment_unlink(game / path)
        else:
            preserved.append(path.as_posix())
    return preserved


def _installed_official_route(meta: dict[str, Any], profile: Path | None, mod_id: str, exe_sha: str) -> bool:
    routes = meta.get("community_official_targets")
    names = routes.get(mod_id) if isinstance(routes, dict) else None
    if (not profile or str(profile) != meta.get("profile_dir") or not isinstance(names, list)
            or exe_sha != meta.get("exe_sha256")
            or not names or len(names) > MAX_IMPORT_FILES or exe_sha not in KNOWN_STOCK_BUILDS):
        return False
    expected = expected_official_format_for_build(KNOWN_STOCK_BUILDS[exe_sha][0])
    if expected not in OFFICIAL_MOD_FORMATS:
        return False
    for name in names:
        if not isinstance(name, str) or not SAFE_DIRNAME_RE.fullmatch(name) or ".." in name:
            return False
        try:
            payload = _community_manifest(profile, PurePosixPath("mods", name, "mod.toml"))
        except (OSError, ValueError, RecursionError):
            return False
        if payload.get("enabled") is False or _parse_official_format(payload) != expected:
            return False
    return True


def _select_hybrid_official_payloads(
    mod: ModPackage, expected_format: int | None, warnings: list[str], *, verified: bool,
) -> list[tuple[str, Path]]:
    if not mod.deploy_meta.get("has_official_subdir") or (verified and expected_format == 0):
        return []
    parent = _community_manifest(mod.root_dir)
    if parent.get("enabled") is False or _requires_external_launcher(parent):
        return []
    candidates = []
    for raw_id in mod.deploy_meta.get("official_subdirs", ()):
        sub_id = str(raw_id)
        if not SAFE_DIRNAME_RE.fullmatch(sub_id) or ".." in sub_id:
            raise ValueError("Invalid hybrid official package ID")
        source = mod.root_dir / "official" / sub_id
        try:
            actual = _community_manifest(mod.root_dir, PurePosixPath("official", sub_id, "mod.toml"))
        except (OSError, ValueError, RecursionError) as error:
            raise ValueError(f"Cannot verify hybrid official pack '{sub_id}'.") from error
        if (actual.get("enabled") is False or _requires_external_launcher(actual)
                or any(key in actual for key in ("events", "byte_patch", "loader", "catalog"))):
            warnings.append(f"Skipped disabled or community-dependent official pack '{sub_id}'.")
            continue
        declared_format = _parse_official_format(actual)
        if declared_format is None:
            nested = actual.get("mod")
            if "format" in actual or (isinstance(nested, dict) and "format" in nested):
                warnings.append(f"Skipped hybrid official pack '{sub_id}' with an unsupported format.")
                continue
            declared_format = 1
        blocked = FORBIDDEN_ASSET_EXTENSIONS | _TOOL_EXEC_EXTENSIONS | {".lua", ".js", ".lnk", ".url"}
        if any(path.suffix.lower() in blocked for path, _, _ in _walk_local_source(source, False)):
            warnings.append(f"Skipped hybrid official pack '{sub_id}' containing a foreign executable or nested archive.")
            continue
        candidates.append((sub_id, source, declared_format))

    # Steam can identify a preferred variant without verifying the executable.
    # Keep a sole fallback until the executable itself rules it out.
    if not verified and not any(fmt == expected_format for _, _, fmt in candidates):
        return [(sub_id, source) for sub_id, source, _ in candidates]
    selected = []
    for sub_id, source, declared_format in candidates:
        if expected_format in OFFICIAL_MOD_FORMATS and declared_format != expected_format:
            warnings.append(
                f"Skipped hybrid official pack '{sub_id}' from '{mod.id}'. "
                f"It uses format = {declared_format}, and this game build reads format = {expected_format}."
            )
            continue
        selected.append((sub_id, source))
    return selected


def inspect_uninstall_plan(
    game_dir: Path,
    profile_dir: Path | None = None,
) -> UninstallSavePlan:
    """Inspect active saves against deployment metadata before running Uninstall (Vanilla)."""
    resolved_game = game_dir.expanduser().resolve()
    state_meta: dict[str, Any] = {}
    state_path = resolved_game / STATE_FILENAME
    saved_profile: Path | None = None
    if state_path.is_file() and not state_path.is_symlink():
        try:
            raw = json.loads(state_path.read_text(encoding="utf-8"))
            if isinstance(raw, dict):
                state_meta = raw
                if isinstance(raw.get("profile_dir"), str) and raw["profile_dir"]:
                    p_cand = Path(raw["profile_dir"]).expanduser()
                    if saves._is_plain_directory(p_cand):
                        saved_profile = p_cand.resolve()
        except (OSError, json.JSONDecodeError):
            pass

    target_profile: Path | None = None
    if profile_dir is not None:
        raw_cand = profile_dir.expanduser()
        if saves._is_plain_directory(raw_cand):
            target_profile = raw_cand.resolve()
    elif saved_profile is not None:
        target_profile = saved_profile
    else:
        discovered = steam.discover_profile_dirs(resolved_game)
        if discovered:
            target_profile = discovered[0]

    return inspect_uninstall_save_plan(target_profile, state_meta)


def _save_set_digest(value: Any) -> str:
    return sha256_bytes(json.dumps(value, sort_keys=True, separators=(",", ":")).encode("utf-8"))


def _save_set_vanilla_key(stock: dict[str, str]) -> str:
    return _save_set_digest(["vanilla-v1", stock])


def _deployed_save_set_digest(
    game: Path, profile: Path, state: dict[str, Any], stock: dict[str, str],
) -> str:
    """Bind save sets to the observed managed inputs. Editable map trees belong to the save set."""
    if any(state.get(key) for key in (
        "survival_mode", "data_pack_modified", "chainload_dlls", "managed_community_mods",
        "managed_proxy_version_dlls", "managed_chainload_companions", "managed_winmm_files",
        "preserved_foreign_host", "preserved_foreign_winmm",
    )):
        raise ValueError("Separate save sets require a stock game and loader-managed mods without chainloads.")
    for name in (INGAME_CONFIG_FILENAME, INGAME_CONFIG_FILENAME + ".tmp", "modloader_dt.exe", "DirtTownLauncher.exe"):
        path = game / name
        if path.exists() or path.is_symlink():
            raise ValueError(f"Resolve {name} before switching save sets.")

    files: dict[str, str] = {}

    def add_file(path: Path, key: str) -> None:
        if path.is_symlink() or not path.is_file():
            raise ValueError(f"Save set verification requires a regular file ({path.name}).")
        if key == f"game/{CONFIG_FILENAME}":
            # The deployment nonce invalidates stale in-game choices and does not change the loadout.
            config = re.sub(rb"(?m)^# Deployment: [0-9a-f]{32}\r?\n", b"", path.read_bytes())
            files[key] = sha256_bytes(config)
        else:
            files[key] = sha256_file(path)

    def add_tree(root: Path, prefix: str, allowed: set[str] | None) -> None:
        if root.is_symlink():
            raise ValueError(f"Save set verification rejects symlinked folders ({root.name}).")
        if not root.exists():
            return
        for child in sorted(root.iterdir()):
            if allowed is not None and child.name not in allowed:
                raise ValueError(f"Unmanaged entry prevents save set switching ({root.name}/{child.name}).")
            if child.is_dir() and not child.is_symlink():
                add_tree(child, f"{prefix}/{child.name}", None)
            else:
                add_file(child, f"{prefix}/{child.name}")

    native_dir = state.get("native_mods_dir", "mods")
    for name in ("mods", NATIVE_ISOLATED_MODS_DIR):
        owned = set(state.get("managed_native_mods", ())) if native_dir == name else set()
        add_tree(game / name, f"game/{name}", owned)
    overlays = set(state.get("managed_overlays", ()))
    add_tree(game / OVERLAYS_DIR_NAME, f"game/{OVERLAYS_DIR_NAME}",
             overlays | {"order.toml", "site_edits.toml"} if overlays else set())
    add_tree(profile / "mods", "profile/mods", set(state.get("managed_official_mods", ())))

    stock_names = {name.lower() for name in stock}
    dlls = {name.lower() for name in state.get("managed_providers", ())}
    if state.get("host_dll") == HOST_DLL_NAME:
        dlls.add(HOST_DLL_NAME)
    for path in game.iterdir():
        name = path.name.lower()
        if name.endswith(".dll") and name not in stock_names:
            if name not in dlls:
                raise ValueError(f"Unmanaged DLL prevents save set switching ({path.name}).")
            add_file(path, f"game/{path.name}")
        elif name.endswith(".toml") and name.startswith(("dt_", "settings.")):
            if not state:
                raise ValueError(f"Unmanaged config prevents save set switching ({path.name}).")
            add_file(path, f"game/{path.name}")
    if not {f"game/{name}" for name in dlls}.issubset(key.lower() for key in files):
        raise ValueError("A runtime DLL recorded in the deployment is missing.")
    if state.get("host_dll") and f"game/{CONFIG_FILENAME}" not in files:
        raise ValueError("The recorded deployment is missing its runtime configuration.")
    add_tree(game / "mod_configs", "game/mod_configs", None if state else set())
    return _save_set_digest([stock, state.get("enabled_mods", []), state.get("overlay_order", []), files])


def _save_set_source(
    game: Path, profile: Path, state: dict[str, Any], stock: dict[str, str], pending: bool,
) -> tuple[str | None, str | None]:
    if pending:
        return None, None
    actual = _deployed_save_set_digest(game, profile, state, stock)
    vanilla = _save_set_vanilla_key(stock)
    if not state:
        return vanilla, vanilla
    recorded = state.get("save_set_context")
    if (not isinstance(recorded, dict) or recorded.get("stock") != stock
            or not isinstance(recorded.get("key"), str) or recorded.get("deployed") != actual):
        raise ValueError("This deployment has no matching save-set identity. Start from vanilla or resume its verified loadout.")
    key = recorded["key"]
    return key, vanilla if key == vanilla else actual


def _verify_save_set_stock(game: Path, stock: Any) -> dict[str, str]:
    if not isinstance(stock, dict) or not stock or "dirttown.exe" not in stock:
        raise ValueError("The save-set deployment is missing its stock verification record.")
    for name, expected in stock.items():
        path = game
        for part in _safe_relpath(name).parts:
            path = path / part
            if path.is_symlink():
                raise ValueError(f"Stock verification rejected a symlink ({name}).")
        if name in NON_RUNTIME_STOCK_FILES:
            continue
        if not path.is_file() or sha256_file(path) != expected:
            raise ValueError(f"Stock verification failed before save set switching ({name}).")
    return stock


def _check_no_pending_apply(data_dir: Path, game_dir: Path) -> None:
    if pending_deployment(data_dir, game_dir):
        raise ValueError("An unfinished Apply has recovery data. Run recover-apply before changing this installation.")


def _resolve_deployment_profile(game: Path, supplied: Path, *, explicit: bool) -> Path:
    raw = supplied.expanduser().absolute()
    if not saves._is_plain_directory(raw):
        raise ValueError(f"Choose an existing, regular Dirt Town profile folder: {supplied}")
    candidate = expand_windows_short_path(raw)
    if not candidate.is_relative_to(game):
        resolved = candidate.resolve()
        if not resolved.is_relative_to(game):
            return resolved
    if not explicit:
        raise ValueError("Select the exact offline profile folder before changing its deployment.")
    return validate_offline_profile(game, candidate)


def resolve_save_operation_profile(game_dir: Path | None, profile_dir: Path | None) -> Path:
    """Resolve an explicit profile or a single discovered profile for the selected game."""
    game = game_dir.expanduser().resolve() if game_dir is not None else None
    explicit = profile_dir is not None
    if profile_dir is None:
        if game is None:
            raise ValueError("Select the Dirt Town game folder or choose a profile under Advanced.")
        profiles = steam.discover_profile_dirs(game)
        if not profiles:
            raise ValueError("No Dirt Town profile was found. Launch the game once or choose a profile under Advanced.")
        if len(profiles) > 1:
            raise ValueError("Multiple Dirt Town profiles were found. Choose a profile under Advanced.")
        profile_dir = profiles[0]

    profile = profile_dir.expanduser()
    if not saves._is_plain_directory(profile):
        raise ValueError("Choose an existing, regular Dirt Town profile folder under Advanced.")
    return _resolve_deployment_profile(game, profile, explicit=explicit) if game is not None else profile.resolve()


def require_steam_launch_ready(
    game_dir: Path | None, data_dir: Path, profile_dir: Path | None,
) -> None:
    """Check only the selected installation and a known profile for pending recovery."""
    if game_dir is None:
        return
    game = game_dir.expanduser().resolve()
    data = data_dir.expanduser().resolve()
    # An overlapping game and data directory cannot have an Apply journal.
    if not data.is_relative_to(game) and not game.is_relative_to(data):
        _check_no_pending_apply(data, game)

    try:
        profile = resolve_save_operation_profile(game, profile_dir)
    except ValueError:
        return
    saves.require_no_pending_loader_restore(profile)

    from save_sets import has_pending_save_switch

    if has_pending_save_switch(profile):
        raise ValueError("Retry the pending save-set switch through the interrupted Apply or Uninstall before launching.")


def _check_profile_recovery(
    selected: Path | None, owner: Path | None, *, switch_saves: bool, action: str,
) -> None:
    from save_sets import has_pending_save_switch

    # Changing the selected profile can still remove the owner's deployed
    # maps and the receipt needed to complete an interrupted switch.
    for profile in (selected, owner if owner != selected else None):
        if profile is None:
            continue
        saves.require_no_pending_loader_restore(profile)
        if not (switch_saves and profile == selected) and has_pending_save_switch(profile):
            raise ValueError(f"Retry the pending save-set switch before {action}.")


def _receipt_deployment_profile(game: Path, value: Any, selected: Path | None) -> Path | None:
    if not isinstance(value, str) or not value:
        return None
    candidate = Path(value).expanduser()
    if not candidate.is_absolute():
        raise ValueError("The last Apply has an invalid profile folder record.")
    return _resolve_deployment_profile(game, candidate, explicit=candidate == selected)


def _check_offline_backup_folder(profile: Path) -> None:
    backup = PurePosixPath(saves.SAVE_BACKUP_DIR_NAME)
    if not _install_directory_exists(profile, backup):
        return
    lock = profile / backup / "loader.lock"
    try:
        info = lock.lstat()
    except FileNotFoundError:
        return
    if (not stat.S_ISREG(info.st_mode) or info.st_nlink > 1
            or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
        raise ValueError(f"The offline profile backup lock must be a regular local file: {lock}")


def recover_failed_apply(
    game_dir: Path, data_dir: Path, profile_dirs: Sequence[Path] = (),
) -> int:
    """Restore deployment files recorded by an interrupted Apply."""
    game = game_dir.expanduser().resolve()
    data = data_dir.expanduser().resolve()
    if data.is_relative_to(game) or game.is_relative_to(data):
        raise ValueError("Choose loader storage outside the Steam game directory")
    profiles = tuple(_resolve_deployment_profile(game, path, explicit=True) for path in profile_dirs)
    offline = next((profile for profile in profiles if profile.is_relative_to(game)), None)
    with operation_lock(data):
        if saves.is_dirt_town_running():
            raise ValueError("Close Dirt Town before recovering an interrupted Apply.")
        return recover_deployment(data, game, profiles, offline_profile=offline)


def deploy_to_steam(
    game_dir: Path,
    enabled_mods: list[ModPackage],
    kit_dir: Path,
    data_dir: Path,
    loader_dir: Path,
    provider_paths: dict[str, Path | None] | None = None,
    priorities: dict[str, int] | None = None,
    verify_depot: bool = True,
    chainload_dlls: list[str] | tuple[str, ...] | None = None,
    preserve_foreign_host: bool = True,
    overlay_order: list[str] | None = None,
    profile_dir: Path | None = None,
    allow_unknown_build_survival: bool = True,
    try_unknown_host: bool = False,
    full_verify: bool = False,
    backup_saves: bool = True,
    chainload_mods_dirs: dict[str, str] | Sequence[str] | None = None,
    omitted_mod_ids: Collection[str] = (),
    switch_saves: bool = False,
    expected_profile_exe_sha256: str | None = None,
    load_preserved_chainload: bool | None = None,
    official_only: Collection[str] = (),
) -> dict:
    """Deploy the selected loadout and undo recorded installation writes if Apply fails."""
    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    provider_paths = provider_paths or {}
    priorities = priorities or {}
    requested_iso_dirs = parse_chainload_mods_dir_specs(chainload_mods_dirs)
    warnings: list[str] = []
    skipped_mods: list[str] = []
    if switch_saves:
        if not verify_depot:
            raise ValueError("Separate save sets require full stock verification.")
        full_verify = True

    if data_dir.is_relative_to(game_dir) or game_dir.is_relative_to(data_dir):
        raise ValueError("Choose loader storage outside the Steam game directory")

    selected_profile = None
    if profile_dir is not None:
        selected_profile = _resolve_deployment_profile(game_dir, profile_dir, explicit=True)
    offline_profile = selected_profile if selected_profile is not None and selected_profile.is_relative_to(game_dir) else None
    if offline_profile is not None:
        _check_offline_backup_folder(offline_profile)

    with operation_lock(data_dir), ExitStack() as locks:
        _check_no_pending_apply(data_dir, game_dir)
        pending_foreign_restores = _read_foreign_restores(game_dir)
        pending_foreign_aliases = {entry.backup for entry in pending_foreign_restores.values()}
        now_ns = time.time_ns()
        selected_revisions = {mod.id: mod.revision_sha256 for mod in enabled_mods if mod.revision_sha256 is not None}
        if selected_revisions:
            enabled_mods = [
                _load_retained_mod(data_dir, mod.id, mod.revision_sha256) if mod.revision_sha256 is not None else mod
                for mod in enabled_mods
            ]
        check_mod_requirements(enabled_mods)

        # Read previous deployment state up front so stock/provider/file fingerprints and stale cleanup carry forward.
        prev_native_mods: set[str] = set()
        prev_native_dir_name = "mods"
        prev_providers: set[str] = set()
        prev_proxy_version_dlls: set[str] = set()
        prev_proxy_version_digests: dict[str, str] = {}
        prev_managed_iso_dirs: set[str] = set()
        prev_winmm_files: list[str] = []
        prev_winmm_digests: dict[str, str] = {}
        prev_winmm_sha: str | None = None
        prev_overlays: set[str] = set()
        prev_community_mods: set[str] = set()
        prev_official_mods: set[str] = set()
        prev_maps: set[str] = set()
        prev_profile_dir: Path | None = None
        prev_host_sha: str | None = None
        preserved_foreign_host: str | None = None
        preserved_foreign_sha: str | None = None
        preserved_foreign_winmm: str | None = None
        preserved_foreign_winmm_sha: str | None = None
        prev_stock_fps: dict[str, Any] = {}
        prev_provider_fps: dict[str, Any] = {}
        prev_deployed_fps: dict[str, Any] = {}
        state_path = game_dir / STATE_FILENAME
        old: dict[str, Any] = {}
        if switch_saves and state_path.is_symlink():
            raise ValueError("Save set switching rejects a symlinked deployment receipt.")
        if state_path.is_file() and not state_path.is_symlink():
            try:
                old = json.loads(state_path.read_text(encoding="utf-8"))
                prev_native_mods = set(old.get("managed_native_mods", old.get("managed_mods", [])))
                nmd = old.get("native_mods_dir")
                if nmd in ("mods", NATIVE_ISOLATED_MODS_DIR):
                    prev_native_dir_name = nmd
                prev_providers = set(old.get("managed_providers", []))
                prev_proxy_version_dlls = {d for d in old.get("managed_proxy_version_dlls", []) if isinstance(d, str)}
                prev_proxy_version_digests = _recorded_file_digests(old, "proxy_version_alias_sha256")
                prev_managed_iso_dirs = {d for d in old.get("managed_isolated_mods_dirs", []) if isinstance(d, str)}
                prev_winmm_files = [f for f in old.get("managed_winmm_files", []) if isinstance(f, str)]
                prev_winmm_digests = _recorded_file_digests(old, "winmm_companion_sha256")
                prev_winmm_sha = _read_recorded_digest(old.get("winmm_sha256"))
                prev_overlays = {o for o in old.get("managed_overlays", []) if isinstance(o, str)}
                prev_community_mods = {c for c in old.get("managed_community_mods", []) if isinstance(c, str)}
                prev_official_mods = {o for o in old.get("managed_official_mods", []) if isinstance(o, str)}
                prev_maps = {m for m in old.get("managed_maps", []) if isinstance(m, str)}
                prev_host_sha = old.get("host_sha256")
                pf = old.get("preserved_foreign_host")
                if pf in (PRESERVED_FOREIGN_HOST_NAME, RESTORE_ONLY_FOREIGN_HOST_NAME) and os.path.lexists(game_dir / pf):
                    preserved_foreign_host = pf
                    preserved_foreign_sha = _read_recorded_digest(old.get("preserved_foreign_host_sha256"))
                pw = old.get("preserved_foreign_winmm")
                if pw == PRESERVED_FOREIGN_WINMM_NAME and os.path.lexists(game_dir / pw):
                    preserved_foreign_winmm = pw
                    preserved_foreign_winmm_sha = _read_recorded_digest(old.get("preserved_foreign_winmm_sha256"))
                if isinstance(old.get("stock_fingerprints"), dict):
                    prev_stock_fps = old["stock_fingerprints"]
                if isinstance(old.get("provider_fingerprints"), dict):
                    prev_provider_fps = old["provider_fingerprints"]
                if isinstance(old.get("deployed_fingerprints"), dict):
                    prev_deployed_fps = old["deployed_fingerprints"]
            except (OSError, ValueError, AttributeError):
                if switch_saves:
                    raise ValueError("The previous deployment receipt cannot verify the outgoing save set.")
        if isinstance(old, dict):
            prev_profile_dir = _receipt_deployment_profile(game_dir, old.get("profile_dir"), selected_profile)
        if preserved_foreign_host in pending_foreign_aliases or preserved_foreign_winmm in pending_foreign_aliases:
            raise ValueError("Finish Uninstall before applying over a pending DLL restore.")

        exe = game_dir / "dirttown.exe"
        if not exe.is_file() or exe.is_symlink():
            raise ValueError(f"dirttown.exe not found in {game_dir}")
        stock_fps_out: dict[str, list[Any]] = {}
        stock_digests: dict[str, str] = {}
        exe_hash = _resolve_stock_file_sha256(
            exe,
            "dirttown.exe",
            prev_stock_fps,
            stock_fps_out,
            now_ns=now_ns,
            full_verify=full_verify or expected_profile_exe_sha256 is not None or bool(selected_revisions),
        )
        if expected_profile_exe_sha256 is not None and exe_hash != expected_profile_exe_sha256:
            raise ValueError("Dirt Town changed since the profile was resolved. Load the profile again for this build.")
        stock_digests["dirttown.exe"] = exe_hash
        detected_build, manifest_name = detect_stock_build(exe_hash, loader_dir)
        steam_branch, steam_manifest_build = steam.detect_steam_branch(game_dir)
        data_pack_modified = False
        survival_mode = False
        stock_manifest: dict[str, str] = {}

        # Determine whether update-safe survival mode applies on an unrecognized build.
        for mod in enabled_mods:
            if mod.held_for_review():
                raise ValueError(f"{mod.name} ({mod.id}): {_HELD_MESSAGE}")
            if mod.has_avatar_crash(exe_hash):
                raise ValueError(f"{mod.name} ({mod.id}): {_AVATAR_UPDATE}")
        candidate_surviving = [mod for mod in enabled_mods if mod.manifest_supports_exe(exe_hash)]
        incompatible_pins = [mod.id for mod in enabled_mods if mod.id in selected_revisions
                             and not _pinned_revision_fits(mod, exe_hash, detected_build, steam_branch)]
        if incompatible_pins:
            raise ValueError(f"Pinned revisions do not support this Dirt Town executable: {', '.join(sorted(incompatible_pins))}.")
        if try_unknown_host:
            if detected_build or not allow_unknown_build_survival or switch_saves:
                raise ValueError("Host trials require an unrecognized build with survival mode and no save switching.")
            if steam_manifest_build in {bid for bid, _ in KNOWN_STOCK_BUILDS.values()}:
                raise ValueError("The installed executable differs from a known Steam build. Verify the game files in Steam.")
            warnings.append("Experimental runtime host trial. Compatibility is unverified. Pinned plugins remain restricted.")
        can_survive_unknown = (
            detected_build is None
            and allow_unknown_build_survival
            and (try_unknown_host or bool(candidate_surviving) or bool(chainload_dlls))
        )

        if can_survive_unknown:
            survival_mode = True
            active_build = steam_manifest_build or "unknown"
            warnings.append(
                f"Unrecognized Dirt Town build ({active_build}) detected — running in update-safe survival mode."
            )
            excluded_ids = {mod.id for mod in enabled_mods if not mod.supports_exe(exe_hash)}
            blocked = _blocked_mod_requirements(enabled_mods, excluded_ids)
            effective_enabled = [mod for mod in candidate_surviving if mod.id not in blocked]
            if not effective_enabled and not chainload_dlls and not try_unknown_host:
                raise ValueError(f"No selected mods can run in survival mode on build {active_build}.")
            for mod in enabled_mods:
                if mod.id in excluded_ids:
                    skipped_mods.append(mod.id)
                    warnings.append(
                        f"Skipped pinned native mod '{mod.id}' ({mod.name}) on build {active_build}."
                    )
                elif mod.id in blocked:
                    skipped_mods.append(mod.id)
                    warnings.append(
                        f"Skipped '{mod.id}' because it requires {', '.join(blocked[mod.id])}."
                    )
        else:
            if detected_build is None:
                # Steam's build number is useful for diagnostics, never for choosing a checksum list.
                if steam_manifest_build and re.fullmatch(r"[0-9]{1,16}", steam_manifest_build):
                    if steam_manifest_build in {bid for bid, _ in KNOWN_STOCK_BUILDS.values()}:
                        raise ValueError(
                            f"Steam reports build {steam_manifest_build}, but dirttown.exe does not match. "
                            "Verify the game files in Steam before applying mods."
                        )
                    raise ValueError(
                        f"Steam reports build {steam_manifest_build}. This loader does not recognize "
                        "dirttown.exe. Use a supported game build or update the loader and mods."
                    )
                raise ValueError(
                    "Expected untouched stock files. Build verification failed for dirttown.exe. "
                    "Check the game folder and the supported builds."
                )
            if verify_depot:
                if manifest_name is None:
                    raise ValueError(f"Missing stock file checksum manifest for build {detected_build}")
                stock_manifest = load_stock_manifest(loader_dir, manifest_name)
                bad = _check_stock_files(
                    game_dir,
                    stock_manifest,
                    prev_stock_fps=prev_stock_fps,
                    out_stock_fps=stock_fps_out,
                    known_hashes={"dirttown.exe": exe_hash},
                    out_digests=stock_digests,
                    now_ns=now_ns,
                    full_verify=full_verify,
                )
                hard_bad: list[str] = []
                soft_bad: list[str] = []
                doc_bad: list[str] = []
                for name in bad:
                    if name in NON_RUNTIME_STOCK_FILES:
                        doc_bad.append(name)
                    elif (
                        name in SOFT_STOCK_FILES
                        and (game_dir / name).is_file()
                        and not (game_dir / name).is_symlink()
                    ):
                        soft_bad.append(name)
                    else:
                        hard_bad.append(name)
                if hard_bad:
                    preview = ", ".join(hard_bad[:5]) + (" ..." if len(hard_bad) > 5 else "")
                    raise ValueError(
                        f"Stock build {detected_build} verification failed for {len(hard_bad)} file(s): {preview}. "
                        "Run 'Verify integrity of game files' in Steam to restore missing or modified stock files."
                    )
                if soft_bad:
                    data_pack_modified = "data.pack" in soft_bad
                    if data_pack_modified:
                        warnings.append(
                            "Modified data.pack detected (compatible — likely from another mod manager). "
                            "Stock dirttown.exe verified."
                        )
                if doc_bad:
                    preview = ", ".join(doc_bad)
                    warnings.append(
                        f"Non-runtime documentation file(s) missing or modified ({preview}) — continuing because "
                        "stock dirttown.exe, shaders, and runtime libraries verified. "
                        "Run 'Verify integrity of game files' in Steam to restore stock docs if desired."
                    )
            active_build = detected_build

            for mod in enabled_mods:
                if not mod.manifest_supports_exe(exe_hash):
                    raise ValueError(
                        f"{mod.name} ({mod.id}) does not support the installed build ({active_build}). "
                        + _native_profile_gap(mod, active_build)
                    )
            effective_enabled = list(enabled_mods)

        for mod in effective_enabled:
            if mod.is_native and exe_hash not in (mod.stock_exe_sha256, *mod.supported_exe_sha256):
                if mod.is_shader_pack and not mod.is_plugin:
                    count = _shader_input_check(mod, game_dir, detected_build)
                    warnings.append(f"{mod.id}: unverified build. Matched {count} local shader inputs.")
                else:
                    warnings.append(f"{mod.id}: unverified build. The plugin opts into runtime checks.")
        check_mod_conflicts(effective_enabled)

        # Partition enabled mods by deployment domain.
        native_enabled = [m for m in effective_enabled if m.is_native]
        proxy_version_mods = _order_chainload_proxies(
            [m for m in effective_enabled if m.kind == "proxy_version"], priorities,
        )
        proxy_winmm_mods = [m for m in effective_enabled if m.kind == "proxy_winmm"]
        overlay_mods = _order_overlay_mods([m for m in effective_enabled if m.kind == "overlay"], overlay_order)
        official_mods = [m for m in effective_enabled if m.kind == "official"]
        map_mods = [m for m in effective_enabled if m.kind == "map"]
        community_mods = [m for m in effective_enabled if m.kind == "community"]

        content_only = set(official_only)
        if content_only - {mod.id for mod in community_mods}:
            raise ValueError("--official-only requires an enabled hybrid community mod.")
        shared_mods = [mod for mod in community_mods if mod.id not in content_only]

        # Resolve user profile dir (required only when official or map mods are enabled).
        effective_profile_dir = selected_profile
        discovered_profiles: list[Path] = []
        if effective_profile_dir is None:
            discovered_profiles = steam.discover_profile_dirs(game_dir)
            if prev_profile_dir is not None:
                effective_profile_dir = prev_profile_dir
            else:
                if switch_saves and len(discovered_profiles) != 1:
                    raise ValueError("Choose the exact Dirt Town profile folder before switching save sets.")
                if discovered_profiles:
                    effective_profile_dir = discovered_profiles[0]

        if content_only and (not detected_build or (not selected_profile and len(discovered_profiles) != 1)):
            raise ValueError("--official-only requires a verified executable and one selected profile.")
        if (official_mods or map_mods or content_only) and effective_profile_dir is None:
            raise ValueError(
                "Dirt Town user profile directory was not found. "
                "Launch Dirt Town once to create it, or specify --profile-dir."
            )

        # Pre-validate proxy DLLs, community DLLs, winmm companions, providers, and shader packs BEFORE mutating game_dir.
        proxy_version_payloads: list[tuple[str, Path, str]] = []  # (target_dll_name, src_path, sha256)
        new_proxy_version_dlls: set[str] = set()
        reviewed_companions: list[_ChainloadCompanion] = []
        for pmod in proxy_version_mods:
            dll_rel = _safe_relpath(str(pmod.deploy_meta.get("dll_rel", HOST_DLL_NAME)))
            src_dll = pmod.root_dir / dll_rel
            verify_win64_dll(src_dll)
            if is_our_runtime_host_dll(src_dll):
                raise ValueError(
                    f"Refusing to deploy {pmod.id} as a chainload proxy: {src_dll.name} is Dirt Town Native Mod Loader's "
                    "own runtime host and would bootstrap plugins twice."
                )
            p_sha = _file_digest(src_dll)
            if (dll_rel.as_posix() == HOST_DLL_NAME and p_sha == _DTML_240_DLL_SHA256
                    and pmod.source_format != CHAINLOAD_ADAPTER_SOURCE_FORMAT):
                reviewed_dtml = _reviewed_dtml_companions(pmod.root_dir, p_sha)
                reviewed_companions.extend(
                    _ChainloadCompanion(pmod.id, pmod.root_dir, path, path, digest)
                    for path, digest in reviewed_dtml.items()
                )
            target_name = _proxy_version_target_name(pmod.id)
            if target_name in new_proxy_version_dlls:
                raise ValueError(f"Multiple selected version proxies target {target_name}.")
            new_proxy_version_dlls.add(target_name)
            _require_proxy_version_destination(
                game_dir, target_name, prev_proxy_version_dlls, prev_deployed_fps, prev_proxy_version_digests,
            )
            proxy_version_payloads.append((target_name, src_dll, p_sha))

        proxy_winmm_payload: tuple[Path, str, list[tuple[PurePosixPath, Path, object, str | None]]] | None = None
        foreign_winmm_backup_bytes: bytes | None = None
        winmm = game_dir / WINMM_DLL_NAME
        prev_winmm_managed = WINMM_DLL_NAME in prev_winmm_files
        prev_winmm_fp = prev_deployed_fps.get(WINMM_DLL_NAME)
        desired_winmm_files: set[str] = set()
        if proxy_winmm_mods:
            wmod = proxy_winmm_mods[0]
            w_rel = _safe_relpath(str(wmod.deploy_meta.get("dll_rel", WINMM_DLL_NAME)))
            w_src = wmod.root_dir / w_rel
            verify_win64_dll(w_src)
            w_sha = sha256_file(w_src)
            w_companions: list[tuple[PurePosixPath, Path, object, str | None]] = []
            previous_paths = {os.path.normcase(name): name for name in prev_winmm_files}
            desired_winmm_files.add(WINMM_DLL_NAME)
            for comp_str in wmod.deploy_meta.get("companion_files", []):
                c_rel = _winmm_companion_path(str(comp_str))
                target_key = os.path.normcase(c_rel.as_posix())
                if target_key in desired_winmm_files:
                    raise ValueError(f"Multiple WinMM companion files target {c_rel}")
                desired_winmm_files.add(target_key)
                c_src = wmod.root_dir / c_rel
                source = _winmm_companion_stat(wmod.root_dir, c_rel)
                if source is None:
                    raise ValueError(f"Missing or unsafe winmm companion file in {wmod.id}: {comp_str}")
                if c_rel.suffix.lower() == ".dll":
                    verify_win64_dll(c_src)
                previous = previous_paths.get(target_key)
                fingerprint = prev_deployed_fps.get(previous) if previous is not None else None
                digest = prev_winmm_digests.get(previous) if previous is not None else None
                _should_copy_winmm_companion(game_dir, c_rel, c_src, fingerprint, digest)
                w_companions.append((c_rel, c_src, fingerprint, digest))
            proxy_winmm_payload = (w_src, w_sha, w_companions)
            if WINMM_DLL_NAME in pending_foreign_restores:
                raise ValueError(f"A pending {WINMM_DLL_NAME} restore conflicts with this deployment.")
            foreign_winmm_backup_bytes = _winmm_original(winmm, prev_winmm_managed, prev_winmm_fp, prev_winmm_sha)
            if foreign_winmm_backup_bytes is not None:
                preserved_foreign_winmm = PRESERVED_FOREIGN_WINMM_NAME
                preserved_foreign_winmm_sha = sha256_bytes(foreign_winmm_backup_bytes)

        for cmod in shared_mods:
            for raw_dll in cmod.deploy_meta.get("code_dlls", []):
                c_dll = cmod.root_dir / _safe_relpath(str(raw_dll))
                verify_win64_dll(c_dll)

        for omod in overlay_mods:
            for rel_str in omod.deploy_meta.get("overlay_files", []):
                osrc = _overlay_source_path(omod, str(rel_str))
                if not osrc.is_file() or osrc.is_symlink():
                    raise ValueError(f"Missing overlay file in {omod.id}: {rel_str}")

        # Install eligible unchecked native plugins (including hybrid shader-pack plugins such as
        # materials / heavy-shaders) as disabled when the in-game menu is selected.
        enabled_native_ids = {mod.id for mod in native_enabled}
        providers: dict[str, _ProviderPlan] = {}
        for mod in native_enabled:
            providers.update(
                _verified_providers(
                    mod,
                    game_dir,
                    provider_paths,
                    prev_provider_fps=prev_provider_fps,
                    full_verify=full_verify,
                )
            )

        preselected_patches: dict[tuple[str, str], dict[str, Path]] = {}
        installed_native = list(native_enabled)
        if INGAME_CONTROL_ID in enabled_native_ids:
            extra_providers: dict[str, dict[str, _ProviderPlan]] = {}
            selected_providers = providers.copy()
            omitted = set(omitted_mod_ids).union(skipped_mods)
            for mod in discover_mods(kit_dir, data_dir):
                if mod.id in enabled_native_ids or mod.id in omitted or not mod.is_native or not mod.is_plugin:
                    continue
                if not mod.supports_exe(exe_hash):
                    continue
                try:
                    extra = _verified_providers(
                        mod,
                        game_dir,
                        provider_paths,
                        prev_provider_fps=prev_provider_fps,
                        full_verify=full_verify,
                    )
                except (OSError, ValueError):
                    continue
                if any(
                    name in providers and providers[name].expected_sha256 != plan.expected_sha256
                    for name, plan in extra.items()
                ):
                    continue
                if mod.shader_pack is not None:
                    try:
                        sel_main = _select_shader_patches(
                            mod,
                            game_dir,
                            active_build,
                            stock_digests=stock_digests,
                            prev_stock_fps=prev_stock_fps,
                            out_stock_fps=stock_fps_out,
                            now_ns=now_ns,
                            full_verify=full_verify,
                        )
                        sel_clean = (
                            _select_shader_patches_from_list(
                                mod,
                                mod.shader_pack.clean_patch_files,
                                game_dir,
                                active_build,
                                stock_digests=stock_digests,
                                prev_stock_fps=prev_stock_fps,
                                out_stock_fps=stock_fps_out,
                                now_ns=now_ns,
                                full_verify=full_verify,
                            )
                            if mod.shader_pack.clean_patch_files
                            else None
                        )
                        sel_proc = (
                            _select_shader_patches_from_list(
                                mod,
                                mod.shader_pack.procedural_patch_files,
                                game_dir,
                                active_build,
                                stock_digests=stock_digests,
                                prev_stock_fps=prev_stock_fps,
                                out_stock_fps=stock_fps_out,
                                now_ns=now_ns,
                                full_verify=full_verify,
                            )
                            if mod.shader_pack.procedural_patch_files
                            else None
                        )
                    except (OSError, ValueError):
                        continue
                    preselected_patches[(mod.id, "main")] = sel_main
                    if sel_clean is not None:
                        preselected_patches[(mod.id, "clean")] = sel_clean
                    if sel_proc is not None:
                        preselected_patches[(mod.id, "procedural")] = sel_proc
                installed_native.append(mod)
                extra_providers[mod.id] = extra
                providers.update(extra)
            # Service-only plugins can accept this executable even when their
            # framework failed an ABI, provider or shader check earlier.
            blocked = _blocked_mod_requirements(installed_native, set())
            if blocked:
                installed_native = [m for m in installed_native if m.id in enabled_native_ids or m.id not in blocked]
                providers = selected_providers
                for mod in installed_native:
                    providers.update(extra_providers.get(mod.id, {}))
        installed_native_ids = {mod.id for mod in installed_native}

        # Validate shader packs against local stock shaders before mutating game_dir.
        for mod in installed_native:
            if mod.shader_pack is not None:
                if (mod.id, "main") not in preselected_patches:
                    preselected_patches[(mod.id, "main")] = _select_shader_patches(
                        mod,
                        game_dir,
                        active_build,
                        stock_digests=stock_digests,
                        prev_stock_fps=prev_stock_fps,
                        out_stock_fps=stock_fps_out,
                        now_ns=now_ns,
                        full_verify=full_verify,
                    )
                if mod.shader_pack.clean_patch_files and (mod.id, "clean") not in preselected_patches:
                    preselected_patches[(mod.id, "clean")] = _select_shader_patches_from_list(
                        mod,
                        mod.shader_pack.clean_patch_files,
                        game_dir,
                        active_build,
                        stock_digests=stock_digests,
                        prev_stock_fps=prev_stock_fps,
                        out_stock_fps=stock_fps_out,
                        now_ns=now_ns,
                        full_verify=full_verify,
                    )
                if mod.shader_pack.procedural_patch_files and (mod.id, "procedural") not in preselected_patches:
                    preselected_patches[(mod.id, "procedural")] = _select_shader_patches_from_list(
                        mod,
                        mod.shader_pack.procedural_patch_files,
                        game_dir,
                        active_build,
                        stock_digests=stock_digests,
                        prev_stock_fps=prev_stock_fps,
                        out_stock_fps=stock_fps_out,
                        now_ns=now_ns,
                        full_verify=full_verify,
                    )

        # Validate requested explicit chainload DLLs before mutating game_dir.
        # Self-heal any previously misclassified copy of our own runtime host in
        # preserved_foreign_host / dt_chainload_version.dll so it is never chainloaded.
        stale_self_hosts_to_remove: list[str] = []
        if preserved_foreign_host is not None and is_our_runtime_host_dll(game_dir / preserved_foreign_host):
            stale_self_hosts_to_remove.append(preserved_foreign_host)
            warnings.append(
                f"Removed duplicate self-host chainload backup ({preserved_foreign_host}) "
                "so the runtime host does not bootstrap twice."
            )
            preserved_foreign_host = None
            preserved_foreign_sha = None

        managed_proxy_shas = {sha for _, _, sha in proxy_version_payloads}
        previous_load_choice = old.get("load_preserved_chainload") if isinstance(old, dict) else None
        load_preserved = previous_load_choice is not False if load_preserved_chainload is None else load_preserved_chainload
        effective_chainloads: list[str] = []
        unverified_host_backup = preserved_foreign_host is not None and not _foreign_backup_matches(
            game_dir / preserved_foreign_host, preserved_foreign_sha,
        )
        if unverified_host_backup:
            warnings.append(f"Kept unverified version.dll backup {preserved_foreign_host} inactive.")
        use_preserved = (load_preserved and preserved_foreign_host == PRESERVED_FOREIGN_HOST_NAME
                         and not unverified_host_backup and preserved_foreign_sha not in managed_proxy_shas)
        if use_preserved:
            effective_chainloads.append(preserved_foreign_host)
        for target_dll_name, _, _ in proxy_version_payloads:
            if not any(x.lower() == target_dll_name.lower() for x in effective_chainloads):
                effective_chainloads.append(target_dll_name)
        for raw_dll in chainload_dlls or ():
            norm = normalize_chainload_name(raw_dll)
            if norm.lower() in pending_foreign_aliases:
                raise ValueError(f"{norm} is reserved for a pending DLL restore.")
            if (not use_preserved and preserved_foreign_host is not None
                    and norm.lower() == preserved_foreign_host.lower()):
                warnings.append(f"Kept {preserved_foreign_host} as a restore copy with its chainload inactive.")
                continue
            if any(x.lower() == norm.lower() for x in stale_self_hosts_to_remove):
                continue
            cand_path = game_dir / norm
            if cand_path.is_file() and not cand_path.is_symlink() and is_our_runtime_host_dll(cand_path):
                if norm.lower() == PRESERVED_FOREIGN_HOST_NAME.lower():
                    stale_self_hosts_to_remove.append(norm)
                    warnings.append(
                        f"Removed duplicate self-host chainload backup ({norm}) "
                        "so the runtime host does not bootstrap twice."
                    )
                    continue
                raise ValueError(
                    f"Refusing to chainload {norm}: it is another copy of Dirt Town Native Mod Loader's "
                    "own runtime host (would bootstrap plugins twice)."
                )
            if not any(x.lower() == norm.lower() for x in effective_chainloads):
                verify_win64_dll(cand_path)
                effective_chainloads.append(norm)

        # Determine whether version.dll runtime host needs to be deployed.
        need_host = try_unknown_host or (not survival_mode) or bool(installed_native) or bool(effective_chainloads)
        host_bytes: bytes | None = None
        host_sha: str | None = None
        host_src_st: os.stat_result | None = None
        host_src_resolved = ""
        foreign_backup_bytes: bytes | None = None
        host_skip_write = False
        prev_host_fp = prev_deployed_fps.get(HOST_DLL_NAME)
        if need_host:
            if HOST_DLL_NAME in pending_foreign_restores:
                raise ValueError(f"A pending {HOST_DLL_NAME} restore conflicts with this deployment.")
            host_dll = find_host_dll(kit_dir, loader_dir)
            if host_dll is None:
                raise ValueError(
                    f"Runtime host {HOST_DLL_NAME} not found under {kit_dir / 'runtime'}. "
                    "Build it with 'python3 host/build.py --out runtime/version.dll' or use a release ZIP."
                )
            verify_win64_dll(host_dll)
            host_src_st = host_dll.stat()
            host_src_resolved = str(host_dll.resolve())

            existing_host = game_dir / HOST_DLL_NAME
            if existing_host.is_symlink():
                raise ValueError(f"Refusing to overwrite symlink: {existing_host}")
            existing_host_st = existing_host.stat() if existing_host.is_file() else None
            if (
                not full_verify
                and existing_host_st is not None
                and isinstance(prev_host_sha, str)
                and len(prev_host_sha) == 64
                and isinstance(prev_host_fp, list)
                and len(prev_host_fp) == 7
                and prev_host_fp[0] == host_src_st.st_size
                and prev_host_fp[1] == host_src_st.st_mtime_ns
                and prev_host_fp[2] == host_src_st.st_ino
                and prev_host_fp[3] == existing_host_st.st_size
                and prev_host_fp[4] == existing_host_st.st_mtime_ns
                and prev_host_fp[5] == existing_host_st.st_ino
                and prev_host_fp[6] == f"host:{prev_host_sha}|{host_src_resolved}"
            ):
                host_sha = prev_host_sha
                host_skip_write = True
            else:
                host_bytes = host_dll.read_bytes()
                host_sha = sha256_bytes(host_bytes)

                if existing_host_st is not None:
                    existing_sha = sha256_file(existing_host) if full_verify else cached_sha256_file(existing_host, now_ns=now_ns)
                    is_ours = (
                        existing_sha == host_sha
                        or (prev_host_sha is not None and existing_sha == prev_host_sha)
                        or is_our_runtime_host_dll(existing_host)
                    )
                    if not is_ours and preserve_foreign_host:
                        verify_win64_dll(existing_host)
                        foreign_backup_bytes = existing_host.read_bytes()
                        preserved_foreign_sha = sha256_bytes(foreign_backup_bytes)
                        backup_name = (
                            RESTORE_ONLY_FOREIGN_HOST_NAME if preserved_foreign_sha in managed_proxy_shas
                            else PRESERVED_FOREIGN_HOST_NAME
                        )
                        if preserved_foreign_host is not None and preserved_foreign_host != backup_name:
                            _require_foreign_backup_slot(game_dir / preserved_foreign_host)
                        _require_foreign_backup_slot(game_dir / backup_name)
                        preserved_foreign_host = backup_name
                        if load_preserved and backup_name == PRESERVED_FOREIGN_HOST_NAME:
                            effective_chainloads.insert(0, backup_name)
                        warnings.append(f"Preserved existing third-party version.dll as {backup_name}.")

        if len(effective_chainloads) > MAX_ACTIVE_CHAINLOADS:
            raise ValueError(f"The runtime supports up to {MAX_ACTIVE_CHAINLOADS} active chainload DLLs. Disable one before applying.")

        prepared_digests = {name.lower(): digest for name, _, digest in proxy_version_payloads}
        if foreign_backup_bytes is not None:
            assert preserved_foreign_host is not None and preserved_foreign_sha is not None
            prepared_digests[preserved_foreign_host.lower()] = preserved_foreign_sha
        dtml_aliases: list[str] = []
        for name in effective_chainloads:
            key = name.lower()
            digest = prepared_digests.get(key)
            if key not in prepared_digests:
                try:
                    digest = _dtml_file_digest(game_dir, PurePosixPath(name))
                except (OSError, ValueError):
                    digest = None
            if digest == _DTML_240_DLL_SHA256:
                dtml_aliases.append(name)
        if len(dtml_aliases) > 1:
            raise ValueError(f"DTML 2.4.0 would load twice. Enable one of {', '.join(dtml_aliases)} before applying.")
        if dtml_aliases:
            build_issue = _dtml_startup_build_issue(exe_hash)
            if build_issue is not None:
                warnings.append(f"{build_issue.title}. {build_issue.detail}")

        # Namespace isolation: isolate native mod.json plugins in dt_mods/ whenever chainloading or
        # any external mods/-scanning launcher (modloader_dt.exe / DirtTownLauncher.exe) is present.
        has_external_mods_scanner = _has_external_mods_scanner(game_dir)
        native_dir_name = NATIVE_ISOLATED_MODS_DIR if (effective_chainloads or has_external_mods_scanner) else "mods"
        new_deployed_fps: dict[str, list[Any]] = {}
        native_plugin_digests: dict[str, str] = {}

        # Resolve opt-in per-DLL IAT `mods/` isolation mappings against active effective_chainloads
        # and validate every target directory component (rejecting symlinks) BEFORE mutating game_dir.
        effective_chain_by_low = {c.lower(): c for c in effective_chainloads}
        effective_iso_dirs: dict[str, str] = {}
        for req_dll, rel_dir in requested_iso_dirs.items():
            canon_dll = effective_chain_by_low.get(req_dll.lower())
            if canon_dll is None:
                warnings.append(
                    f"Ignored opt-in isolated mods_dir mapping for inactive chainload DLL '{req_dll}'."
                )
                continue
            cur_p = game_dir
            for seg in rel_dir.split("/"):
                cur_p = cur_p / seg
                if cur_p.is_symlink() or (cur_p.exists() and not cur_p.is_dir()):
                    raise ValueError(f"Refusing to use symlink or non-directory for isolated mods_dir: {cur_p}")
            effective_iso_dirs[canon_dll] = rel_dir

        for cl_name in effective_chainloads:
            try:
                cl_rel = _safe_relpath(cl_name)
            except ValueError:
                continue
            cl_path = game_dir / cl_rel
            cl_kind, _ = _inspect_foreign_host_dll(cl_path)
            if cl_kind is None:
                for tname, src_dll, _ in proxy_version_payloads:
                    if tname.lower() == cl_name.lower():
                        cl_kind, _ = _inspect_foreign_host_dll(src_dll)
                        break
            if data_pack_modified and cl_kind == "componentopierce-sideloader":
                warnings.append(
                    f"Chainloaded sideloader '{cl_name}' requires an unmodified stock data.pack "
                    "and will skip loading until stock data.pack is restored."
                )
            if cl_kind == "modloader-api" and cl_name in effective_iso_dirs:
                warnings.append(
                    f"Opt-in IAT mods/ isolation on '{cl_name}' -> '{effective_iso_dirs[cl_name]}': "
                    "ModLoaderApi loaders scan mods/ synchronously during DllMain before post-load IAT patching; "
                    "keep DllMain-sync loaders on default mods/ and isolate EP-hooking loaders instead."
                )

        owned_game_mods = prev_community_mods | (prev_native_mods if prev_native_dir_name == "mods" else set())
        owned_native = owned_game_mods if native_dir_name == "mods" else (
            prev_native_mods if prev_native_dir_name == native_dir_name else set()
        )
        game_targets: list[tuple[str, Collection[str], Collection[str]]] = []
        if installed_native:
            game_targets.append((native_dir_name, [mod.id for mod in installed_native], owned_native))
        if prev_native_mods:
            game_targets.append((prev_native_dir_name, (), ()))
        if shared_mods or prev_community_mods:
            game_targets.append(("mods", [mod.id for mod in shared_mods], owned_game_mods))
        if overlay_mods or prev_overlays:
            game_targets.append((OVERLAYS_DIR_NAME, [mod.id for mod in overlay_mods], prev_overlays))
        _preflight_install_directories(game_dir, game_targets, "mod")
        if overlay_mods and not prev_overlays:
            for name in ("order.toml", "site_edits.toml"):
                target = game_dir / OVERLAYS_DIR_NAME / name
                if target.exists() or target.is_symlink():
                    raise ValueError(f"An unmanaged overlay control file already exists at {target}.")

        adapters = [mod for mod in proxy_version_mods if mod.source_format == CHAINLOAD_ADAPTER_SOURCE_FORMAT]
        previous_companions = _recorded_chainload_companions(old)
        protected_companions: set[PurePosixPath] = set()
        chainload_companion_plan: list[_ChainloadCompanion] = []
        if adapters or reviewed_companions or previous_companions:
            winmm_paths = (path.as_posix() for path, _, _, _ in proxy_winmm_payload[2]) if proxy_winmm_payload else ()
            protected_companions = _chainload_protected_paths(loader_dir, (
                *_chainload_game_receipt_paths(old), *providers, *effective_chainloads, *effective_iso_dirs.values(),
                *winmm_paths, *(f"{folder}/{name}" for folder, names, _ in game_targets for name in names),
                *(f"mods/{mod.id}" for mod in installed_native),
            ))
            chainload_companion_plan = _plan_chainload_companions(
                game_dir, adapters, reviewed_companions, previous_companions, protected_companions,
            )
        cleanup_profile = prev_profile_dir
        same_profile = cleanup_profile == effective_profile_dir
        expected_off_fmt = expected_official_format_for_build(active_build, steam_branch)
        hybrid_official = {
            mod.id: _select_hybrid_official_payloads(mod, expected_off_fmt, warnings, verified=detected_build is not None)
            for mod in community_mods
        } if effective_profile_dir is not None else {}
        for key in content_only:
            if not hybrid_official.get(key):
                raise ValueError(f"No matching independent official payload for {key}.")
        reviewed, other = _shared_loader_access(
            dtml_aliases, effective_chainloads, effective_iso_dirs, has_external_mods_scanner,
        )
        provider_warnings = set()
        for mod in shared_mods:
            problems = _community_loader_issues(
                mod.root_dir, mod.id, reviewed_provider=reviewed, other_provider=other,
                official=bool(hybrid_official.get(mod.id) and detected_build), exe_sha=exe_hash,
            )
            if problems:
                provider_warnings.add(mod.id)
                warnings.extend(f"{mod.id}: {issue.detail}" for issue in problems)
        requested_maps = [str(name) for mod in map_mods for name in mod.deploy_meta.get("site_names", ())]
        requested_official = [str(mod.deploy_meta.get("official_id", mod.id)) for mod in official_mods]
        requested_official.extend(sub_id for payloads in hybrid_official.values() for sub_id, _ in payloads)
        if effective_profile_dir is not None:
            profile_targets = [
                (folder, names, owned if same_profile else ()) for folder, names, owned in (
                    ("sites", requested_maps, prev_maps), ("mods", requested_official, prev_official_mods),
                ) if names
            ]
            _preflight_install_directories(effective_profile_dir, profile_targets, "profile")
        if cleanup_profile is not None:
            _preflight_profile_payloads(
                cleanup_profile, (("mods", prev_official_mods), ("sites", prev_maps)),
                offline=cleanup_profile == offline_profile,
            )
        stale_official = prev_official_mods.difference(requested_official) if same_profile else prev_official_mods
        stale_maps = prev_maps.difference(requested_maps) if same_profile else prev_maps
        deployment_profiles = tuple(dict.fromkeys(
            profile for profile in (
                effective_profile_dir if requested_official or requested_maps else None,
                cleanup_profile if stale_official or stale_maps else None,
            ) if profile is not None
        ))
        offline_deployment = offline_profile if offline_profile in deployment_profiles else None
        if offline_deployment is not None and detected_build is None:
            raise ValueError("Profile deployment in the game folder requires a recognized Dirt Town build.")
        journal = DeploymentJournal(data_dir, game_dir, deployment_profiles, offline_profile=offline_deployment)

        # Decode every selected lane before the first installation write. Reuse the
        # prepared bytes at commit so a later pack cannot invalidate an earlier one.
        shader_plans: dict[str, list[_ShaderWrites]] = {}
        stock_bytes_cache: dict[str, bytes] = {}
        for (mod_id, lane), selected in preselected_patches.items():
            subdir = {"main": "shaders", "clean": "shaders_clean", "procedural": "shaders_procedural"}[lane]
            dst = game_dir / native_dir_name / mod_id / subdir
            mod = next(m for m in installed_native if m.id == mod_id)
            plan = _prepare_shader_writes(mod, selected, game_dir, dst, prev_deployed_fps, stock_bytes_cache, full_verify)
            shader_plans.setdefault(mod_id, []).append(plan)

        site_altering_active = saves.mods_have_site_or_runtime_save_impact(effective_enabled, effective_chainloads)
        save_switch = None
        save_set_key = None
        vanilla_key = None
        _check_profile_recovery(
            effective_profile_dir, cleanup_profile, switch_saves=switch_saves, action="applying another loadout",
        )
        if switch_saves:
            import save_sets
            from packs import compute_mod_content_sha256

            if saves.is_dirt_town_running():
                raise ValueError("Close Dirt Town before switching save sets.")
            if effective_profile_dir is None or (old and prev_profile_dir != effective_profile_dir):
                raise ValueError("Switch save sets from the profile that owns the current deployment.")
            backup_root = effective_profile_dir / saves.SAVE_BACKUP_DIR_NAME
            if backup_root.is_symlink():
                raise ValueError("Save set switching rejects a symlinked backup folder.")
            locks.enter_context(operation_lock(backup_root))
            saves.require_no_pending_loader_restore(effective_profile_dir)
            if survival_mode or data_pack_modified or not stock_manifest or not manifest_name:
                raise ValueError("Separate save sets require an unmodified, recognized stock build.")
            if effective_chainloads or proxy_version_mods or proxy_winmm_mods or community_mods or has_external_mods_scanner:
                raise ValueError("Separate save sets require loader-managed mods without third-party loaders or chainloads.")
            if official_mods and any(
                official_mod_format(mod) != expected_official_format_for_build(active_build, steam_branch)
                for mod in official_mods
            ):
                raise ValueError("Use official packages compatible with this build before switching save sets.")
            _verify_save_set_stock(game_dir, stock_manifest)
            vanilla_key = _save_set_vanilla_key(stock_manifest)
            pending = save_sets.has_pending_save_switch(effective_profile_dir)
            source_key, source_deployment = _save_set_source(game_dir, effective_profile_dir, old, stock_manifest, pending)
            save_set_key = vanilla_key
            if site_altering_active or map_mods:
                contents = [
                    (mod.id, mod.kind, mod.deploy_meta, priorities.get(mod.id, mod.default_priority),
                     compute_mod_content_sha256(mod.root_dir))
                    for mod in sorted(effective_enabled, key=lambda mod: mod.id)
                ]
                save_set_key = _save_set_digest([
                    "modded-v1", vanilla_key, host_sha, contents, [mod.id for mod in overlay_mods],
                    sorted((name, plan.expected_sha256) for name, plan in providers.items()),
                ])
            save_switch = save_sets.prepare_save_switch(
                effective_profile_dir, game_dir, source_key, save_set_key,
                source_sites=tuple(sorted(prev_maps)), target_sites=tuple(sorted(requested_maps)),
                keep_if_new=not site_altering_active and source_key == vanilla_key,
                source_deployment=source_deployment,
            )
            recorded = old.get("save_set_context")
            if pending and save_switch is not None and isinstance(recorded, dict) and recorded.get("key") == save_set_key:
                deployed = _deployed_save_set_digest(game_dir, effective_profile_dir, old, stock_manifest)
                if recorded.get("stock") != stock_manifest or recorded.get("deployed") != deployed:
                    raise ValueError("The pending deployment changed. Restore its loadout before retrying the save switch.")
                save_deployment = vanilla_key if save_set_key == vanilla_key else deployed
                old["save_switch"] = save_sets.finish_save_switch(save_switch, target_deployment=save_deployment)
                return old

        if cleanup_profile is not None:
            # Two loadouts can deploy different revisions to the same map folder.
            # Preserve departing edits separately before installing the new base.
            for name in sorted(prev_maps if save_switch is not None else stale_maps):
                if not SAFE_DIRNAME_RE.fullmatch(name) or ".." in name:
                    continue
                kept = saves.preserve_modified_site_files(
                    cleanup_profile, name, cleanup_profile / "sites" / name, deployed_fingerprints=prev_deployed_fps,
                )
                if kept:
                    warnings.append(f"Backed up {len(kept)} edited file(s) from map '{name}'.")

        # 0. Automatic save safety snapshot BEFORE mutating game_dir or profile_dir.
        vanilla_baseline_id: str | None = None
        save_backup_id: str | None = None
        stashed_modded_backup_id: str | None = None
        if backup_saves and not switch_saves and effective_profile_dir is not None:
            try:
                base_rec = saves.ensure_vanilla_baseline_backup(effective_profile_dir)
                if base_rec is not None:
                    vanilla_baseline_id = base_rec.backup_id
                    save_backup_id = base_rec.backup_id
                if site_altering_active:
                    pre_rec = saves.create_save_backup(
                        effective_profile_dir,
                        reason="before-apply",
                        kind="auto-pre-apply",
                        active_mods=[m.id for m in effective_enabled],
                        dedupe=True,
                    )
                    if pre_rec is not None:
                        save_backup_id = pre_rec.backup_id
                    for rec in saves.list_loader_backups(effective_profile_dir):
                        if rec.kind == "modded-before-vanilla-swap":
                            stashed_modded_backup_id = rec.backup_id
                            break
            except (OSError, ValueError) as exc:
                warnings.append(f"Automatic save backup skipped: {exc}")

        transaction = locks.enter_context(ExitStack())
        transaction.enter_context(journal)
        transaction.callback(_active_deployment.reset, _active_deployment.set(journal))

        if foreign_backup_bytes is not None:
            assert preserved_foreign_host is not None
            backup = game_dir / preserved_foreign_host
            _require_foreign_backup_slot(backup)
            if not _foreign_backup_matches(game_dir / HOST_DLL_NAME, preserved_foreign_sha):
                raise ValueError(f"The existing {HOST_DLL_NAME} changed during Apply.")
            atomic_write(backup, foreign_backup_bytes)

        # 1. Deploy (or clean in survival-without-host mode) version.dll runtime host.
        if need_host:
            if host_skip_write and isinstance(prev_host_fp, list):
                new_deployed_fps[HOST_DLL_NAME] = list(prev_host_fp)
            else:
                assert host_bytes is not None and host_src_st is not None and host_sha is not None
                host_dst = game_dir / HOST_DLL_NAME
                atomic_write(host_dst, host_bytes)
                after_host_st = host_dst.stat()
                new_deployed_fps[HOST_DLL_NAME] = [
                    host_src_st.st_size,
                    host_src_st.st_mtime_ns,
                    host_src_st.st_ino,
                    after_host_st.st_size,
                    after_host_st.st_mtime_ns,
                    after_host_st.st_ino,
                    f"host:{host_sha}|{host_src_resolved}",
                ]
        elif prev_host_sha is not None:
            cur_host = game_dir / HOST_DLL_NAME
            if cur_host.is_file() and not cur_host.is_symlink() and cached_sha256_file(cur_host, now_ns=now_ns) == prev_host_sha:
                _deployment_unlink(cur_host)
                if load_preserved and preserved_foreign_host is not None and _restore_foreign_proxy(
                    game_dir / preserved_foreign_host, cur_host, preserved_foreign_sha,
                ):
                    preserved_foreign_host = None
                    preserved_foreign_sha = None

        # 1b. Remove any stale self-host chainload backups detected during validation.
        for stale_self in stale_self_hosts_to_remove:
            sp = game_dir / stale_self
            if sp.is_file() and not sp.is_symlink() and is_our_runtime_host_dll(sp):
                _deployment_unlink(sp)

        # 2. Deploy proxy_version DLLs (`dt_chainload_<id>.dll`) and remove stale ones.
        preserved_proxy_aliases = _remove_proxy_version_aliases(
            game_dir, (name for name in prev_proxy_version_dlls - new_proxy_version_dlls
                       if not preserved_foreign_host or name.lower() != preserved_foreign_host.lower()),
            prev_deployed_fps, prev_proxy_version_digests,
        )
        warnings.extend(f"Preserved version proxy alias {name!r} because its ownership could not be verified."
                        for name in preserved_proxy_aliases)
        new_proxy_version_digests: dict[str, str] = {}
        for target_dll_name, src_dll, payload_digest in proxy_version_payloads:
            _require_proxy_version_destination(
                game_dir, target_dll_name, prev_proxy_version_dlls, prev_deployed_fps, prev_proxy_version_digests,
            )
            dst_dll = game_dir / target_dll_name
            copied = _copy_file_incremental(
                src_dll,
                dst_dll,
                target_dll_name,
                prev_deployed_fps,
                new_deployed_fps,
                full_verify=full_verify,
                tag="proxy_version",
                expected_sha256=payload_digest,
            )
            if (copied or prev_proxy_version_digests.get(target_dll_name) == payload_digest
                    or sha256_file(dst_dll) == payload_digest):
                new_proxy_version_digests[target_dll_name] = payload_digest

        # 3. Deploy proxy_winmm DLL + tracked companion files and clean stale ones.
        new_winmm_files: list[str] = []
        new_winmm_digests: dict[str, str] = {}
        new_winmm_sha: str | None = None
        if proxy_winmm_payload is not None:
            w_src, w_sha, w_companions = proxy_winmm_payload
            if _winmm_original(winmm, prev_winmm_managed, prev_winmm_fp, prev_winmm_sha) != foreign_winmm_backup_bytes:
                raise ValueError(f"The existing WinMM proxy changed during Apply at {winmm}.")
            if foreign_winmm_backup_bytes is not None:
                bkp_w = game_dir / PRESERVED_FOREIGN_WINMM_NAME
                _require_foreign_backup_slot(bkp_w)
                atomic_write(bkp_w, foreign_winmm_backup_bytes)

            _copy_file_incremental(
                w_src,
                winmm,
                WINMM_DLL_NAME,
                prev_deployed_fps,
                new_deployed_fps,
                full_verify=full_verify or prev_winmm_sha != w_sha,
                tag="proxy_winmm",
            )
            if sha256_file(winmm) != w_sha:
                raise ValueError(f"The selected WinMM proxy changed during Apply at {w_src}.")
            new_winmm_sha = w_sha
            new_winmm_files.append(WINMM_DLL_NAME)
            for c_rel, c_src, fingerprint, previous_digest in w_companions:
                payload_digest = sha256_file(c_src)
                if not _should_copy_winmm_companion(
                    game_dir, c_rel, c_src, fingerprint, previous_digest, source_digest=payload_digest,
                ):
                    continue
                c_dst = game_dir / c_rel
                name = c_rel.as_posix()
                copied = _copy_file_incremental(
                    c_src,
                    c_dst,
                    name,
                    prev_deployed_fps,
                    new_deployed_fps,
                    full_verify=full_verify or previous_digest not in (None, payload_digest),
                    tag="winmm_companion",
                )
                new_winmm_files.append(name)
                if copied or previous_digest == payload_digest or sha256_file(c_dst) == payload_digest:
                    new_winmm_digests[name] = payload_digest

        stale_winmm_files = [name for name in prev_winmm_files if os.path.normcase(name) not in desired_winmm_files]
        if WINMM_DLL_NAME in stale_winmm_files and not _remove_winmm_primary(winmm, prev_winmm_fp, prev_winmm_sha):
            warnings.append(f"Preserved {WINMM_DLL_NAME} because its ownership could not be verified.")
        preserved_companions = _remove_winmm_companions(
            game_dir, (name for name in stale_winmm_files if name != WINMM_DLL_NAME), prev_deployed_fps, prev_winmm_digests,
        )
        warnings.extend(f"Preserved WinMM companion {name} because its ownership could not be verified."
                        for name in preserved_companions)
        if proxy_winmm_payload is None and preserved_foreign_winmm is not None:
            bkp_w = game_dir / preserved_foreign_winmm
            if _restore_foreign_proxy(bkp_w, winmm, preserved_foreign_winmm_sha):
                preserved_foreign_winmm = None
                preserved_foreign_winmm_sha = None
            elif os.path.lexists(bkp_w):
                warnings.append(_retained_backup_message(bkp_w.name))

        new_chainload_companions: dict[str, dict[str, str]] = {}
        for companion in chainload_companion_plan:
            relative = companion.destination
            source = companion.root / companion.source
            if (_winmm_companion_stat(companion.root, companion.source) is None
                    or sha256_file(source) != companion.sha256):
                raise ValueError(f"Chainload companion source {companion.source} changed during Apply. Retry Apply.")
            previous = previous_companions.get(relative)
            if _should_copy_chainload_companion(game_dir, companion, previous):
                name = relative.as_posix()
                _copy_file_incremental(
                    source, game_dir / relative, name, prev_deployed_fps, new_deployed_fps,
                    full_verify=full_verify or (previous is not None and previous[1] != companion.sha256),
                    tag="chainload_companion",
                )
                if _file_digest(game_dir / relative) != companion.sha256:
                    raise ValueError(f"Chainload companion {relative} changed during Apply. Retry Apply.")
                new_chainload_companions[name] = {"owner": companion.owner, "sha256": companion.sha256}
        retained_companions = {companion.destination for companion in chainload_companion_plan}
        preserved_adapters = _remove_chainload_companions(game_dir, previous_companions, retained_companions, protected_companions)
        warnings.extend(f"Preserved chainload companion {name} because its ownership could not be verified."
                        for name in preserved_adapters)
        if dtml_aliases:
            updater_issue = _dtml_updater_issue(game_dir)
            if updater_issue is not None:
                warnings.append(f"{updater_issue.title}. {updater_issue.detail}")

        # 4. Deploy native plugins & shader packs (isolated in dt_mods/ when chainloading, else mods/).
        if prev_native_dir_name != native_dir_name:
            old_native_root = game_dir / prev_native_dir_name
            for old_id in prev_native_mods:
                if ID_PATTERN.fullmatch(old_id):
                    old_dir = old_native_root / old_id
                    if old_dir.is_dir() and not old_dir.is_symlink():
                        _deployment_rmtree(old_dir)
            if old_native_root.is_dir() and not old_native_root.is_symlink():
                try:
                    _deployment_rmdir(old_native_root)
                except OSError:
                    pass

        native_dst_root = game_dir / native_dir_name
        if installed_native:
            _deployment_mkdir(native_dst_root, exist_ok=True)
        if prev_native_dir_name == native_dir_name:
            for stale_id in prev_native_mods - installed_native_ids:
                if ID_PATTERN.fullmatch(stale_id):
                    stale_dir = native_dst_root / stale_id
                    if stale_dir.is_dir() and not stale_dir.is_symlink():
                        _deployment_rmtree(stale_dir)
        if (not installed_native and prev_native_mods and prev_native_dir_name == native_dir_name
                and native_dst_root.is_dir() and not native_dst_root.is_symlink()):
            try:
                _deployment_rmdir(native_dst_root)
            except OSError:
                pass

        for mod in installed_native:
            dst = native_dst_root / mod.id
            if dst.is_symlink():
                raise ValueError(f"Refusing to overwrite symlink: {dst}")
            _deployment_mkdir(dst, parents=True, exist_ok=True)
            mod_rel_prefix = f"{native_dir_name}/{mod.id}"
            mod_root_str = str(mod.root_dir)
            if mod.is_shader_pack:
                for plan in shader_plans.get(mod.id, ()):
                    _commit_shader_writes(plan, new_deployed_fps)
                _deploy_shader_pack(
                    mod, game_dir, dst, prev_deployed_fps=prev_deployed_fps,
                    out_deployed_fps=new_deployed_fps, full_verify=full_verify,
                )
            if mod.is_plugin:
                assert mod.plugin_dll is not None
                if not mod.is_shader_pack:
                    _copy_file_incremental(
                        mod.root_dir / "mod.json",
                        dst / "mod.json",
                        f"{mod_rel_prefix}/mod.json",
                        prev_deployed_fps,
                        new_deployed_fps,
                        full_verify=full_verify,
                        tag="manifest",
                        src_id=f"{mod_root_str}/mod.json",
                    )
                dll_key = f"{mod_rel_prefix}/{mod.plugin_dll_name}"
                digest = _file_digest(mod.plugin_dll)
                if digest in _HELD_DLLS.values():
                    raise ValueError(f"{mod.name} ({mod.id}): {_HELD_MESSAGE}")
                if exe_hash in _EXPANDED_AVATAR_EXES and digest in _AVATAR_CRASH_DLLS.values():
                    raise ValueError(f"{mod.name} ({mod.id}): {_AVATAR_UPDATE}")
                _copy_file_incremental(
                    mod.plugin_dll,
                    dst / mod.plugin_dll_name,
                    dll_key,
                    prev_deployed_fps,
                    new_deployed_fps,
                    full_verify=full_verify,
                    tag="plugin_dll",
                    src_id=str(mod.plugin_dll),
                    expected_sha256=digest,
                )
                native_plugin_digests[dll_key] = digest

            for rel_asset in mod.assets:
                rel_p = _safe_relpath(rel_asset)
                rel_posix = rel_p.as_posix()
                asset_src = mod.root_dir / rel_p
                asset_dst = dst / rel_p
                _copy_file_incremental(
                    asset_src,
                    asset_dst,
                    f"{mod_rel_prefix}/{rel_posix}",
                    prev_deployed_fps,
                    new_deployed_fps,
                    full_verify=full_verify,
                    tag="asset",
                    src_id=f"{mod_root_str}/{rel_posix}",
                )
        preserved_native_files = _prune_native_revision_files(
            game_dir, native_dir_name, installed_native_ids & owned_native, prev_deployed_fps, new_deployed_fps,
        )
        warnings.extend(f"Preserved obsolete mod file {name} because its previous deployment could not be verified."
                        for name in preserved_native_files)

        # 5. Deploy verified provider DLLs and remove unused previously managed providers.
        for stale_prov in prev_providers - set(providers):
            p = game_dir / stale_prov
            if p.is_file() and not p.is_symlink():
                _deployment_unlink(p)
        new_provider_fps: dict[str, list[Any]] = {}
        for fname, plan in providers.items():
            dst_prov = game_dir / fname
            if dst_prov.is_symlink():
                raise ValueError(f"Refusing to overwrite symlink: {dst_prov}")
            if plan.skip_write:
                new_provider_fps[fname] = list(plan.fingerprint)
            else:
                assert plan.content is not None
                atomic_write(dst_prov, plan.content)
                after_prov_st = dst_prov.stat()
                fp = list(plan.fingerprint)
                fp[5] = after_prov_st.st_size
                fp[6] = after_prov_st.st_mtime_ns
                fp[7] = after_prov_st.st_ino
                new_provider_fps[fname] = fp

        # 6. Deploy non-destructive overlay mods into <game_dir>/dt_overlays/<id>/ + order.toml + site_edits.toml.
        overlays_root = game_dir / OVERLAYS_DIR_NAME
        new_overlay_ids = {m.id for m in overlay_mods}
        for stale_ov in prev_overlays - new_overlay_ids:
            if ID_PATTERN.fullmatch(stale_ov):
                sdir = overlays_root / stale_ov
                if sdir.is_dir() and not sdir.is_symlink():
                    _deployment_rmtree(sdir)

        if overlay_mods:
            _deployment_mkdir(overlays_root, exist_ok=True)
            for omod in overlay_mods:
                odst = overlays_root / omod.id
                if odst.is_symlink():
                    raise ValueError(f"Refusing to overwrite symlink: {odst}")
                _deployment_mkdir(odst, parents=True, exist_ok=True)
                desired_ov: set[PurePosixPath] = set()
                for rel_str in omod.deploy_meta.get("overlay_files", []):
                    rel_p = _safe_relpath(str(rel_str))
                    desired_ov.add(rel_p)
                    src_p = _overlay_source_path(omod, rel_p.as_posix())
                    dst_p = odst / rel_p
                    rel_ov_key = dst_p.relative_to(game_dir).as_posix()
                    _copy_file_incremental(
                        src_p,
                        dst_p,
                        rel_ov_key,
                        prev_deployed_fps,
                        new_deployed_fps,
                        full_verify=full_verify,
                        tag="overlay",
                    )
                for existing in sorted(odst.rglob("*"), reverse=True):
                    if existing.is_symlink():
                        continue
                    rel_e = PurePosixPath(existing.relative_to(odst).as_posix())
                    if existing.is_file() and rel_e not in desired_ov:
                        _deployment_unlink(existing)
                    elif existing.is_dir():
                        try:
                            _deployment_rmdir(existing)
                        except OSError:
                            pass
            atomic_write(overlays_root / "order.toml", _format_overlay_order_toml(overlay_mods).encode("utf-8"))
            site_edits_text = _format_site_edits_toml(overlay_mods)
            se_path = overlays_root / "site_edits.toml"
            if site_edits_text:
                atomic_write(se_path, site_edits_text.encode("utf-8"))
            elif se_path.is_file() and not se_path.is_symlink():
                _deployment_unlink(se_path)
        elif prev_overlays:
            for meta_f in ("order.toml", "site_edits.toml"):
                mf = overlays_root / meta_f
                if mf.is_file() and not mf.is_symlink():
                    _deployment_unlink(mf)
            if overlays_root.is_dir() and not overlays_root.is_symlink():
                try:
                    _deployment_rmdir(overlays_root)
                except OSError:
                    pass

        # 7. Deploy community mods into <game_dir>/mods/<id>/ (and hybrid official/<subid>/ on unknown/0.2.0 builds).
        community_root = game_dir / "mods"
        new_community_ids = {m.id for m in shared_mods}
        for stale_cm in prev_community_mods - new_community_ids:
            if ID_PATTERN.fullmatch(stale_cm) and stale_cm not in installed_native_ids:
                sdir = community_root / stale_cm
                if sdir.is_dir() and not sdir.is_symlink():
                    _deployment_rmtree(sdir)

        hybrid_official_syncs = [entry for group in hybrid_official.values() for entry in group]
        for cmod in shared_mods:
            cdst = community_root / cmod.id
            _sync_directory_atomic(
                cmod.root_dir,
                cdst,
                exclude_names=frozenset({PKG_META_FILENAME, "SHA256SUMS"}),
                prev_fps=prev_deployed_fps,
                out_fps=new_deployed_fps,
                key_prefix=f"mods/{cmod.id}/",
                full_verify=full_verify,
            )
            chosen_subs = hybrid_official.get(cmod.id, ())
            if not effective_chainloads and not chosen_subs and cmod.id not in provider_warnings:
                warnings.append(
                    f"Community mod '{cmod.id}' was deployed to mods/{cmod.id}/; "
                    "import or chainload a compatible community version.dll runtime if required."
                )

        # 8. Deploy official 0.2.0+ mods & custom site maps into <profile_dir>/{mods,sites}/.
        new_official_ids: set[str] = set()
        new_map_names: set[str] = set()
        if effective_profile_dir is not None:
            prof_mods_root = effective_profile_dir / "mods"
            for omod in official_mods:
                off_id = str(omod.deploy_meta.get("official_id", omod.id))
                if not SAFE_DIRNAME_RE.fullmatch(off_id) or ".." in off_id:
                    raise ValueError(f"Invalid official mod directory name: {off_id!r}")
                src_sub = str(omod.deploy_meta.get("official_source_subdir", "") or "")
                src_dir = (omod.root_dir / PurePosixPath(src_sub)) if src_sub else omod.root_dir
                with _profile_deployment(effective_profile_dir):
                    _sync_directory_atomic(
                        src_dir,
                        prof_mods_root / off_id,
                        exclude_names=frozenset({PKG_META_FILENAME, "SHA256SUMS"}),
                        prev_fps=prev_deployed_fps,
                        out_fps=new_deployed_fps,
                        key_prefix=f"profile:{effective_profile_dir}/mods/{off_id}/",
                        full_verify=full_verify,
                    )
                new_official_ids.add(off_id)
                off_fmt = official_mod_format(omod)
                if expected_off_fmt == 0:
                    warnings.append(
                        f"Official mod '{omod.id}' (format = {off_fmt}) was deployed to profile/mods/, "
                        f"but {format_build_label(active_build, steam_branch)} (0.1.0) does not load official format = 1/2 packs."
                    )
                elif expected_off_fmt == 2 and off_fmt == 1:
                    warnings.append(
                        f"Official mod '{omod.id}' uses format = 1, but Staging 0.2.0 ({active_build}) "
                        "reads format = 2 and rejects format = 1 packs."
                    )
                elif expected_off_fmt == 1 and off_fmt == 2:
                    warnings.append(
                        f"Official mod '{omod.id}' uses format = 2, which requires Staging 0.2.0 build "
                        f"{STAGING_BUILD_27267753}+ (detected {format_build_label(active_build, steam_branch)} reads format = 1)."
                    )
            for subid, sub_src in hybrid_official_syncs:
                with _profile_deployment(effective_profile_dir):
                    _sync_directory_atomic(
                        sub_src,
                        prof_mods_root / subid,
                        exclude_names=frozenset({PKG_META_FILENAME, "SHA256SUMS"}),
                        prev_fps=prev_deployed_fps,
                        out_fps=new_deployed_fps,
                        key_prefix=f"profile:{effective_profile_dir}/mods/{subid}/",
                        full_verify=full_verify,
                    )
                new_official_ids.add(subid)

            prof_sites_root = effective_profile_dir / "sites"
            for mmod in map_mods:
                layout = str(mmod.deploy_meta.get("layout", "sites_dir"))
                for sname in mmod.deploy_meta.get("site_names", []):
                    sname = str(sname)
                    if not SAFE_DIRNAME_RE.fullmatch(sname) or ".." in sname:
                        raise ValueError(f"Invalid site map directory name: {sname!r}")
                    if layout == "sites_dir" and (mmod.root_dir / "sites" / sname).is_dir():
                        site_src = mmod.root_dir / "sites" / sname
                    else:
                        site_src = mmod.root_dir
                    site_dst = prof_sites_root / sname
                    player_edits: frozenset[str] = frozenset()
                    if site_dst.exists() and save_switch is None:
                        player_edits = frozenset(saves.modified_site_files(
                            effective_profile_dir, sname, site_dst, prev_deployed_fps,
                        ))
                    with _profile_deployment(effective_profile_dir):
                        _sync_directory_atomic(
                            site_src,
                            site_dst,
                            preserve_paths=player_edits,
                            exclude_names=frozenset({PKG_META_FILENAME, "SHA256SUMS"}),
                            prev_fps=prev_deployed_fps,
                            out_fps=new_deployed_fps,
                            key_prefix=f"profile:{effective_profile_dir}/sites/{sname}/",
                            full_verify=full_verify,
                        )
                    new_map_names.add(sname)

        if cleanup_profile is not None:
            with _profile_deployment(cleanup_profile):
                old_prof_mods = cleanup_profile / "mods"
                for stale_off in stale_official:
                    if SAFE_DIRNAME_RE.fullmatch(stale_off) and ".." not in stale_off:
                        sdir = old_prof_mods / stale_off
                        if sdir.is_dir() and not sdir.is_symlink() and not (sdir / ".modloader").exists():
                            _deployment_rmtree(sdir)
                if stale_official and old_prof_mods.is_dir() and not old_prof_mods.is_symlink():
                    try:
                        _deployment_rmdir(old_prof_mods)
                    except OSError:
                        pass

                old_prof_sites = cleanup_profile / "sites"
                for stale_map in stale_maps:
                    if SAFE_DIRNAME_RE.fullmatch(stale_map) and ".." not in stale_map:
                        sdir = old_prof_sites / stale_map
                        if sdir.is_dir() and not sdir.is_symlink():
                            _deployment_rmtree(sdir)
                if stale_maps and old_prof_sites.is_dir() and not old_prof_sites.is_symlink():
                    try:
                        _deployment_rmdir(old_prof_sites)
                    except OSError:
                        pass

        # 9. Write dt_mods.toml (native plugins + [chainload]), dt_materials.toml, and state receipt.
        ordered_native = sorted(installed_native, key=lambda m: (-priorities.get(m.id, m.default_priority), m.id))
        native_plugins = [m for m in ordered_native if m.is_plugin]
        standalone_packs = [m for m in ordered_native if m.is_shader_pack and not m.is_plugin]
        has_hybrid_materials = any(m.is_plugin and m.is_shader_pack for m in ordered_native)
        # Prevent `materials.dll` from auto-discovering other staged hybrid shader packs (e.g. heavy-shaders)
        # as external packs when staged disabled alongside `materials` for in-game F6 toggling.
        suppressed_hybrid_packs = (
            [m for m in ordered_native if m.is_plugin and m.is_shader_pack and m.id != "materials"]
            if "materials" in installed_native_ids
            else []
        )

        cfg_path = game_dir / CONFIG_FILENAME
        if need_host:
            active_chain_lower = {c.lower() for c in effective_chainloads}
            preserved_alias = preserved_foreign_host.lower() if preserved_foreign_host else ""
            disabled_chainloads: list[str] = []
            if preserved_foreign_host is not None and preserved_alias not in active_chain_lower:
                # The host keeps a bounded veto list. Keep the restore copy first even if the scan fails.
                disabled_chainloads.append(preserved_foreign_host)
            try:
                for cand in sorted(game_dir.iterdir(), key=lambda p: p.name.lower()):
                    if cand.is_symlink() or not cand.is_file():
                        continue
                    cname = cand.name
                    clow = cname.lower()
                    if (clow.startswith("dt_chainload_") and clow.endswith(".dll")
                            and clow not in active_chain_lower and clow != preserved_alias):
                        disabled_chainloads.append(cname)
            except OSError:
                pass
            ui_lines = _preserved_ui_preferences(game_dir)
            config = _format_dt_mods_toml(
                native_plugins,
                enabled_native_ids,
                priorities,
                effective_chainloads,
                disabled_chainloads,
                chainload_mods_dirs=effective_iso_dirs,
            )
            if ui_lines:
                config += "\n[ui]\n" + "\n".join(ui_lines) + "\n"
            atomic_write(cfg_path, config.encode("utf-8"))
            for rel_dir in sorted(set(effective_iso_dirs.values())):
                iso_path = game_dir / Path(*rel_dir.split("/"))
                _deployment_mkdir(iso_path, parents=True, exist_ok=True)
        elif cfg_path.is_file() and not cfg_path.is_symlink():
            _deployment_unlink(cfg_path)

        # Remove stale managed isolated directories ONLY if empty (never delete user-placed mods).
        active_iso_dir_set = set(effective_iso_dirs.values()) if need_host else set()
        for stale_iso in sorted(prev_managed_iso_dirs - active_iso_dir_set):
            try:
                norm_stale = normalize_chainload_mods_dir(stale_iso)
            except ValueError:
                continue
            s_path = game_dir / Path(*norm_stale.split("/"))
            if s_path.is_dir() and not s_path.is_symlink():
                try:
                    _deployment_rmdir(s_path)
                    _remove_empty_parents(s_path.parent, game_dir)
                except OSError:
                    pass

        # Desktop Apply supersedes any previous in-game overlay file; remove stale files cleanly.
        for stale_ingame in (INGAME_CONFIG_FILENAME, INGAME_CONFIG_FILENAME + ".tmp"):
            ig_path = game_dir / stale_ingame
            if ig_path.is_file() and not ig_path.is_symlink():
                _deployment_unlink(ig_path)

        mat_cfg = game_dir / MATERIALS_CONFIG_FILENAME
        existing_toggles = ""
        if mat_cfg.is_file() and not mat_cfg.is_symlink():
            existing_toggles = _extract_materials_toggles_block(mat_cfg.read_text(encoding="utf-8", errors="replace"))
        if standalone_packs or suppressed_hybrid_packs:
            mat_packs = list(standalone_packs) + [
                m for m in suppressed_hybrid_packs if all(p.id != m.id for p in standalone_packs)
            ]
            mat_enabled = {m.id for m in standalone_packs if m.id in enabled_native_ids}
            atomic_write(
                mat_cfg,
                _format_dt_materials_toml(
                    mat_packs,
                    mat_enabled,
                    priorities,
                    toggles_block=existing_toggles if has_hybrid_materials else "",
                ).encode("utf-8"),
            )
        elif mat_cfg.is_file() and not mat_cfg.is_symlink():
            if not (has_hybrid_materials and existing_toggles):
                _deployment_unlink(mat_cfg)

        enabled_non_native_ids = [
            m.id for m in (proxy_version_mods + proxy_winmm_mods + overlay_mods + community_mods + official_mods + map_mods)
        ]
        all_enabled_ordered = [m.id for m in ordered_native if m.id in enabled_native_ids] + enabled_non_native_ids

        state: dict[str, Any] = {
            "schema": 3,
            "installer": "dirt-town-native-mod-loader",
            "host_dll": HOST_DLL_NAME if need_host else None,
            "host_sha256": host_sha,
            "build_id": active_build,
            "exe_sha256": exe_hash,
            "survival_mode": survival_mode,
            "unknown_host_trial": try_unknown_host,
            "native_mods_dir": native_dir_name,
            "enabled_mods": all_enabled_ordered,
            "enabled_non_native": enabled_non_native_ids,
            "skipped_mods": skipped_mods,
            "managed_mods": sorted(installed_native_ids),
            "managed_native_mods": sorted(installed_native_ids),
            "managed_providers": sorted(providers),
            "managed_proxy_version_dlls": sorted(new_proxy_version_dlls),
            "managed_winmm_files": sorted(new_winmm_files),
            "managed_overlays": [m.id for m in overlay_mods],
            "overlay_order": [m.id for m in overlay_mods],
            "managed_community_mods": sorted(new_community_ids),
            "official_only": sorted(content_only),
            "community_official_targets": {
                key: [name for name, _ in values] for key, values in hybrid_official.items() if values and detected_build
            },
            "community_official_providers": sorted(
                key for key, values in hybrid_official.items() if values and detected_build
            ),
            "managed_official_mods": sorted(new_official_ids),
            "managed_maps": sorted(new_map_names),
            "chainload_dlls": effective_chainloads,
            "chainload_mods_dirs": effective_iso_dirs if need_host else {},
            "managed_isolated_mods_dirs": sorted(active_iso_dir_set),
            "data_pack_modified": data_pack_modified,
            "site_altering_mods_active": site_altering_active,
            "warnings": warnings,
            "stock_fingerprints": stock_fps_out,
            "provider_fingerprints": new_provider_fps,
            "deployed_fingerprints": new_deployed_fps,
        }
        if effective_profile_dir is not None:
            state["profile_dir"] = str(effective_profile_dir)
        if selected_revisions:
            state["mod_revisions"] = {mod_id: digest for mod_id, digest in selected_revisions.items()
                                      if mod_id in all_enabled_ordered}
        if native_plugin_digests:
            state["native_plugin_sha256"] = native_plugin_digests
        if new_proxy_version_digests:
            state["proxy_version_alias_sha256"] = new_proxy_version_digests
        if new_winmm_digests:
            state["winmm_companion_sha256"] = new_winmm_digests
        if new_winmm_sha is not None:
            state["winmm_sha256"] = new_winmm_sha
        if new_chainload_companions:
            state["managed_chainload_companions"] = new_chainload_companions
        recent_additions = _latest_added_mods(old if isinstance(old, dict) else {}, all_enabled_ordered, effective_profile_dir)
        if recent_additions is not None:
            state["recently_added_mods"] = recent_additions
        if save_backup_id is not None:
            state["save_backup_id"] = save_backup_id
        if vanilla_baseline_id is not None:
            state["vanilla_baseline_backup_id"] = vanilla_baseline_id
        if stashed_modded_backup_id is not None:
            state["stashed_modded_backup_id"] = stashed_modded_backup_id
        if preserved_foreign_host is not None:
            state["preserved_foreign_host"] = preserved_foreign_host
            if preserved_foreign_sha is not None:
                state["preserved_foreign_host_sha256"] = preserved_foreign_sha
        if preserved_foreign_host is not None or load_preserved_chainload is not None or isinstance(previous_load_choice, bool):
            state["load_preserved_chainload"] = load_preserved
        if preserved_foreign_winmm is not None:
            state["preserved_foreign_winmm"] = preserved_foreign_winmm
            if preserved_foreign_winmm_sha is not None:
                state["preserved_foreign_winmm_sha256"] = preserved_foreign_winmm_sha
        save_deployment = None
        if save_set_key is not None and effective_profile_dir is not None:
            _verify_save_set_stock(game_dir, stock_manifest)
            deployed = _deployed_save_set_digest(game_dir, effective_profile_dir, state, stock_manifest)
            state["save_set_context"] = {"key": save_set_key, "stock": stock_manifest, "deployed": deployed}
            save_deployment = vanilla_key if save_set_key == vanilla_key else deployed
        atomic_write(state_path, (json.dumps(state, indent=2) + "\n").encode("utf-8"))
        journal.commit()
        transaction.close()

        # 10. On Linux/Proton, configure Dirt Town's prefix DllOverrides so Steam loads local version.dll automatically.
        proton_reg: Path | None = None
        if need_host and sys.platform.startswith("linux"):
            try:
                proton_reg = ensure_proton_dll_override(game_dir)
                if proton_reg is None:
                    state["proton_notice"] = steam.PROTON_MISSING
            except (OSError, ValueError):
                state["proton_notice"] = steam.PROTON_WRITE_FAILED
        state["proton_override"] = proton_reg is not None
        if save_switch is not None:
            if saves.is_dirt_town_running():
                raise ValueError("Dirt Town started during deployment. Close it and retry the pending save-set switch.")
            state["save_switch"] = save_sets.finish_save_switch(save_switch, target_deployment=save_deployment)
        elif switch_saves:
            state["save_switch"] = {"switched": False, "restored_snapshot": None}
        return state


def uninstall_from_steam(
    game_dir: Path,
    data_dir: Path,
    profile_dir: Path | None = None,
    *,
    backup_saves: bool = True,
    restore_vanilla_saves: bool = False,
    check_game_running: bool = True,
    switch_saves: bool = False,
) -> dict:
    """Remove runtime host and ALL loader-managed files across game_dir and profile_dir cleanly.

    Never deletes player saves. Optionally creates a pre-uninstall backup (default True),
    preserves player-modified files inside managed custom maps, and can swap back to the
    pinned pre-mod vanilla save baseline (`restore_vanilla_saves=True`) while stashing
    modded saves cleanly for future re-installs.
    """
    if switch_saves and restore_vanilla_saves:
        raise ValueError("Choose separate save sets or the legacy vanilla backup restore.")
    game_dir = game_dir.expanduser().resolve()
    data_dir = data_dir.expanduser().resolve()
    selected_profile = None
    if profile_dir is not None:
        selected_profile = _resolve_deployment_profile(game_dir, profile_dir, explicit=True)
    offline_profile = selected_profile if selected_profile is not None and selected_profile.is_relative_to(game_dir) else None
    if offline_profile is not None:
        _check_offline_backup_folder(offline_profile)
    restored_foreign_host = False
    restored_foreign_winmm = False
    warnings: list[str] = []
    save_backup_id: str | None = None
    restored_vanilla_saves = False
    restored_vanilla_backup_id: str | None = None
    preserved_site_edits: list[str] = []
    vf_sidecar_count = 0
    mismatched_saves: list[str] = []
    save_switch_result: dict[str, Any] | None = None
    with operation_lock(data_dir), ExitStack() as locks:
        _check_no_pending_apply(data_dir, game_dir)
        pending_foreign_restores = _read_foreign_restores(game_dir)
        state_path = game_dir / STATE_FILENAME
        saved_meta: dict[str, Any] = {}
        saved_deployed_fps: dict[str, Any] = {}
        saved_proxy_version_digests: dict[str, str] = {}
        saved_winmm_digests: dict[str, str] = {}
        managed_mods: list[str] = []
        managed_native_mods: list[str] = []
        managed_providers: list[str] = []
        managed_proxy_version_dlls: list[str] = []
        managed_isolated_mods_dirs: list[str] = []
        managed_winmm_files: list[str] = []
        managed_overlays: list[str] = []
        managed_community_mods: list[str] = []
        managed_official_mods: list[str] = []
        managed_maps: list[str] = []
        saved_profile_dir: Path | None = None
        preserved_foreign_host: str | None = None
        preserved_foreign_winmm: str | None = None
        if state_path.is_file() and not state_path.is_symlink():
            try:
                meta = json.loads(state_path.read_text(encoding="utf-8"))
                if isinstance(meta, dict):
                    saved_meta = meta
                if isinstance(meta.get("deployed_fingerprints"), dict):
                    saved_deployed_fps = meta["deployed_fingerprints"]
                saved_proxy_version_digests = _recorded_file_digests(meta, "proxy_version_alias_sha256")
                saved_winmm_digests = _recorded_file_digests(meta, "winmm_companion_sha256")
                managed_mods = [m for m in meta.get("managed_mods", []) if isinstance(m, str)]
                managed_native_mods = [m for m in meta.get("managed_native_mods", managed_mods) if isinstance(m, str)]
                managed_providers = [p for p in meta.get("managed_providers", []) if isinstance(p, str)]
                managed_proxy_version_dlls = [d for d in meta.get("managed_proxy_version_dlls", []) if isinstance(d, str)]
                managed_isolated_mods_dirs = [d for d in meta.get("managed_isolated_mods_dirs", []) if isinstance(d, str)]
                managed_winmm_files = [f for f in meta.get("managed_winmm_files", []) if isinstance(f, str)]
                managed_overlays = [o for o in meta.get("managed_overlays", []) if isinstance(o, str)]
                managed_community_mods = [c for c in meta.get("managed_community_mods", []) if isinstance(c, str)]
                managed_official_mods = [o for o in meta.get("managed_official_mods", []) if isinstance(o, str)]
                managed_maps = [m for m in meta.get("managed_maps", []) if isinstance(m, str)]
                pf = meta.get("preserved_foreign_host")
                if pf in (PRESERVED_FOREIGN_HOST_NAME, RESTORE_ONLY_FOREIGN_HOST_NAME):
                    preserved_foreign_host = pf
                pw = meta.get("preserved_foreign_winmm")
                if pw == PRESERVED_FOREIGN_WINMM_NAME:
                    preserved_foreign_winmm = pw
            except (OSError, json.JSONDecodeError):
                pass
        saved_profile_dir = _receipt_deployment_profile(game_dir, saved_meta.get("profile_dir"), selected_profile)
        if saved_profile_dir is not None:
            if offline_profile is not None and saved_profile_dir != offline_profile and (managed_official_mods or managed_maps):
                raise ValueError("Select the profile that owns the installed maps and official mods before uninstalling.")
            _preflight_profile_payloads(
                saved_profile_dir, (("mods", managed_official_mods), ("sites", managed_maps)),
                offline=saved_profile_dir == offline_profile,
            )

        chainload_companions = _recorded_chainload_companions(saved_meta)
        protected_companions = _chainload_protected_paths(
            Path(__file__).resolve().parent, _chainload_game_receipt_paths(saved_meta),
        ) if chainload_companions else set()

        # Resolve user profile dir up front so save backups / vanilla swap fail closed BEFORE touching game_dir.
        target_profile = selected_profile
        if target_profile is None and saved_profile_dir is not None:
            target_profile = saved_profile_dir
        if target_profile is None:
            discovered = steam.discover_profile_dirs(game_dir)
            if (switch_saves or restore_vanilla_saves) and len(discovered) != 1:
                raise ValueError("Choose the exact Dirt Town profile folder before switching or restoring saves.")
            if discovered:
                target_profile = discovered[0]

        save_switch = None
        stock_manifest: dict[str, str] = {}
        _check_profile_recovery(
            target_profile, saved_profile_dir, switch_saves=switch_saves, action="uninstalling",
        )
        if switch_saves:
            import save_sets

            if saves.is_dirt_town_running():
                raise ValueError("Close Dirt Town before switching save sets.")
            if target_profile is None or saved_profile_dir != target_profile or not saved_meta:
                raise ValueError("Switch save sets from the profile that owns the current deployment.")
            backup_root = target_profile / saves.SAVE_BACKUP_DIR_NAME
            if backup_root.is_symlink():
                raise ValueError("Save set switching rejects a symlinked backup folder.")
            locks.enter_context(operation_lock(backup_root))
            saves.require_no_pending_loader_restore(target_profile)
            recorded = saved_meta.get("save_set_context")
            if not isinstance(recorded, dict):
                raise ValueError("This deployment has no verified save-set identity.")
            stock_manifest = _verify_save_set_stock(game_dir, recorded.get("stock"))
            vanilla_key = _save_set_vanilla_key(stock_manifest)
            pending = save_sets.has_pending_save_switch(target_profile)
            if saved_meta.get("save_set_uninstalled") is True:
                _deployed_save_set_digest(game_dir, target_profile, {}, stock_manifest)
                save_switch = save_sets.prepare_save_switch(
                    target_profile, game_dir, None if pending else vanilla_key, vanilla_key,
                    source_deployment=None if pending else vanilla_key,
                )
                result = (
                    save_sets.finish_save_switch(save_switch, target_deployment=vanilla_key)
                    if save_switch is not None else {"switched": False, "restored_snapshot": None}
                )
                state_path.unlink()
                return {"save_switch": result}
            source_key, source_deployment = _save_set_source(game_dir, target_profile, saved_meta, stock_manifest, pending)
            save_switch = save_sets.prepare_save_switch(
                target_profile, game_dir, source_key, vanilla_key,
                source_sites=tuple(sorted(managed_maps)), source_deployment=source_deployment,
            )

        save_plan = saves.inspect_uninstall_save_plan(target_profile, saved_meta)
        vf_sidecar_count = save_plan.vf_sidecar_count
        mismatched_saves = [s.filename for s in save_plan.mismatched_saves]

        if restore_vanilla_saves and target_profile is not None:
            if check_game_running and saves.is_dirt_town_running():
                raise ValueError(
                    "Close Dirt Town before swapping back to vanilla saves so the game and Steam Cloud do not overwrite them."
                )
            if not save_plan.vanilla_baseline_id:
                raise ValueError("No pre-mod vanilla save baseline backup was found for this profile.")

        host_backup = game_dir / preserved_foreign_host if preserved_foreign_host else None
        host_backup_digest = _read_recorded_digest(saved_meta.get("preserved_foreign_host_sha256"))
        winmm_backup_digest = _read_recorded_digest(saved_meta.get("preserved_foreign_winmm_sha256"))
        own_host_backup = (
            HOST_DLL_NAME not in pending_foreign_restores and host_backup is not None
            and host_backup.is_file() and not host_backup.is_symlink()
            and is_our_runtime_host_dll(host_backup)
            and (host_backup_digest is None or _foreign_backup_matches(host_backup, host_backup_digest))
        )
        # Validate foreign recovery provenance BEFORE mutating live saves or profile files.
        updated_foreign_restores = dict(pending_foreign_restores)
        if saved_meta.get("installer") == "dirt-town-native-mod-loader":
            for name, backup_name, digest in (
                (HOST_DLL_NAME, None if own_host_backup else preserved_foreign_host, host_backup_digest),
                (WINMM_DLL_NAME, preserved_foreign_winmm, winmm_backup_digest),
            ):
                if backup_name is not None and digest is not None and os.path.lexists(game_dir / backup_name):
                    entry = _ForeignRestore(backup_name, digest)
                    if name in updated_foreign_restores and updated_foreign_restores[name][:2] != entry[:2]:
                        raise ValueError(f"Conflicting recovery records for {name}.")
                    updated_foreign_restores.setdefault(name, entry)

        # Preserve player edits in managed maps BEFORE swapping/backing up live saves or deleting files.
        sites_to_remove: list[Path] = []
        if saved_profile_dir is not None:
            if saved_profile_dir == offline_profile:
                validate_offline_profile(game_dir, saved_profile_dir)
                _preflight_profile_payloads(
                    saved_profile_dir, (("mods", managed_official_mods), ("sites", managed_maps)), offline=True,
                )
            prof_sites = saved_profile_dir / "sites"
            for sname in managed_maps:
                if SAFE_DIRNAME_RE.fullmatch(sname) and ".." not in sname:
                    sdir = prof_sites / sname
                    if sdir.is_dir() and not sdir.is_symlink():
                        preserved_site_edits.extend(saves.preserve_modified_site_files(
                            saved_profile_dir, sname, sdir, deployed_fingerprints=saved_deployed_fps,
                        ))
                        sites_to_remove.append(sdir)

        if restore_vanilla_saves and target_profile is not None:
            assert save_plan.vanilla_baseline_id is not None
            swap_res = saves.restore_loader_backup(
                target_profile,
                save_plan.vanilla_baseline_id,
                restore_player_files=True,
                restore_bindings=False,
                restore_vf_sidecars=False,
                pre_restore_reason="before-uninstall-modded",
                pre_restore_kind="modded-before-vanilla-swap",
                pre_restore_pinned=True,
                check_running=check_game_running,
            )
            save_backup_id = swap_res.get("pre_restore_backup_id")
            restored_vanilla_saves = True
            restored_vanilla_backup_id = save_plan.vanilla_baseline_id
        elif backup_saves and not switch_saves and target_profile is not None:
            try:
                active_ids = [m for m in saved_meta.get("enabled_mods", []) if isinstance(m, str)]
                rec = saves.create_save_backup(
                    target_profile,
                    reason="before-uninstall",
                    kind="auto-pre-uninstall",
                    active_mods=active_ids,
                    dedupe=True,
                )
                if rec is not None:
                    save_backup_id = rec.backup_id
            except (OSError, ValueError) as exc:
                warnings.append(f"Automatic save backup skipped: {exc}")

        # Keep verified source provenance independently of the mod ownership receipt before teardown.
        if updated_foreign_restores != pending_foreign_restores:
            _write_foreign_restores(game_dir, updated_foreign_restores)
            pending_foreign_restores = updated_foreign_restores
        recovery_aliases = {entry.backup for entry in pending_foreign_restores.values()}

        # Clean managed official 0.2.0 mods & custom maps in user profile dir.
        if saved_profile_dir is not None:
            prof_mods = saved_profile_dir / "mods"
            for off_id in managed_official_mods:
                if SAFE_DIRNAME_RE.fullmatch(off_id) and ".." not in off_id:
                    odir = prof_mods / off_id
                    if odir.is_dir() and not odir.is_symlink() and not (odir / ".modloader").exists():
                        shutil.rmtree(odir)
            if managed_official_mods and prof_mods.is_dir() and not prof_mods.is_symlink():
                try:
                    prof_mods.rmdir()
                except OSError:
                    pass

            prof_sites = saved_profile_dir / "sites"
            for sdir in sites_to_remove:
                shutil.rmtree(sdir)
            if managed_maps and prof_sites.is_dir() and not prof_sites.is_symlink():
                try:
                    prof_sites.rmdir()
                except OSError:
                    pass

        host = game_dir / HOST_DLL_NAME
        owned_host = host.is_file() and not host.is_symlink() and (
            is_our_runtime_host_dll(host) or sha256_file(host) == saved_meta.get("host_sha256")
        )
        for fname in (
            *((HOST_DLL_NAME,) if owned_host else ()),
            CONFIG_FILENAME,
            MATERIALS_CONFIG_FILENAME,
            MATERIALS_CONFIG_FILENAME + ".tmp",
            HEAVY_SHADERS_CONFIG_FILENAME,
            HEAVY_SHADERS_CONFIG_FILENAME + ".tmp",
            VISUAL_OVERHAUL_CONFIG_FILENAME,
            VISUAL_OVERHAUL_CONFIG_FILENAME + ".tmp",
            FLOWING_WATER_CONFIG_FILENAME,
            FLOWING_WATER_CONFIG_FILENAME + ".tmp",
            VEHICLE_OPT_CONFIG_FILENAME,
            VEHICLE_OPT_CONFIG_FILENAME + ".tmp",
            INGAME_CONFIG_FILENAME,
            INGAME_CONFIG_FILENAME + ".tmp",
            LOG_FILENAME,
            EXE_HASH_CACHE_FILENAME,
            EXE_HASH_CACHE_FILENAME + ".tmp",
            *managed_providers,
        ):
            try:
                rel = _safe_relpath(fname)
            except ValueError:
                continue
            target = game_dir / rel
            if target.is_file() and not target.is_symlink():
                target.unlink()

        preserved_proxy_aliases = _remove_proxy_version_aliases(
            game_dir, (name for name in managed_proxy_version_dlls
                       if name.lower() not in recovery_aliases and name.lower() != preserved_foreign_host),
            saved_deployed_fps, saved_proxy_version_digests,
        )

        # Remove managed winmm.dll + companion files and restore preserved foreign winmm.dll if any.
        winmm = game_dir / WINMM_DLL_NAME
        if WINMM_DLL_NAME in managed_winmm_files and not _remove_winmm_primary(
            winmm, saved_deployed_fps.get(WINMM_DLL_NAME), _read_recorded_digest(saved_meta.get("winmm_sha256")),
        ):
            warnings.append(f"Preserved {WINMM_DLL_NAME} because its ownership could not be verified.")
        preserved_winmm_companions = _remove_winmm_companions(
            game_dir, (name for name in managed_winmm_files if name != WINMM_DLL_NAME), saved_deployed_fps, saved_winmm_digests,
        )
        if WINMM_DLL_NAME not in pending_foreign_restores and preserved_foreign_winmm is not None:
            backup_w = game_dir / preserved_foreign_winmm
            restored_foreign_winmm = _restore_foreign_proxy(
                backup_w, winmm, winmm_backup_digest,
            )
            if not restored_foreign_winmm and os.path.lexists(backup_w):
                warnings.append(_retained_backup_message(backup_w.name))

        # If we preserved a previous third-party version.dll, restore it cleanly on uninstall.
        # Never restore a misclassified copy of our own runtime host back onto version.dll.
        removed_self_chainload_host = False
        if HOST_DLL_NAME not in pending_foreign_restores and host_backup is not None:
            if own_host_backup:
                host_backup.unlink()
                removed_self_chainload_host = True
            else:
                restored_foreign_host = _restore_foreign_proxy(host_backup, host, host_backup_digest)
                if not restored_foreign_host and os.path.lexists(host_backup):
                    warnings.append(_retained_backup_message(host_backup.name))
        fallback_self_backup = game_dir / PRESERVED_FOREIGN_HOST_NAME
        if (
            fallback_self_backup.name not in recovery_aliases
            and (host_backup != fallback_self_backup or host_backup_digest is None)
            and fallback_self_backup.is_file()
            and not fallback_self_backup.is_symlink()
            and is_our_runtime_host_dll(fallback_self_backup)
        ):
            fallback_self_backup.unlink()
            removed_self_chainload_host = True

        preserved_chainload_companions = _remove_chainload_companions(
            game_dir, chainload_companions, set(), protected_companions,
        )

        # Clean managed native & community mod folders across both dt_mods/ and mods/.
        all_native_ids = set(managed_mods) | set(managed_native_mods)
        for root_name, id_set in (
            (NATIVE_ISOLATED_MODS_DIR, all_native_ids),
            ("mods", all_native_ids | set(managed_community_mods)),
        ):
            mdir_root = game_dir / root_name
            for mod_id in id_set:
                if ID_PATTERN.fullmatch(mod_id):
                    mdir = mdir_root / mod_id
                    if mdir.is_dir() and not mdir.is_symlink():
                        shutil.rmtree(mdir)
            if mdir_root.is_dir() and not mdir_root.is_symlink():
                try:
                    mdir_root.rmdir()  # Only removes if empty (preserves unmanaged third-party mods).
                except OSError:
                    pass

        # Clean managed dt_overlays/ folders and generated order/site_edits configs.
        overlays_root = game_dir / OVERLAYS_DIR_NAME
        if overlays_root.is_dir() and not overlays_root.is_symlink():
            for ov_id in managed_overlays:
                if ID_PATTERN.fullmatch(ov_id):
                    odir = overlays_root / ov_id
                    if odir.is_dir() and not odir.is_symlink():
                        shutil.rmtree(odir)
            for meta_f in ("order.toml", "site_edits.toml"):
                mf = overlays_root / meta_f
                if mf.is_file() and not mf.is_symlink():
                    mf.unlink()
            try:
                overlays_root.rmdir()
            except OSError:
                pass

        # Clean managed isolated loader mods/ directories ONLY if empty (preserves user-placed mods).
        for iso_rel in managed_isolated_mods_dirs:
            try:
                norm_iso = normalize_chainload_mods_dir(iso_rel)
            except ValueError:
                continue
            iso_path = game_dir / Path(*norm_iso.split("/"))
            if iso_path.is_dir() and not iso_path.is_symlink():
                try:
                    iso_path.rmdir()
                    _remove_empty_parents(iso_path.parent, game_dir)
                except OSError:
                    pass

        if switch_saves and target_profile is not None:
            _verify_save_set_stock(game_dir, stock_manifest)
            _deployed_save_set_digest(game_dir, target_profile, {}, stock_manifest)
            if save_switch is not None:
                saved_meta["save_set_uninstalled"] = True
                atomic_write(state_path, (json.dumps(saved_meta, indent=2) + "\n").encode("utf-8"))
                if saves.is_dirt_town_running():
                    raise ValueError("Dirt Town started during uninstall. Close it and retry the pending save-set switch.")
                save_switch_result = save_sets.finish_save_switch(save_switch, target_deployment=vanilla_key)
            else:
                save_switch_result = {"switched": False, "restored_snapshot": None}
        if state_path.is_file() and not state_path.is_symlink():
            state_path.unlink()
            if pending_foreign_restores:
                _sync_directory(game_dir)
        if not switch_saves and pending_foreign_restores:
            recovery = _finish_foreign_restores(game_dir, pending_foreign_restores)
            restored_foreign_host |= HOST_DLL_NAME in recovery["restored"]
            restored_foreign_winmm |= WINMM_DLL_NAME in recovery["restored"]
            warnings.extend(recovery["messages"])
            if recovery["pending"]:
                warnings.append("Kept verified backup records. Use restore-foreign to retry after clearing the reported conflicts.")
        if sys.platform.startswith("linux") and not host.exists():
            try:
                remove_proton_dll_override(game_dir)
            except (OSError, ValueError):
                pass
    return {
        "restored_foreign_host": restored_foreign_host,
        "restored_foreign_winmm": restored_foreign_winmm,
        "warnings": warnings,
        "preserved_winmm_companions": preserved_winmm_companions,
        "preserved_proxy_version_aliases": preserved_proxy_aliases,
        "preserved_chainload_companions": preserved_chainload_companions,
        "removed_self_chainload_host": removed_self_chainload_host,
        "save_backup_id": save_backup_id,
        "restored_vanilla_saves": restored_vanilla_saves,
        "restored_vanilla_backup_id": restored_vanilla_backup_id,
        "preserved_site_edits": preserved_site_edits,
        "vf_sidecar_count": vf_sidecar_count,
        "mismatched_saves": mismatched_saves,
        **({"save_switch": save_switch_result} if save_switch_result is not None else {}),
    }


@dataclass(frozen=True)
class _OverlayFile:
    mod: ModPackage
    source: str
    target: str
    merges_toml: bool


def _overlay_pack_key(path: str) -> str:
    # The runtime ignores a leading data/ prefix and preserves the rest of the case.
    return path[5:] if path[:5].lower() == "data/" else path


_BARE_OVERLAY_TOML_KEY = re.compile(r"[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+)*")


def _overlay_patch_keys(text: str) -> dict[tuple[str, str], str]:
    # The conflict preview covers the bare, single-line assignments recognized by the
    # line parser. Quoted dotted keys and arrays of tables have different merge semantics.
    cleaned = text.lstrip("\ufeff")
    for raw_line in cleaned.splitlines():
        line = _strip_toml_comment(raw_line).strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            if _BARE_OVERLAY_TOML_KEY.fullmatch(line[1:-1].strip()):
                continue
        else:
            key, separator, value = line.partition("=")
            value = value.strip()
            if separator and _BARE_OVERLAY_TOML_KEY.fullmatch(key.strip()) and value:
                closing = {"[": "]", "{": "}", '"': '"', "'": "'"}.get(value[0])
                if not value.startswith(('"""', "'''")) and (closing is None or value.endswith(closing, 1)):
                    continue
        raise ValueError("Unsupported TOML syntax in overlay conflict preview")
    return _extract_toml_keys(cleaned)


def _overlay_file_conflict(files: list[_OverlayFile], mod_ids: list[str]) -> dict[str, Any]:
    path = min(file.target for file in files)
    result: dict[str, Any] = {
        "path": path, "mods": mod_ids, "winner": None, "colliding_keys": [], "key_conflicts": [],
    }
    if not any(file.merges_toml for file in files):
        winner = mod_ids[-1]
        return {
            **result, "winner": winner, "resolution": "file-override", "severity": "warn",
            "summary": f"{path} · {winner} supplies the file over {', '.join(mod_ids[:-1])}.",
        }
    if not all(file.merges_toml for file in files):
        return {
            **result, "resolution": "TOML replacement and merge", "severity": "warn",
            "summary": f"{path} · Whole-file replacement and TOML patches from {', '.join(mod_ids)}.",
        }

    key_owners: dict[tuple[str, str], list[str]] = {}
    for file in files:
        try:
            src = _overlay_source_path(file.mod, file.source)
            keys = _overlay_patch_keys(src.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return {
                **result, "resolution": "Unverified TOML overlap", "severity": "warn",
                "summary": f"{path} · Could not verify TOML key precedence for all patches.",
            }
        for section_key in keys:
            owners = key_owners.setdefault(section_key, [])
            if not owners or owners[-1] != file.mod.id:
                owners.append(file.mod.id)

    key_conflicts = [
        {"key": f"[{section}].{key}" if section else key, "mods": owners, "winner": owners[-1]}
        for (section, key), owners in key_owners.items() if len(owners) >= 2
    ]
    key_conflicts.sort(key=lambda item: item["key"])
    if not key_conflicts:
        return {
            **result, "resolution": "key-merged", "severity": "info",
            "summary": f"{path} · No shared setting keys detected across {', '.join(mod_ids)}.",
        }
    winners = {item["winner"] for item in key_conflicts}
    shown = " · ".join(f"{item['winner']} takes precedence for {item['key']}" for item in key_conflicts[:4])
    extra = f" (+{len(key_conflicts) - 4} more keys)" if len(key_conflicts) > 4 else ""
    return {
        **result,
        "winner": next(iter(winners)) if len(winners) == 1 else None,
        "resolution": "same-key override",
        "severity": "warn",
        "colliding_keys": [item["key"] for item in key_conflicts],
        "key_conflicts": key_conflicts,
        "summary": f"{path} · same-key override · {shown}{extra}.",
    }


def detect_overlay_conflicts(
    mods: list[ModPackage],
    enabled_ids: set[str] | list[str] | tuple[str, ...],
    overlay_order: list[str] | None = None,
) -> list[dict[str, Any]]:
    """Detect overlapping relative paths and TOML [section].key collisions across enabled overlay mods."""
    enabled_set = set(enabled_ids)
    active_overlays = _order_overlay_mods(
        [m for m in mods if m.kind == "overlay" and m.id in enabled_set],
        overlay_order,
    )
    if len(active_overlays) < 2:
        return []

    by_path: dict[str, list[_OverlayFile]] = {}
    for mod in active_overlays:
        for rel_str in mod.deploy_meta.get("overlay_files", []):
            source = PurePosixPath(str(rel_str)).as_posix()
            lower = source.lower()
            patch = lower.endswith(".toml.patch") and len(source) > len(".toml.patch")
            target = source[:-len(".patch")] if patch else source
            merges_toml = patch or (
                lower.endswith(".toml") and len(source) > len(".toml") and bool(mod.deploy_meta.get("merge_toml", True))
            )
            by_path.setdefault(_overlay_pack_key(target), []).append(_OverlayFile(mod, source, target, merges_toml))

    conflicts: list[dict[str, Any]] = []
    for _, files in sorted(by_path.items()):
        mod_ids = list(dict.fromkeys(file.mod.id for file in files))
        if len(mod_ids) >= 2:
            conflicts.append(_overlay_file_conflict(files, mod_ids))

    edits_by_file: dict[str, list[tuple[str, str, dict[str, str]]]] = {}
    for mod in active_overlays:
        for edit in mod.deploy_meta.get("site_edits", []):
            if isinstance(edit, dict) and edit.get("file"):
                target = PurePosixPath(str(edit["file"])).as_posix()
                edits_by_file.setdefault(_overlay_pack_key(target), []).append((mod.id, target, edit))
    for _, items in sorted(edits_by_file.items()):
        unique_mods = list(dict.fromkeys(mid for mid, _, _ in items))
        if len(unique_mods) < 2:
            continue
        target_file = min(target for _, target, _ in items)
        finds = [str(edit["find"]) for _, _, edit in items if edit.get("find")]
        has_dup_find = len(finds) != len(set(finds))
        conflicts.append({
            "path": target_file,
            "mods": unique_mods,
            "winner": None,
            "resolution": "Site edit overlap",
            "severity": "warn" if has_dup_find else "info",
            "colliding_keys": [],
            "key_conflicts": [],
            "summary": (
                f"{target_file} · {'Repeated find text' if has_dup_find else 'Sequential site edits'} "
                f"from {', '.join(unique_mods)}. Results depend on the site text and earlier edits."
            ),
        })

    return conflicts


def discover_mod_config_files(
    mod: ModPackage,
    game_dir: Path | None,
    profile_dir: Path | None = None,
) -> list[Path]:
    """Discover existing regular, editable text config files belonging to a mod."""
    candidates: list[Path] = []

    def add_if_valid(p: Path) -> None:
        try:
            if p.is_file() and not p.is_symlink() and p.suffix.lower() in ALLOWED_CONFIG_EXTENSIONS:
                resolved = p.resolve()
                if p.name == PKG_META_FILENAME or (mod.revision_sha256 and resolved.is_relative_to(mod.root_dir)):
                    return
                candidates.append(resolved)
        except OSError:
            return

    slug_dash = mod.id
    slug_under = mod.id.replace("-", "_")
    alias_names = {
        f"dt_{slug_dash}.toml",
        f"dt_{slug_under}.toml",
        f"settings.{slug_dash}.toml",
        f"settings.{slug_under}.toml",
    }
    if mod.id == "vehicle-optimization":
        alias_names.add("dt_vehicle_opt.toml")
    elif mod.id == "qh400-helicopter":
        alias_names.add("settings.qh400.toml")
    elif mod.id in ("materials", "textures"):
        alias_names.update({"dt_materials.toml", "settings.textures.toml"})

    if game_dir is not None:
        gdir = game_dir.expanduser().resolve()
        if gdir.is_dir():
            for fname in sorted(alias_names):
                add_if_valid(gdir / fname)
            for mc_name in (f"{slug_dash}.ini", f"{slug_under}.ini", f"{slug_dash}.toml", f"{slug_under}.toml"):
                add_if_valid(gdir / "mod_configs" / mc_name)
            for root_name in (NATIVE_ISOLATED_MODS_DIR, "mods"):
                mdir = gdir / root_name / mod.id
                if mdir.is_dir() and not mdir.is_symlink():
                    for p in sorted(mdir.glob("*.toml")) + sorted(mdir.glob("*.ini")) + sorted(mdir.glob("*.cfg")):
                        add_if_valid(p)
            if mod.kind == "proxy_winmm":
                for sub_name in ("mod_tools", "data"):
                    sdir = gdir / sub_name
                    if sdir.is_dir() and not sdir.is_symlink():
                        for p in sorted(sdir.rglob("*")):
                            if p.suffix.lower() in (".toml", ".ini", ".cfg"):
                                add_if_valid(p)

    if mod.kind == "overlay":
        for rel_str in mod.deploy_meta.get("overlay_files", []):
            try:
                src = _overlay_source_path(mod, str(rel_str))
            except ValueError:
                continue
            if src.suffix.lower() in (".toml", ".ini", ".cfg"):
                add_if_valid(src)
        add_if_valid(mod.root_dir / "mod.toml")
    elif mod.kind == "official":
        off_id = str(mod.deploy_meta.get("official_id", mod.id))
        if profile_dir is not None and (profile_dir / "mods" / off_id).is_dir():
            for p in sorted((profile_dir / "mods" / off_id).glob("*.toml")):
                add_if_valid(p)
        else:
            src_sub = str(mod.deploy_meta.get("official_source_subdir", "") or "")
            base = (mod.root_dir / PurePosixPath(src_sub)) if src_sub else mod.root_dir
            for p in sorted(base.glob("*.toml")):
                add_if_valid(p)
    elif mod.kind == "map":
        for sname in mod.deploy_meta.get("site_names", []):
            if profile_dir is not None and (profile_dir / "sites" / str(sname)).is_dir():
                for p in sorted((profile_dir / "sites" / str(sname)).glob("*.toml")):
                    add_if_valid(p)
            elif (mod.root_dir / "sites" / str(sname)).is_dir():
                for p in sorted((mod.root_dir / "sites" / str(sname)).glob("*.toml")):
                    add_if_valid(p)
        for p in sorted(mod.root_dir.glob("*.toml")):
            add_if_valid(p)
    elif mod.kind == "community":
        add_if_valid(mod.root_dir / "mod.toml")
    elif mod.kind == "proxy_winmm":
        for comp_str in mod.deploy_meta.get("companion_files", []):
            try:
                p = mod.root_dir / _safe_relpath(str(comp_str))
                if p.suffix.lower() in (".toml", ".ini", ".cfg"):
                    add_if_valid(p)
            except ValueError:
                continue

    seen: set[Path] = set()
    unique: list[Path] = []
    for p in sorted(candidates, key=lambda item: str(item).lower()):
        if p not in seen:
            seen.add(p)
            unique.append(p)
    return unique


def _validate_config_path(path: Path) -> Path:
    if ".." in path.parts:
        raise ValueError(f"Path traversal rejected in config path: {path}")
    if path.is_symlink():
        raise ValueError(f"Refusing to access symlinked config file: {path}")
    if path.suffix.lower() not in ALLOWED_CONFIG_EXTENSIONS:
        raise ValueError(f"Unsupported config file extension {path.suffix!r}: {path.name}")
    return path.expanduser().resolve()


def read_config_text(path: Path) -> str:
    """Safely read a bounded UTF-8 text config file, rejecting symlinks, traversal, and binaries."""
    resolved = _validate_config_path(path)
    if not resolved.is_file() or resolved.is_symlink():
        raise ValueError(f"Config file not found: {resolved}")
    size = resolved.stat().st_size
    if size > MAX_CONFIG_BYTES:
        raise ValueError(f"Config file exceeds {MAX_CONFIG_BYTES} byte safety limit: {resolved.name}")
    raw = resolved.read_bytes()
    if b"\x00" in raw:
        raise ValueError(f"Refusing to read binary file as config text: {resolved.name}")
    try:
        return raw.decode("utf-8-sig")
    except UnicodeDecodeError as exc:
        raise ValueError(f"Config file is not valid UTF-8 text: {resolved.name}") from exc


def write_config_text(path: Path, text: str) -> None:
    """Atomically write a bounded UTF-8 text config file, rejecting symlinks, traversal, and binaries."""
    resolved = _validate_config_path(path)
    if not isinstance(text, str) or "\x00" in text:
        raise ValueError("Config text must be valid non-binary text")
    encoded = text.encode("utf-8")
    if len(encoded) > MAX_CONFIG_BYTES:
        raise ValueError(f"Config text exceeds {MAX_CONFIG_BYTES} byte safety limit")
    atomic_write(resolved, encoded)


def load_overlay_order(data_dir: Path) -> list[str]:
    """Read saved default overlay priority order from `<data_dir>/overlay-order.json`."""
    path = data_dir.expanduser().resolve() / OVERLAY_ORDER_FILENAME
    if not path.is_file() or path.is_symlink():
        return []
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
        items = raw.get("overlay_order", []) if isinstance(raw, dict) else []
        return [x for x in items if isinstance(x, str) and ID_PATTERN.fullmatch(x)]
    except (OSError, json.JSONDecodeError):
        return []


def save_overlay_order(data_dir: Path, overlay_order: list[str] | tuple[str, ...]) -> list[str]:
    """Persist default overlay priority order atomically in `<data_dir>/overlay-order.json`."""
    data_dir = data_dir.expanduser().resolve()
    cleaned: list[str] = []
    for mid in overlay_order:
        if not isinstance(mid, str) or not ID_PATTERN.fullmatch(mid):
            raise ValueError(f"Invalid overlay mod id: {mid!r}")
        if mid not in cleaned:
            cleaned.append(mid)
    with operation_lock(data_dir):
        atomic_write(
            data_dir / OVERLAY_ORDER_FILENAME,
            (json.dumps({"schema": 1, "overlay_order": cleaned}, indent=2) + "\n").encode("utf-8"),
        )
    return cleaned


def load_profiles(data_dir: Path) -> dict[str, dict[str, Any]]:
    """Load named mod profiles from `<data_dir>/profiles.json`."""
    path = data_dir.expanduser().resolve() / PROFILES_FILENAME
    if path.is_symlink():
        raise ValueError(f"Profiles file must not be a symlink: {path}")
    if not path.is_file():
        return {}
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return {}
    profiles_raw = raw.get("profiles", {}) if isinstance(raw, dict) else {}
    if not isinstance(profiles_raw, dict):
        return {}
    out: dict[str, dict[str, Any]] = {}
    for name in sorted(profiles_raw):
        entry = profiles_raw[name]
        if not isinstance(name, str) or not isinstance(entry, dict):
            continue
        raw_iso_p = entry.get("chainload_mods_dirs")
        clean_iso_p: dict[str, str] = {}
        if isinstance(raw_iso_p, dict):
            try:
                clean_iso_p = parse_chainload_mods_dir_specs(raw_iso_p)
            except ValueError:
                clean_iso_p = {}
        out[name] = {
            "enabled_ids": [x for x in entry.get("enabled_ids", []) if isinstance(x, str)],
            "overlay_order": [x for x in entry.get("overlay_order", []) if isinstance(x, str)],
            "chainload_dlls": [x for x in entry.get("chainload_dlls", []) if isinstance(x, str)],
            "chainload_mods_dirs": clean_iso_p,
        }
        if "revision_pins" in entry:
            out[name]["revision_pins"] = entry["revision_pins"]
    return out


def _profile_revision_pins(raw: object) -> dict[str, dict[str, Any]]:
    if not isinstance(raw, dict):
        raise ValueError("Profile revision pins must be an object keyed by mod ID.")
    result: dict[str, dict[str, Any]] = {}
    for mod_id, pin in raw.items():
        if not isinstance(mod_id, str) or not ID_PATTERN.fullmatch(mod_id) or not isinstance(pin, dict):
            raise ValueError(f"Invalid profile revision pin for {mod_id!r}.")
        if pin.keys() - {"default", "builds"}:
            raise ValueError(f"Invalid revision pin fields for {mod_id}.")
        default = _read_recorded_digest(pin.get("default"))
        if "default" in pin and default is None:
            raise ValueError(f"Invalid default revision digest for {mod_id}.")
        builds = pin.get("builds", {})
        if not isinstance(builds, dict) or any(
            not isinstance(build, str) or re.fullmatch(r"[0-9]+", build) is None or _read_recorded_digest(digest) is None
            for build, digest in builds.items()
        ):
            raise ValueError(f"Invalid game build revision pins for {mod_id}.")
        if default is not None or builds:
            result[mod_id] = {"builds": dict(builds)}
            if default is not None:
                result[mod_id]["default"] = default
    return result


def _load_retained_mod(data_dir: Path, mod_id: str, digest: str) -> ModPackage:
    from revisions import load_revision

    try:
        package = load_revision(data_dir, mod_id, digest)
    except (OSError, ValueError) as exc:
        raise ValueError(f"Cannot use pinned revision {digest} of {mod_id}. {exc}") from exc
    return replace(package, revision_sha256=digest)


def _pinned_revision_fits(package: ModPackage, exe_sha: str, build: str | None, steam_branch: str | None) -> bool:
    if package.kind == "official":
        expected_format = expected_official_format_for_build(build, steam_branch)
        return expected_format is None or (expected_format != 0 and official_mod_format(package) == expected_format)
    return package.supports_exe(exe_sha)


def resolve_profile_revisions(
    mods: list[ModPackage], profile: dict[str, Any], data_dir: Path, game_dir: Path | None, loader_dir: Path,
) -> tuple[list[ModPackage], str | None]:
    """Resolve enabled package revisions against an inspected executable without changing the library."""
    configured = _profile_revision_pins(profile.get("revision_pins", {}))
    pins = {mod_id: configured[mod_id] for mod_id in profile["enabled_ids"] if mod_id in configured}
    if not pins:
        return mods, None

    exe_sha = None
    build = None
    steam_branch = None
    if game_dir is not None:
        exe = game_dir.expanduser() / "dirttown.exe"
        try:
            if exe.is_symlink() or not exe.is_file():
                raise ValueError(f"Choose a Dirt Town folder with a regular {exe.name} to resolve package revisions.")
            exe_sha = sha256_file(exe)
        except OSError as exc:
            raise ValueError(f"Could not read {exe.name} to resolve package revisions. {exc}") from exc
        build, _ = detect_stock_build(exe_sha, loader_dir)
        steam_branch, _ = steam.detect_steam_branch(game_dir)
    if build is None and any(pin["builds"] for pin in pins.values()):
        raise ValueError("Choose a known stock Dirt Town build to resolve this profile's build-specific revisions.")

    resolved = {mod.id: mod for mod in mods}
    for mod_id, pin in pins.items():
        digest = pin["builds"].get(build, pin.get("default"))
        if digest is None:
            continue
        package = _load_retained_mod(data_dir, mod_id, digest)
        if exe_sha is not None and not _pinned_revision_fits(package, exe_sha, build, steam_branch):
            raise ValueError(f"Pinned revision {digest} of {mod_id} does not support Dirt Town build {build or 'unknown'}.")
        resolved[mod_id] = package
    return sorted(resolved.values(), key=lambda mod: (-mod.default_priority, mod.name.lower(), mod.id)), exe_sha


def _write_profiles(data_dir: Path, profiles: dict[str, dict[str, Any]]) -> None:
    payload = {"schema": 1, "profiles": {key: profiles[key] for key in sorted(profiles)}}
    atomic_write(data_dir / PROFILES_FILENAME, (json.dumps(payload, indent=2) + "\n").encode("utf-8"))


def set_profile_revision(
    data_dir: Path, name: str, mod_id: str, digest: str | None, *, build: str | None = None,
) -> None:
    """Update one default or build-specific pin under the profile operation lock."""
    if not ID_PATTERN.fullmatch(mod_id) or (build is not None and re.fullmatch(r"[0-9]+", build) is None):
        raise ValueError("Use a valid mod ID and numeric Dirt Town build ID.")
    if digest is not None and _read_recorded_digest(digest) is None:
        raise ValueError("Use the full 64-character lowercase SHA-256 of a retained revision.")
    data_dir = data_dir.expanduser().resolve()
    with operation_lock(data_dir):
        profiles = load_profiles(data_dir)
        if name not in profiles:
            raise ValueError(f"Profile not found: {name}")
        profile = profiles[name]
        pins = _profile_revision_pins(profile.get("revision_pins", {}))
        rule = pins.setdefault(mod_id, {"builds": {}})
        target, key = (rule, "default") if build is None else (rule["builds"], build)
        if digest is None:
            target.pop(key, None)
        else:
            _load_retained_mod(data_dir, mod_id, digest)
            target[key] = digest
        pins = _profile_revision_pins(pins)
        if pins:
            profile["revision_pins"] = pins
        else:
            profile.pop("revision_pins", None)
        _write_profiles(data_dir, profiles)


def save_profile(
    data_dir: Path,
    name: str,
    enabled_ids: list[str] | set[str] | tuple[str, ...],
    overlay_order: list[str] | tuple[str, ...] | None = None,
    chainload_dlls: list[str] | tuple[str, ...] | None = None,
    chainload_mods_dirs: dict[str, str] | Sequence[str] | None = None,
    *,
    revision_pins: dict[str, Any] | None = None,
) -> dict[str, Any]:
    """Save or update a named mod profile atomically in `<data_dir>/profiles.json`."""
    clean_name = (name or "").strip()
    if not PROFILE_NAME_RE.fullmatch(clean_name):
        raise ValueError(f"Invalid profile name {name!r} (use letters, digits, spaces, ., _, -)")
    data_dir = data_dir.expanduser().resolve()

    clean_enabled: list[str] = []
    for mid in enabled_ids:
        if not isinstance(mid, str) or not ID_PATTERN.fullmatch(mid):
            raise ValueError(f"Invalid mod id in profile: {mid!r}")
        if mid not in clean_enabled:
            clean_enabled.append(mid)

    clean_order: list[str] = []
    for mid in overlay_order or ():
        if not isinstance(mid, str) or not ID_PATTERN.fullmatch(mid):
            raise ValueError(f"Invalid overlay id in profile: {mid!r}")
        if mid not in clean_order:
            clean_order.append(mid)

    clean_chain: list[str] = []
    for dll in chainload_dlls or ():
        norm = normalize_chainload_name(str(dll))
        if not any(x.lower() == norm.lower() for x in clean_chain):
            clean_chain.append(norm)

    clean_iso_dirs = parse_chainload_mods_dir_specs(chainload_mods_dirs)

    record = {
        "enabled_ids": clean_enabled,
        "overlay_order": clean_order,
        "chainload_dlls": clean_chain,
        "chainload_mods_dirs": clean_iso_dirs,
    }
    with operation_lock(data_dir):
        profiles = load_profiles(data_dir)
        previous = profiles.get(clean_name, {})
        if revision_pins is not None:
            pins = _profile_revision_pins(revision_pins)
            if pins:
                record["revision_pins"] = pins
        elif "revision_pins" in previous:
            record["revision_pins"] = previous["revision_pins"]
        profiles[clean_name] = record
        _write_profiles(data_dir, profiles)
    return record


def delete_profile(data_dir: Path, name: str) -> bool:
    """Delete a named mod profile from `<data_dir>/profiles.json`, returning True if it existed."""
    clean_name = (name or "").strip()
    data_dir = data_dir.expanduser().resolve()
    with operation_lock(data_dir):
        profiles = load_profiles(data_dir)
        if clean_name not in profiles:
            return False
        del profiles[clean_name]
        _write_profiles(data_dir, profiles)
        return True


def _normalize_trust_prefs(raw: Any) -> dict[str, Any]:
    suppress = False
    hashes: list[str] = []
    if isinstance(raw, dict):
        suppress = bool(raw.get("suppress_unknown_dll_warning", False))
        seen: set[str] = set()
        raw_hashes = raw.get("acknowledged_dll_hashes", [])
        if isinstance(raw_hashes, (list, tuple, set)):
            for item in raw_hashes:
                if not isinstance(item, str):
                    continue
                digest = item.strip().lower()
                if re.fullmatch(r"[0-9a-f]{64}", digest) and digest not in seen:
                    seen.add(digest)
                    hashes.append(digest)
                    if len(hashes) >= MAX_TRUST_HASHES:
                        break
    return {
        "schema": 1,
        "suppress_unknown_dll_warning": suppress,
        "acknowledged_dll_hashes": hashes,
    }


def load_trust_prefs(data_dir: Path) -> dict[str, Any]:
    """Load shared third-party DLL trust-warning preferences from `<data_dir>/trust-prefs.json`."""
    path = data_dir.expanduser().resolve() / TRUST_PREFS_FILENAME
    if path.is_symlink():
        raise ValueError(f"Trust preferences file must not be a symlink: {path}")
    if not path.is_file():
        return _normalize_trust_prefs(None)
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return _normalize_trust_prefs(None)
    return _normalize_trust_prefs(raw)


def save_trust_prefs(data_dir: Path, prefs: dict[str, Any]) -> dict[str, Any]:
    """Persist shared third-party DLL trust-warning preferences atomically in `<data_dir>/trust-prefs.json`."""
    resolved_dir = data_dir.expanduser().resolve()
    normalized = _normalize_trust_prefs(prefs)
    with operation_lock(resolved_dir):
        path = resolved_dir / TRUST_PREFS_FILENAME
        if path.is_symlink():
            raise ValueError(f"Trust preferences file must not be a symlink: {path}")
        atomic_write(path, (json.dumps(normalized, indent=2) + "\n").encode("utf-8"))
    return normalized


def record_acknowledged_dlls(
    data_dir: Path,
    entries: Sequence[UntrustedDllEntry],
    *,
    suppress: bool = False,
) -> dict[str, Any]:
    """Record confirmed third-party DLL SHA-256 digests (and optional suppression) in `trust-prefs.json`."""
    prefs = load_trust_prefs(data_dir)
    hashes = list(prefs["acknowledged_dll_hashes"])
    seen = set(hashes)
    for entry in entries:
        digest = (entry.sha256 or "").strip().lower()
        if re.fullmatch(r"[0-9a-f]{64}", digest) and digest not in seen:
            seen.add(digest)
            hashes.append(digest)
    prefs["acknowledged_dll_hashes"] = hashes[-MAX_TRUST_HASHES:]
    if suppress:
        prefs["suppress_unknown_dll_warning"] = True
    return save_trust_prefs(data_dir, prefs)


def reset_trust_prefs(data_dir: Path, *, clear_hashes: bool = True) -> dict[str, Any]:
    """Re-enable third-party DLL trust confirmation prompts (and optionally clear acknowledged hashes)."""
    prefs = load_trust_prefs(data_dir)
    prefs["suppress_unknown_dll_warning"] = False
    if clear_hashes:
        prefs["acknowledged_dll_hashes"] = []
    return save_trust_prefs(data_dir, prefs)


def filter_unacknowledged_dll_entries(
    entries: Sequence[UntrustedDllEntry],
    prefs: dict[str, Any] | None,
) -> list[UntrustedDllEntry]:
    """Filter untrusted DLL entries against stored suppression flag and acknowledged SHA-256 hashes."""
    norm = _normalize_trust_prefs(prefs)
    if norm["suppress_unknown_dll_warning"]:
        return []
    acked = set(norm["acknowledged_dll_hashes"])
    pending: list[UntrustedDllEntry] = []
    seen: set[tuple[str, str]] = set()
    for entry in entries:
        digest = (entry.sha256 or "").strip().lower()
        if digest and digest in acked:
            continue
        key = (digest, entry.filename.lower())
        if key in seen:
            continue
        seen.add(key)
        pending.append(entry)
    return pending


def _load_first_party_digests() -> frozenset[str]:
    catalog = Path(__file__).with_name("first-party-dlls.sha256")
    try:
        lines = catalog.read_text(encoding="ascii").splitlines()
    except (OSError, UnicodeError):
        return frozenset()
    return frozenset(line[:64] for line in lines if re.fullmatch(r"[0-9a-f]{64}  .+", line))


FIRST_PARTY_DLL_DIGESTS = _load_first_party_digests()


def is_first_party_dll_digest(digest: str) -> bool:
    return digest in FIRST_PARTY_DLL_DIGESTS


def _inspect_archive_untrusted_dlls(zip_path: Path) -> list[UntrustedDllEntry]:
    """Classify DLLs using their complete contents before extraction."""
    if not zip_path.is_file() or zip_path.is_symlink() or not zipfile.is_zipfile(zip_path):
        return []
    with zipfile.ZipFile(zip_path) as archive:
        return _archive_untrusted_dlls(archive, zip_path.name)


def _archive_untrusted_dlls(archive: zipfile.ZipFile, archive_name: str) -> list[UntrustedDllEntry]:
    found: list[UntrustedDllEntry] = []
    members = [(info, _safe_relpath(info.filename)) for info in archive.infolist()
               if not info.is_dir() and (info.external_attr >> 16) & 0o170000 != 0o120000]
    names = {rel.name.lower() for _, rel in members}
    is_pack = "dt-pack.json" in names or archive_name.lower().endswith(".dtpack.zip")
    total = 0
    for info, rel in sorted(members, key=lambda item: (item[1].name.lower() != WINMM_DLL_NAME, item[1].as_posix())):
        if rel.suffix.lower() != ".dll" or _is_archive_junk(rel):
            continue
        total += info.file_size
        if total > (2 << 30 if is_pack else MAX_IMPORT_BYTES):
            raise ValueError("Archive DLL payload exceeds import size limit")
        with archive.open(info) as stream:
            sample = stream.read(64 << 10)
            hasher = hashlib.sha256(sample)
            for chunk in iter(lambda: stream.read(1 << 20), b""):
                hasher.update(chunk)
        digest = hasher.hexdigest()
        if is_first_party_dll_digest(digest):
            continue
        if is_pack:
            kind = "Mod Pack DLL"
        elif "mod.json" in names:
            kind = "Native mod DLL"
        elif rel.name.lower() == HOST_DLL_NAME:
            foreign_kind, _ = _inspect_foreign_host_bytes(sample)
            kind = f"Chainload DLL ({foreign_kind})"
        elif rel.name.lower() == WINMM_DLL_NAME:
            kind = "Proxy DLL (winmm.dll)"
        elif WINMM_DLL_NAME in names:
            kind = "Proxy DLL companion"
        else:
            kind = "Community mod DLL"
        found.append(UntrustedDllEntry(rel.as_posix(), kind, archive_name, digest))
    return found


def collect_untrusted_dll_entries(
    *,
    archive_paths: Sequence[Path] | None = None,
    game_dir: Path | None = None,
    foreign_dll_names: Sequence[str] | None = None,
    data_dir: Path | None = None,
    enabled_mods: Sequence[ModPackage] | None = None,
    chainload_dlls: Sequence[str] | None = None,
    preserve_foreign_host: bool = False,
    kit_dir: Path | None = None,
    loader_dir: Path | None = None,
    omitted_mod_ids: Collection[str] = (),
) -> list[UntrustedDllEntry]:
    """Summarize unknown/third-party native DLLs across archives, game folder imports, or pending deployments."""
    collected: list[UntrustedDllEntry] = []

    for zp in archive_paths or ():
        collected.extend(_inspect_archive_untrusted_dlls(Path(zp)))

    resolved_game: Path | None = None
    if game_dir is not None:
        try:
            cand_g = Path(game_dir).expanduser().resolve()
            if cand_g.is_dir():
                resolved_game = cand_g
        except OSError:
            resolved_game = None

    for raw_dll in foreign_dll_names or ():
        raw_p = Path(str(raw_dll))
        target = (resolved_game / raw_p) if (resolved_game is not None and not raw_p.is_absolute()) else raw_p.expanduser()
        try:
            if not target.is_file() or target.is_symlink():
                continue
            digest = sha256_file(target)
        except OSError:
            continue
        low_name = target.name.lower()
        if low_name in (HOST_DLL_NAME, PRESERVED_FOREIGN_HOST_NAME):
            fkind, _ = _inspect_foreign_host_dll(target)
            cls = f"Chainload DLL ({fkind or 'foreign-version-dll'})"
        elif low_name == WINMM_DLL_NAME:
            cls = "Proxy DLL (winmm.dll)"
        else:
            cls = "Chainload DLL"
        collected.append(UntrustedDllEntry(
            filename=target.name,
            classification=cls,
            source="Game folder",
            sha256=digest,
        ))

    managed_proxy_version_shas: set[str] = set()
    managed_proxy_winmm_shas: set[str] = set()
    candidates = list(enabled_mods or ())
    if kit_dir is not None and data_dir is not None and any(mod.id == INGAME_CONTROL_ID for mod in candidates):
        selected = {mod.id for mod in candidates}.union(omitted_mod_ids)
        candidates.extend(mod for mod in discover_mods(kit_dir, data_dir)
                          if mod.id not in selected and mod.is_native and mod.is_plugin)
    for mod in candidates:
        if mod.is_native:
            files = [mod.root_dir / _safe_relpath(asset) for asset in mod.assets if asset.lower().endswith(".dll")]
            if mod.plugin_dll is not None:
                files.insert(0, mod.plugin_dll)
            for path in files:
                digest = sha256_file(path)
                collected.append(UntrustedDllEntry(path.name, "Native mod DLL", mod.name, digest))
        elif mod.kind == "proxy_version":
            try:
                dll_rel = _safe_relpath(str(mod.deploy_meta.get("dll_rel", HOST_DLL_NAME)))
                dll_path = mod.root_dir / dll_rel
                if dll_path.is_file() and not dll_path.is_symlink():
                    digest = sha256_file(dll_path)
                    managed_proxy_version_shas.add(digest)
                    fkind = str(mod.deploy_meta.get("foreign_kind") or "foreign-version-dll")
                    collected.append(UntrustedDllEntry(
                        filename=dll_path.name,
                        classification=f"Chainload DLL ({fkind})",
                        source=f"Mod: {mod.name} ({mod.id})",
                        sha256=digest,
                    ))
                    if (dll_rel.as_posix() == HOST_DLL_NAME and mod.source_format != CHAINLOAD_ADAPTER_SOURCE_FORMAT
                            and _DTML_UPDATE_DLL in _reviewed_dtml_companions(mod.root_dir, digest)):
                        collected.append(UntrustedDllEntry(
                            filename=_DTML_UPDATE_DLL.as_posix(),
                            classification="DTML 2.4.0 companion DLL",
                            source=f"Mod: {mod.name} ({mod.id})",
                            sha256=digest,
                        ))
                if mod.source_format == CHAINLOAD_ADAPTER_SOURCE_FORMAT:
                    adapter = read_chainload_companions(mod.root_dir)
                    if adapter is not None and adapter[0] == mod.id:
                        for source, target in adapter[1].items():
                            if source.suffix.casefold() == ".dll":
                                collected.append(UntrustedDllEntry(
                                    filename=target.as_posix(),
                                    classification="Chainload DLL companion",
                                    source=f"Mod: {mod.name} ({mod.id})",
                                    sha256=sha256_file(mod.root_dir / source),
                                ))
            except (OSError, ValueError):
                continue
        elif mod.kind == "proxy_winmm":
            try:
                dll_rel = _safe_relpath(str(mod.deploy_meta.get("dll_rel", WINMM_DLL_NAME)))
                dll_path = mod.root_dir / dll_rel
                if dll_path.is_file() and not dll_path.is_symlink():
                    digest = sha256_file(dll_path)
                    managed_proxy_winmm_shas.add(digest)
                    collected.append(UntrustedDllEntry(
                        filename=dll_path.name,
                        classification="Proxy DLL (winmm.dll)",
                        source=f"Mod: {mod.name} ({mod.id})",
                        sha256=digest,
                    ))
                for comp in mod.deploy_meta.get("companion_files", ()):
                    c_rel = _safe_relpath(str(comp))
                    if c_rel.suffix.lower() != ".dll":
                        continue
                    c_path = mod.root_dir / c_rel
                    if c_path.is_file() and not c_path.is_symlink():
                        collected.append(UntrustedDllEntry(
                            filename=c_rel.as_posix(),
                            classification="Proxy DLL companion",
                            source=f"Mod: {mod.name} ({mod.id})",
                            sha256=sha256_file(c_path),
                        ))
            except (OSError, ValueError):
                continue
        elif mod.kind == "community":
            for raw_dll in mod.deploy_meta.get("code_dlls", ()):
                try:
                    c_rel = _safe_relpath(str(raw_dll))
                    c_path = mod.root_dir / c_rel
                    if c_path.is_file() and not c_path.is_symlink():
                        collected.append(UntrustedDllEntry(
                            filename=c_rel.as_posix(),
                            classification="Community mod DLL",
                            source=f"Mod: {mod.name} ({mod.id})",
                            sha256=sha256_file(c_path),
                        ))
                except (OSError, ValueError):
                    continue

    if resolved_game is not None:
        for raw_cl in chainload_dlls or ():
            try:
                norm = normalize_chainload_name(str(raw_cl))
            except ValueError:
                continue
            cand = resolved_game / norm
            try:
                if not cand.is_file() or cand.is_symlink():
                    continue
                digest = sha256_file(cand)
            except OSError:
                continue
            collected.append(UntrustedDllEntry(
                filename=cand.name,
                classification="Chainload DLL",
                source="Advanced [chainload]",
                sha256=digest,
            ))

        if preserve_foreign_host:
            managed_winmm_files: set[str] = set()
            state_path = resolved_game / STATE_FILENAME
            if state_path.is_file() and not state_path.is_symlink():
                try:
                    old = json.loads(state_path.read_text(encoding="utf-8"))
                    managed_winmm_files = {
                        str(f).lower() for f in old.get("managed_winmm_files", ()) if isinstance(f, str)
                    }
                except (OSError, json.JSONDecodeError):
                    pass

            bundled_sha: str | None = None
            if kit_dir is not None and loader_dir is not None:
                bhost = find_host_dll(kit_dir, loader_dir)
                if bhost is not None:
                    try:
                        bundled_sha = sha256_file(bhost)
                    except OSError:
                        bundled_sha = None

            existing_host = resolved_game / HOST_DLL_NAME
            if existing_host.is_file() and not existing_host.is_symlink():
                try:
                    existing_sha = sha256_file(existing_host)
                    is_ours = (
                        (bundled_sha is not None and existing_sha == bundled_sha)
                        or is_first_party_dll_digest(existing_sha)
                    )
                    if not is_ours and existing_sha not in managed_proxy_version_shas:
                        fkind, _ = _inspect_foreign_host_dll(existing_host)
                        collected.append(UntrustedDllEntry(
                            filename=HOST_DLL_NAME,
                            classification=f"Auto-preserved version.dll ({fkind or 'foreign-version-dll'})",
                            source="Game folder",
                            sha256=existing_sha,
                        ))
                except OSError:
                    pass

            existing_winmm = resolved_game / WINMM_DLL_NAME
            if existing_winmm.is_file() and not existing_winmm.is_symlink() and WINMM_DLL_NAME not in managed_winmm_files:
                try:
                    winmm_sha = sha256_file(existing_winmm)
                    if winmm_sha not in managed_proxy_winmm_shas:
                        collected.append(UntrustedDllEntry(
                            filename=WINMM_DLL_NAME,
                            classification="Unmanaged winmm.dll proxy",
                            source="Game folder",
                            sha256=winmm_sha,
                        ))
                except OSError:
                    pass

    # Deduplicate by (sha256, lower filename) while preserving order.
    deduped: list[UntrustedDllEntry] = []
    seen: set[tuple[str, str]] = set()
    for entry in collected:
        key = ((entry.sha256 or "").lower(), entry.filename.lower())
        if is_first_party_dll_digest(key[0]) or key in seen:
            continue
        seen.add(key)
        deduped.append(entry)
    return deduped


def format_untrusted_dll_lines(entries: Sequence[UntrustedDllEntry]) -> list[str]:
    """Format concise human-readable lines summarizing untrusted DLL entries for dialogs and CLI."""
    lines: list[str] = []
    for entry in entries:
        lines.append(
            f"• {entry.filename} — {entry.classification} (Source: {entry.source}, SHA-256: {entry.short_sha256}…)"
        )
    return lines
