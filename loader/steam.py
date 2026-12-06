"""Cross-platform Steam discovery and launch helpers for Dirt Town (AppID 5275590)."""

from __future__ import annotations

import os
from pathlib import Path
import re
import subprocess
import sys


APP_ID = "5275590"
BUILD = "27140130"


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


def launch_via_steam() -> None:
    """Ask the local Steam client to launch Dirt Town via the standard Steam URI."""
    uri = f"steam://rungameid/{APP_ID}"
    if sys.platform == "win32":
        os.startfile(uri)  # type: ignore[attr-defined]
    elif sys.platform == "darwin":
        subprocess.Popen(["open", uri], start_new_session=True)
    else:
        subprocess.Popen(["xdg-open", uri], start_new_session=True)
