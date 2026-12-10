# Desktop Mod Library

- [ ] Add **Remove from Library** and **Archived Mods → Restore** to both desktop loader UIs. Use the existing checkbox to disable a mod temporarily. [Native Mod Loader](mod-loader.md)

  - **Remove from Library** moves every bundled and imported copy of the selected
    mod ID to a recoverable archive outside both scanned `mods/` directories.
    Clear the mod from the current selection. Show which enabled mods require it
    and flag affected saved profiles while preserving their selections.
  - For a deployed mod, prompt the player to close Dirt Town and use **Apply to
    Steam** to remove the loader-managed copy. Use the existing deployment and
    save safeguards. Preserve manually installed copies.
  - **Restore** returns the package to the library unchecked. If a mod with the
    same ID has since been imported, show the versions and let the player choose
    which one to use. Keep the other copy recoverable.
  - Verify removal and restoration for bundled-only, imported-only, and duplicate
    IDs. Cover enabled dependents, saved profiles, deployed copies, re-imports,
    and recovery after a failed move.
