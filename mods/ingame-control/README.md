# In-game Mod Control

Optional standalone plugin for Dirt Town Steam build `27140130`. It requires
the Native Mod Loader runtime host from the same or a newer build.

1. In the desktop loader, import the In-game Mod Control ZIP, check
   **In-game Mod Control**, and click **Apply to Steam**.
2. In Dirt Town, click **MODS** on the title screen or press **F6**.
3. Check or uncheck individual mods, then click **Apply**. Restart Dirt Town
   to run with those choices.

## Manual installation

1. With Dirt Town closed, copy `runtime/version.dll` from the matching Runtime
   Only ZIP into the Steam game folder, beside `dirttown.exe`.
2. Copy `mod.json` and `ingame_control.dll` from this ZIP into
   `mods/ingame-control/` inside that game folder.
3. For each other plugin, copy its `mod.json` and DLL into `mods/<id>/`, using
   the `id` in its manifest as the folder name. Follow the plugin's instructions
   for any local vendor DLL it needs. Install only one upscaler at a time.
4. On Linux or Steam Deck with Proton, set the game's Steam launch option to
   `WINEDLLOVERRIDES="version=n,b" %command%`. Launch the game and use **MODS**
   or **F6** to choose which installed plugins to run after the next restart.

The panel manages installed plugins. Add or remove plugin files with the game
closed. If you turn off In-game Mod Control, re-enable it from the desktop loader
or remove its saved choice from `dt_mods.ingame.toml` with the game closed.

The host saves choices for the next game launch in
`dt_mods.ingame.toml`. Applying a selection from the desktop creates a new
deployment, which supersedes choices from an older deployment. The runtime installs the selected plugins and their native hooks at game startup.

To install from the CLI, use `loader/main.py import` on the release ZIP and
include `--mod ingame-control` along with your other checked mods when you apply.
