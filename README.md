# Dirt Town Mods

**Staging 5 build 27700264 and Staging 4 builds 27634278 and 27601761 have full 20-plugin support in 0.7.9.** Back up your profile and extract the bundle into a fresh folder. All 20 audited native plugins are ported and verified against Staging 5 `27700264` and Staging 4 `27634278` and `27601761` (plus 9 earlier full-support builds). Plugins pinned to verified builds remain safely disabled on unrecognized executables. Use **UNIVERSAL MODS** on the title screen for native plugins and **MODS** for official packages. Choose at most one upscaler and supply its vendor DLL separately.

**Build 27535554 on Public and Staging 3 remains partial (8 profiles)** covering the built-in host menu plus **Asset Overlay**, **Flowing Water**, **Outline Toggle**, **Visual Overhaul**, standalone **Materials** or **Heavy Shaders**, and legacy **In-Game Control**. Leave vehicle, simulation, multiplayer, Engine Sounds, DLSS and FSR plugins disabled on `27535554`. The `b27184849` suffix identifies the packaging baseline. Native checks cover `27700264`, `27634278`, `27601761` and `27535554`. Earlier Proton startup checks covered world loading on the three Staging 4 and 5 builds. Vehicle operation, save recovery in-game and live multiplayer still need dedicated playtests.

**Installing a plugin** · Import its original ZIP into Universal Mod Loader and select **Apply to Steam**. Keep `mod.json` intact. Converting it to `mod.toml` cannot load a native DLL. The game’s official **MODS** menu handles a separate package format. For softer terrain with the original particle colors, choose **Natural Soil** in Visual Overhaul.

**Future updates** · Back up your profile first. On an unrecognized executable, click Apply with no mods selected to try the runtime, or use `apply --try-unknown-host` from the CLI. This can remove previously applied mods. A crash is possible. Plugins pinned to other builds stay disabled. Service clients still need their providers. Pure shader packs can proceed when local inputs match and every output verifies. A pack containing a native DLL also needs a compatible native profile.

**Loader 0.7.9 protects save recovery on shared PCs.** When the selected profile is missing or linked, Apply and Uninstall stop before writing files. To restore vanilla saves, select the exact profile if the loader cannot identify one account.

Clean-room native runtime plugin host, universal desktop/CLI mod loader, and 19 downloadable native plugins for **Dirt Town** (Steam App `5275590`, **13 supported builds**: full 20-plugin support on **Staging 5 `27700264`** and **Staging 4 `27634278` and `27601761`**, partial 8-profile support on **Public / Staging 3 `27535554`**, and full support across earlier **Staging `27489676`, `27427751`, `27397682`, `27314317`, `27290801` and `27267753`**, **Public `27366926` and `27184849`**, and **Legacy `27140130`**, plus update-safe survival support for newer Steam builds).

Stock `dirttown.exe` is **never modified on disk**. A lightweight `version.dll` runtime plugin host loads any number of independent native plugins simultaneously at startup, forwards third-party `ModLoaderApi` exports when chainloading community loaders, and keeps every operation **100% offline** (zero network requests, zero auto-downloads). No copyrighted game files, recovered assets, or third-party vendor DLLs are distributed in this repository or its release archives.

---

## Download All-in-One Bundle

> [!TIP]
> **[Download the Latest Bundle on GitHub Releases →](https://github.com/RaresKeY/dirt-town-mods/releases)**
>
> Open the **newest release or pre-release** at the top of the [Releases](https://github.com/RaresKeY/dirt-town-mods/releases) page, expand **Assets**, and grab the top **All-in-One Bundle** (includes the Mod Loader + **17 pre-loaded mods**, with **Visual Overhaul** enabled by default):
> - **Windows x64 (Recommended — portable, no Python needed):** `dirt-town-all-mods-bundle-*-windows-x64.zip` *(asset #1)*
> - **Linux / Steam Deck (Proton, Python 3.10+):** `dirt-town-all-mods-bundle-*.zip` *(asset #2)*
>
> [Nexus Mods](https://www.nexusmods.com/dirttown/mods/77?tab=files) offers the **Portable Windows Loader** for desktop ZIP imports and **Runtime Only** for manual installs with the in-game **MODS** and **MOD SETTINGS** menus. Both All-in-One Bundles are available on [GitHub Releases](https://github.com/RaresKeY/dirt-town-mods/releases).

[![Download the All-in-One Bundle from GitHub Releases](docs/download-bundle-guide.png)](https://github.com/RaresKeY/dirt-town-mods/releases)

### Optional: Direct DLSS & FSR Binary Links

Only needed if you want to enable **NVIDIA DLSS & DLAA** *or* **AMD Temporal FSR** (choose one — they are mutually exclusive). Because the Mod Loader is **100% offline** and never redistributes or downloads vendor DLLs, download your chosen DLL directly from NVIDIA or AMD below and select it once in the Mod Loader UI (see [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md)):

| Upscaler | Supported GPUs | Direct Binary Download | Source / Expected SHA-256 |
|---|---|---|---|
| **NVIDIA DLSS & DLAA** | NVIDIA RTX 20 / 30 / 40 / 50 | [**Download `nvngx_dlss.dll`**](https://github.com/NVIDIA/DLSS/raw/9981c6350dc5/lib/Windows_x86_64/rel/nvngx_dlss.dll) *(56.2 MiB)* | [GitHub file](https://github.com/NVIDIA/DLSS/blob/9981c6350dc5/lib/Windows_x86_64/rel/nvngx_dlss.dll) · NVIDIA DLSS 310.9.16<br>`d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e` |
| **AMD Temporal FSR** | AMD, Intel & NVIDIA (D3D12) | [**Download `amd_fidelityfx_upscaler_dx12.dll`**](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/raw/7539ae8b6568ad29ed78a753404351daf3b5cca7/Kits/FidelityFX/signedbin/amd_fidelityfx_upscaler_dx12.dll) *(55.0 MiB)* | [GitHub file](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/7539ae8b6568ad29ed78a753404351daf3b5cca7/Kits/FidelityFX/signedbin/amd_fidelityfx_upscaler_dx12.dll) · FidelityFX SDK 2.4.0<br>`aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace` |

### Mod Loader UI — Quick Instructions

1. **Extract & launch** — Extract the All-in-One Bundle ZIP to a folder **outside** your Steam library (for example `C:\Tools\DirtTownMods`), then double-click **`Start Loader.cmd`** (Windows) or run **`bash 'Start Loader.sh'`** (Linux / Steam Deck). The bundled mods are pre-loaded in the left **`MODS`** list.
2. **Select your mods** — Check or uncheck mods in the **`MODS`** list (dependencies enable automatically and conflicting mods uncheck automatically):
   - **Enabling DLSS or FSR:** Check **Dirt Town DLSS & DLAA** *or* **Dirt Town Temporal FSR**, then click **`Browse`** next to `nvngx_dlss.dll` / `amd_fidelityfx_upscaler_dx12.dll` under **`STEAM INSTALLATION`** and pick the DLL you downloaded above (verified offline by SHA-256).
   - **Adding extra mods & modpacks:** Use **Import Mod / Pack…** for mod archives, modpacks, presets and standalone DLLs, or **Import Folder…** for an extracted mod. You can also drop these files or folders onto the loader window on Windows and Linux.
   - **Profiles, Shareable Modpacks, Co-op & Configs:** Use the top-left profile bar (**`Save…` / `Delete` / `Share…`**) to save local presets or share modlists across co-op groups as a **drag-and-drop Modpack ZIP (`.dtpack.zip`)**, a lightweight **Modlist Preset (`.dtpreset.json`)**, or a copy-paste **`DTPACK1:` share code** (with a one-click **`Co-op Required Only`** filter that omits personal `client_only` graphics/audio mods, an explicit DLL trust preview before importing, and optional privacy-scrubbed config export). Use the **`Co-op`** dropdown to filter by multiplayer compatibility, and the right inspector to preview screenshots/comparisons, click **`Edit Config…`**, or adjust overlay priority (**`▲ Up` / `▼ Down`**).
3. **Confirm Steam folder & apply** — Verify **`Steam game`** points to your `Dirt Town` folder (auto-detected; click **`Browse`** if Steam is in a custom location). If an unmanaged third-party `version.dll` or `winmm.dll` is detected, click **`Import & Chainload`** in the health banner so both run together. Click **`Apply to Steam`** to deploy cleanly without modifying `dirttown.exe`.
4. **Launch & configure in-game** — Click **`Launch via Steam`** (or start Dirt Town normally from Steam; Linux/Proton configures `version=native,builtin` automatically). Open **UNIVERSAL MODS** on the title screen (**MODS** on older builds) or **MODS** on the pause menu. Use **`F6`** standalone or **`F8`** when chainloading to toggle mods, manage chainloads, run **Fix Deps**, inspect Co-op tags, or export `dt_diagnostics.txt`, and open **MOD SETTINGS** from the **Main Menu** or **ESC Pause Menu** (plus **Settings → Graphics** for DLSS/FSR and Outlines) — Visual Overhaul presets (`Full Heavy`, `Clean 1K (Light)`, `Procedural (0 VRAM)`, `Performance (No Grass)`) can be switched live without restarting.

> **Useful footer controls:** Click **`Uninstall (Vanilla)`** anytime to remove all loader-managed files and restore any preserved third-party DLLs, or **`Export diagnostics…`** to save a 100% offline, privacy-scrubbed support ZIP.

---

## Chainloading Other `version.dll` Modloaders & Mods

Windows (and Proton) only loads one `version.dll` from your `Dirt Town` folder. **Dirt Town Native Mod Loader** is designed to sit in the primary `version.dll` slot and **chainload** up to **16** other Win64 `version.dll` modloaders or standalone `version.dll` mods alongside your native plugins:

- **Keep Dirt Town Native Mod Loader as `version.dll`** (not the reverse). Its freestanding `version.dll` proxies all 17 Windows `version.dll` exports **and** dynamically forwards third-party `ModLoaderApi`, `ModLoaderNoticeBottom`, `ModLoaderVersion`, and `ModLoaderMachineDisplay` exports (`@18..@21`) so third-party code mods querying `<game_dir>\version.dll` bind seamlessly to a chainloaded community loader.
- **Automatic `dt_mods/` namespace isolation:** Whenever chainloading is active, the desktop Mod Loader deploys our native `mod.json` plugins into `<game_dir>/dt_mods/<id>/` instead of `<game_dir>/mods/<id>/` so third-party `mods/` scanners never double-load or warn on our plugins.
- **Loader-lock & update safe:** Our host restores `dirttown.exe`'s entry point before loading `[chainload]` DLLs (so both entry-point-hooking and `DllMain`/worker-thread loaders initialize cleanly) and keeps `[chainload]` DLLs active even in **update-safe survival mode** on newer/unrecognized Steam builds.
- **Self-chainload guard:** Both the loader and `version.dll` reject chainloading another copy of Dirt Town Native Mod Loader's own `version.dll` so plugins never bootstrap twice.

### Option A — Desktop Mod Loader (Recommended)

Choose whichever matches your setup:

1. **You already have another `version.dll` in your `Dirt Town` folder:**
   - **Managed import (recommended):** Open the Mod Loader (`Start Loader.cmd` / `Start Loader.sh`). When the **Install Health** banner detects the third-party `version.dll`, click **`Import & Chainload`**, confirm it is checked in the left **`MODS`** list (shown as `Chainload DLL`), and click **`Apply to Steam`**.
     - *Behavior:* Installs our `version.dll`, deploys the third-party DLL as `dt_chainload_<id>.dll` in `[chainload]`, and isolates our native plugins in `dt_mods/`. Clicking **`Uninstall (Vanilla)`** returns the game folder to clean vanilla while keeping the imported loader in your Mod Loader library to re-enable anytime.
   - **Auto-preserve:** Leave the existing `version.dll` in place and click **Apply to Steam**. The loader preserves the original DLL and loads it by default. To keep the backup inactive, clear **Load preserved version.dll** under **Advanced**, then use **Apply to Steam**. **Uninstall (Vanilla)** restores the verified original to the root `version.dll` when the destination is clear.
2. **You downloaded a third-party `version.dll` as a `.zip`:**
   - Click **`Import Mod / Pack…`** (or drag & drop the `.zip` onto the window on Windows or Linux) and select the archive. The loader validates the Win64 DLL and classifies it as **`Chainload DLL`**. Check it and click **`Apply to Steam`**.
   - If an unrecognized ZIP contains a single standalone Win64 DLL, choose **`Load this DLL anyway`** to import it as a **`Chainload DLL`**, then click **`Apply to Steam`**. The game will try to load it at startup. The DLL must be able to initialize on its own, and only the DLL is deployed.
   - You can select a loose Win64 DLL directly. Review its SHA-256 prefix and approve **Load this DLL anyway** to stage it. You can import the same DLL in the CLI with `import <path-to-dll> --load-dll-anyway`. A manual chainload deploys only the DLL as `dt_chainload_<id>.dll`. Follow the mod's instructions for companion configuration files.
   - For third-party **`mod.toml` / code `.dll` mods** loaded by a chainloaded community loader, import their `.zip` with **`Import Mod / Pack…`** (classified as **`Community`** → deployed to `<game_dir>/mods/<id>/`, with hybrid `official/<id>/` folders auto-synced on `0.2.0+` builds) or place them in `<game_dir>/mods/` manually.
3. **Loose `.dll`, `.7z`/`.rar` extract, or multiple `version.dll` mods at once (up to 16):**
   - Rename each third-party `version.dll` to a safe top-level filename **with no spaces** (ASCII letters, digits, `.`, `-`, `_` only; must end in `.dll` and cannot be named `version.dll` — e.g. `community_modloader.dll`, `mod_menu.dll`) and copy it directly beside `dirttown.exe`.
   - Under **`STEAM INSTALLATION`**, click **`▸ Advanced`**, then click **`Add DLL`** next to **Manual chainload** (or enter a comma-separated list such as `community_modloader.dll, mod_menu.dll`), and click **`Apply to Steam`**.
   - Named profiles (**`Save…`** in the top-left bar) store your enabled mods, overlay order, and **`Chainload`** list together.

### Option B — Manual / Runtime-Only Setup (Nexus Mods / No Desktop Loader)

If you use the DLL-only **Runtime Only** download (`dirt-town-native-mod-loader-runtime-*.zip`, distributed on Nexus Mods and GitHub Releases — contains only `runtime/version.dll`, `README.md`, and `SHA256SUMS` with zero `.exe`/`.cmd`/`.sh`/`.py` files):

1. Close Dirt Town and open the game folder in Steam (**Manage → Browse local files**).
2. *(Only if you already have another `version.dll` loader)* Rename the existing `version.dll` beside `dirttown.exe` to `dt_chainload_<name>.dll` with no spaces (for example `dt_chainload_community.dll` or `dt_chainload_version.dll`). Our runtime automatically discovers and pre-chainloads `dt_chainload_*.dll` files in alphabetical order on pristine game code.
3. Copy Dirt Town Native Mod Loader's `runtime/version.dll` beside `dirttown.exe`.
4. Extract each native `mod.json` plugin into **`dt_mods/<id>/`** (recommended whenever chainloading so third-party `mods/` scanners never see them) or **`mods/<id>/`** when running standalone, using the manifest's `id` as the folder name. Leave any third-party loader's own mods in `mods/`. You do **not** need to install `In-game Mod Control` separately — the **MODS** menu and **MOD SETTINGS** are built right into `runtime/version.dll`.
5. *(Optional)* Create or edit `dt_mods.toml` beside `dirttown.exe` (`< 16 KiB`, UTF-8) to customize the built-in **MODS** menu or set explicit `[chainload]` ordering/toggles (quote filenames containing `.dll`):
   ```toml
   [ui]
   mods_menu = true          # true (default) or false to disable the built-in MODS menu
   hotkey = "auto"           # "auto" (F6 standalone / F8 chainload), "f6", "f7", "f8", or "none"

   [chainload]
   "dt_chainload_version.dll" = true
   # Optional: list up to 16 Win64 DLLs placed beside dirttown.exe (no spaces or subfolders)
   # "mod_menu.dll" = true
   ```
   *(All discovered native plugins default to enabled; `[enabled]` and `[priority]` are optional. Saving choices in the built-in **MODS** menu writes `dt_mods.ingame.toml` and preserves `[chainload]`; you can also manage chainloaded DLLs directly from the in-game **MODS → Chainload** tab.)*
6. **Linux / Steam Deck (Proton) only:** Set Steam Launch Options once to `WINEDLLOVERRIDES="version=n,b" %command%`. No extra override is needed for `dt_chainload_*.dll` because `version.dll` loads chainloaded DLLs by full path.
7. Launch Dirt Town and open **UNIVERSAL MODS** from the title screen (**MODS** on older builds). Press **`F6`** standalone or **`F8`** when chainloading to toggle plugins, view **Co-op** compatibility badges/summary, click **Fix Deps**, check inline missing-provider or unextracted-ZIP hints, or click **Export Diag** to write a privacy-scrubbed `dt_diagnostics.txt` beside `dirttown.exe`.

### Option C — CLI (`loader/main.py` or `"Start Loader.cmd"`)

```bash
# Inspect detected third-party version.dll / winmm.dll / mods/ coexistence
python3 loader/main.py health --game "/path/to/Dirt Town"

# Auto-preserve an existing foreign version.dll + add another sibling DLL
python3 loader/main.py apply --game "/path/to/Dirt Town" \
  --mod visual-overhaul --mod core-optimizations \
  --chainload mod_menu.dll

# Or import a third-party version.dll ZIP as a managed Chainload DLL package
python3 loader/main.py import path/to/third-party-loader.zip
python3 loader/main.py list
python3 loader/main.py apply --game "/path/to/Dirt Town" --mod <imported-id> --mod visual-overhaul
```

*(Pass `--no-preserve-foreign-host` to `apply` only if you want to overwrite an existing third-party `version.dll` instead of preserving and chainloading it.)*

### Other Third-Party Loaders & Mods (Do Not Put in `[chainload]`)

| Mod / Loader Type | Needs `[chainload]`? | How to Run Alongside Dirt Town Native Mod Loader |
|---|---|---|
| **`winmm.dll` proxy mods** | **No** | Uses a different DLL name and coexists beside `version.dll`. Click **`Import winmm.dll`** in the health banner or import its `.zip` as **`Proxy DLL`** (only one `winmm.dll` proxy can be active at a time). **Linux/Proton:** set Steam Launch Options to `WINEDLLOVERRIDES="version,winmm=n,b" %command%`. |
| **External launchers (`modloader_dt.exe`, etc.)** | **No** | Detected non-destructively and left untouched alongside `version.dll`. |
| **TOML / `data.pack` tweak packs, Official `0.2.0` mods, Custom Maps** | **No** | Import directly via **`Import Mod / Pack…`** (`Overlay / TOML` via `asset-overlay`, `Official 0.2.0`, or `Map`) — no second `version.dll` or disk patching needed. |
| **DXGI / D3D12 injectors (`dxgi.dll`, `d3d12.dll`, ReShade, etc.)** | **No** | Different DLL name; if using **DLSS** or **FSR**, avoid overlapping swapchain/upscaler injectors. |
| **Tools that patch `dirttown.exe` on disk** | **Incompatible with pinned plugins** | Modifying `dirttown.exe` breaks stock SHA-256 verification and skips pinned native plugins; run Steam's **Verify integrity of game files** to restore stock `dirttown.exe`. *(A modified `data.pack` is tolerated with an info notice.)* |

### Verifying & Troubleshooting Chainloading

1. **Check `<game_dir>/dt_mod_loader.log`** after launching Dirt Town. Successful chainloading logs:
   ```text
   [INFO]  [host] Chainloaded sibling DLL: dt_chainload_version.dll
   [INFO]  [host] Forwarding third-party chainload exports via dt_chainload_version.dll (ModLoaderApi, ModLoaderNoticeBottom, ModLoaderVersion)
   [INFO]  [host] Host bootstrap complete (build=27184849): ... chain=1/1).
   ```
   *(The `Forwarding third-party chainload exports` line appears only when the chainloaded DLL exports `ModLoaderApi`, `ModLoaderNoticeBottom`, or `ModLoaderVersion`.)*
2. **Filename or load failure (`Failed to chainload sibling DLL` or entry ignored):**
   - Confirm the DLL sits **directly beside `dirttown.exe`** (no subfolders), is a **64-bit (Win64)** DLL, has **no spaces** or special characters (`A-Z`, `a-z`, `0-9`, `.`, `-`, `_` only, `< 128` chars, cannot start with `.`), is **not** named `version.dll`, and is within the **16-DLL** `[chainload]` limit.
3. **Removing or unchecking a chainloaded DLL:**
   - If **Apply** identifies an obsolete managed alias in **Manual chainload**, remove that filename from Advanced or select its library mod again.
   - Clear **Load preserved version.dll** in **Advanced**, then apply to disable the preserved loader and keep its restore copy. Enable it again with the same checkbox and Apply. The CLI equivalents are `apply --preserved-chainload disable` and `apply --preserved-chainload enable`.
4. **Shared hook-site conflicts & live-testing note:**
   - Dynamic chainload forwarding (`ModLoaderApi` / `ModLoaderNoticeBottom` / `ModLoaderVersion`) and `dt_mods/` isolation are verified in automated tests, while full-stack live testing of every third-party `version.dll` + code-mod combination alongside all 20 native plugins is ongoing.
   - Because two loaders patching the exact same internal function without chaining can conflict (especially around camera updates, the Forward Station board, or unknown-build AOB file-read hooks), if something stops working: first test **`Apply to Steam`** with **0 native plugins checked** + your chainloaded DLL to confirm chainloading alone works, then re-enable native plugins in groups to isolate any shared hook conflict.
   - Click **`Export diagnostics…`** in the desktop loader (or **Export Diag** inside the in-game **MODS** menu to write `dt_diagnostics.txt`) to generate a 100% offline, privacy-scrubbed support report (`dt_mod_loader.log`, `dt_mods.toml`, and root DLL inventory) when reporting coexistence issues.

---

## Included Mods

| Component | Directory | Description |
|---|---|---|
| **Runtime Plugin Host & SDK** | [host/](host/), [sdk/](sdk/) | Clean-room freestanding Win64 `version.dll` (`kernel32.dll` import only, embedded `VS_VERSION_INFO` metadata and valid PE checksum, exact 21 exports: 17 Windows `version.dll` proxies + dynamic `ModLoaderApi`, `ModLoaderNoticeBottom`, `ModLoaderVersion`, and `ModLoaderMachineDisplay` chainload forwarders) with `DtHostApi` v1: multi-build SHA-256 guard (13 executable profiles, `supported_exe_sha256`, `allow_unknown_build` survival), dual-root `dt_mods/` + `mods/` discovery for clean namespace isolation during chainload, fail-closed **Settings → Graphics** tail-hook scanner, built-in in-game **MODS** manager menu (Main Menu, ESC Pause Menu, conflict-free `F6` standalone / `F8` chainload hotkey configurable via `[ui]` in `dt_mods.toml`, Co-op compatibility tags/summary, Chainload manager tab, one-click Fix Deps, missing-provider guidance, unextracted-ZIP hints, and one-click privacy-scrubbed `dt_diagnostics.txt` export) alongside built-in **MOD SETTINGS** (`register_mod_settings_section`), transactional inter-mod service registry (`register_service` / `query_service` / `register_post_init`), ASLR-safe chainable `hook_call` (`E8`/`E9`) & `hook_sdl_thunk`, conflict-checked `hook_jump`, transitive `requires` + priority-guided topological load order, auto-discovered `dt_chainload_*.dll` + `[chainload]` (up to 16 DLLs), `dt_mods.toml`, and `dt_mod_loader.log`. |
| **Unified Dirt Town Mod Loader** | [loader/](loader/) | Cross-platform desktop GUI (PySide6 or zero-dependency `tkinter` with native Windows drag-and-drop) and stdlib CLI for Windows & Linux/Proton Steam installations: universal drag-and-drop & multi-ZIP import classifying **Native**, **Native Shaders**, **Official 0.2.0** (`<profile>/mods/`), **Custom Maps** (`<profile>/sites/`), **Overlay / TOML** (`dt_overlays/`), **Community** (`mods/`), **Chainload DLL** (`version.dll`), and **Proxy DLL** (`winmm.dll`) packages; shareable co-op **Modpack ZIPs (`.dtpack.zip`)**, **Modlist Presets (`.dtpreset.json`)**, and **`DTPACK1:` share codes** with `Co-op Required Only` filtering, content SHA-256 diffing, and explicit DLL trust previews; contextual install-health & migration banner with 1-click foreign `version.dll` / `winmm.dll` import; Steam branch/build & `%APPDATA%` profile auto-detection with update-safe survival deploy; `▲`/`▼` overlay load ordering with key-level TOML conflict checks; named profiles (`Save…` / `Delete` / `Share…`); inline config editor (`Edit Config…`); offline privacy-scrubbed diagnostics (**Export diagnostics…**); and clean vanilla uninstall. |
| **Dirt Town DLSS & DLAA** | [mods/dlss/](mods/dlss/) | Standalone native D3D12 NVIDIA DLSS & DLAA plugin (`dlss.dll`, ~113 KiB) with `R16G16_FLOAT` camera, rigid mesh, and 16-player avatar motion vectors, Halton jitter fix, negative texture mip LOD bias (`DT_DLSS_MIP_BIAS=0`), steady-state `fxaa_fs` bypass with on-demand readback materialization (`DT_DLSS_SKIP_FXAA=0`), `MAILBOX + 3` swapchain fix, Windows DCH `_nvngx.dll` DriverStore discovery + D3D12 descriptor-heap restore, and live-switchable **DLSS Preset** (`Auto` → Preset K on RTX 20/30, Preset M on RTX 40/50) in **Settings → Graphics** and **MOD SETTINGS**. *(Exclusive with FSR; requires local `nvngx_dlss.dll`.)* |
| **Dirt Town Temporal FSR** | [mods/fsr/](mods/fsr/) | Standalone native D3D12 AMD FidelityFX FSR plugin (`fsr.dll`, ~59 KiB) with the same motion-vector pipeline, Halton jitter fix, `MAILBOX + 3` swapchain fix, and persistent Graphics controls for AMD, Intel, and NVIDIA GPUs. *(Exclusive with DLSS; requires local `amd_fidelityfx_upscaler_dx12.dll`.)* |
| **Dirt Town Visual Overhaul** | [mods/visual-overhaul/](mods/visual-overhaul/) | Unified multi-lane visual overhaul (`visual_overhaul.dll` + 1K BC7 PBR atlas `materials.dtmat` + three shader lanes `shaders/` Heavy, `shaders_clean/` Clean 1K, and `shaders_procedural/` 0-VRAM procedural): combines on-the-fly CPU GeoVert8 edge wear/cavity AO, 1K Clean PBR vehicles, hex anti-tiled PBR terrain/foliage/particles, v5 3D grass blades / Tileable 1K / `Disabled (Hidden / +FPS)` grass draw-skip, embedded SM 6.2 GTAO + sun contact shadows + colored bounce, user-editable TOML presets (`presets/`), and true dynamic VRAM unloading. **Enabled by default in the All-in-One Bundles** (`Full Heavy` preset, with lighter presets such as `Clean 1K (Light)`, `Procedural (0 VRAM)`, and `Performance (No Grass)` selectable live in-game). *(Exclusive with `materials` and `heavy-shaders`; recommends `vehicle-optimization`.)* |
| **Dirt Town Flowing Water** | [mods/flowing-water/](mods/flowing-water/) | Standalone classic 2D flowing water shader & deterministic `512×512` seamless procedural wave/caustic/foam texture (`flowing_water.dll`, `1.33 MiB` VRAM, zero external texture blobs) driven by Dirt Town's simulated 2D flow field via Valve-style 2-phase UV flow advection, perturbed sky reflections, crisp sun sparkles, projected Voronoi bed caustics, animated shore & rapids foam, and zero-reload live presets (`Classic 2D Flow`, `Crisp Stream`, `Calm Glass`, `Stylized Retro 2D`, `Stock`). Zero conflicts — coexists cleanly with `visual-overhaul`, `heavy-shaders`, `materials`, `dlss`, `fsr`, and `outlines`. |
| **Dirt Town Materials & Shaders** | [mods/materials/](mods/materials/) | Lighter standalone materials runtime (`materials.dll`, ~55 KiB + 30 1K PBR shaders + 7 pure-HLSL procedural ground shaders + single 20-layer 1K BC7 GPU atlas `materials.dtmat` v2 via `DTDP0001` `.dxilpatch` deltas): hex anti-tiled terrain/earth/gravel/grass/rock, clean 1K vehicle finishes (with `"dt.vehicle_opt"` baked-bevel synergy), bark & foliage with 3D grass blades, and motion-locked soil particles with live per-category toggles & presets. *(Available as a standalone release download; exclusive with `visual-overhaul` and `heavy-shaders`.)* |
| **Dirt Town Heavy Shaders & Materials** | [mods/heavy-shaders/](mods/heavy-shaders/) | Lighter standalone heavy graphics & materials runtime (`heavy_shaders.dll` + 1K BC7 PBR atlas `materials.dtmat` via `DTDP0001` `.dxilpatch` deltas) featuring on-the-fly CPU geometry analysis (welded inward convexity, 3-face corners, crevice cavity AO, smooth bent normals), screen-space GTAO + sun contact shadows + colored diffuse bounce, and live `HeavyParams` controls & presets. *(Available as a standalone release download; exclusive with `visual-overhaul` and `materials`.)* |
| **Dirt Town Outline Toggle** | [mods/outlines/](mods/outlines/) | Standalone plugin (`outlines.dll`, ~8 KiB) adding a live **Outlines** (`On`/`Off`) toggle in both **Settings → Graphics** and **MOD SETTINGS** persisted to `settings.outlines.toml` while preserving hover rings & 3D aim dot. |
| **Dirt Town Resolution Picker** (on hold, excluded from bundles pending Nexus review) | [mods/resolution-picker/](mods/resolution-picker/) | Standalone plugin (`resolution_picker.dll`, ~13 KiB) adding a **Resolution** selector in both **Settings → Graphics** and **MOD SETTINGS** supporting fullscreen display modes (`settings.fullscreen.dat`) and centered windowed presets. |
| **In-game Mod Control *(Legacy)*** | [mods/ingame-control/](mods/ingame-control/) | Legacy compatibility plugin (`ingame_control.dll`) for older runtime hosts. **Now built directly into `runtime/version.dll`** — players on the current Mod Loader or Runtime Only package do not need to install this standalone plugin (and `version.dll` automatically skips any leftover `ingame-control` folder unless `[ui] mods_menu = false`). |
| **Dirt Town Core Optimizations** | [mods/core-optimizations/](mods/core-optimizations/) | GPU, CPU simulation, pipeline cache, and AVX2/FMA tow-chain optimizations in one plugin. Includes Gen-1 tow hooks for Public and Legacy and Gen-2 tow and winch hooks for both Staging builds. Use `DT_TOW_OPT=off` to keep stock tow physics. |
| **Dirt Town Stock Vehicle Optimization** | [mods/vehicle-optimization/](mods/vehicle-optimization/) | Standalone stock vehicle multi-LOD & baked surface-detail plugin (`vehicle_optimization.dll`): distance-based multi-LOD with 16-player adaptive LOD scaling, dynamic `.coarse`/`.dtuv` streaming, BC7/RGBA8 baked bevel/AO `Texture2DArray` streaming, auto-growing companion UV+tangent vertex buffer, and `"dt.vehicle_opt"` v2 inter-mod service API. |
| **Dirt Town Multiplayer Optimizations & 16-Player Co-op** | [mods/multiplayer-optimizations/](mods/multiplayer-optimizations/) | Standalone multiplayer networking rework & 16-player cap plugin (`multiplayer_optimizations.dll`, ~61 KiB): expands all 7 fixed 8-slot tables plus stock-safe `0xF1` 16-bit P2P link sync and `0xF2` 16-slot bed `deposit_seq` sync; raises terrain dirty-block cap (`32 → 256`) with smooth non-cliff backpressure, pools the 312 KiB deflate compressor, eliminates reallocs across terrain/ghost/machine-state serializers, adds adaptive ghost throttling & priority shedding, scales Steam send limits (`4–16 MB/s` + `4 MiB`), caches `GetConnectionInfo` at 1 Hz, and adds co-op tow-chain soft-take lease hysteresis (`0.5 s → 3.0 s`) + bounded `0x31` `line_pull` handoff carryover. *(Requires `core-optimizations`.)* |
| **Dirt Town Asset & TOML Overlay** | [mods/asset-overlay/](mods/asset-overlay/) | Standalone non-destructive VFS & TOML overlay plugin (`asset_overlay.dll`, `allow_unknown_build: true`): mounts ordered overlay roots (`<game_dir>/dt_overlays/order.toml`, `dt_mods/<id>/overlay/`, `mods/<id>/overlay/`, and `overlay/`), performs priority-ordered key-level `.toml` & `*.toml.patch` merging (preserving untouched keys/comments), applies in-memory `[[site_edit]]` patches (`dt_overlays/site_edits.toml`), includes a fail-closed AOB `ReadPackOrFile` survival fallback for newer builds, and exposes `"dt.asset_overlay"` v1 without touching `data.pack` on disk. |
| **Dirt Town Engine Sounds** | [mods/engine-sounds/](mods/engine-sounds/) | Standalone `client_only` 48 kHz stereo 3D stock-vehicle engine audio overhaul & clean-room sound bank library (`engine_sounds.dll` + 209 clean-room 48 kHz mono PCM16 WAVs across 12 Dirt Town, UTV, motocross & hydrostatic V8 dozer banks + 5 shared wheeled/tracked undercarriage WAVs, backing 13 calibrated profiles — free for modders to reuse with credit), 40-voice distance-prioritized mixer, live **MOD SETTINGS** stock vehicle modes (`Replace Stock` default / `Blend` / `Off (API Only)`), and the `"dt.engine_sounds"` v1 stock-bank service API. |
| **Dirt Town Vehicle Framework** | [mods/vehicle-framework/](mods/vehicle-framework/) | Modular vehicle runtime plugin (`vehicle_framework.dll`, `"dt.vehicle_framework"` v1.4 service + 5 shared undercarriage WAVs) with Vehicle Framework 2.0 Jolt Dynamic rigid-body physics, 64-part hierarchical DAG kinematics, `SplineLoopDef` closed track/chain/conveyor loops, procedural/hydraulic animations, D3D12/SDL3 `.qh4m` + `TyreU_0` tyre-deflation renderer, multi-shape Jolt collisions & walkable decks, chain/winch hooks, embedded 48 kHz stereo 3D engine & spatial SFX mixer (zero `engine-sounds` dependency for custom vehicles, with optional stock-bank fallback), Forward Station / **MOD SETTINGS** buy/spawn/8-zone paint catalog, 16-player co-op sync (`0xF3..0xF8`), clean exit-crash fix, and vanilla-safe `VFSV` v2 sidecar persistence. |
| **S70 Compact Skid-Steer** | [mods/s70-skidsteer/](mods/s70-skidsteer/) | Standalone vehicle mod (`s70_skidsteer.dll` + repaired 36-part QH4M v2 PBR/bucket/cab `skidsteer_compact.qh4m` + 17-WAV `skidsteer_diesel_i4` engine bank + 15 spatial SFX WAVs): compact hydrostatic skid-steer loader with VF 2.0 Jolt Dynamic physics, 22-link continuous tracks / live `TyreU_0` tyre deflation (`310/220/140 kPa`), native GPU 3D dirt bucket physics, coaxial boom/tilt hydraulics, hollow bucket + Quick-Attach forks, BICS lap-bar interlock, cab door/wiper/LEDs, and 5-layout Dirt Town operator controls. *(Requires `vehicle-framework`.)* |
| **STRATA TX240 Tracked Rock Trencher** | [mods/tx240-trencher/](mods/tx240-trencher/) | Standalone 24-tonne hydrostatic tracked rock trencher mod (`tx240_trencher.dll` + 47-part QH4M v2 CAD mesh + 17-WAV `tx240_diesel_i6` 6.8L turbo-diesel bank + 14 spatial mechanical/cab SFX): `+0.72 m` hydraulically elevating ROPS cab with live SDF gauges, symmetric twin coaxial lift cylinders, articulated crumber shoe, elevated `4.1 m` shiftable reversible cross-conveyor, 4 closed-spline track/chain/conveyor loops (`54×2` track shoes, `72` carbide rock-chain flights, `34` conveyor cleats), real 7-sample Ground excavation across `materials.toml` IDs, and ballistic rooster-tail spoil arc. *(Requires `vehicle-framework`.)* |
| **Class-1 Baja 1-Seater Buggy** | [mods/baja-buggy/](mods/baja-buggy/) | Standalone vehicle mod (`baja_buggy.dll` + 43-part `buggy_1seater.qh4m` + 17-WAV `utv_turbo_i3` engine bank + 12 spatial SFX WAVs): long-travel double-wishbone/coilover off-road turbo buggy with live `TyreU_0` tyre air-down (`115/85/160 kPa`), dynamic coilover spring compression, gravel drift & turbo flutter SFX, and self-contained `utv_turbo_i3` engine audio. *(Requires `vehicle-framework`.)* |
| **Quartz QH-400 Utility Helicopter** | [mods/qh400-helicopter/](mods/qh400-helicopter/) | Standalone flyable utility helicopter plugin (`qh400_heli.dll`, ~200 KiB + original `.qh4m` CAD mesh & 10 synthesized 48 kHz WAVs) with 6-DOF rotor aerodynamics, 40 articulated parts (`57,628+` triangles), Jolt Kinematic compound body + 5 native tow-chain attachment points (4 skid wrap + belly cargo hook), live 5-zone paint & optional bidirectional `"dt.vehicle_framework"` integration, Dirt Town-inspired Dual-Hand / Farm-Sim Mouse / Classic WASD / SDL3 Gamepad controls with full **Settings → Controls → EDIT** (`SHOWING: helicopter`) rebinding, `100%`–`200%` paper HUD, dynamic aviation lamps, native 3-band shading/outlines, and Chase / 360° Pilot Cab cameras. |
| **RIDGE 10 Hang Glider** | [mods/ridge10-glider/](mods/ridge10-glider/) | Standalone non-vehicle player hang glider plugin (`ridge10_glider.dll` + 64,262-triangle PBR QH4M v3 Dacron wing & swinging harness + 5 synthesized 48 kHz WAVs): press Jump mid-air on any control scheme to deploy and glide with full hands-on-control-bar IK posing, weight-shift aerodynamics (~12:1 best glide), terrain slope ridge lift, sunlit thermals, flare landings, water splashdown, and native **MOD SETTINGS** tuning. *(Zero dependency on `vehicle-framework`.)* |

## Additional Install & CLI Options

> **Requirements & Upgrading**: Supports stock **Dirt Town** Steam **Staging `27489676`, `27427751`, `27397682`, `27314317`, `27290801` and `27267753`**, **Public `27366926` and `27184849`**, and **Legacy `27140130`** builds natively across the runtime host, loader, and all 19 distributed plugins (plus update-safe survival support for newer Steam builds). **Windows players do not need Python installed** when using either Windows Portable ZIP. If upgrading from an earlier desktop loader cache, import the new ZIPs (or clear cached mods under your loader data folder's `mods/`) so older versions do not shadow newer builds.
>
> **Bundle Visual Packs**: The All-in-One Bundle ships **Dirt Town Visual Overhaul** enabled by default (`Full Heavy` preset, with lighter presets selectable live in-game). Standalone **Dirt Town Materials & Shaders** (`materials`) and **Dirt Town Heavy Shaders & Materials** (`heavy-shaders`) are omitted from the All-in-One Bundle to avoid shipping duplicate 43 MiB GPU atlases, and remain available as lighter individual downloads on [Releases](https://github.com/RaresKeY/dirt-town-mods/releases).

### Loader-Only Install (Pick Individual Mod ZIPs)
1. Download `dirt-town-native-mod-loader-0.7.9-b27184849-windows-x64.zip` (Windows, no Python needed) or `dirt-town-native-mod-loader-0.7.9-b27184849.zip` (Linux / Steam Deck, Python 3.10+) plus whichever standalone mod ZIPs you want from [Releases](https://github.com/RaresKeY/dirt-town-mods/releases) (including standalone `Dirt Town Materials` or `Dirt Town Heavy Shaders` if you prefer a lighter individual visual pack instead of `Visual Overhaul`).
2. Extract the portable Mod Loader to any folder **outside** your Steam library (for example `C:\Tools\DirtTownModLoader`) and launch `Start Loader.cmd` (Windows) or `bash 'Start Loader.sh'` (Linux / Steam Deck).
3. Use **Import Mod / Pack…**, **Import Folder…** or drag-and-drop. Linux can import single-mod `.7z` and `.rar` archives directly when Bubblewrap and libarchive 3.8.11 or later are available. On other systems, extract these archives and import the mod folder. Check the mods you want active, provide your local vendor DLL if DLSS or FSR is checked, and click **Apply to Steam**.
   - Installs `version.dll` + enabled plugins (automatically isolated in `dt_mods/` when chainloading is active so third-party `mods/` scanners never double-load) + `dt_mods.toml`, `dt_overlays/`, and `<profile>/{mods,sites}/`. Stock `dirttown.exe` and `data.pack` stay untouched.

### Linux / Steam Deck (Proton Manual Fallback)
On Linux / Steam Deck, clicking **`Apply to Steam`** or **`Launch via Steam`** automatically writes `"version"="native,builtin"` to Dirt Town's Proton prefix (`compatdata/5275590/pfx/user.reg`) and auto-detects Dirt Town's Proton `%APPDATA%` profile directory for Official `0.2.0` mods and custom maps.

Only if you have never launched Dirt Town once yet or use a custom Proton prefix path, either launch Dirt Town once and re-apply or set Steam → **Dirt Town → Properties → Launch Options**:
```text
WINEDLLOVERRIDES="version=n,b" %command%
```

### Built-in In-Game MODS Menu & Settings

Both the **MODS** manager menu and **MOD SETTINGS** are built directly into `runtime/version.dll` — you no longer need to install the legacy standalone **In-game Mod Control** plugin (any leftover `dt_mods/ingame-control/` or `mods/ingame-control/` folder is automatically skipped while the built-in menu is active):

- **Open in-game:** Click **UNIVERSAL MODS** on the title screen (**MODS** on older builds) or **MODS** on the pause menu, or press **`F6`** standalone (automatically switches to **`F8`** when chainloading another `version.dll` loader so hotkeys never collide).
- **Manage mods & chainloads:** Toggle plugins, review **Co-op** compatibility badges & summary, switch to the **Chainload** tab to manage sibling `dt_chainload_*.dll` loaders, click **Fix Deps** to resolve dependencies/conflicts in one click, follow inline missing-provider guidance (for local DLSS/FSR vendor DLLs) or unextracted-ZIP hints, and click **Apply** (changes take effect on the next launch and save to `dt_mods.ingame.toml`).
- **One-click diagnostics:** Click **Export Diag** inside the **MODS** menu to write a privacy-scrubbed `dt_diagnostics.txt` report beside `dirttown.exe`.
- **Optional `[ui]` config in `dt_mods.toml`:** Set `mods_menu = false` to disable the built-in menu (or fall back to legacy `ingame-control`), or override the hotkey with `hotkey = "auto" | "f6" | "f7" | "f8" | "none"`.

### CLI Usage (Zero External Dependencies)
```bash
python3 loader/main.py discover
python3 loader/main.py list
python3 loader/main.py import path/to/mod.zip
python3 loader/main.py health --game "/path/to/Dirt Town"
python3 loader/main.py order overlay-a overlay-b
python3 loader/main.py profile save MySetup --mod dlss --mod outlines --mod overlay-a --order overlay-a
python3 loader/main.py profile load MySetup --game "/path/to/Dirt Town" --ngx "/path/to/nvngx_dlss.dll"
python3 loader/main.py pack export --name "Friday Co-op" --mode zip --coop-only --out friday-coop.dtpack.zip
python3 loader/main.py pack export --name "Friday Co-op" --mode preset --coop-only --out friday-coop.dtpreset.json
python3 loader/main.py pack code --name "Friday Co-op" --coop-only
python3 loader/main.py pack inspect friday-coop.dtpack.zip
python3 loader/main.py pack import friday-coop.dtpack.zip --coop-only
python3 loader/main.py apply --game "/path/to/Dirt Town" \
  --mod dlss --mod outlines --mod core-optimizations \
  --ngx "/path/to/nvngx_dlss.dll"
python3 loader/main.py export-diagnostics --game "/path/to/Dirt Town"
python3 loader/main.py uninstall --game "/path/to/Dirt Town"
```

## Compatibility & Known Limits

- **Supported Steam builds** include Staging 5 `27700264` and Staging 4 `27634278` and `27601761` (full 20-plugin support), Public / Staging 3 `27535554` (partial 8-profile support), Staging 3 `27489676`, `27427751` and `27397682`, Public `27366926`, Staging `27314317`, `27290801` and `27267753`, Public `27184849` and Legacy `27140130`. The loader checks the executable SHA-256 before selecting a native profile. A future-build runtime trial does not enable plugins pinned to another build. See the [compatibility guide](specs/mod-loader.md).
- **Platform verification** covers single-player Flower Hill on Public 27366926 and Staging 3 under Steam Proton with D3D12 and VKD3D-Proton, plus an offscreen Staging 4 `27601761` startup/world-load pass under Proton D3D12. Cold D3D12 async graphics pipeline compilation defaults to safe `ComputeOnly` (synchronous graphics compiles on cold cache misses; opt-in via `DT_SHADER_ASYNC_PSO=on`) until live native-Windows cold-cache GPU verification clears it. FSR ran on the GTX 960; DLSS fell back to native rendering on that GPU. DLSS image quality on RTX and native Windows gameplay require separate tests. Windows CI covers launcher startup.
- **Co-op (experimental beyond 4 players)** has offline binary and unit-test admission/protocol coverage through 16 simulated slots (including 5th/9th/16th joins, 17th rejection, upper-slot disconnect/reuse, and `27601761` roster/status/reconcile fixes). Live multi-peer 5–16 player Steam sessions remain unverified, so expanded 5–16 player co-op is shipped as experimental until live multi-peer proof passes.

## Building & Verification (Zero Game Files Needed)

```bash
# Run unit tests, UI tests, freestanding Win64 builds for version.dll + plugins, offset self-tests, and hygiene audit
python3 -m unittest discover -s tests -v

# Verify multi-build hook/patch and struct-offset contracts offline (pass --exe for live EXE verification)
python3 scripts/verify_plugin_offsets.py --self-test

# Build the runtime plugin host (version.dll) directly from clean-room source (requires Clang + LLD + llvm-dlltool)
python3 host/build.py --out dist/version.dll

# Build portable Windows x64 Mod Loader ZIP (hash-verified against vendored/windows-runtime.lock.json)
python3 scripts/build_windows_portable.py --host-dll dist/version.dll --cache-dir .local/win-inputs --fetch --out dist/

# Reproducibly build Mod Loader ZIPs, all plugin ZIPs, and mandatory All-in-One Bundles (requires Clang + LLD + DXC v1.10.2611; pass --windows-runtime-cache for Windows x64 portable loader + bundle)
python3 scripts/build_release.py --host-dll dist/version.dll --dxc "/path/to/dxc" --windows-runtime-cache .local/win-inputs --fetch-windows-runtime --out dist/
```

## Writing Compatible Mods

Third-party and future first-party native plugins simply include [sdk/dt_mod_api.h](sdk/dt_mod_api.h), export `uint32_t dt_mod_init(const DtHostApi* api)`, and ship a `mod.json` (schema v2) beside their Win64 DLL. Optional inter-mod service headers ([dt_asset_overlay_api.h](sdk/dt_asset_overlay_api.h), [dt_engine_sounds_api.h](sdk/dt_engine_sounds_api.h), [dt_vehicle_framework_api.h](sdk/dt_vehicle_framework_api.h), [dt_vehicle_opt_api.h](sdk/dt_vehicle_opt_api.h)) expose overlay, audio, vehicle-framework, and vehicle-optimization APIs via `query_service()`. Start with the **[Plugin Authoring Guide](docs/PLUGIN_AUTHORING.md)** for a complete walkthrough and examples, and see [specs/runtime-host.md](specs/runtime-host.md) for the full ABI contract.

## Documentation

- [Plugin Authoring Guide](docs/PLUGIN_AUTHORING.md) — writing compatible native plugins, inter-mod services, and `mod.json` manifests
- [Specs Index](specs/_readme.md) — architecture, runtime plugin host ABI, unified loader contract, DLSS & standalone plugin specs
- [Player roadmap](ROADMAP.md)
- [Provenance & AI Disclosure](PROVENANCE.md)
- [Third-Party Notices](vendored/THIRD_PARTY_NOTICES.md)
