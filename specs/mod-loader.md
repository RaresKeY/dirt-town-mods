# Dirt Town Native Mod Loader Spec

## Status & Scope

- **Version**: `0.4.2`
- **Target game**: Dirt Town Steam App `5275590`, Build `27184849` (`dirttown.exe` SHA-256 `7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140`), with backwards compatibility for Build `27140130` (`dirttown.exe` SHA-256 `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`).
- **Owning sources**: [loader/core.py](../loader/core.py), [loader/verify.py](../loader/verify.py), [loader/steam.py](../loader/steam.py), [loader/main.py](../loader/main.py), [loader/ui.py](../loader/ui.py), [loader/ui_tk.py](../loader/ui_tk.py), [loader/stock-files.sha256](../loader/stock-files.sha256), [loader/stock-files-27140130.sha256](../loader/stock-files-27140130.sha256), plus bundled `runtime/version.dll` ([specs/runtime-host.md](runtime-host.md)).

## Contracts

### 1. Offline-Only Operation
The loader makes zero network requests, performs no auto-updates, and never downloads vendor DLLs. Players supply their own local Steam installation and verified vendor libraries (`nvngx_dlss.dll` for DLSS).

### 2. Cross-Platform Steam Discovery & Launch
- **Windows**: Reads `HKCU\Software\Valve\Steam` (`SteamPath`), `HKLM\SOFTWARE\WOW6432Node\Valve\Steam` / `HKLM\SOFTWARE\Valve\Steam` (`InstallPath`), default `Program Files` paths, and `steamapps/libraryfolders.vdf` to locate `appmanifest_5275590.acf`.
- **Linux**: Checks `~/.steam/steam`, `~/.local/share/Steam`, `$XDG_DATA_HOME/Steam`, and Flatpak `~/.var/app/com.valvesoftware.Steam/.local/share/Steam`.
- **Launch**: Uses the standard `steam://rungameid/5275590` URI (`os.startfile` on Windows, `xdg-open` on Linux). Never modifies Steam account configuration files.
- **Linux/Proton automatic DLL override**: On Linux, `deploy_to_steam()` (and GUI **Launch via Steam** when `version.dll` is installed) automatically writes `"version"="native,builtin"` under `[Software\\Wine\\DllOverrides]` inside Dirt Town's own Proton prefix (`steamapps/compatdata/5275590/pfx/user.reg`) atomically so Proton loads `version.dll` without requiring manual Steam Launch Options; `uninstall_from_steam()` removes that entry cleanly. The loader still shows `WINEDLLOVERRIDES="version=n,b" %command%` as a manual fallback if the prefix has not been created yet.

### 3. Non-Destructive Multi-Mod Deployment & Clean Uninstall
- Acquires a non-blocking exclusive lock (`msvcrt.locking` on Windows, `fcntl.flock` on POSIX) under `<data_dir>/loader.lock`.
- Verifies stock depot files in `stock-files.sha256` for Build `27184849` (or `stock-files-27140130.sha256` for Build `27140130`; optional `--skip-depot-verify` checks only `dirttown.exe`) before deploying. `dirttown.exe`, shaders, and core runtime binaries are hard-verified, while a modified `data.pack` (e.g. from community `data.pack` mod managers) produces a non-fatal compatibility notice instead of blocking deployment.
- Automatically detects an existing third-party `version.dll` beside `dirttown.exe`: instead of clobbering it, `deploy_to_steam()` preserves it as `dt_chainload_version.dll`, writes `[chainload]` in `dt_mods.toml` (plus any explicit user-configured `--chainload` / GUI sibling DLLs), and `uninstall_from_steam()` restores `dt_chainload_version.dll` back to `version.dll`. `inspect_game()` also surfaces coexisting third-party items (`winmm.dll`, `modloader_dt.exe`, `mods/*.zip`, `mods/<name>/mod.toml`) without modifying them.
- Matches per-mod `supported_exe_sha256` / `supported_steam_builds` / `allow_unknown_build` manifest rules, and selects per-build shader deltas (`<stem>.<build_id>.dxilpatch`, falling back to `<stem>.dxilpatch` with stock SHA-256 verification) when reconstructing shader packs locally.
- **Never modifies `dirttown.exe` on disk** (no EXE patching and no EXE backup mutation required).
- `deploy_to_steam()` enforces symmetric `conflicts` checks (e.g. preventing `dlss` and `fsr` from being enabled simultaneously) and `requires` dependency checks from `mod.json` (e.g. requiring `core-optimizations` whenever `multiplayer-optimizations` is enabled; enforced again at runtime by `version.dll` for both startup loading and in-game toggling). `reconcile_mod_selection()` maintains inductive transitive `requires` and symmetric `conflicts` closure on every checkbox toggle and startup reconciliation in both Qt and Tk UIs, and `inspect_game()` prunes dependent mods from `active_mods` whenever F6 in-game choices disable a required dependency. `loader/dxilpatch.py` enforces strict bounded zlib decompression (`max_length`) against decompression bombs. `deploy_to_steam()` validates `runtime/version.dll` (Win64 PE32+ DLL) and all required user-supplied provider DLL SHA-256 digests before writing anything to `<game_dir>`, then atomically (`*.dt-tmp` + `os.replace()`) deploys:
  1. `<game_dir>/version.dll`
  2. `<game_dir>/mods/<id>/{mod.json, <plugin>.dll}` plus any validated non-executable runtime files declared in `mod.json`'s optional `"assets"` array (e.g. `assets/qh400_mesh.qh4m`, `assets/audio/*.wav`) for every checked mod. When In-game Mod Control is checked, the loader also installs unchecked compatible imports that have all required vendor DLLs and marks them disabled. It preserves manual third-party folders in `mods/`.
  3. Verified provider DLLs beside `dirttown.exe` (cleaning stale previously managed providers)
  4. `<game_dir>/dt_mods.toml` (`[enabled]` and `[priority]`) and `<game_dir>/.dt-mod-state.json`
- `uninstall_from_steam()` removes `version.dll`, `dt_mods.toml`, `dt_mods.ingame.toml`, `dt_mod_loader.log`, `.dt-mod-state.json`, loader-managed `mods/<id>/` directories, and loader-managed provider DLLs (leaving stock `dirttown.exe` and any third-party manual folders untouched).

### 4. Mod Archive Import (`mod.json` schema v2)
- Rejects path traversal (`..`, absolute paths, backslashes, drive prefixes), nested archives (ZIP/7z magic), excessive file counts (>128), and archives exceeding 64 MiB uncompressed.
- Verifies embedded `SHA256SUMS` when present, validates schema v2 (`plugin.dll`, `plugin.abi_version == 1`), and validates the Win64 PE32+ DLL header (`verify.verify_win64_dll`) before installing into `<data_dir>/mods/<id>/`.

### 5. UI, Portable Windows Bundle & CLI Fallbacks
- CLI requires only Python 3.10+ stdlib (`discover`, `list`, `import`, `status`, `apply`/`install` with repeatable `--mod`, `uninstall`/`restore`, `export-diagnostics`, `--smoke-test`).
- Desktop GUI prefers `PySide6` ([loader/ui.py](../loader/ui.py)) and automatically falls back to stdlib `tkinter` ([loader/ui_tk.py](../loader/ui_tk.py), with Windows DPI awareness); both present multi-mod checkboxes for simultaneous activation, automatically uncheck mutually exclusive conflicting mods, and provide an **"Export diagnostics…"** button backed by [loader/diagnostics.py](../loader/diagnostics.py) that saves a 100% offline, privacy-scrubbed support ZIP (`SUMMARY.txt`, `environment.json`, `game_and_mods.json`, `REDACTION_REPORT.txt`, scrubbed `dt_*.toml` configs, and scrubbed runtime/crash logs) after passing a built-in PII self-audit (never bundling saves, Steam account files, screenshots, or vendor DLLs).
- The Qt Status row sits below the game fields and wraps across the details pane.
- **In-game Mod Control** is a separate import and starts unchecked. The graphics
  settings remain with their owning mods. This plugin adds a title-screen **MODS**
  button and F6 menu with a checkbox per installed mod and an Apply action.
  The loader uses saved in-game choices when the desktop app opens. A new desktop
  deployment takes precedence over previous in-game changes.
- `scripts/build_windows_portable.py` bundles hash-verified CPython 3.12 + `tkinter` (`vendored/windows-runtime.lock.json`) with unpacked `Lib/` (zero nested archives, zero LGPLv3 libraries), `runtime/version.dll`, `sdk/dt_mod_api.h`, and `Start Loader.cmd` (`python\pythonw.exe -I` for GUI / `python\python.exe -I` for CLI args).
- `scripts/build_release.py` auto-discovers every plugin and shader pack under `mods/*/mod.json` and optionally packages all-in-one bundle ZIPs (`dirt-town-all-mods-bundle-*-windows-x64.zip` and cross-platform `dirt-town-all-mods-bundle-*.zip`) with every mod pre-staged under `mods/<id>/` (strictly rejecting nested archives, stock game files, and vendor DLLs). `default_enabled_for_mod()` keeps pre-bundled conflicting or vendor-DLL mods (`dlss`, `fsr`) unchecked and selectable by default in both GUIs and default CLI `apply`.

## Qualification Limits
- Linux CI covers unit tests, freestanding `version.dll` + `dlss.dll` Win64 PE compilation/link verification, and hygiene audit.
- Windows CI builds the portable Windows x64 ZIP with `runtime/version.dll`, audits it for zero nested archives/leaks, extracts it into a path containing spaces with host Python stripped from `PATH`, and passes `Start Loader.cmd --smoke-test` (live `tkinter` window creation) + CLI commands.
- Live NVIDIA D3D12 gameplay testing on native Windows is planned. [Roadmap](../ROADMAP.md)
