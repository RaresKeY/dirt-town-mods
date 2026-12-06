# Dirt Town Mods

Clean-room native runtime plugin host, desktop mod loader, and independent native mods for **Dirt Town** (Steam App `5275590`, Build `27140130`).

Stock `dirttown.exe` is **never modified on disk**. A lightweight `version.dll` runtime plugin host loads any number of independent `mods/<id>/*.dll` plugins simultaneously at startup, and the loader + plugins are **100% offline** (zero network requests, zero auto-downloads). No copyrighted game files, recovered assets, or third-party vendor DLLs are distributed in this repository or its release archives.

## Included in v0.2.0

| Component | Directory | Description |
|---|---|---|
| **Runtime Plugin Host & SDK** | [host/](host/), [sdk/](sdk/) | Clean-room freestanding Win64 `version.dll` (~31 KiB, `kernel32.dll` import only) with `DtHostApi` v1: SHA-256 build guard, ASLR-safe hook chaining (`hook_call`, `hook_sdl_thunk`, `hook_jump`), composable Graphics UI row registration, `mods/<id>/mod.json` discovery, `dt_mods.toml` enable/priority control, and `dt_mod_loader.log`. |
| **Dirt Town Native Mod Loader** | [loader/](loader/) | Cross-platform desktop GUI (PySide6 or bundled Python `tkinter`) and stdlib CLI for Windows & Linux Steam installations: imports standalone mod ZIPs, verifies stock build `27140130`, lets you check multiple mods to run together simultaneously, deploys `version.dll` + `mods/<id>/` + `dt_mods.toml` without touching `dirttown.exe`, and uninstalls cleanly to vanilla. |
| **Dirt Town DLSS & DLAA** | [mods/dlss/](mods/dlss/) | Standalone native D3D12 NVIDIA DLSS & DLAA runtime plugin (`dlss.dll`, ~59 KiB) with camera, rigid mesh, and avatar motion vectors, rigid Halton jitter fix, `MAILBOX + 3` swapchain latency fix, and persistent **Settings → Graphics** controls. |

## Quick Install (Players)

> **Requirements**: Stock **Dirt Town** Steam Build `27140130`, and for DLSS/DLAA your own local `nvngx_dlss.dll` (`310.9.16`, Windows x64 — downloaded by you from NVIDIA's official repo; see [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md)). **Windows players do not need Python installed** when using the Portable Windows ZIP.

### Windows Portable (Recommended — No Python Needed)
1. Download `dirt-town-native-mod-loader-0.2.0-b27140130-windows-x64.zip` and `dirt-town-dlss-dlaa-0.2.0-b27140130.zip` from Releases (or Nexus Mods).
2. Extract the portable Mod Loader to any folder **outside** your Steam library (for example `C:\Tools\DirtTownModLoader`).
3. Double-click `Start Loader.cmd` (uses its bundled isolated Python + `tkinter` runtime).
4. Click **Import Mod ZIP…** and select `dirt-town-dlss-dlaa-0.2.0-b27140130.zip` (plus any other compatible Dirt Town plugin ZIPs).
5. Check every mod you want active simultaneously, confirm your Steam `Dirt Town` folder, select your local `nvngx_dlss.dll` for DLSS, and click **Apply Mods to Steam**.
   - Installs `version.dll` + enabled `mods/<id>/` + `dt_mods.toml` + verified `nvngx_dlss.dll`. Stock `dirttown.exe` stays 100% untouched.
   - Click **Launch via Steam** (or play normally from Steam).
   - Click **Uninstall Host** at any time for clean vanilla.

### Linux / Steam Deck (Proton — Requires Python 3.10+)
1. Download `dirt-town-native-mod-loader-0.2.0-b27140130.zip` (~44 KiB), extract outside Steam, and run `bash 'Start Loader.sh'` (uses `PySide6` if installed or falls back to `tkinter`).
2. Import and apply your selected mods.
3. In Steam → **Dirt Town → Properties → Launch Options**, set once:
   ```text
   WINEDLLOVERRIDES="version=n,b" %command%
   ```

### CLI Usage (Zero External Dependencies)
```bash
python3 loader/main.py discover
python3 loader/main.py import dirt-town-dlss-dlaa-0.2.0-b27140130.zip
python3 loader/main.py apply --game "/path/to/Dirt Town" --mod dlss --ngx "/path/to/nvngx_dlss.dll"
python3 loader/main.py status --game "/path/to/Dirt Town"
python3 loader/main.py uninstall --game "/path/to/Dirt Town"
```
Repeat `--mod <id>` to activate multiple plugins simultaneously. DLSS & DLAA also includes a standalone `install.py` inside its archive — see [mods/dlss/README.md](mods/dlss/README.md).

## Compatibility & Known Limits

- **Pinned Steam build**: Targets Dirt Town Steam build **27140130** (`dirttown.exe` SHA-256 `2c00bcf7...`). On a future game update, `version.dll` safely detects the changed hash and skips incompatible plugins instead of crashing.
- **Platform verification**: Multi-plugin `version.dll` + `dlss.dll` runtime execution is verified on Linux + Steam Proton (NVIDIA RTX 2080 Ti) against 100% unmodified stock `dirttown.exe`. **Native Windows live D3D12 execution is pending Windows GPU host testing** (the portable Windows Mod Loader ZIP is built and GUI smoke-tested on GitHub Actions `windows-latest`; live GPU verification is tracked in [TODO.md](TODO.md)).
- **Co-op / online**: Tested in single-player; online co-op behavior with native renderer hooks is unverified.

## Building & Verification (Zero Game Files Needed)

```bash
# Run unit tests, freestanding Win64 version.dll + dlss.dll compile/link checks, and hygiene audit
python3 -m unittest discover -s tests -v

# Build the runtime plugin host (version.dll) directly from clean-room source (requires Clang + LLD + llvm-dlltool)
python3 host/build.py --out dist/version.dll

# Build portable Windows x64 Mod Loader ZIP (hash-verified against vendored/windows-runtime.lock.json)
python3 scripts/build_windows_portable.py --host-dll dist/version.dll --cache-dir .local/win-inputs --fetch --out dist/

# Reproducibly build lightweight Mod Loader ZIP and standalone DLSS plugin ZIP (requires Clang + LLD + DXC v1.10.2611)
python3 scripts/build_release.py --dxc "/path/to/dxc" --out dist/
```

## Writing Compatible Mods

Third-party and future first-party native plugins simply include [sdk/dt_mod_api.h](sdk/dt_mod_api.h), export `uint32_t dt_mod_init(const DtHostApi* api)`, and ship a `mod.json` (schema v2) beside their Win64 DLL. See [specs/runtime-host.md](specs/runtime-host.md) for the full ABI contract.

## Documentation

- [Specs Index](specs/_readme.md) — architecture, runtime plugin host ABI, loader contract, and DLSS contract
- [Roadmap & Modularity TODO](TODO.md) — keeping mods separate, Windows testing, and future standalone plugins
- [Provenance & AI Disclosure](PROVENANCE.md)
- [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md)
