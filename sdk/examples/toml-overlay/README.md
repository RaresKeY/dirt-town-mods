# Zero-Code TOML & Asset Overlay Example (`sdk/examples/toml-overlay/`)

Minimal zero-code overlay starter demonstrating non-destructive `data.pack` `.toml` key-level merging and in-memory `[[site_edit]]` patching powered by **`asset-overlay`** (`mods/asset-overlay/`).

No compiler or C++ code is required, and stock `data.pack` is never modified on disk.

## Included Layouts

This folder shows both supported installation structures:

### 1. Desktop Loader Package (`mod.toml` + `override/`)
Zip `mod.toml` and `override/` together and import via **Import Mod ZIP…** in Dirt Town Native Mod Loader:
- `mod.toml` provides mod metadata (`id`, `name`, `version`, `author`, `summary`) and optional `[[site_edit]]` entries.
- `override/` mirrors `data.pack`-relative paths (for example `override/shop.toml`).
- The loader automatically requires `asset-overlay` and deploys files into `<game_dir>/dt_overlays/<id>/` alongside generated `order.toml` (`merge_toml = true`) and `site_edits.toml`.

### 2. Manual Runtime-Only Layout (`dt_overlays/`)
When running `version.dll` + `mods/asset-overlay/` without the desktop loader, copy `dt_overlays/` directly beside `dirttown.exe`:
- `dt_overlays/order.toml` declares each `[[overlay]]` root (`id`, relative `path`, `priority`, `merge_toml`, `enabled`).
- `dt_overlays/example-toml-overlay/shop.toml` merges key-by-key into stock `shop.toml` (or serves as a brand-new virtual `.toml` if absent from `data.pack`).
- `dt_overlays/site_edits.toml` declares optional `[[site_edit]]` text patches.

*(Note: `asset-overlay` also auto-discovers `<game_dir>/mods/<id>/overlay/` at priority `50` and `<game_dir>/overlay/` at priority `100`. Inside `merge_toml = false` roots or `<game_dir>/overlay/`, use `<file>.toml.patch` for key-level patches instead of replacing the entire `.toml` file.)*

## Key Merging & `[[site_edit]]` Behavior
- **Composable keys**: Multiple overlays editing different keys in the same `.toml` file compose cleanly; on colliding keys, higher `priority` wins.
- **Array tables**: `[[catalog]]` and similar `[[array_table]]` blocks append cleanly.
- **Key deletion**: Assign `some_key = __DT_DELETE__` to delete an existing key from the merged output.
- **Fail-closed `[[site_edit]]`**: `find` requires an exact single occurrence in the target buffer (`0` or `> 1` matches skip safely without mutating).
- **Live hot-rescan**: Edit your `.toml` files while the game is running, open **MOD SETTINGS -> ASSET OVERLAY**, and click **Rescan Overlays** to reload immediately.

See [`docs/PLUGIN_AUTHORING.md`](../../../docs/PLUGIN_AUTHORING.md) for the complete authoring reference.
