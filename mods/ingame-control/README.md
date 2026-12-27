# In-game Mod Control

> [!IMPORTANT]
> **Built into `Dirt Town Native Mod Loader` (`runtime/version.dll`) — standalone install no longer needed.**
>
> **In-game Mod Control** is now built directly into `Dirt Town Native Mod Loader` (`runtime/version.dll`). Players using the current **Runtime Only** or **Desktop Mod Loader** do **not** need to download or install this standalone plugin anymore.
>
> The built-in host **MODS** menu (**UNIVERSAL MODS** on newer title screens, **MODS** in the pause menu, **F6** standalone or **F8** when chainloading — configurable via `[ui]` in `dt_mods.toml`) supersedes this package and adds built-in **MOD SETTINGS** coordination, Co-op compatibility tags/summary, a **Chainload** manager tab, one-click **Fix Deps**, missing-provider guidance, unextracted-ZIP hints, and one-click privacy-scrubbed **Export Diag** (`dt_diagnostics.txt`).
>
> When running a current `version.dll`, any leftover `dt_mods/ingame-control/` or `mods/ingame-control/` folder is **automatically skipped** while the built-in menu is active. Only if you explicitly want to disable the built-in host menu and fall back to this legacy plugin, set the following in `dt_mods.toml` beside `dirttown.exe`:
>
> ```toml
> [ui]
> mods_menu = false
> ```

---

## Legacy Compatibility (Older Runtime Hosts)

The standalone plugin (`ingame_control.dll`) works with Dirt Town Native Mod Loader runtime hosts that provide the ABI v1 mod-choice functions. It supports Staging 5 build `27700264`, Staging 4 builds `27634278` and `27601761`, Public and Staging 3 build `27535554`, Staging builds `27489676`, `27427751`, `27397682`, `27314317`, `27290801`, and `27267753`, Public builds `27366926` and `27184849`, and Legacy build `27140130`. On hosts with a built-in **MODS** menu, the standalone plugin is active when `mods_menu = false`.

### Legacy Features

- **Main Menu & ESC Pause Menu access + focus-gated F6:** Click **MODS** on the
  title screen or in the **ESC** pause menu footer, or press **F6** while Dirt Town
  is the active foreground window.
- **Live runtime status badges:** Displays per-mod runtime status (`Active`, `Off`,
  `Conflict`, `Missing Req`, `No DLL`, `Unsupported`, or `Failed`) alongside a
  detail strip showing ID, `Requires`, `Conflicts`, and host skip detail.
- **Conflict & dependency diagnostics:** Highlights conflicting or required mods
  on toggle and displays the host's named validation error from
  `save_mod_choices_ex()` if **Apply** is rejected.
- **Keyboard navigation & modal coordination:** Supports **Up/Down**, **Left/Right**
  pagination, **Space/Enter** toggle, **Reset**, **ESC** cancel, and de-conflicts
  with **MOD SETTINGS**.

### Legacy Manual Installation (Older `version.dll` Only)

1. Close Dirt Town and ensure an older `runtime/version.dll` is beside `dirttown.exe`
   (or set `[ui] mods_menu = false` in `dt_mods.toml` on a current host).
2. Copy `mod.json` and `ingame_control.dll` into `dt_mods/ingame-control/` (or
   `mods/ingame-control/`).
3. On Linux or Steam Deck with Proton, ensure `WINEDLLOVERRIDES="version=n,b" %command%`
   is set if launching manually.
4. Use **MODS** or **F6** to toggle installed plugins, click **Apply**, and restart
   Dirt Town. Saved choices are stored in `dt_mods.ingame.toml` and superseded by a
   newer desktop loader deployment. If you turn off this legacy plugin from within
   the menu, re-enable it from the desktop loader or remove its entry from
   `dt_mods.ingame.toml` with the game closed.
