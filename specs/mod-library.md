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
  The loader checks the selected archive and every copy it would move against
  the files reviewed for restore. If any copy changes, reopen Archived Mods to
  review the new selection.
  The desktop selection for a restored mod takes precedence over choices saved
  in-game for the earlier deployment until the next Apply to Steam.
- Importing a package over an existing imported copy moves the previous
  directory to `archived-mods/`, preserving local files and edits even when both
  copies have the same version label. Recover the previous package in
  **Archived Mods**. This applies to direct imports, replacements approved
  during bundled pack import, and DLLs imported from the game folder.
- Library moves and imports share the loader's operation lock with Apply.
  When a move fails, the loader attempts to return all moved packages to their
  original folders and reports any archive location that still needs recovery.

The focused tests cover bundled and imported copies, duplicate IDs, dependent
mods and saved profiles, preservation of local edits during replacement,
managed deployment cleanup, and rollback after failed moves or import
validation.

## Keep archives when changing kits

When replacing an extracted loader kit, open **Library… → Copy Archives
from Kit…** and choose the previous kit folder. The CLI equivalent is
`carry-archives <previous-kit-folder>`. The command copies the old kit's
`archived-mods/` packages into the current loader data directory, including
local edits. Windows accepts short (8.3) names in the previous kit path
and still rejects links and junctions. Keep using this data directory with
the new kit.

Exact copies already in the loader archive are skipped. Copies with the same
mod ID and version remain distinct when their files differ. The copy leaves
the old kit and source files intact. The new copies appear in **Archived
Mods** under **Previous Kit** and restore into the imported library. The
active kit, selected mods, and saved profiles are preserved during the copy.
Copying again after a restore can add a fresh archived copy while keeping
the restored mod in the imported library.

Linux and Windows Python under Proton passed the same-data upgrade, repeat
copy, preserved pin, restore, and failed-promotion rollback fixtures. Both
desktop actions passed offscreen.

## Mod Inbox

Open **Library… → Mod Inbox…** to create or find the loader's `inbox`
folder. Put a mod ZIP, an extracted mod folder, or a loose DLL there,
then select the item to import. The loader validates the package and
reviews third-party DLLs through its usual import controls. A newly
imported mod starts unchecked. Use **Apply to Steam** to deploy a selection.
Modpacks and presets use **Import Mod / Pack…**.

The CLI lists the folder with `import-inbox`. Use
`import-inbox --create` to create it or `import-inbox <entry>` to select
one exact filename or folder name. The inbox follows the current loader
data directory, including a supplied `--data`. **Storage Locations…**
also shows its path. Reuse the same data directory when updating the
kit to keep the inbox, imported mods, and saved revision pins. On
Windows, extract 7z and RAR files first.

Importing from the inbox preserves the source package. An exact match
with the library or an archived copy leaves that copy in place.
Replacing different files for the same mod ID requires approval
(`--replace` in the CLI) and archives the previous imported copy.
Retained revisions and saved profile pins remain available.

Fresh-directory checks covered Linux and Windows Python under Proton.
The Windows replay reused loader data created by the v0.6.9 All-in-One
Bundle. Importing the same map twice preserved the original files and
saved profile byte for byte and created no archived copy. Offscreen Qt
and Tk checks covered selection, replacement consent, and checked-state
preservation when a package changes during review.

## Exact package revisions in profiles

Use `profile revisions <mod-id>` to list retained revisions and archived
package paths. `profile retain <mod-id>` captures the active package. Pass
`--archive <path>` to capture one of its archived copies. The snapshot keeps
the full package and local edits in the loader's `mod-revisions/` directory.
Identical snapshots share a digest. Two packages with the same version label
can have different digests. Removing a copy from the ordinary library leaves
retained snapshots available to profiles that pin them.

Use `profile pin <name> <mod-id> <sha256>` for a profile's default revision.
Add `--build <Steam-build-id>` to override it for a stock executable identified
by its SHA-256. Profiles use the default pin when the verified game build has
no override and follow the active library copy when the mod has neither pin.
`profile unpin` clears the matching default or build-specific selection.
Saving ordinary profile selections preserves its pins.
Supply `--game` when inspecting hooks or exporting a profile with build
overrides so those commands use the same revision as Apply.
The Qt and Tk loaders use the pins when you select that saved profile. Use
the CLI to create and clear pins.

Apply verifies the selected snapshot, checks its compatibility, and records
its digest in the deployment receipt. A changed, missing, or incompatible
pinned revision is reported without substituting the active library copy.
Recovery after a game update uses the recorded revision if it is still
available and compatible. Edit configurations in the deployed game or
profile, or edit a library copy and retain it as another revision.
When a replacement native package drops a file, Apply removes it if the
previous receipt identifies it and its file fingerprint still matches.

If the active copy differs from a pack, preset, or share code, import can pin
a retained package that uniquely matches its content checksum. An ambiguous
match is reported for review. Replacing a saved profile through pack import
replaces its revision choices as well.
