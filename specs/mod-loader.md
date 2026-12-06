# Dirt Town Native Mod Loader Spec

## Status & Scope

- **Version**: `0.1.0`
- **Target game**: Dirt Town Steam App `5275590`, Build `27140130` (`dirttown.exe` SHA-256 `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`).
- **Owning sources**: [loader/core.py](../loader/core.py), [loader/patcher.py](../loader/patcher.py), [loader/steam.py](../loader/steam.py), [loader/main.py](../loader/main.py), [loader/ui.py](../loader/ui.py), [loader/ui_tk.py](../loader/ui_tk.py), [loader/stock-files.sha256](../loader/stock-files.sha256).

## Contracts

### 1. Offline-Only Operation
The loader makes zero network requests, performs no auto-updates, and never downloads vendor DLLs. Players supply their own local Steam installation and verified vendor libraries.

### 2. Cross-Platform Steam Discovery & Launch
- **Windows**: Reads `HKCU\Software\Valve\Steam` (`SteamPath`), `HKLM\SOFTWARE\WOW6432Node\Valve\Steam` / `HKLM\SOFTWARE\Valve\Steam` (`InstallPath`), default `Program Files` paths, and `steamapps/libraryfolders.vdf` to locate `appmanifest_5275590.acf`.
- **Linux**: Checks `~/.steam/steam`, `~/.local/share/Steam`, `$XDG_DATA_HOME/Steam`, and Flatpak `~/.var/app/com.valvesoftware.Steam/.local/share/Steam`.
- **Launch**: Uses the standard `steam://rungameid/5275590` URI (`os.startfile` on Windows, `xdg-open` on Linux). Never modifies Steam account configuration files.

### 3. Verified Backup, Atomic Install, and One-Click Restore
- Acquires a non-blocking exclusive lock (`msvcrt.locking` on Windows, `fcntl.flock` on POSIX) under `<data_dir>/loader.lock`.
- Verifies all 136 depot files in `stock-files.sha256` (optional `--skip-depot-verify` checks only `dirttown.exe`) before installing.
- Saves an immutable verified stock copy at `<data_dir>/backups/27140130/dirttown.exe` and verifies its SHA-256 before modifying the game directory.
- Reconstructs patched `dirttown.exe` via `patcher.apply_payload()`, verifies the output SHA-256, verifies any user-supplied provider DLL SHA-256, and swaps files atomically (`*.dt-tmp` + `os.replace()`).
- Records managed files and hashes in `<game_dir>/.dt-mod-state.json`.
- `restore_steam()` verifies backup SHA-256, atomically restores stock `dirttown.exe`, removes managed provider DLLs, and deletes `.dt-mod-state.json`.
- `stage_copy()` writes patched files to a fresh external directory without mutating Steam (note: Dirt Town calls `SteamAPI_RestartAppIfNecessary`, so direct execution outside Steam redirects to Steam).

### 4. Mod Archive Import (`mod.json` schema v1)
- Rejects path traversal (`..`, absolute paths, backslashes, drive prefixes), nested archives (ZIP/7z magic), excessive file counts (>128), and archives exceeding 64 MiB uncompressed.
- Verifies embedded `SHA256SUMS` when present and validates patch payload framing (`patcher.inspect_payload`) before activating into `<data_dir>/mods/<id>/`.

### 5. UI & CLI Fallbacks
- CLI requires only Python 3.10+ stdlib (`discover`, `list`, `import`, `status`, `install`, `restore`, `stage`).
- Desktop GUI prefers `PySide6` ([loader/ui.py](../loader/ui.py)) and automatically falls back to stdlib `tkinter` ([loader/ui_tk.py](../loader/ui_tk.py)) so Windows users with a standard Python installer need zero `pip` packages.

## Qualification Limits
- Unit tests cover discovery, backup/install/restore, corruption rejection, ZIP import safety, and offscreen Qt initialization on Linux.
- Native Windows host execution and Bottles smoke testing remain open in [TODO.md](../TODO.md).
