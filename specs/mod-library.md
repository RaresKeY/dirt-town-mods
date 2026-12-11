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
- Library moves share the loader's operation lock with Apply and ZIP import.
  When a move fails, the loader attempts to return all moved packages to their
  original folders and reports any archive location that still needs recovery.

The focused tests cover bundled and imported copies, duplicate IDs, dependent
mods and saved profiles, re-imports, managed deployment cleanup, and failed
moves during removal and restoration.
