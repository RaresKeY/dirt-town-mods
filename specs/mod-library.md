# Desktop Mod Library

Both desktop loader UIs offer **Library… → Remove from Library** and
**Library… → Archived Mods**. Use the checkbox to disable a mod temporarily.
[Native Mod Loader](mod-loader.md)

- **Remove from Library** moves every bundled and imported copy of the selected
  mod ID into timestamped folders under each library's sibling `archived-mods/`
  directory. This keeps moves on the same volume as the original package. The
  loader unchecks the mod and its enabled dependents. The confirmation lists
  dependent mods and affected saved profiles. Saved profile choices are preserved
  and loading a profile with missing mods shows a warning.
- Close Dirt Town and use **Apply to Steam** to update a deployed mod after
  archiving. Apply uses the existing deployment receipt and save safeguards.
- **Archived Mods** lists each archived copy by version and source. Restore
  returns the chosen copy to its original library unchecked. If that mod ID is
  already in the library, compare versions and confirm to archive the currently
  available copies before restoring, or cancel to keep the current version.
  The desktop selection for a restored mod takes precedence over choices saved
  in-game for the earlier deployment until the next Apply to Steam.
- Importing a package over an existing imported copy moves the previous
  directory to `archived-mods/`, preserving local files and edits even when both
  copies have the same version label. Recover the previous package in
  **Archived Mods**. This applies to direct imports, replacements approved
  during bundled pack import, and DLLs imported from the game folder. Profiles
  continue selecting the active copy by mod ID. Per-profile and per-build
  version selection remains open.
- Library moves and imports share the loader's operation lock with Apply.
  When a move fails, the loader attempts to return all moved packages to their
  original folders and reports any archive location that still needs recovery.

The focused tests cover bundled and imported copies, duplicate IDs, dependent
mods and saved profiles, preservation of local edits during replacement,
managed deployment cleanup, and rollback after failed moves or import
validation.
