"""Offline, privacy-scrubbed diagnostic support bundle exporter for Dirt Town Native Mod Loader.

100% offline (zero network calls) and strictly stdlib-only so it works identically in the
portable Windows x64 tkinter bundle, the Linux PySide6 GUI, and CLI (`export-diagnostics`).

Every text payload written into the exported ZIP passes through `PrivacyScrubber` (stripping
usernames, hostnames, home paths, Steam64/Steam3 IDs, Windows SIDs, IPs, MACs, emails, and
secrets) followed by an independent post-export self-audit (`audit_scrubbed_bundle`).
"""

from __future__ import annotations

from dataclasses import dataclass, field
import datetime as dt
import getpass
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import struct
import subprocess
import sys
import zipfile

from core import (
    DTMAT_MAGIC,
    HOST_DLL_NAME,
    LOG_FILENAME,
    MOD_KIND_LABELS,
    NATIVE_ISOLATED_MODS_DIR,
    OVERLAYS_DIR_NAME,
    PRESERVED_FOREIGN_HOST_NAME,
    discover_mods,
    find_proton_user_reg,
    inspect_game,
    inspect_save_overview,
    sha256_file,
)
import saves
import steam


BUNDLE_SCHEMA_VERSION = 1
MAX_LOG_BYTES = 256 * 1024
MAX_LOG_LINES = 450

# Root-directory DLLs beside dirttown.exe worth flagging as potential hooks/overlays or providers.
NOTABLE_ROOT_DLLS = {
    "version.dll",
    "dt_chainload_version.dll",
    "dxgi.dll",
    "d3d12.dll",
    "d3d11.dll",
    "d3d9.dll",
    "opengl32.dll",
    "winmm.dll",
    "dinput8.dll",
    "xinput1_3.dll",
    "xinput1_4.dll",
    "nvngx_dlss.dll",
    "nvngx_dlssg.dll",
    "sl.interposer.dll",
    "sl.dlss.dll",
    "amd_fidelityfx_upscaler_dx12.dll",
    "amd_fidelityfx_dx12.dll",
    "reshade64.dll",
    "optiscaler.dll",
    "specialk64.dll",
}

# Mod settings files persisted inside Dirt Town's SettingsDir() (<AppData>/Dirt Town or Proton prefix).
SETTINGS_DIR_CONFIG_FILES = (
    "settings.engine_sounds.toml",
    "settings.fullscreen.dat",
    "settings.textures.toml",
    "settings.outlines.toml",
    "settings.qh400.toml",
    "settings.ridge10_glider.toml",
    "settings.vehicle_framework.toml",
)

# Config files safe to include (after scrubbing). Save files, Steam account/login config,
# screenshots, and third-party vendor binaries are NEVER included.
ALLOWED_CONFIG_FILES = (
    "dt_mods.toml",
    "dt_mods.ingame.toml",
    "dt_materials.toml",
    "dt_heavy_shaders.toml",
    "dt_visual_overhaul.toml",
    "dt_flowing_water.toml",
    "dt_vehicle_opt.toml",
    "dt_dlss.toml",
    "dt_fsr.toml",
    *SETTINGS_DIR_CONFIG_FILES,
    f"{OVERLAYS_DIR_NAME}/order.toml",
    f"{OVERLAYS_DIR_NAME}/site_edits.toml",
)

# Log files safe to tail and scrub (when present).
ALLOWED_LOG_NAMES = (
    LOG_FILENAME,
    "dt_dlss.log",
    "dt_materials.log",
    "nvsdk_ngx.log",
    "nvngx_dlss.log",
    "steam-5275590.log",
)

_RE_APPDATA_PATH = re.compile(r"(?i)([A-Z]:\\Users\\(?:<USER>|[^\\\r\n\"'<>|]+)\\AppData\\(?:Roaming|Local))")
_RE_WIN_USER_PATH = re.compile(r"(?i)([A-Z]:\\Users\\)(?:<USER>|[^\\\r\n\"'<>|]+)")
_RE_UNIX_USER_PATH = re.compile(r"(/(?:home|Users)/)([A-Za-z0-9._-]+)")
_RE_STEAM64 = re.compile(r"\b7656119[0-9]{10}\b")
_RE_STEAM_USERDATA = re.compile(r"(?i)(userdata[/\\])([0-9]{4,12})(?=[/\\]|$|[\s\"'<>|])")
_RE_DIRT_TOWN_ACCOUNT = re.compile(r"(?i)(Dirt Town[/\\])([0-9]{4,14})(?=[/\\]|$|[\s\"'<>|])")
_RE_WIN_SID = re.compile(r"\bS-1-5-21(?:-[0-9]+){3,5}\b")
_RE_EMAIL = re.compile(r"\b[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}\b")
_RE_MAC = re.compile(r"\b(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}\b")
_RE_IPV4 = re.compile(
    r"(?<![A-Za-z0-9_.])(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}(?:25[0-5]|2[0-4]\d|1?\d?\d)(?![A-Za-z0-9_.])"
)
_RE_IPV6 = re.compile(
    r"(?<![A-Fa-f0-9:])(?:[A-Fa-f0-9]{1,4}:){2,7}[A-Fa-f0-9]{0,4}(?![A-Fa-f0-9:])"
)
_RE_SECRET = re.compile(
    r"(?i)\b(bearer\s+[A-Za-z0-9._~+/=-]{8,}|gh[pousr]_[A-Za-z0-9_]{16,}|"
    r"(?:api[_-]?key|password|passwd|secret|csrf[_-]?token|auth[_-]?token)\s*[:=]\s*[^\s,;\"']+)"
)

# Version-like prefixes immediately preceding a 4-part dotted number (do not redact as IPv4).
_RE_VERSION_PREFIX = re.compile(r"(?i)(?:version|ver|driver|build|dll|ngx|v)\s*[:=]?\s*$")


@dataclass
class ScrubStats:
    counts: dict[str, int] = field(default_factory=dict)

    def bump(self, key: str, n: int = 1) -> None:
        if n > 0:
            self.counts[key] = self.counts.get(key, 0) + n

    @property
    def total(self) -> int:
        return sum(self.counts.values())


class PrivacyScrubber:
    """Context-aware multi-tier PII & path scrubber for diagnostic text."""

    def __init__(
        self,
        *,
        game_dir: Path | None = None,
        kit_dir: Path | None = None,
        data_dir: Path | None = None,
        profile_dir: Path | None = None,
        extra_usernames: tuple[str, ...] = (),
        extra_hostnames: tuple[str, ...] = (),
        extra_homes: tuple[Path, ...] = (),
    ) -> None:
        self.stats = ScrubStats()
        self._literal_rules: list[tuple[str, str, str, bool]] = []  # (needle, repl, label, case_insensitive)
        self._audit_forbidden: list[tuple[str, str]] = []

        # Collect path replacements longest-first so specific roots win over <USER_HOME>.
        path_pairs: list[tuple[str, str, str]] = []

        def _add_path_variants(p: Path, repl: str, label: str, *, audit: bool = False) -> None:
            cands: list[str] = [str(p)]
            try:
                cands.append(str(p.resolve()))
            except OSError:
                pass
            if sys.platform == "win32":
                # Also scrub Windows 8.3 short-path aliases (e.g. RUNNER~1 vs runneradmin).
                try:
                    import ctypes
                    buf = ctypes.create_unicode_buffer(4096)
                    for base in list(cands):
                        n = ctypes.windll.kernel32.GetShortPathNameW(base, buf, len(buf))
                        if 0 < n < len(buf):
                            cands.append(buf.value)
                except Exception:
                    pass
            for s in cands:
                if s:
                    path_pairs.append((s, repl, label))
                    if audit:
                        self._audit_forbidden.append((s, label))

        if profile_dir is not None:
            _add_path_variants(profile_dir, "<PROFILE_DIR>", "profile_path", audit=True)
            if re.fullmatch(r"[0-9]{5,14}", profile_dir.name):
                self._audit_forbidden.append((profile_dir.name, "steam_account_id"))
        if game_dir is not None:
            _add_path_variants(game_dir, "<GAME_DIR>", "game_path")
        if kit_dir is not None:
            _add_path_variants(kit_dir, "<KIT_DIR>", "kit_path")
        if data_dir is not None:
            _add_path_variants(data_dir, "<DATA_DIR>", "data_path")

        for env_key, repl in (("APPDATA", "<APPDATA>"), ("LOCALAPPDATA", "<LOCALAPPDATA>")):
            raw_app = os.environ.get(env_key)
            if raw_app and len(raw_app) >= 4:
                clean_app = raw_app.rstrip("/\\")
                path_pairs.append((clean_app, repl, "appdata_path"))
                self._audit_forbidden.append((clean_app, "appdata_path"))

        homes: set[str] = set()
        for cand in (
            os.environ.get("USERPROFILE"),
            os.environ.get("HOME"),
            str(Path.home()),
            *(str(p) for p in extra_homes),
        ):
            if cand and len(cand) >= 4:
                homes.add(cand.rstrip("/\\"))
        for h in homes:
            path_pairs.append((h, "<USER_HOME>", "home_path"))
            self._audit_forbidden.append((h, "home_path"))

        # Normalize slash variants so Windows backslashes and POSIX forward slashes both scrub.
        seen_paths: set[tuple[str, str]] = set()
        for raw_p, repl, label in sorted(path_pairs, key=lambda item: len(item[0]), reverse=True):
            for variant in (raw_p, raw_p.replace("\\", "/"), raw_p.replace("/", "\\")):
                key = (variant.lower(), repl)
                if len(variant) >= 4 and key not in seen_paths:
                    seen_paths.add(key)
                    self._literal_rules.append((variant, repl, label, True))

        # Collect usernames & hostnames (skip very short generic strings < 3 chars).
        usernames: set[str] = set()
        for cand in (
            os.environ.get("USERNAME"),
            os.environ.get("USER"),
            os.environ.get("LOGNAME"),
            *extra_usernames,
        ):
            if cand and len(cand) >= 3:
                usernames.add(cand)
        try:
            u = getpass.getuser()
            if u and len(u) >= 3:
                usernames.add(u)
        except Exception:
            pass
        for u in sorted(usernames, key=len, reverse=True):
            self._audit_forbidden.append((u, "username"))
            self._literal_rules.append((u, "<USER>", "username", True))

        hostnames: set[str] = set()
        for cand in (
            os.environ.get("COMPUTERNAME"),
            os.environ.get("HOSTNAME"),
            *extra_hostnames,
        ):
            if cand and len(cand) >= 3:
                hostnames.add(cand)
        try:
            hn = platform.node()
            if hn and len(hn) >= 3:
                hostnames.add(hn)
                short = hn.split(".")[0]
                if len(short) >= 3:
                    hostnames.add(short)
        except OSError:
            pass
        for h in sorted(hostnames, key=len, reverse=True):
            if h.lower() in {"localhost", "localdomain"}:
                continue
            self._audit_forbidden.append((h, "hostname"))
            self._literal_rules.append((h, "<HOST>", "hostname", True))

        if profile_dir is not None and re.fullmatch(r"[0-9]{5,14}", profile_dir.name):
            self._literal_rules.append((profile_dir.name, "<STEAM_ACCOUNT>", "steam_account_id", False))

    def scrub(self, text: str) -> str:
        if not text:
            return text
        out = text

        # 1. Exact path / username / hostname / account-ID replacements.
        for needle, repl, label, ci in self._literal_rules:
            if label in ("username", "hostname", "steam_account_id"):
                # Match as an identifier boundary or inside paths so we don't mangle unrelated words.
                pat = re.compile(r"(?<![A-Za-z0-9])" + re.escape(needle) + r"(?![A-Za-z0-9])", re.I if ci else 0)
            else:
                pat = re.compile(re.escape(needle), re.I if ci else 0)
            out, n = pat.subn(repl, out)
            self.stats.bump(label, n)

        # 2. Structural regex redactions.
        def _sub_path(pattern: re.Pattern[str], label: str, repl_fn) -> None:
            nonlocal out
            out, n = pattern.subn(repl_fn, out)
            self.stats.bump(label, n)

        _sub_path(_RE_APPDATA_PATH, "appdata_path", lambda m: "<APPDATA>")
        _sub_path(_RE_WIN_USER_PATH, "win_user_path", lambda m: "<USER_HOME>")
        _sub_path(_RE_UNIX_USER_PATH, "unix_user_path", lambda m: "<USER_HOME>")
        _sub_path(_RE_STEAM64, "steam64_id", lambda m: "<STEAM64_ID>")
        _sub_path(_RE_STEAM_USERDATA, "steam_account_id", lambda m: m.group(1) + "<STEAM_ACCOUNT>")
        _sub_path(_RE_DIRT_TOWN_ACCOUNT, "steam_account_id", lambda m: m.group(1) + "<STEAM_ACCOUNT>")
        _sub_path(_RE_WIN_SID, "windows_sid", lambda m: "<WIN_SID>")
        _sub_path(_RE_EMAIL, "email", lambda m: "<EMAIL>")
        _sub_path(_RE_SECRET, "secret_token", lambda m: "<REDACTED_SECRET>")
        _sub_path(_RE_MAC, "mac_addr", lambda m: "<MAC_ADDR>")

        # 3. IPv4 redaction (preserve loopback 127.0.0.1 / 0.0.0.0 and dotted version strings).
        def _ipv4_repl(m: re.Match[str]) -> str:
            val = m.group(0)
            if val in ("127.0.0.1", "0.0.0.0"):
                return val
            prefix = out[max(0, m.start() - 24):m.start()]
            if _RE_VERSION_PREFIX.search(prefix):
                return val
            self.stats.bump("ipv4_addr", 1)
            return "<IP_ADDR>"

        out = _RE_IPV4.sub(_ipv4_repl, out)

        # 4. IPv6 redaction (only strings with >= 2 colons and hex segments, excluding ::1 / timestamps).
        def _ipv6_repl(m: re.Match[str]) -> str:
            val = m.group(0)
            if val in ("::1", "::"):
                return val
            # Exclude HH:MM:SS timestamps (3 segments of 2 digits only, no hex a-f, no ::).
            if re.fullmatch(r"\d{2}:\d{2}:\d{2}", val):
                return val
            # Exclude short 3-segment log thread/prefix IDs like 0134:0138:013c or 4+ hex-only only if >= 4 colons or ::.
            if "::" not in val and val.count(":") < 4:
                return val
            self.stats.bump("ipv6_addr", 1)
            return "<IPV6_ADDR>"

        out = _RE_IPV6.sub(_ipv6_repl, out)
        return out

    def audit_text(self, label: str, text: str) -> list[str]:
        """Verify zero leaked identity strings or raw high-risk patterns remain."""
        leaks: list[str] = []
        lower = text.lower()
        for secret, kind in self._audit_forbidden:
            if len(secret) < 4:
                continue
            if kind in ("username", "hostname", "steam_account_id"):
                if re.search(r"(?<![A-Za-z0-9])" + re.escape(secret) + r"(?![A-Za-z0-9])", text, re.I):
                    leaks.append(f"{label}: leaked {kind}")
            elif secret.lower() in lower:
                leaks.append(f"{label}: leaked {kind}")
        if _RE_APPDATA_PATH.search(text):
            leaks.append(f"{label}: leaked appdata_path")
        if _RE_STEAM64.search(text):
            leaks.append(f"{label}: leaked steam64_id")
        if _RE_STEAM_USERDATA.search(text) or _RE_DIRT_TOWN_ACCOUNT.search(text):
            leaks.append(f"{label}: leaked steam_account_id")
        if _RE_WIN_SID.search(text):
            leaks.append(f"{label}: leaked windows_sid")
        if _RE_EMAIL.search(text):
            leaks.append(f"{label}: leaked email")
        if _RE_SECRET.search(text):
            leaks.append(f"{label}: leaked secret_token")
        return leaks


def _run_quiet(cmd: list[str], timeout: float = 4.0) -> str:
    try:
        res = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, check=False)
        return res.stdout.strip() if res.returncode == 0 else ""
    except (OSError, subprocess.SubprocessError):
        return ""


def _collect_cpu_and_memory() -> dict:
    info: dict = {
        "architecture": platform.machine(),
        "logical_cores": os.cpu_count() or 0,
        "isa_flags": [],
        "ram_total_mib": None,
        "ram_available_mib": None,
    }
    if sys.platform.startswith("linux"):
        try:
            cpuinfo = Path("/proc/cpuinfo").read_text(encoding="utf-8", errors="ignore")
            for line in cpuinfo.splitlines():
                if line.lower().startswith("model name") and "cpu_model" not in info:
                    info["cpu_model"] = line.split(":", 1)[1].strip()
                elif line.lower().startswith("flags") and not info["isa_flags"]:
                    all_flags = set(line.split(":", 1)[1].split())
                    info["isa_flags"] = sorted(
                        f for f in ("sse4_2", "avx", "avx2", "fma", "f16c", "avx512f") if f in all_flags
                    )
        except OSError:
            pass
        try:
            mem = Path("/proc/meminfo").read_text(encoding="utf-8", errors="ignore")
            for line in mem.splitlines():
                if line.startswith("MemTotal:"):
                    info["ram_total_mib"] = int(line.split()[1]) // 1024
                elif line.startswith("MemAvailable:"):
                    info["ram_available_mib"] = int(line.split()[1]) // 1024
        except (OSError, ValueError):
            pass
    elif sys.platform == "win32":
        info["cpu_model"] = platform.processor() or os.environ.get("PROCESSOR_IDENTIFIER", "")
        try:
            import ctypes

            class MEMORYSTATUSEX(ctypes.Structure):
                _fields_ = [
                    ("dwLength", ctypes.c_uint32),
                    ("dwMemoryLoad", ctypes.c_uint32),
                    ("ullTotalPhys", ctypes.c_uint64),
                    ("ullAvailPhys", ctypes.c_uint64),
                    ("ullTotalPageFile", ctypes.c_uint64),
                    ("ullAvailPageFile", ctypes.c_uint64),
                    ("ullTotalVirtual", ctypes.c_uint64),
                    ("ullAvailVirtual", ctypes.c_uint64),
                    ("ullAvailExtendedVirtual", ctypes.c_uint64),
                ]

            st = MEMORYSTATUSEX()
            st.dwLength = ctypes.sizeof(MEMORYSTATUSEX)
            if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(st)):
                info["ram_total_mib"] = int(st.ullTotalPhys // (1024 * 1024))
                info["ram_available_mib"] = int(st.ullAvailPhys // (1024 * 1024))
            # Check Windows IsProcessorFeaturePresent for AVX2 (PF_AVX2_INSTRUCTIONS_AVAILABLE = 40)
            flags = []
            if ctypes.windll.kernel32.IsProcessorFeaturePresent(40):
                flags.append("avx2")
            if ctypes.windll.kernel32.IsProcessorFeaturePresent(39):
                flags.append("avx")
            info["isa_flags"] = flags
        except Exception:
            pass
    return info


def _collect_os_and_gpu() -> dict:
    env: dict = {
        "platform": sys.platform,
        "os_system": platform.system(),
        "os_release": platform.release(),
        "python_version": platform.python_version(),
        "gpus": [],
    }
    if sys.platform.startswith("linux"):
        os_rel = Path("/etc/os-release")
        if os_rel.is_file():
            for line in os_rel.read_text(encoding="utf-8", errors="ignore").splitlines():
                if line.startswith("PRETTY_NAME="):
                    env["linux_distro"] = line.split("=", 1)[1].strip().strip('"')
                    break
        env["session_type"] = os.environ.get("XDG_SESSION_TYPE", "")
        env["wayland_present"] = bool(os.environ.get("WAYLAND_DISPLAY"))
        env["x11_present"] = bool(os.environ.get("DISPLAY"))
        env["flatpak_steam_detected"] = (
            Path.home() / ".var/app/com.valvesoftware.Steam/.local/share/Steam"
        ).is_dir()

        nvsmi = _run_quiet(
            ["nvidia-smi", "--query-gpu=name,driver_version,memory.total", "--format=csv,noheader"]
        )
        if nvsmi:
            for row in nvsmi.splitlines():
                parts = [p.strip() for p in row.split(",")]
                if len(parts) >= 3:
                    env["gpus"].append(
                        {"name": parts[0], "driver_version": parts[1], "vram": parts[2], "source": "nvidia-smi"}
                    )
        icd_names: list[str] = []
        for icd_dir in (Path("/usr/share/vulkan/icd.d"), Path("/etc/vulkan/icd.d")):
            if icd_dir.is_dir():
                icd_names.extend(sorted(p.name for p in icd_dir.glob("*.json")))
        env["vulkan_icds"] = sorted(set(icd_names))
    elif sys.platform == "win32":
        wv = sys.getwindowsversion()
        env["windows_version"] = f"{wv.major}.{wv.minor}.{wv.build}"
        try:
            import winreg

            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Windows NT\CurrentVersion") as k:
                for val_name, out_key in (
                    ("DisplayVersion", "windows_display_version"),
                    ("CurrentBuildNumber", "windows_build"),
                    ("UBR", "windows_ubr"),
                ):
                    try:
                        val, _ = winreg.QueryValueEx(k, val_name)
                        env[out_key] = str(val)
                    except OSError:
                        pass
            # Check NGXCore registry presence (never emit raw usernames; only existence & DLL size).
            ngx_reg: dict = {}
            for hive_path, label in (
                (r"SOFTWARE\NVIDIA Corporation\Global\NGXCore", "global_ngxcore"),
                (r"SYSTEM\CurrentControlSet\Services\nvlddmkm\Parameters\NGXCore", "nvlddmkm_params_ngxcore"),
            ):
                try:
                    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, hive_path) as k:
                        for vname in ("FullPath", "NGXPath"):
                            try:
                                raw_p, _ = winreg.QueryValueEx(k, vname)
                                expanded = Path(os.path.expandvars(str(raw_p)))
                                dll_cands = [expanded / "_nvngx.dll", expanded / "nvngx.dll", expanded]
                                found_dll = next((p for p in dll_cands if p.is_file()), None)
                                ngx_reg[label] = {
                                    "key_present": True,
                                    "dll_found": found_dll is not None,
                                    "dll_name": found_dll.name if found_dll else "",
                                    "dll_size": found_dll.stat().st_size if found_dll else 0,
                                }
                                break
                            except OSError:
                                pass
                except OSError:
                    ngx_reg[label] = {"key_present": False}
            env["windows_ngx_registry"] = ngx_reg
        except Exception:
            pass

        ps_gpu = _run_quiet(
            [
                "powershell",
                "-NoProfile",
                "-NonInteractive",
                "-Command",
                "Get-CimInstance Win32_VideoController | Select-Object Name,DriverVersion,AdapterRAM | ConvertTo-Json -Compress",
            ],
            timeout=5.0,
        )
        if ps_gpu:
            try:
                parsed = json.loads(ps_gpu)
                items = parsed if isinstance(parsed, list) else [parsed]
                for item in items:
                    if isinstance(item, dict) and item.get("Name"):
                        env["gpus"].append(
                            {
                                "name": str(item.get("Name", "")),
                                "driver_version": str(item.get("DriverVersion", "")),
                                "vram_bytes": item.get("AdapterRAM"),
                                "source": "Win32_VideoController",
                            }
                        )
            except json.JSONDecodeError:
                pass
    return env


def _collect_proton_info(game_dir: Path) -> dict | None:
    if not sys.platform.startswith("linux"):
        return None
    compat_dir: Path | None = None
    registry = find_proton_user_reg(game_dir)
    if registry is not None:
        compat_dir = registry.parent.parent
    elif game_dir.parent.name == "common":
        cand = game_dir.parent.parent / "compatdata" / steam.APP_ID
        if cand.is_dir():
            compat_dir = cand
    # Local isolated playtest bench layout: <bench>/game -> <bench>/compat
    if compat_dir is None:
        cand = game_dir.parent / "compat"
        if (cand / "pfx").is_dir():
            compat_dir = cand
    if compat_dir is None:
        return {"prefix_found": False}

    info: dict = {"prefix_found": True}
    ver_file = compat_dir / "version"
    if ver_file.is_file():
        info["proton_version"] = ver_file.read_text(encoding="utf-8", errors="ignore").strip()
    user_reg = compat_dir / "pfx" / "user.reg"
    if user_reg.is_file():
        txt = user_reg.read_text(encoding="utf-8", errors="ignore")
        info["version_dll_override_present"] = '"version"="native,builtin"' in txt
    else:
        info["version_dll_override_present"] = False

    sys32 = compat_dir / "pfx" / "drive_c" / "windows" / "system32"
    info["prefix_nvngx_dlls"] = {
        name: (sys32 / name).is_file() for name in ("_nvngx.dll", "nvngx.dll", "nvapi64.dll")
    }
    return info


def _inspect_dtmat_meta(path: Path) -> dict | None:
    if not path.is_file() or path.stat().st_size < 32:
        return None
    with path.open("rb") as f:
        hdr = f.read(32)
    if hdr[:4] != DTMAT_MAGIC:
        return {"valid": False}
    _, version, width, height, layers, mips, arrays, data_bytes = struct.unpack("<8I", hdr)
    return {
        "valid": data_bytes + 32 == path.stat().st_size and version in (1, 2),
        "version": version,
        "format": "BC7" if version == 2 else ("RGBA8" if version == 1 else f"v{version}"),
        "width": width,
        "height": height,
        "layers": layers,
        "mips": mips,
        "size_bytes": path.stat().st_size,
    }


def _inspect_dtbak_meta(path: Path) -> dict | None:
    if path.is_symlink() or not path.is_file():
        return None
    size = path.stat().st_size
    if size < 8:
        return {"present": True, "valid": False, "size_bytes": size}
    with path.open("rb") as f:
        hdr = f.read(32)
    magic_ok = hdr[:4] == b"DTBK"
    version = struct.unpack_from("<I", hdr, 4)[0] if len(hdr) >= 8 and magic_ok else 0
    return {
        "present": True,
        "valid": magic_ok and version in (1, 2),
        "version": version,
        "format": "BC7" if version == 2 else ("RGBA8" if version == 1 else "unknown"),
        "size_bytes": size,
    }


def _inspect_qh4m_meta(path: Path, base_dir: Path) -> dict:
    size = path.stat().st_size
    with path.open("rb") as f:
        hdr = f.read(8)
    magic_ok = hdr[:4] == b"QH4M"
    version = struct.unpack_from("<I", hdr, 4)[0] if len(hdr) >= 8 and magic_ok else 0
    return {
        "path": path.relative_to(base_dir).as_posix(),
        "valid": magic_ok and size >= 32,
        "version": version,
        "size_bytes": size,
    }


def _check_writable(directory: Path) -> dict:
    info: dict = {"exists": directory.is_dir(), "writable": False, "free_mib": None}
    if not directory.is_dir():
        return info
    try:
        info["free_mib"] = int(shutil.disk_usage(directory).free // (1024 * 1024))
    except OSError:
        pass
    probe = directory / ".dt_diag_write_probe.tmp"
    try:
        probe.write_bytes(b"ok")
        probe.unlink()
        info["writable"] = True
    except OSError:
        info["writable"] = False
    return info


def _collect_game_and_mods(
    game_dir: Path,
    kit_dir: Path,
    data_dir: Path,
    loader_dir: Path,
    profile_dir: Path | None = None,
) -> dict:
    result: dict = {
        "game_dir_access": _check_writable(game_dir),
        "data_dir_access": _check_writable(data_dir),
    }
    try:
        st = inspect_game(
            game_dir, kit_dir, loader_dir, check_all_files=True,
            profile_dir=profile_dir, data_dir=data_dir,
        )
        result["inspection"] = {
            "build_id": st.build_id,
            "steam_branch": st.steam_branch,
            "steam_manifest_build": st.steam_manifest_build,
            "profile_dir_found": st.profile_dir is not None,
            "exe_is_stock": st.exe_is_stock,
            "exe_sha256": st.exe_sha256,
            "host_installed": st.host_installed,
            "host_up_to_date": st.host_up_to_date,
            "foreign_host_dll": st.foreign_host_dll,
            "foreign_host_kind": st.foreign_host_kind,
            "data_pack_modified": st.data_pack_modified,
            "active_mods": list(st.active_mods),
            "active_non_native": list(st.active_non_native),
            "chainload_dlls": list(st.chainload_dlls),
            "chainload_mods_dirs": {dll: rel for dll, rel in st.chainload_mods_dirs},
            "third_party_items": list(st.third_party_items),
            "health_issues": [
                {
                    "severity": h.severity,
                    "code": h.code,
                    "title": h.title,
                    "detail": h.detail,
                    "action": h.action,
                }
                for h in st.health_issues
            ],
            "missing_stock_files_count": len(st.missing_stock_files),
            "missing_stock_files_sample": list(st.missing_stock_files[:25]),
            "has_log": st.has_log,
        }
        if st.profile_dir is not None:
            # Strictly numeric/boolean counts only — save files, paths, and IDs are NEVER bundled.
            ov = inspect_save_overview(st.profile_dir)
            result["save_summary"] = {
                "active_saves_count": len(ov.active_saves),
                "loader_backups_count": len(ov.loader_backups),
                "game_backups_count": len(ov.game_backups),
                "refused_saves_count": len(ov.refused_saves),
                "vf_sidecars_count": len(ov.vf_sidecars),
                "has_vanilla_baseline": ov.vanilla_baseline_id is not None,
            }
    except Exception as exc:
        result["inspection_error"] = str(exc)

    # Scan notable root DLLs beside dirttown.exe (filename, size, sha256 prefix only).
    root_dlls: list[dict] = []
    if game_dir.is_dir():
        for entry in sorted(game_dir.iterdir(), key=lambda p: p.name.lower()):
            if not entry.is_file() or entry.is_symlink():
                continue
            lname = entry.name.lower()
            if lname in NOTABLE_ROOT_DLLS or (lname.endswith(".dll") and lname.startswith(("dt_", "reshade", "optiscaler"))):
                root_dlls.append(
                    {
                        "name": entry.name,
                        "size_bytes": entry.stat().st_size,
                        "sha256_prefix": sha256_file(entry)[:16],
                    }
                )
    result["root_dlls"] = root_dlls

    root_dtbak = game_dir / "vehicles_baked.dtbak"
    if root_dtbak.is_file() and not root_dtbak.is_symlink():
        result["root_vehicles_baked_dtbak"] = _inspect_dtbak_meta(root_dtbak)

    # Installed mods/<id>/ and dt_mods/<id>/ inventory.
    installed_mods: list[dict] = []
    for root_name in (NATIVE_ISOLATED_MODS_DIR, "mods"):
        mods_root = game_dir / root_name
        if not mods_root.is_dir() or mods_root.is_symlink():
            continue
        for mdir in sorted(mods_root.iterdir(), key=lambda p: p.name.lower()):
            if not mdir.is_dir() or mdir.is_symlink():
                continue
            rec: dict = {"dir_name": mdir.name, "root": root_name}
            mjson = mdir / "mod.json"
            if mjson.is_file():
                try:
                    meta = json.loads(mjson.read_text(encoding="utf-8"))
                    rec["id"] = meta.get("id", mdir.name)
                    rec["version"] = meta.get("version", "")
                    rec["schema"] = meta.get("schema")
                    if rec["id"] == "core-optimizations":
                        conflicts = meta.get("conflicts")
                        rec["integrated_tow_solver"] = isinstance(conflicts, list) and "tow-optimization" in conflicts
                    if isinstance(meta.get("plugin"), dict):
                        dll_name = meta["plugin"].get("dll", "")
                        rec["dll"] = dll_name
                        dll_path = mdir / dll_name
                        if dll_path.is_file():
                            rec["dll_size"] = dll_path.stat().st_size
                            rec["dll_sha256_prefix"] = sha256_file(dll_path)[:16]
                        else:
                            rec["dll_missing"] = True
                    declared_assets = meta.get("assets")
                    if isinstance(declared_assets, list) and declared_assets:
                        mdir_resolved = mdir.resolve()
                        present_cnt = 0
                        missing_assets: list[str] = []
                        for rel_a in declared_assets:
                            if not isinstance(rel_a, str):
                                continue
                            try:
                                cand = mdir / Path(rel_a)
                                ok = (
                                    not cand.is_symlink()
                                    and cand.is_file()
                                    and cand.resolve().is_relative_to(mdir_resolved)
                                )
                            except OSError:
                                ok = False
                            if ok:
                                present_cnt += 1
                            else:
                                missing_assets.append(rel_a)
                        rec["declared_assets"] = {
                            "total": len(declared_assets),
                            "present": present_cnt,
                            "missing_count": len(missing_assets),
                            "missing_sample": missing_assets[:10],
                        }
                except (OSError, json.JSONDecodeError) as exc:
                    rec["manifest_error"] = str(exc)
            elif (mdir / "mod.toml").is_file():
                rec["has_mod_toml"] = True
            shaders_dir = mdir / "shaders"
            if shaders_dir.is_dir() and not shaders_dir.is_symlink():
                rec["reconstructed_dxil_count"] = sum(
                    1 for p in shaders_dir.glob("*.dxil") if p.is_file() and not p.is_symlink()
                )
            proc_shaders_dir = mdir / "shaders_procedural"
            if proc_shaders_dir.is_dir() and not proc_shaders_dir.is_symlink():
                rec["procedural_dxil_count"] = sum(
                    1 for p in proc_shaders_dir.glob("*.dxil") if p.is_file() and not p.is_symlink()
                )
            dtmat = mdir / "materials.dtmat"
            if dtmat.is_file() and not dtmat.is_symlink():
                rec["dtmat"] = _inspect_dtmat_meta(dtmat)
            for dtbak_cand in (mdir / "assets" / "vehicles_baked.dtbak", mdir / "vehicles_baked.dtbak"):
                if dtbak_cand.is_file() and not dtbak_cand.is_symlink():
                    meta_bak = _inspect_dtbak_meta(dtbak_cand)
                    if meta_bak is not None:
                        meta_bak["path"] = dtbak_cand.relative_to(mdir).as_posix()
                        rec["vehicles_baked_dtbak"] = meta_bak
                    break
            qh4m_files = sorted(
                p for p in mdir.rglob("*.qh4m") if p.is_file() and not p.is_symlink()
            )
            if qh4m_files:
                rec["qh4m_meshes"] = [_inspect_qh4m_meta(p, mdir) for p in qh4m_files[:16]]
            installed_mods.append(rec)
    result["installed_mods"] = installed_mods

    # Compare kit_dir/mods vs data_dir/mods to detect stale data_dir cache shadowing.
    shadowed: list[dict] = []
    kit_mods_dir = kit_dir / "mods"
    data_mods_dir = data_dir / "mods"
    if kit_mods_dir.is_dir() and data_mods_dir.is_dir():
        for kmod in sorted(kit_mods_dir.iterdir(), key=lambda p: p.name.lower()):
            dmod = data_mods_dir / kmod.name
            if not (kmod.is_dir() and dmod.is_dir()):
                continue
            kdlls = list(kmod.glob("*.dll"))
            ddlls = list(dmod.glob("*.dll"))
            if kdlls and ddlls and sha256_file(kdlls[0]) != sha256_file(ddlls[0]):
                shadowed.append(
                    {
                        "mod": kmod.name,
                        "kit_dll_size": kdlls[0].stat().st_size,
                        "data_cache_dll_size": ddlls[0].stat().st_size,
                    }
                )
    result["shadowed_cache_mods"] = shadowed
    result["discovered_loader_mods"] = [
        {
            "id": m.id,
            "version": m.version,
            "kind": m.kind,
            "kind_label": MOD_KIND_LABELS.get(m.kind, m.kind),
            "multiplayer_scope": m.multiplayer.scope,
            "multiplayer_label": m.multiplayer.label,
            "source_format": m.source_format,
            "is_plugin": m.is_plugin,
            "is_shader_pack": m.is_shader_pack,
        }
        for m in discover_mods(kit_dir, data_dir)
    ]
    return result


def _collect_windows_crash_events() -> str:
    """Return scrubbed summary of recent dirttown.exe Application crash events on Windows only."""
    if sys.platform != "win32":
        return ""
    ps_script = (
        "Get-WinEvent -FilterHashtable @{LogName='Application'; Id=1000} -MaxEvents 40 -ErrorAction SilentlyContinue "
        "| Where-Object { $_.Message -match 'dirttown\\.exe' } "
        "| Select-Object -First 5 TimeCreated, Id, Message "
        "| Format-List | Out-String -Width 200"
    )
    return _run_quiet(["powershell", "-NoProfile", "-NonInteractive", "-Command", ps_script], timeout=6.0)


def _read_tail(path: Path, max_bytes: int = MAX_LOG_BYTES, max_lines: int = MAX_LOG_LINES) -> str:
    size = path.stat().st_size
    with path.open("rb") as f:
        if size > max_bytes:
            f.seek(size - max_bytes)
        raw = f.read()
    text = raw.decode("utf-8", errors="replace")
    lines = text.splitlines()
    if len(lines) > max_lines:
        lines = [f"... ({len(lines) - max_lines} earlier lines truncated) ..."] + lines[-max_lines:]
    return "\n".join(lines) + ("\n" if lines else "")


def _discover_settings_dirs(game_dir: Path, profile_dir: Path | None = None) -> list[Path]:
    """Locate Dirt Town's SettingsDir() (<AppData>/Dirt Town or Proton prefix AppData/Roaming/Dirt Town)."""
    candidates: list[Path] = []
    if profile_dir is not None:
        if profile_dir.parent.name.lower() == "dirt town":
            candidates.append(profile_dir.parent)
        candidates.append(profile_dir)

    if sys.platform == "win32":
        appdata = os.environ.get("APPDATA")
        if appdata:
            candidates.append(Path(appdata) / "Dirt Town")
        else:
            candidates.append(Path.home() / "AppData" / "Roaming" / "Dirt Town")
    else:
        proton_sub = (
            Path("compatdata") / steam.APP_ID / "pfx" / "drive_c" / "users"
            / "steamuser" / "AppData" / "Roaming" / "Dirt Town"
        )
        if game_dir.parent.name == "common":
            candidates.append(game_dir.parent.parent / proton_sub)
        candidates.append(
            game_dir.parent / "compat" / "pfx" / "drive_c" / "users"
            / "steamuser" / "AppData" / "Roaming" / "Dirt Town"
        )

    out: list[Path] = []
    seen: set[Path] = set()
    for cand in candidates:
        try:
            if cand.is_dir() and not cand.is_symlink():
                res = cand.resolve()
                if res not in seen:
                    seen.add(res)
                    out.append(res)
        except OSError:
            continue
    return out


def _collect_logs_and_configs(
    game_dir: Path,
    data_dir: Path,
    profile_dir: Path | None = None,
    *,
    include_settings_dirs: bool = True,
) -> tuple[dict[str, str], dict[str, str]]:
    logs: dict[str, str] = {}
    configs: dict[str, str] = {}

    # Check both game_dir and data_dir / %LOCALAPPDATA% fallback for logs.
    log_dirs = [("game", game_dir), ("data", data_dir)]
    if sys.platform == "win32":
        local_app = os.environ.get("LOCALAPPDATA")
        if local_app:
            log_dirs.append(("localappdata", Path(local_app) / "DirtTownNativeModLoader"))

    for prefix, ldir in log_dirs:
        if not ldir.is_dir():
            continue
        for fname in ALLOWED_LOG_NAMES:
            fpath = ldir / fname
            if fpath.is_file() and not fpath.is_symlink():
                key = f"{prefix}_{fname}" if prefix != "game" else fname
                try:
                    logs[key] = _read_tail(fpath)
                except OSError:
                    pass

    if game_dir.is_dir():
        for cname in ALLOWED_CONFIG_FILES:
            cpath = game_dir / cname
            if cpath.is_file() and not cpath.is_symlink():
                try:
                    configs[cname] = cpath.read_text(encoding="utf-8", errors="replace")
                except OSError:
                    pass

    # Collect SettingsDir() plugin configs (AppData/Roaming/Dirt Town or Proton prefix).
    for sdir in (_discover_settings_dirs(game_dir, profile_dir) if include_settings_dirs else ()):
        for sname in SETTINGS_DIR_CONFIG_FILES:
            spath = sdir / sname
            if spath.is_file() and not spath.is_symlink():
                try:
                    body = spath.read_text(encoding="utf-8", errors="replace")
                except OSError:
                    continue
                if sname not in configs:
                    configs[sname] = body
                elif configs[sname] != body and f"settings_dir/{sname}" not in configs:
                    configs[f"settings_dir/{sname}"] = body

    win_crashes = _collect_windows_crash_events()
    if win_crashes:
        logs["windows_dirttown_crash_events.txt"] = win_crashes
    return logs, configs


def _build_quick_findings(env_info: dict, cpu_info: dict, proton_info: dict | None, game_info: dict, logs: dict[str, str]) -> list[str]:
    findings: list[str] = []
    insp = game_info.get("inspection") or {}
    active = set(insp.get("active_mods") or ())

    if insp and not insp.get("exe_is_stock"):
        branch = insp.get("steam_branch")
        mbuild = insp.get("steam_manifest_build")
        extra = f", branch={branch}, manifest_build={mbuild}" if (branch or mbuild) else ""
        findings.append(f"[WARN] dirttown.exe hash does not match a known stock build (build={insp.get('build_id')}{extra}).")
    for issue in insp.get("health_issues") or ():
        sev = str(issue.get("severity", "info")).upper()
        findings.append(f"[{sev}] ({issue.get('code', 'health')}) {issue.get('title', '')}")
    if insp and not insp.get("host_installed"):
        findings.append("[WARN] Runtime host version.dll is NOT installed in game directory.")
    elif insp and not insp.get("host_up_to_date"):
        findings.append("[INFO] Runtime host version.dll differs from current kit version (re-apply recommended).")

    if not (game_info.get("game_dir_access") or {}).get("writable", True):
        findings.append("[WARN] Game directory is NOT writable (Windows Program Files UAC or read-only permissions).")

    if issue := steam.last_launch_issue():
        findings.append(f"[WARN] {issue}")
    if proton_info is not None:
        if not proton_info.get("prefix_found"):
            findings.append("[WARN] Proton prefix not found; verify Steam Launch Options include WINEDLLOVERRIDES=\"version=n,b\" %command%.")
        elif not proton_info.get("version_dll_override_present"):
            findings.append("[WARN] Proton user.reg is missing \"version\"=\"native,builtin\" override (version.dll will not load).")
        if "dlss" in active:
            nv_map = proton_info.get("prefix_nvngx_dlls") or {}
            if not (nv_map.get("_nvngx.dll") or nv_map.get("nvngx.dll")):
                findings.append("[WARN] DLSS is enabled on Linux/Proton, but _nvngx.dll/nvngx.dll was not found in prefix system32.")

    root_names = {d["name"].lower() for d in game_info.get("root_dlls") or ()}
    if "dlss" in active and "nvngx_dlss.dll" not in root_names:
        findings.append("[WARN] DLSS is enabled, but nvngx_dlss.dll is missing from game root (check mods/dlss/).")
    if "fsr" in active and "amd_fidelityfx_upscaler_dx12.dll" not in root_names:
        findings.append("[WARN] FSR is enabled, but amd_fidelityfx_upscaler_dx12.dll is missing from game root (check mods/fsr/).")

    for mod_rec in game_info.get("installed_mods") or ():
        assets_info = mod_rec.get("declared_assets")
        if isinstance(assets_info, dict) and assets_info.get("missing_count", 0) > 0:
            sample = ", ".join(assets_info.get("missing_sample") or ())
            findings.append(
                f"[WARN] Installed mod '{mod_rec.get('dir_name', '?')}' is missing "
                f"{assets_info['missing_count']} declared asset file(s) ({sample})."
            )

    third_party_hooks = sorted(root_names & {"dxgi.dll", "d3d12.dll", "d3d11.dll", "reshade64.dll", "optiscaler.dll", "specialk64.dll"})
    if third_party_hooks:
        findings.append(f"[INFO] Third-party graphics hook DLL(s) detected beside dirttown.exe: {', '.join(third_party_hooks)}.")

    isa = set(cpu_info.get("isa_flags") or ())
    if "tow-optimization" in active and isa and "avx2" not in isa:
        findings.append("[WARN] tow-optimization is enabled, but AVX2 CPU flag was not detected.")
    if "core-optimizations" in active and isa and "avx2" not in isa and any(
        mod.get("integrated_tow_solver") for mod in game_info.get("installed_mods") or ()
    ):
        findings.append("[INFO] AVX2 was not detected. Core Optimizations can run with its tow-chain solver disabled.")

    shadowed = game_info.get("shadowed_cache_mods") or []
    if shadowed:
        names = ", ".join(s["mod"] for s in shadowed)
        findings.append(f"[WARN] Cached mod(s) in data_dir differ from kit bundle (possible stale import shadow): {names}.")

    loader_log = logs.get(LOG_FILENAME, "") or logs.get(f"data_{LOG_FILENAME}", "")
    if loader_log:
        err_lines = [ln for ln in loader_log.splitlines() if "[ERROR]" in ln or "[WARN]" in ln]
        if err_lines:
            findings.append(f"[WARN] Found {len(err_lines)} warning/error line(s) in {LOG_FILENAME} (last: {err_lines[-1][:140]}).")
    elif insp.get("host_installed"):
        findings.append(f"[INFO] No {LOG_FILENAME} found yet (launch Dirt Town once after applying mods).")

    if not findings:
        findings.append("[OK] No obvious configuration or environment issues detected.")
    return findings


@dataclass(frozen=True)
class ExportResult:
    zip_path: Path
    files_included: tuple[str, ...]
    findings: tuple[str, ...]
    redactions_total: int
    redaction_counts: dict[str, int]
    self_audit_passed: bool


def default_diagnostics_filename() -> str:
    stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
    return f"dirt-town-diagnostics-{stamp}.zip"


def export_diagnostics_bundle(
    game_dir: Path,
    kit_dir: Path,
    data_dir: Path,
    loader_dir: Path,
    out_zip: Path,
    *,
    profile_dir: Path | None = None,
    extra_usernames: tuple[str, ...] = (),
    extra_hostnames: tuple[str, ...] = (),
) -> ExportResult:
    """Collect, scrub, self-audit, and write an offline diagnostic ZIP bundle."""
    raw_game_dir = game_dir.expanduser()
    raw_kit_dir = kit_dir.expanduser()
    raw_data_dir = data_dir.expanduser()
    raw_profile_dir = profile_dir.expanduser() if profile_dir is not None else None
    game_dir = raw_game_dir.resolve()
    kit_dir = raw_kit_dir.resolve()
    data_dir = raw_data_dir.resolve()
    out_zip = out_zip.expanduser().resolve()

    resolved_profile: Path | None = None
    scrubber_profile: Path | None = None
    if raw_profile_dir is not None:
        if saves._is_plain_directory(raw_profile_dir):
            resolved_profile = raw_profile_dir.resolve()
            scrubber_profile = raw_profile_dir
    else:
        profs = steam.discover_profile_dirs(game_dir)
        if profs:
            resolved_profile = profs[0]
            scrubber_profile = resolved_profile

    scrubber = PrivacyScrubber(
        game_dir=raw_game_dir,
        kit_dir=raw_kit_dir,
        data_dir=raw_data_dir,
        profile_dir=scrubber_profile,
        extra_usernames=extra_usernames,
        extra_hostnames=extra_hostnames,
    )

    cpu_info = _collect_cpu_and_memory()
    env_info = _collect_os_and_gpu()
    proton_info = _collect_proton_info(game_dir)
    invalid_explicit_profile = raw_profile_dir is not None and resolved_profile is None
    inspect_profile = raw_profile_dir if invalid_explicit_profile else resolved_profile
    game_info = _collect_game_and_mods(game_dir, kit_dir, data_dir, loader_dir, profile_dir=inspect_profile)
    raw_logs, raw_configs = _collect_logs_and_configs(
        game_dir, data_dir, profile_dir=resolved_profile, include_settings_dirs=not invalid_explicit_profile,
    )

    scrubbed_logs = {name: scrubber.scrub(body) for name, body in raw_logs.items()}
    scrubbed_configs = {name: scrubber.scrub(body) for name, body in raw_configs.items()}

    env_payload = {
        "schema_version": BUNDLE_SCHEMA_VERSION,
        "generated_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "offline_only": True,
        "environment": env_info,
        "cpu_memory": cpu_info,
        "proton": proton_info,
    }
    env_json_text = scrubber.scrub(json.dumps(env_payload, indent=2, sort_keys=True) + "\n")
    game_json_text = scrubber.scrub(json.dumps(game_info, indent=2, sort_keys=True) + "\n")

    findings = _build_quick_findings(env_info, cpu_info, proton_info, game_info, scrubbed_logs)
    scrubbed_findings = [scrubber.scrub(f) for f in findings]

    summary_lines = [
        "Dirt Town Native Mod Loader — Offline Diagnostic Support Bundle",
        "===============================================================",
        f"Generated (UTC): {env_payload['generated_utc']}",
        "Privacy        : 100% offline; personal paths, usernames, hostnames, Steam IDs, IPs, emails & tokens scrubbed.",
        "Excluded       : Save files, Steam account/login files, screenshots, and vendor DLL binaries are never included.",
        "",
        "Quick Diagnostic Findings:",
        *[f"  - {line}" for line in scrubbed_findings],
        "",
        "System Summary:",
        f"  OS      : {env_info.get('linux_distro') or env_info.get('windows_version') or env_info.get('os_system')} ({env_info.get('os_release')})",
        f"  CPU     : {cpu_info.get('cpu_model', 'unknown')} ({cpu_info.get('logical_cores')} threads, ISA={','.join(cpu_info.get('isa_flags') or []) or 'unknown'})",
        f"  RAM     : {cpu_info.get('ram_total_mib')} MiB total / {cpu_info.get('ram_available_mib')} MiB available",
        f"  GPUs    : {'; '.join(g.get('name', '?') + ' (driver ' + str(g.get('driver_version', '?')) + ')' for g in env_info.get('gpus') or []) or 'none detected'}",
    ]
    insp = game_info.get("inspection") or {}
    if insp.get("steam_branch") or insp.get("steam_manifest_build"):
        summary_lines.append(
            f"  Branch  : {insp.get('steam_branch') or 'unknown'} (manifest build {insp.get('steam_manifest_build') or 'unknown'})"
        )
    if proton_info is not None:
        summary_lines.append(
            f"  Proton  : {proton_info.get('proton_version', 'unknown')} (version override={proton_info.get('version_dll_override_present')})"
        )
    summary_text = scrubber.scrub("\n".join(summary_lines) + "\n")

    entries: dict[str, str] = {
        "SUMMARY.txt": summary_text,
        "environment.json": env_json_text,
        "game_and_mods.json": game_json_text,
    }
    for name, body in sorted(scrubbed_configs.items()):
        entries[f"configs/{name}"] = body
    for name, body in sorted(scrubbed_logs.items()):
        entries[f"logs/{name}"] = body

    # Post-scrub self-audit across every single payload before writing the ZIP.
    audit_leaks: list[str] = []
    for name, body in sorted(entries.items()):
        audit_leaks.extend(scrubber.audit_text(name, body))

    redaction_lines = [
        "Offline Privacy Redaction & Self-Audit Report",
        "=============================================",
        f"SELF_AUDIT: {'PASS (0 leaked PII patterns detected)' if not audit_leaks else 'FAIL'}",
        f"Total redactions applied: {scrubber.stats.total}",
        "",
        "Redactions by category:",
    ]
    if scrubber.stats.counts:
        for k, v in sorted(scrubber.stats.counts.items()):
            redaction_lines.append(f"  - {k}: {v}")
    else:
        redaction_lines.append("  - (none needed)")
    if audit_leaks:
        redaction_lines.append("")
        redaction_lines.append("Audit warnings:")
        for leak in audit_leaks:
            redaction_lines.append(f"  - {leak}")
    entries["REDACTION_REPORT.txt"] = "\n".join(redaction_lines) + "\n"

    if audit_leaks:
        raise ValueError("Diagnostics privacy self-audit failed: " + "; ".join(audit_leaks))

    out_zip.parent.mkdir(parents=True, exist_ok=True)
    tmp = out_zip.with_suffix(out_zip.suffix + ".tmp")
    with zipfile.ZipFile(tmp, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for name in sorted(entries):
            info = zipfile.ZipInfo(name, date_time=(2026, 12, 8, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            zf.writestr(info, entries[name].encode("utf-8"))
    os.replace(tmp, out_zip)

    return ExportResult(
        zip_path=out_zip,
        files_included=tuple(sorted(entries)),
        findings=tuple(scrubbed_findings),
        redactions_total=scrubber.stats.total,
        redaction_counts=dict(scrubber.stats.counts),
        self_audit_passed=True,
    )
