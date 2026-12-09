"""Cross-platform Steam discovery and launch helpers for Dirt Town (AppID 5275590)."""

from __future__ import annotations

import os
from pathlib import Path
import re
import subprocess
import sys


APP_ID = "5275590"
BUILD = "27184849"


def vdf(text: str) -> dict:
    """Parse Steam's Valve Data Format (KeyValues) text safely."""
    tokens = [
        word for word in re.findall(r'"(?:\\.|[^"\\])*"|//[^\n]*|[{}]|[^\s{}"]+', text)
        if not word.startswith("//")
    ]

    def atom(token: str) -> str:
        return re.sub(r'\\([\\"])', r"\1", token[1:-1]) if token.startswith('"') else token

    def group(index: int, depth: int) -> tuple[dict, int]:
        if depth > 32:
            raise ValueError("Steam manifest nesting is too deep")
        result = {}
        while index < len(tokens):
            token = tokens[index]
            if token == "}":
                if not depth:
                    raise ValueError("Unexpected Steam manifest closing brace")
                return result, index + 1
            if token == "{" or index + 1 == len(tokens) or tokens[index + 1] == "}":
                raise ValueError("Invalid Steam manifest")
            name = atom(token)
            index += 1
            if tokens[index] == "{":
                value, index = group(index + 1, depth + 1)
            else:
                value, index = atom(tokens[index]), index + 1
            result[name] = value
        if depth:
            raise ValueError("Incomplete Steam manifest")
        return result, index

    return group(0, 0)[0]


def read_vdf(path: Path) -> dict:
    with path.open("rb") as stream:
        data = stream.read((2 << 20) + 1)
    if len(data) > 2 << 20:
        raise ValueError("Steam manifest is too large")
    return vdf(data.decode("utf-8-sig"))


def steam_roots() -> list[Path]:
    """Return candidate Steam installation directories for Windows or Linux."""
    if sys.platform == "win32":
        roots: list[Path] = []
        try:
            import winreg

            for hive, subkey, value_name in (
                (winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam", "SteamPath"),
                (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath"),
                (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam", "InstallPath"),
            ):
                try:
                    with winreg.OpenKey(hive, subkey) as key:
                        raw = winreg.QueryValueEx(key, value_name)[0]
                        if isinstance(raw, str) and raw.strip():
                            roots.append(Path(raw))
                except OSError:
                    continue
        except ImportError:
            pass
        for env_name, fallback in (("PROGRAMFILES(X86)", r"C:\Program Files (x86)"), ("PROGRAMFILES", r"C:\Program Files")):
            roots.append(Path(os.environ.get(env_name, fallback)) / "Steam")
        return roots

    home = Path.home()
    return [
        home / ".steam/steam",
        home / ".local/share/Steam",
        Path(os.environ.get("XDG_DATA_HOME", home / ".local/share")) / "Steam",
        home / ".var/app/com.valvesoftware.Steam/.local/share/Steam",
    ]


def discover(roots: list[Path] | None = None) -> list[Path]:
    """Discover installed Dirt Town game folders from Steam library manifests."""
    found: set[Path] = set()
    for root in steam_roots() if roots is None else roots:
        libraries = {Path(root)}
        try:
            table = read_vdf(Path(root) / "steamapps/libraryfolders.vdf").get("libraryfolders", {})
            for value in table.values():
                path = value.get("path") if isinstance(value, dict) else value
                if isinstance(path, str) and Path(path).is_absolute():
                    libraries.add(Path(path))
        except (OSError, ValueError, AttributeError):
            pass
        for library in sorted(libraries):
            try:
                app = read_vdf(library / f"steamapps/appmanifest_{APP_ID}.acf")["AppState"]
                name = app["installdir"]
                if app.get("appid") != APP_ID or not name or name in (".", "..") or "/" in name or "\\" in name:
                    continue
                game = library / "steamapps/common" / name
                if (game / "dirttown.exe").is_file():
                    found.add(game.resolve())
            except (OSError, ValueError, KeyError, TypeError, AttributeError):
                continue
    return sorted(found)


def _ci_get(mapping: dict, key: str, default=None):
    """Case-insensitive lookup in a parsed Valve Data Format mapping."""
    if not isinstance(mapping, dict):
        return default
    if key in mapping:
        return mapping[key]
    target = key.lower()
    for k, v in mapping.items():
        if isinstance(k, str) and k.lower() == target:
            return v
    return default


def detect_steam_branch(game_dir: Path) -> tuple[str | None, str | None]:
    """Read sibling ../../appmanifest_5275590.acf to return (branch_name, steam_build_id).

    Defaults branch_name to "public" when the manifest exists and BetaKey is absent/empty.
    Returns (None, None) when the Steam manifest is absent or unreadable.
    """
    try:
        resolved = game_dir.expanduser().resolve()
        acf_path = resolved.parent.parent / f"appmanifest_{APP_ID}.acf"
        if not acf_path.is_file() or acf_path.is_symlink():
            return None, None
        parsed = read_vdf(acf_path)
        app = _ci_get(parsed, "AppState")
        if not isinstance(app, dict):
            return None, None
        appid = _ci_get(app, "appid")
        if appid is not None and str(appid).strip() != APP_ID:
            return None, None

        raw_build = _ci_get(app, "buildid")
        build_id = str(raw_build).strip() if isinstance(raw_build, str) and raw_build.strip() else None

        branch: str | None = None
        for section_name in ("UserConfig", "MountedConfig"):
            section = _ci_get(app, section_name)
            if isinstance(section, dict):
                beta = _ci_get(section, "BetaKey")
                if isinstance(beta, str) and beta.strip():
                    branch = beta.strip()
                    break
        if not branch:
            branch = "public"
        return branch, build_id
    except (OSError, ValueError, TypeError, AttributeError):
        return None, None


def _collect_profile_account_dirs(appdata_dt_root: Path, found: set[Path]) -> None:
    """Add numeric Steam account subdirectories under a 'Dirt Town' AppData root."""
    try:
        if not appdata_dt_root.is_dir() or appdata_dt_root.is_symlink():
            return
        for child in sorted(appdata_dt_root.iterdir(), key=lambda p: p.name):
            if child.is_dir() and not child.is_symlink() and re.fullmatch(r"[0-9]{1,20}", child.name):
                found.add(child.resolve())
    except OSError:
        return


def discover_profile_dirs(game_dir: Path | None = None) -> list[Path]:
    """Discover existing Dirt Town user profile directories (<AppData>/Dirt Town/<account_id>).

    - Windows: %APPDATA%\\Dirt Town\\<account_id>
    - Linux/Proton: <steamapps>/compatdata/5275590/pfx/drive_c/users/steamuser/AppData/Roaming/Dirt Town/<account_id>
    Returns sorted existing profile paths and never raises if directories are missing.
    """
    found: set[Path] = set()
    try:
        if sys.platform == "win32":
            appdata = os.environ.get("APPDATA")
            candidates: list[Path] = []
            if appdata:
                candidates.append(Path(appdata) / "Dirt Town")
            else:
                candidates.append(Path.home() / "AppData" / "Roaming" / "Dirt Town")
            for cand in candidates:
                _collect_profile_account_dirs(cand, found)
            return sorted(found)

        proton_sub = Path("compatdata") / APP_ID / "pfx" / "drive_c" / "users" / "steamuser" / "AppData" / "Roaming" / "Dirt Town"
        dt_roots: list[Path] = []
        if game_dir is not None:
            resolved = game_dir.expanduser().resolve()
            if resolved.parent.name == "common" and resolved.parent.parent.name == "steamapps":
                sibling_root = resolved.parent.parent / proton_sub
                dt_roots.append(sibling_root)
                # Only fall back to system Steam roots if this game_dir is a real discovered Steam install
                # and the sibling compatdata directory was not populated (e.g. secondary library + primary prefix).
                if not sibling_root.is_dir() and resolved in discover():
                    for sroot in steam_roots():
                        dt_roots.append(sroot / "steamapps" / proton_sub)
            else:
                # Isolated local playtest bench layout (<bench>/game -> <bench>/compat/pfx/...).
                bench_root = (
                    resolved.parent / "compat" / "pfx" / "drive_c" / "users" / "steamuser"
                    / "AppData" / "Roaming" / "Dirt Town"
                )
                dt_roots.append(bench_root)
        else:
            libraries: set[Path] = set()
            for root in steam_roots():
                libraries.add(Path(root))
                try:
                    table = read_vdf(Path(root) / "steamapps/libraryfolders.vdf").get("libraryfolders", {})
                    for value in table.values():
                        path = value.get("path") if isinstance(value, dict) else value
                        if isinstance(path, str) and Path(path).is_absolute():
                            libraries.add(Path(path))
                except (OSError, ValueError, AttributeError):
                    pass
            for lib in sorted(libraries):
                dt_roots.append(lib / "steamapps" / proton_sub)

        for dt_root in dt_roots:
            _collect_profile_account_dirs(dt_root, found)
    except (OSError, ValueError):
        return sorted(found)
    return sorted(found)


def launch_via_steam() -> None:
    """Ask the local Steam client to launch Dirt Town via the standard Steam URI."""
    uri = f"steam://rungameid/{APP_ID}"
    if sys.platform == "win32":
        os.startfile(uri)  # type: ignore[attr-defined]
    elif sys.platform == "darwin":
        subprocess.Popen(["open", uri], start_new_session=True)
    else:
        subprocess.Popen(["xdg-open", uri], start_new_session=True)
