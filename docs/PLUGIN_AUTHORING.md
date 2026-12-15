# Dirt Town Plugin & Overlay Authoring Guide

This guide explains how to author third-party **native C++20 plugins** (`mod.json` + `.dll`) and **zero-code TOML/asset overlays** for the **Dirt Town Native Mod Loader** (`version.dll`, ABI v1).

Copy-ready starters live under [`sdk/examples/`](../sdk/examples/):
- [`sdk/examples/hello-plugin/`](../sdk/examples/hello-plugin/) — freestanding Win64 C++20 native plugin starter
- [`sdk/examples/toml-overlay/`](../sdk/examples/toml-overlay/) — zero-code TOML merge and `[[site_edit]]` overlay starter

---

## Choosing a Mod Format

| Goal | Recommended Format | Code Required? | Survives Game Updates? |
|---|---|---|---|
| Edit `.toml` config values, swap loose `data.pack` files, or apply text `[[site_edit]]` patches | **TOML / Asset Overlay** (`asset-overlay`) | No | Yes (with `asset-overlay` AOB survival) |
| Hook engine functions, register custom vehicles/audio, add UI settings, or expose an inter-mod service | **Native Plugin** (`mod.json` + Win64 DLL) | Yes (C++20 / C ABI) | Optional (`allow_unknown_build: true` + runtime checks) |

---

## 1. `mod.json` Schema v2 Reference

Every native plugin lives in `<game_dir>/mods/<id>/mod.json` (or `<game_dir>/dt_mods/<id>/mod.json` when chainloading a third-party `version.dll`; `dt_mods/` takes precedence on duplicate `<id>`).

```json
{
  "schema": 2,
  "id": "hello-plugin",
  "name": "Hello Dirt Town Plugin",
  "version": "1.0.0",
  "summary": "Minimal freestanding plugin starter.",
  "author": "Your Name",
  "multiplayer": {
    "scope": "client_only",
    "note": "Logs diagnostics locally; safe in any lobby."
  },
  "steam_app_id": "5275590",
  "steam_build_id": "27184849",
  "stock_exe_sha256": "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140",
  "supported_steam_builds": [
    "27184849",
    "27140130"
  ],
  "supported_exe_sha256": [
    "7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140",
    "2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee"
  ],
  "allow_unknown_build": false,
  "plugin": {
    "dll": "hello_plugin.dll",
    "abi_version": 1,
    "priority": 50
  },
  "requires": [],
  "recommended": [],
  "conflicts": [],
  "providers": []
}
```

### Field Reference

| Field | Required | Description |
|---|---|---|
| `schema` | Yes | Must be `2`. |
| `id` | Yes | Directory slug (`[A-Za-z0-9._-]+`, no `..`, cannot start with `.`). Must match the plugin folder name. |
| `name` | Recommended | Human-readable display name shown in the desktop loader and in-game **MODS** menu (defaults to `id`). |
| `version` | Recommended | SemVer string (e.g. `"1.0.0"`). |
| `summary` | Optional | Short one-line description for the Mod Inspector. |
| `plugin.dll` | Yes | Relative DLL filename inside `mods/<id>/` (safe single path segment, e.g. `"my_mod.dll"`). |
| `plugin.abi_version` | Yes | Must be `1` (`DT_HOST_API_VERSION`). |
| `plugin.priority` | Optional | Signed 32-bit integer load priority (default `50`; lower values load earlier when not constrained by `requires`/`recommended`/`after`). |
| `requires` | Optional | Array of plugin `id`s that must be installed and enabled. Enforced as a hard load-order edge and transitive dependency check (`DT_MOD_ERR_MISSING_REQUIREMENT`). |
| `recommended` / `after` | Optional | Soft load-order hints: if listed mods are enabled, they initialize before this plugin. |
| `conflicts` | Optional | Array of incompatible plugin `id`s. Treated **symmetrically** by both the desktop loader and `version.dll` (`DT_MOD_ERR_CONFLICT`). |
| `providers` | Optional | External user-supplied DLLs expected beside `dirttown.exe` (each item: `{"filename": "...", "required": true}`). Missing required providers skip the plugin with `DT_MOD_SKIP_MISSING_PROVIDER`. |
| `steam_build_id` / `stock_exe_sha256` | Optional | Primary target Steam build ID and lowercase 64-hex SHA-256 of stock `dirttown.exe`. |
| `supported_steam_builds` / `supported_exe_sha256` | Optional | Multi-build arrays allowing one DLL to target several verified builds (for example Builds `27184849` and `27140130`). |
| `allow_unknown_build` | Optional | Boolean (default `false`). Set `true` **only** if your plugin has no hardcoded build-specific RVAs or uses a fail-closed pattern scanner that returns `DT_MOD_ERR_UNSUPPORTED_BUILD` without patching when signatures do not match uniquely. |
| `multiplayer` | Recommended | Either a scope string (`"client_only"`) or `{"scope": "...", "note": "..."}` object. |

### `multiplayer.scope` Values

The desktop loader recognizes eight scopes, while the compact in-game **MODS** panel summarizes them into three badges:

| `scope` Value | In-Game Badge | Meaning |
|---|---|---|
| `client_only` | `Client` | Purely local (UI, rendering, audio, client-side tweaks); safe in any lobby. |
| `all_players` | `All Players` | Host and all joining players must install the mod. |
| `host_only` | `All Players` | Only the session host needs the mod; clients may stay vanilla. |
| `host_or_all` | `All Players` | Works on host/client alone, with expanded features when all players install it. |
| `may_desync` | `All Players` | Runs across mismatched peers, but physics or state may drift unless everyone matches. |
| `solo_only` / `unsynced` | `Solo` | Local simulation with no multiplayer replication; intended for single-player only. |
| `depends` | *(dynamic)* | Depends on loaded sub-content (for example `asset-overlay` and TOML overlay packs). |
| `unknown` | `Unknown` | Multiplayer impact not declared. |

### Known Build SHA-256 Reference

- Steam Build `27184849`: `7de2c8575898322ab337147cba25dfff372b83295862123b93fe945a0c8ca140`
- Steam Build `27140130`: `2c00bcf74f0c00ba3afa26fb5290cf8ffe9e77e64d12885ad0e3b2d5cff731ee`

If neither `stock_exe_sha256` nor `supported_exe_sha256` is specified, the host permits loading on any build. If either is specified, the host matches the running `dirttown.exe` hash against them and only loads an unmatched hash when `allow_unknown_build` is `true`.

---

## 2. Native Plugin Lifecycle & `DtHostApi` (ABI v1)

Include [`sdk/dt_mod_api.h`](../sdk/dt_mod_api.h) and export a single C entry point:

```cpp
#include "dt_mod_api.h"

extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api) {
    if (!api || api->api_version != DT_HOST_API_VERSION || !DT_HOST_HAS_FIELD(api, log))
        return DT_MOD_ERR_INVALID_ARG;

    api->log(DT_LOG_INFO, "my-plugin", "Initialized");
    return DT_MOD_OK;
}
```

### Startup Sequence

1. `version.dll` runs a loader-lock-safe EntryPoint bootstrap before instruction 0 of `dirttown.exe`.
2. Any configured or auto-discovered `[chainload]` DLLs initialize first on pristine `.text`.
3. `version.dll` allocates a 128 KiB near-EXE trampoline slab (max 512 hooks, 64 plugins), resolves `requires` / `conflicts` / priorities, and loads each enabled plugin DLL.
4. Each plugin's `dt_mod_init(api)` runs inside a **transactional `HookTransaction`**. Returning any non-zero `DtModResult` (such as `DT_MOD_ERR_UNSUPPORTED_BUILD` or `DT_MOD_ERR_BYTES_MISMATCH`) automatically rolls back every patch, hook, registered service, and `post_init` callback made during that call.
5. After all enabled plugins finish `dt_mod_init()`, the host locks trampoline memory **RX (W^X)** and invokes all registered `post_init` callbacks so plugins can bind inter-mod services regardless of load order.
6. Execution transfers cleanly to `dirttown.exe`.

### Forward-Compatible ABI Checks (`DT_HOST_HAS_FIELD`)

`DtHostApi` grows strictly by appending new fields to the tail of the struct and reporting its live size in `api->struct_size`. Always guard optional tail fields with `DT_HOST_HAS_FIELD(api, field)` and a non-null check:

```cpp
if (DT_HOST_HAS_FIELD(api, register_post_init) && api->register_post_init) {
    api->register_post_init(&on_post_init, nullptr);
}
```

### Runtime Patching & Hooking

All offsets passed to `DtHostApi` are **RVAs** (relative virtual addresses measured from `api->exe_base`), making hooks ASLR-safe.

- **`api->resolve_rva(rva)`**: Converts an RVA to a live pointer (`exe_base + rva`).
- **`api->patch_bytes(rva, expected, replacement, length)`**: Verifies `expected` bytes before patching. Idempotent if another plugin already wrote identical `replacement` bytes; returns `DT_MOD_ERR_BYTES_MISMATCH` or `DT_MOD_ERR_CONFLICT` on mismatch/overlap.
- **`api->hook_call(call_site_rva, expected_target_rva, replacement_fn, &orig_target)`**: Chainably hooks a 5-byte relative `CALL` (`E8 rel32`) or tail-`JMP` (`E9 rel32`). Preserves the original opcode and chains cleanly across multiple plugins (and across pre-chainloaded third-party detours on verified builds). Always call through `orig_target`.
- **`api->hook_sdl_thunk(thunk_rva, slot_rva, replacement_fn, &orig_fn)`**: Chainably hooks a 7-byte indirect `JMP` thunk (`48 FF 25 rel32 -> iat_slot_rva`), such as SDL3 dynapi GPU thunks. Generates a live-slot trampoline safe across lazy dynapi initialization.
- **`api->hook_jump(site_rva, expected, length, replacement_fn, &continue_addr)`**: Replaces a mid-function block (`length >= 5`, NOP-padded) with a relative jump and writes `exe_base + site_rva + length` to `continue_addr`. **Non-chainable**: returns `DT_MOD_ERR_CONFLICT` if another plugin already hooked `site_rva`. Prefer `hook_call` whenever possible.

### Composable UI Registration

- **`api->register_graphics_row(callback, user_data)`**: Appends a UI row at the bottom of **Settings -> Graphics** without colliding on Graphics panel hook sites.
- **`api->register_mod_settings_section(title, callback, user_data)`** *(check `DT_HOST_HAS_FIELD`)*: Adds a titled section to the native cream-paper **MOD SETTINGS** submenu accessible from both the Main Menu and the ESC Pause Menu (auto-paginated when multiple mods register sections).

### Inter-Mod Services & `post_init`

Plugins never add extra PE exports beyond `dt_mod_init`. Instead, framework mods publish versioned C vtables through the host service registry:

- **Provider** (during `dt_mod_init`):
  ```cpp
  if (DT_HOST_HAS_FIELD(api, register_service) && api->register_service) {
      api->register_service("my.service", 1u, &g_service_vtable);
  }
  ```
- **Consumer** (register a `post_init` callback during `dt_mod_init`, then query in `post_init` so load order never matters):
  ```cpp
  static void on_post_init(void*) {
      uint32_t ver = 0;
      const auto* svc = static_cast<const DtAssetOverlayApi*>(
          g_query_service(DT_ASSET_OVERLAY_SERVICE_NAME, DT_ASSET_OVERLAY_API_VERSION, &ver)
      );
      if (svc && DT_ASSET_OVERLAY_HAS_FIELD(svc, get_stats)) {
          DtAssetOverlayStats stats{};
          svc->get_stats(&stats);
      }
  }
  ```

---

## 3. Built-In Inter-Mod Services

All public service headers live in [`sdk/`](../sdk/) and follow the same `api_version` + `struct_size` + `*_HAS_FIELD` pattern as `DtHostApi`.

### `"dt.asset_overlay"` v1 ([`sdk/dt_asset_overlay_api.h`](../sdk/dt_asset_overlay_api.h))
Non-destructive `data.pack` overrides and composable TOML patches without touching `data.pack` on disk:
- `register_file_override(pack_path, data, size, priority)` — register an in-memory file override or new virtual file.
- `register_toml_patch(pack_path, patch_toml, length, priority)` — register a priority-ordered key-level TOML patch.
- `register_disk_root(dir_utf8, priority)` / `register_disk_root_ex(dir_utf8, priority, merge_toml)` — mount a loose directory (with optional full-`.toml` key-level merge).
- `register_site_edit(pack_path, find_text, replace_text, append_text)` — register a fail-closed single-occurrence text edit or append.
- `rescan_overlays()` — hot-reload disk overlays while replaying plugin-registered service rules.
- `has_override(pack_path)` / `get_stats(&out_stats)`.
- Guard optional tail fields with `DT_ASSET_OVERLAY_HAS_FIELD(api, field)`.

### `"dt.vehicle_framework"` v1 ([`sdk/dt_vehicle_framework_api.h`](../sdk/dt_vehicle_framework_api.h))
Unified custom & hybrid vehicle lifecycle, Forward Station Shop/Dispatch, multi-zone paint, 16-player co-op sync, and sidecar persistence:
- `register_external_vehicle(&reg)` — bridge an external physics/rendering plugin (`DtVfExternalRegistration`, guarded with `DT_VF_REG_HAS_FIELD`).
- `register_vehicle_pack(blueprint_id, pack_mod_dir_utf8)` — bind a standalone vehicle pack directory's mesh/audio assets.
- `register_attachment(&reg)` / `buy_attachment` / `equip_attachment` — data-driven Shop & Dispatch attachments (`DT_VF_ATT_HAS_FIELD`).
- `buy_vehicle` / `spawn_vehicle` / `despawn_vehicle` / `set_vehicle_paint` / `enter_seat` / `exit_seat`.
- `submit_external_dynamic_lights(source_id, lights, count)` — submit per-frame world lights into the clustered Forward+ pipeline.
- Guard optional extensions with `DT_VF_HAS_FIELD(api, field)`.

### `"dt.engine_sounds"` v1 ([`sdk/dt_engine_sounds_api.h`](../sdk/dt_engine_sounds_api.h))
48 kHz polyphonic powertrain audio synthesizer shared by vehicle plugins:
- `acquire_voice(profile_id)` / `release_voice(handle)` / `set_voice_profile(handle, profile_id)` — built-in profiles include `utv_turbo_i3`, `utv_vtwin`, `hauler_diesel`, `dozer_diesel`, `excavator_diesel`, `medium_loader`, `truck_v8`, `bandvagn_v6`, `dirtbike_2t`, `snowmobile_2t`, `tractor_diesel`, `dirtbike_450_4t`, and `dozer_liebherr_v8`.
- `register_custom_bank(profile_id, bank_dir_utf8, &cfg)` — register a custom 48 kHz mono PCM16 WAV bank.
- `update_voice(handle, &input)` / `trigger_oneshot(handle, shot_kind, strength)` / `get_voice_telemetry(handle, &out_tel)`.
- Guard additive tail trims (`set_layer_mix`, `set_track_gain`) with `DT_ENG_API_HAS_FIELD(api, field)`.

### `"dt.controls_ui"` v1 ([`sdk/dt_controls_ui_api.h`](../sdk/dt_controls_ui_api.h))
Shared filter coordinator so multiple plugins can add categories to **Settings -> Controls -> EDIT** without fighting over the single native `showing_ptr` sentinel:
- `clear_if_vanilla_changed(*showing_ptr)` — clears active mod filter when the user picks a vanilla category.
- `set_active_filter(filter_id)` / `get_active_filter()` / `is_filter_active(filter_id)`.
- Guard with `DT_CONTROLS_UI_HAS_FIELD(api, field)`.

---

## 4. Zero-Code TOML & Asset Overlays

If you only need to tweak `.toml` values, add/replace loose files inside `data.pack`, or apply targeted `[[site_edit]]` patches, you do not need a compiler. Install `asset-overlay` alongside `version.dll` and choose either layout:

1. **Desktop Loader ZIP package (`mod.toml` + `override/`)**:
   - Put metadata and optional `[[site_edit]]` blocks in `mod.toml`.
   - Put mirrored `data.pack` files under `override/` (for example `override/shop.toml`).
   - When imported via the desktop loader, it automatically declares `requires = ["asset-overlay"]` and deploys into `<game_dir>/dt_overlays/<id>/` with generated `order.toml` (`merge_toml = true`) and `site_edits.toml`.
2. **Manual Runtime-Only layout (`<game_dir>/dt_overlays/`)**:
   - Place loose files in `<game_dir>/dt_overlays/<your-pack>/...`.
   - Declare the root in `<game_dir>/dt_overlays/order.toml` (`[[overlay]]` with `id`, safe relative `path`, `priority`, `merge_toml = true`, optional `enabled = true`).
   - Put optional `[[site_edit]]` blocks in `<game_dir>/dt_overlays/site_edits.toml`.
   - Note: `asset-overlay` also auto-discovers `<game_dir>/mods/<id>/overlay/` (and `dt_mods/<id>/overlay/`) for active mods at priority `50`, plus `<game_dir>/overlay/` at priority `100`.

### Key-Level `.toml` Merging & `[[site_edit]]` Rules

- Inside `merge_toml = true` roots, standard `*.toml` files merge **key-by-key** in ascending `(priority, sequence)` order while preserving comments and untouched keys from stock `data.pack` and other mods. Brand-new `.toml` files absent from `data.pack` are served as virtual files automatically.
- In `merge_toml = false` roots (or `<game_dir>/overlay/`), regular `*.toml` files replace the entire file, while `*.toml.patch` files register as composable key-level patches targeting the stripped `*.toml` path.
- `[[array_table]]` blocks append cleanly; setting `some_key = __DT_DELETE__` removes a key from the merged output.
- `[[site_edit]]` runs after base reads and TOML merges. Its `find` text requires an **exact single occurrence** (`0` or `> 1` matches skip safely without mutating).
- Open **MOD SETTINGS -> ASSET OVERLAY** in-game and click **Rescan Overlays** to hot-reload disk edits without restarting.

See [`sdk/examples/toml-overlay/`](../sdk/examples/toml-overlay/) for a complete working example.

---

## 5. Freestanding Win64 C++20 Compilation

First-party and recommended third-party plugins compile as **freestanding Win64 C++20 DLLs** with **zero CRT** and **`kernel32.dll`-only static imports**:

- **No MSVCRT / UCRT / MinGW runtime DLL dependencies** — works identically across Windows 10/11 and Steam Proton without redistributables.
- **Small stack frames** (`-Wframe-larger-than=3072` and `-mno-stack-arg-probe`) — avoids implicit `__chkstk` probes.
- **Minimal boilerplate**: provide `extern "C" int _fltused = 0;`, word-wise `memcpy`/`memset`, a `DllMain` calling `DisableThreadLibraryCalls`, and a tiny `kernel32.def` listing only the Win32 functions you import.
- **Single export**: export only `dt_mod_init` (publish extra APIs via `register_service`).

### Option A: Clang + LLD (Recommended, Zero Windows SDK Required)

Works natively on Linux and Windows with LLVM (`clang++`, `llvm-dlltool`, `lld-link`):

```bash
llvm-dlltool -m i386:x86-64 -d src/kernel32.def -l kernel32.lib

clang++ --target=x86_64-pc-windows-msvc -std=c++20 -O2 \
  -Wall -Wextra -Werror -Wframe-larger-than=3072 \
  -I../../ \
  -ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics \
  -funwind-tables -fno-stack-protector -mno-stack-arg-probe -fno-builtin \
  -c src/plugin_main.cpp -o plugin_main.obj

lld-link /dll /entry:DllMain /nodefaultlib /subsystem:windows \
  /opt:ref /opt:icf /machine:x64 /timestamp:0 \
  /out:hello_plugin.dll plugin_main.obj kernel32.lib
```

### Option B: MinGW-w64 (`x86_64-w64-mingw32-g++`)

```bash
x86_64-w64-mingw32-dlltool -d src/kernel32.def -l libkernel32_min.a

x86_64-w64-mingw32-g++ -std=c++20 -O2 -shared \
  -Wall -Wextra -Werror -Wframe-larger-than=3072 \
  -I../../ \
  -ffreestanding -nostdlib -fno-exceptions -fno-rtti \
  -fno-threadsafe-statics -fno-stack-protector -mno-stack-arg-probe -fno-builtin \
  -Wl,--entry,DllMain -Wl,--enable-stdcall-fixup \
  src/plugin_main.cpp libkernel32_min.a -o hello_plugin.dll
```

### Verifying PE Imports & Exports

Confirm your DLL imports only `kernel32.dll` and exports only `dt_mod_init`:

```bash
llvm-objdump -p hello_plugin.dll | grep -E "DLL Name:|Export Table:|dt_mod_init"
```

Expected output shows `DLL Name: kernel32.dll` as the sole import DLL and `dt_mod_init` as the sole export.

---

## 6. Packaging, Installation & Diagnostics

### Distribution Layout

Ship a ZIP containing your plugin directory:

```text
mods/
  hello-plugin/
    mod.json
    hello_plugin.dll
    overlay/              # Optional: auto-mounted by asset-overlay at priority 50
    media/                # Optional: offline banner.png / cover.png / gallery PNGs
```

- **Windows**: Place `version.dll` beside `dirttown.exe` once, then drop `mods/<id>/` into `<game_dir>/mods/`.
- **Linux / Steam Deck (Proton)**: The desktop loader configures Wine's DLL override automatically; for manual Runtime-Only installs, set Steam Launch Options once to:
  ```text
  WINEDLLOVERRIDES="version=n,b" %command%
  ```
- **In-game management** uses `F6` standalone or `F8` when chainloading. Choose **UNIVERSAL MODS** on the title screen (**MODS** on older builds) or **MODS** in the pause menu.

### Logs & Diagnostics

- **`<game_dir>/dt_mod_loader.log`**: Full startup log written on every launch (detected `dirttown.exe` SHA-256 and build ID, resolved load order, hook counts, skip reasons, and every `api->log(...)` line). Entries are also mirrored to `OutputDebugStringA`.
- **`<game_dir>/dt_diagnostics.txt`**: Click **Export Diag** inside the in-game **MODS** panel to emit a privacy-scrubbed summary (host version, build ID, EXE hash, hotkey, hook/service counts, chainload states, and per-mod load/skip status) suitable for bug reports.
