"""Shared desktop provider DLL selections and read-through legacy preferences."""

from collections.abc import Iterable, Mapping
from dataclasses import dataclass
import json
import os
from pathlib import Path, PureWindowsPath
import re
import stat
import tempfile

from core import _local_source_info, operation_lock
from deployment_journal import _sync_directory


PROVIDER_PATHS_FILENAME = "provider-paths.json"
_QT_KEY_ESCAPE = re.compile(r"%U([0-9a-fA-F]{4})|%([0-9a-fA-F]{2})")
_QT_PATH = re.compile(r'(?:[^"\\]|\\["\\])*')


@dataclass(frozen=True)
class ProviderChoice:
    value: str = ""
    warning: str = ""
    legacy: bool = False


def _read_local_text(path: Path) -> str | None:
    try:
        info = _local_source_info(path)
    except FileNotFoundError:
        return None
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f"Expected a local file for {path.name}")
    return path.read_text(encoding="utf-8-sig")


def _read_shared(data_dir: Path) -> dict:
    text = _read_local_text(data_dir / PROVIDER_PATHS_FILENAME)
    if text is None:
        return {"schema": 1, "paths": {}}
    store = json.loads(text)
    if (not isinstance(store, dict) or store.get("schema") != 1
            or not isinstance(store.get("paths"), dict)
            or any(not isinstance(value, str) for value in store["paths"].values())):
        raise ValueError(f"Invalid {PROVIDER_PATHS_FILENAME}")
    return store


def _qt_string(value: str) -> str | None:
    value = value.strip()
    if value.startswith('"') and value.endswith('"') and len(value) >= 2:
        value = value[1:-1]
    elif "," in value or ";" in value:
        return None
    if value.startswith("@") or not _QT_PATH.fullmatch(value):
        return None
    return re.sub(r'\\(["\\])', r"\1", value)


def _read_legacy_qt(data_dir: Path, provider_ids: set[str]) -> dict[str, object]:
    """Read plain provider strings in a Qt-generated INI without loading Qt."""
    text = _read_local_text(data_dir / "loader.ini")
    values: dict[str, object] = {}
    in_provider_group = False
    for line in (text or "").splitlines():
        line = line.strip()
        if line.startswith("["):
            in_provider_group = line == "[provider]"
        if not in_provider_group or line.startswith((";", "#")):
            continue
        encoded, split, value = line.partition("=")
        if split:
            key = _QT_KEY_ESCAPE.sub(lambda match: chr(int(match[1] or match[2], 16)), encoded.strip())
            key = key.replace("\\", "/")
            if key in provider_ids:
                values[key] = None if key in values else _qt_string(value)
    return values


def _read_legacy_tk(data_dir: Path) -> dict:
    text = _read_local_text(data_dir / "loader-prefs.json")
    values = json.loads(text) if text is not None else {}
    if not isinstance(values, dict):
        raise ValueError("Invalid loader-prefs.json")
    return {key[9:]: value for key, value in values.items() if key.startswith("provider:")}


def _selection(values: list[object], *, legacy: bool) -> ProviderChoice:
    if not values:
        return ProviderChoice()
    if not all(isinstance(value, str) for value in values):
        return ProviderChoice(warning="Choose this provider again. Its previous selection could not be read.")
    texts = [value.strip() for value in values]
    if not texts[0] and not any(texts):
        return ProviderChoice()
    if any(not value or any(ord(char) < 32 for char in value) for value in texts):
        return ProviderChoice(warning="Choose this provider again. Previous selections disagree or are invalid.")
    try:
        paths = [Path(value).expanduser() for value in texts]
        path = paths[0]
        if any(other != path for other in paths[1:]):
            return ProviderChoice(warning="Choose this provider again. Previous selections disagree.")
        if os.name != "nt" and PureWindowsPath(texts[0]).drive:
            return ProviderChoice(warning="Choose a provider DLL for this platform.")
        if legacy and (not path.is_absolute() or path.drive.startswith("\\\\")):
            return ProviderChoice(warning="Choose a local provider DLL to carry over the previous selection.")
        if not path.is_file():
            return ProviderChoice(warning="Choose this provider again. The saved DLL is unavailable.")
    except (OSError, ValueError, RuntimeError):
        return ProviderChoice(warning="Choose this provider again. The saved DLL is unavailable.")
    return ProviderChoice(texts[0], legacy=legacy)


def load_provider_choices(
    data_dir: Path,
    provider_ids: Iterable[str],
    *,
    qt_legacy: Mapping[str, object] | None = None,
) -> dict[str, ProviderChoice]:
    """Read the shared choices and report ambiguous legacy values to the caller."""
    ids = tuple(dict.fromkeys(provider_ids))
    if not ids:
        return {}
    try:
        shared = _read_shared(data_dir)["paths"]
    except (OSError, ValueError, RecursionError):
        return dict.fromkeys(ids, ProviderChoice(warning=f"Could not read {PROVIDER_PATHS_FILENAME}. Choose a DLL for this Apply."))

    unresolved = {key for key in ids if key not in shared}
    choices = {key: _selection([shared[key]], legacy=False) for key in ids if key in shared}
    if unresolved:
        try:
            qt = qt_legacy if qt_legacy is not None else _read_legacy_qt(data_dir, unresolved)
            tk = _read_legacy_tk(data_dir)
        except (OSError, ValueError, RecursionError):
            choices.update(dict.fromkeys(unresolved, ProviderChoice(
                warning="Choose this provider again. An older preference file could not be read.",
            )))
        else:
            choices.update({
                key: _selection([prefs[key] for prefs in (qt, tk) if key in prefs], legacy=True)
                for key in unresolved
            })
    return choices


def save_provider_choices(
    data_dir: Path,
    changes: Mapping[str, str],
    *,
    legacy: Mapping[str, str] | None = None,
) -> None:
    """Persist an intentional change, or adopt a legacy value if still unset."""
    if not changes and not legacy:
        return
    explicit = {}
    for key, value in changes.items():
        value = value.strip()
        if value and not _selection([value], legacy=False).value:
            raise ValueError(f"Cannot save the provider path for {key}. Choose an available DLL.")
        explicit[key] = str(Path(value).expanduser().absolute()) if value else ""
    data_dir = data_dir.expanduser().resolve()
    path = data_dir / PROVIDER_PATHS_FILENAME
    with operation_lock(data_dir):
        payload = _read_shared(data_dir)
        existing = payload["paths"]
        paths = {key: value for key, value in (legacy or {}).items() if _selection([value], legacy=True).value}
        paths.update(existing)
        paths.update(explicit)
        if paths == existing:
            return
        payload["paths"] = paths
        with tempfile.TemporaryDirectory(prefix=".provider-paths-", dir=data_dir) as work:
            staged = Path(work) / path.name
            with staged.open("x", encoding="utf-8", newline="\n") as stream:
                json.dump(payload, stream, indent=2, ensure_ascii=False)
                stream.write("\n")
                stream.flush()
                os.fsync(stream.fileno())
            os.replace(staged, path)
            _sync_directory(data_dir)
