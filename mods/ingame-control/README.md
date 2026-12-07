# In-game Mod Control

Optional standalone plugin for Dirt Town Steam build `27140130`. It requires
the Native Mod Loader runtime host from the same or a newer build.

1. In the desktop loader, import the In-game Mod Control ZIP, check
   **In-game Mod Control**, and click **Apply to Steam**.
2. In Dirt Town, click **MODS** on the title screen or press **F6**.
3. Check or uncheck individual mods, then click **Apply**. Restart Dirt Town
   to run with those choices.

The panel lists installed plugins. Use the desktop loader to import more mods or
provide required vendor DLLs. If you turn off In-game Mod Control, you can turn
it back on from the desktop loader.

The host saves choices for the next game launch in
`dt_mods.ingame.toml`. Applying a selection from the desktop creates a new
deployment, which supersedes choices from an older deployment. The runtime installs the selected plugins and their native hooks at game startup.

To install from the CLI, use `loader/main.py import` on the release ZIP and
include `--mod ingame-control` along with your other checked mods when you apply.
