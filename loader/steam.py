"""Cross-platform Steam discovery and launch helpers for Dirt Town (AppID 5275590)."""

from __future__ import annotations

from dataclasses import dataclass
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
from typing import BinaryIO, Callable


APP_ID = "5275590"
BUILD = "27184849"
_ACCOUNT_DIRECTORY_NAME = re.compile(r"[0-9]{1,20}")


@dataclass(frozen=True)
class WorkshopInstall:
    item_id: str
    content_dir: Path
    recorded: bool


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


def _read_vdf_stream(stream: BinaryIO) -> dict:
    data = stream.read((2 << 20) + 1)
    if len(data) > 2 << 20:
        raise ValueError("Steam manifest is too large")
    return vdf(data.decode("utf-8-sig"))


def read_vdf(path: Path) -> dict:
    with path.open("rb") as stream:
        return _read_vdf_stream(stream)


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
            table = _ci_get(read_vdf(Path(root) / "steamapps/libraryfolders.vdf"), "libraryfolders", {})
            for value in table.values():
                path = _ci_get(value, "path") if isinstance(value, dict) else value
                if isinstance(path, str) and Path(path).is_absolute():
                    libraries.add(Path(path))
        except (OSError, ValueError, AttributeError):
            pass
        for library in sorted(libraries):
            try:
                app = _ci_get(read_vdf(library / f"steamapps/appmanifest_{APP_ID}.acf"), "AppState")
                name = _ci_get(app, "installdir")
                if (_ci_get(app, "appid") != APP_ID or not isinstance(name, str) or not name
                        or name in (".", "..") or "/" in name or "\\" in name):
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


def _is_reparse_or_symlink(info: os.stat_result) -> bool:
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def _plain_directory(path: Path, *, allow_missing: bool = False) -> bool:
    try:
        info = path.lstat()
    except FileNotFoundError:
        return allow_missing
    except OSError:
        return False
    return stat.S_ISDIR(info.st_mode) and not _is_reparse_or_symlink(info)


def _valid_workshop_item_id(item_id: str) -> bool:
    return bool(re.fullmatch(r"[1-9][0-9]{0,19}", item_id) and int(item_id) <= (1 << 64) - 1)


def _recorded_workshop_ids(receipt: Path) -> set[str]:
    try:
        expected = receipt.lstat()
        if not stat.S_ISREG(expected.st_mode) or _is_reparse_or_symlink(expected):
            return set()
        flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
        with os.fdopen(os.open(receipt, flags), "rb") as stream:
            opened = os.fstat(stream.fileno())
            if not stat.S_ISREG(opened.st_mode) or not os.path.samestat(opened, expected):
                return set()
            app = _ci_get(_read_vdf_stream(stream), "AppWorkshop")
    except (OSError, ValueError):
        return set()
    if _ci_get(app, "appid") != APP_ID:
        return set()
    installed = _ci_get(app, "WorkshopItemsInstalled")
    if not isinstance(installed, dict):
        return set()
    return {item_id for item_id, entry in installed.items()
            if isinstance(entry, dict) and _valid_workshop_item_id(item_id)}


def discover_workshop_installations(game_dir: Path) -> list[WorkshopInstall]:
    """Report Workshop records and cache directories in the selected game's Steam library.

    A recorded item may have a missing content directory.
    """
    game = game_dir.expanduser().absolute()
    common = game.parent
    steamapps = common.parent
    if (os.path.normcase(common.name) != "common" or os.path.normcase(steamapps.name) != "steamapps"
            or ".." in game.parts):
        return []
    workshop = steamapps / "workshop"
    if not all(_plain_directory(path) for path in (*reversed(game.parents), game, workshop)):
        return []

    content = workshop / "content"
    app_content = content / APP_ID
    if not _plain_directory(content, allow_missing=True) or not _plain_directory(app_content, allow_missing=True):
        return []
    recorded = _recorded_workshop_ids(workshop / f"appworkshop_{APP_ID}.acf")
    item_ids = {item_id for item_id in recorded if _plain_directory(app_content / item_id, allow_missing=True)}
    try:
        item_ids.update(
            path.name for path in app_content.iterdir()
            if _valid_workshop_item_id(path.name) and _plain_directory(path)
        )
    except OSError:
        pass
    return [WorkshopInstall(item_id, app_content / item_id, item_id in recorded) for item_id in sorted(item_ids, key=int)]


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
        if not _plain_directory(appdata_dt_root):
            return
        for child in sorted(appdata_dt_root.iterdir(), key=lambda p: p.name):
            if _ACCOUNT_DIRECTORY_NAME.fullmatch(child.name) and _plain_directory(child):
                found.add(child.resolve())
    except OSError:
        return


def primary_prefixes_for_game(game_dir: Path) -> list[Path]:
    """Only consider Steam installations that actually list this library."""
    roots = dict.fromkeys(root.resolve() for root in steam_roots() if root.is_dir())
    return [root / "steamapps/compatdata" / APP_ID for root in roots if game_dir in discover([root])]


def _settings_dir_candidates(game_dir: Path | None) -> list[Path]:
    if sys.platform == "win32":
        appdata = os.environ.get("APPDATA")
        roaming = Path(appdata) if appdata else Path.home() / "AppData" / "Roaming"
        return [roaming / "Dirt Town"]

    pfx_roaming = Path("pfx/drive_c/users/steamuser/AppData/Roaming/Dirt Town")
    proton_sub = Path("compatdata") / APP_ID / pfx_roaming
    if game_dir is not None:
        resolved = game_dir.expanduser().resolve()
        if resolved.parent.name != "common" or resolved.parent.parent.name != "steamapps":
            return [resolved.parent / "compat" / pfx_roaming]
        sibling_root = resolved.parent.parent / proton_sub
        roots = [sibling_root]
        # Only a discovered Steam install can use the primary prefix as a fallback.
        if not sibling_root.is_dir():
            roots.extend(prefix / pfx_roaming for prefix in primary_prefixes_for_game(resolved))
        return roots

    libraries: set[Path] = set()
    for root in steam_roots():
        libraries.add(Path(root))
        try:
            table = _ci_get(read_vdf(Path(root) / "steamapps/libraryfolders.vdf"), "libraryfolders", {})
            for value in table.values():
                path = _ci_get(value, "path") if isinstance(value, dict) else value
                if isinstance(path, str) and Path(path).is_absolute():
                    libraries.add(Path(path))
        except (OSError, ValueError, AttributeError):
            pass
    return [library / "steamapps" / proton_sub for library in sorted(libraries)]


def discover_profile_dirs(game_dir: Path | None = None) -> list[Path]:
    """Discover existing Dirt Town user profile directories (<AppData>/Dirt Town/<account_id>).

    - Windows: %APPDATA%\\Dirt Town\\<account_id>
    - Linux/Proton: <steamapps>/compatdata/5275590/pfx/drive_c/users/steamuser/AppData/Roaming/Dirt Town/<account_id>
    Returns sorted existing profile paths and never raises if directories are missing.
    """
    found: set[Path] = set()
    try:
        for root in _settings_dir_candidates(game_dir):
            _collect_profile_account_dirs(root, found)
    except (OSError, ValueError):
        return sorted(found)
    return sorted(found)


def discover_settings_dirs(game_dir: Path, profile_dir: Path | None = None) -> list[Path]:
    """Return plain directories that may hold the selected game's stock SettingsDir.

    An explicit profile limits lookup to its own standard account parent.
    """
    try:
        if profile_dir is not None:
            profile = profile_dir.expanduser().absolute()
            parent = profile.parent
            if not (_ACCOUNT_DIRECTORY_NAME.fullmatch(profile.name)
                    and parent.name.casefold() == "dirt town"
                    and _plain_directory(parent) and _plain_directory(profile)):
                return []
            return [parent.resolve(strict=True)]
        candidates = _settings_dir_candidates(game_dir)
    except (OSError, RuntimeError, ValueError):
        return []

    found: dict[Path, None] = {}
    for candidate in candidates:
        try:
            if _plain_directory(candidate):
                found[candidate.resolve(strict=True)] = None
        except (OSError, RuntimeError, ValueError):
            continue
    return list(found)


PROTON_MISSING = (
    'Proton prefix not found. Start Dirt Town once from Steam, close it and reapply, '
    'or set Steam Launch Options to WINEDLLOVERRIDES="version=n,b" %command%.'
)
PROTON_WRITE_FAILED = (
    'Could not update the Proton DLL override. Close the game and check prefix permissions, '
    'or set Steam Launch Options to WINEDLLOVERRIDES="version=n,b" %command%.'
)
_last_launch_issue: str | None = None


def last_launch_issue() -> str | None:
    return _last_launch_issue


def _handler_error(code: int | None = None) -> str:
    global _last_launch_issue
    detail = f" (exit {code})" if code is not None else ""
    _last_launch_issue = (
        f"The desktop could not open the Steam link{detail}. Try Play in Steam. "
        "If that works, check the desktop Steam URI handler"
        + (" and Flatpak integration." if sys.platform.startswith("linux") else ".")
    )
    return _last_launch_issue


def launch_via_steam() -> subprocess.Popen | None:
    """Request a launch. A successful URI handoff does not prove the game started."""
    global _last_launch_issue
    _last_launch_issue = None
    uri = f"steam://rungameid/{APP_ID}"
    try:
        if sys.platform == "win32":
            os.startfile(uri)  # type: ignore[attr-defined]
            return None
        opener = "open" if sys.platform == "darwin" else "xdg-open"
        return subprocess.Popen([opener, uri], start_new_session=True)
    except OSError as exc:
        raise RuntimeError(_handler_error()) from exc


def monitor_launch(request: subprocess.Popen, schedule: Callable, failed: Callable[[str], None]) -> None:
    """Observe short-lived desktop handlers without blocking or killing a Steam client."""
    def poll(remaining: int = 100) -> None:
        status = request.poll()
        if status is None:
            if remaining:
                schedule(100, lambda: poll(remaining - 1))
        elif status:
            failed(_handler_error(status))

    poll()
