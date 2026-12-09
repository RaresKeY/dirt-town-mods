# Runtime Plugin Host & SDK (`version.dll`, ABI v1)

## Status & Scope

- **Version**: `0.6.0` (`DT_HOST_API_VERSION = 1`)
- **Owning sources**: [sdk/dt_mod_api.h](../sdk/dt_mod_api.h), [host/host_core.h](../host/host_core.h), [host/host.cpp](../host/host.cpp), [host/version_proxy.S](../host/version_proxy.S), [host/sha256.h](../host/sha256.h), [host/version.def](../host/version.def), [host/kernel32.def](../host/kernel32.def), [host/build.py](../host/build.py), [host/tests/test_host_core.cpp](../host/tests/test_host_core.cpp).
- **Purpose**: Provide a single lightweight DLL-proxy runtime host owned by Dirt Town Native Mod Loader so stock `dirttown.exe` is never modified on disk, any number of independent native plugins (`dt_mods/<id>/*.dll` or `mods/<id>/*.dll`) can load and compose cleanly at startup, and chainloaded third-party `version.dll` loaders retain full compatibility.

## Why `version.dll`

- `dirttown.exe` imports `VERSION.dll` directly (`GetFileVersionInfoA`, `GetFileVersionInfoSizeA`, `VerQueryValueA`), and `version.dll` is not a Windows `KnownDLL`.
- The compiled `version.dll` (~96 KiB) is freestanding Win64 C++20/x86-64 (`-Wframe-larger-than=3072`, 64-bit word `memcpy`/`memset`/`memmove`) with **zero CRT** and **zero network imports** (`kernel32.dll` is its sole import DLL).
- The DLL exports **20** symbols:
  - `@1..@17`: All 17 standard Windows `version.dll` exports, transparently forwarded to `%SystemRoot%\System32\version.dll` via tail-jump stubs in [host/version_proxy.S](../host/version_proxy.S).
  - `@18..@20`: Dynamic chainload compatibility forwarders (`ModLoaderApi`, `ModLoaderNoticeBottom`, `ModLoaderVersion`) implemented directly in freestanding `host/host.cpp` so third-party code mods querying `<game_dir>\version.dll` via `GetProcAddress` bind seamlessly to a chainloaded third-party mod loader. Each forwarder scans loaded `[chainload]` handles (with a race-free `GetModuleHandleW` fallback across configured `[chainload]` names while a module's `LoadLibraryExW` is still in flight, and self-module/self-pointer rejection to prevent recursion), returning `nullptr` / `0.0f` / `nullptr` when no chainloaded DLL exports that symbol.

## Loader-Lock-Safe Bootstrap Flow

1. Inside `DllMain(DLL_PROCESS_ATTACH)`, the host verifies the host process basename is `dirttown.exe`, acquires a per-PID process-wide single-instance named event (`Local\DirtTownNativeModLoaderHost_<pid_hex>` via `CreateEventW` + `GetLastError() == ERROR_ALREADY_EXISTS`) so a second copy of the runtime host never double-hooks the process, and installs a 14-byte indirect jump trampoline (`FF 25 00 00 00 00 <addr>`) at the executable's PE `AddressOfEntryPoint` — avoiding `LoadLibraryW` calls under the Windows DLL loader lock.
2. When the main thread begins executing `dirttown.exe`, `dt_host_bootstrap()` runs before instruction 0 of the game:
   - Immediately restores the original 14 bytes of `AddressOfEntryPoint` and flushes the instruction cache.
   - Pre-warms all 17 `System32\version.dll` function pointers and verifies that if another `version.dll` module is already loaded (`primary != g_self_module`) and carries our host signature (`"Dirt Town Native Mod Loader runtime host"`), this secondary copy exits cleanly without touching `dt_mod_loader.log` or re-initializing plugins.
   - Opens `<game_dir>/dt_mod_loader.log` (and mirrors entries to `OutputDebugStringA`). During `dt_host_bootstrap()`, `DT_LOG_INFO` messages on the bootstrap thread accumulate in a `16 KiB` in-memory buffer and flush in a single `WriteFile` call before `post_init` and at bootstrap exit (flushing immediately on `DT_LOG_WARN`/`DT_LOG_ERROR` or buffer full); background-thread and post-bootstrap `api->log` calls flush immediately so runtime/crash logs are never lost.
   - Computes the SHA-256 of `dirttown.exe` on disk using a verified sidecar cache (`<game_dir>/.dt_exe_hash.cache`, 128-byte binary record with magic `"DTHC0001"` storing `file_size`, `last_write_time`, PE COFF `TimeDateStamp`, PE OptionalHeader `CheckSum`, head 64 KiB SHA-256, tail 64 KiB SHA-256, and full SHA-256). On startup it validates metadata, PE headers, and head/tail 64 KiB hashes (`<2 ms` cache hit); on any mismatch or missing/corrupt cache it hashes the full executable with a `1 MiB` `.bss` read buffer and atomically updates `.dt_exe_hash.cache` via `MoveFileExW` (ignoring write failure gracefully on read-only directories). Matches `7de2c857...` -> `build_id = "27184849"`, `2c00bcf7...` -> `build_id = "27140130"`, or `"unknown"` on newer/unrecognized builds. On unknown builds, pinned plugins (`allow_unknown_build = false`) are skipped cleanly with informative log messages while `allow_unknown_build = true` plugins still initialize, `post_init` callbacks still execute, and `[chainload]` DLLs still load cleanly.
   - Allocates a 128 KiB W^X near-exe trampoline slab within ±2 GiB of `exe_base` (`kMaxHooks = 512` per table, `kMaxMods = 64`, `kMaxGraphicsRows = 64`, `kMaxModSettingsSections = 32`, `kMaxJsonBytes = 65536`) so 5-byte relative `CALL`/`JMP` patches reach any plugin DLL regardless of ASLR placement, with cross-table byte-range overlap (including `patch_bytes` records) and `exe_image_size` bounds enforcement.
   - Performs dual-root native plugin discovery: scans `<game_dir>/dt_mods/<id>/mod.json` first, then `<game_dir>/mods/<id>/mod.json` (up to `64 KiB` per manifest), deduplicating by `id` (case-insensitively) so `dt_mods/` takes precedence when both exist while preserving full backwards compatibility with manual `<game_dir>/mods/<id>/` installations. Parses optional `<game_dir>/dt_mods.toml` (`[enabled]`, `[priority]`, and `[chainload]`), merges a matching in-game checkbox selection, resolves symmetric manifest `conflicts` (higher priority wins, deterministic `id` tie-break), computes fixed-point transitive `requires` pruning + priority-guided Kahn topological load order honoring soft `recommended` / `after` ordering hints (skipping cyclic or unsatisfied dependents cleanly), checks per-mod `stock_exe_sha256` / `supported_exe_sha256` / `allow_unknown_build` guards and required third-party `providers` DLLs (beside `dirttown.exe` or inside `mod_dir`, recording `DT_MOD_SKIP_MISSING_PROVIDER` if absent), gives each plugin its own persistent `DtHostApi` and exact resolved `mod_dir` path (`<game_dir>\dt_mods\<id>` or `<game_dir>\mods\<id>`), loads each enabled plugin DLL from that directory with `LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH)`, and invokes `dt_mod_init(&api)` inside a `HookTransaction`. If `dt_mod_init()` returns non-zero, all partial patches, call/jump/SDL hooks, graphics rows, mod-settings sections, registered services, and `post_init` callbacks installed by that plugin are rolled back in reverse order and any dependents requiring it are skipped cleanly.
   - `dt_host_graphics_row_trampoline` preserves volatile `xmm0..xmm5` around registered row callbacks.
   - Selects the **Settings → Graphics** tail hook per known build (`27184849`: `0x12D99E7 -> 0x130A2A0`, `row_height` at `caller_rsp + 0xC4`; `27140130`: `0x12675AE -> 0x1297860`, `row_height` at `caller_rsp + 0x50`) and falls back on unknown builds to a fail-closed `.rdata`/`.text` signature scan (`\0Mirrors\0` + unique `E8 rel32; 48 8D 0D disp32` + indirect `row_height` pointer slot) only if a plugin registers a Graphics row.
   - Locks the trampoline slab RX (W^X) and fires all registered `post_init` callbacks.
   - Optionally chainloads sibling proxy/native DLLs declared under `[chainload]` in `dt_mods.toml` (`"dt_chainload_version.dll" = true`, up to 8 validated top-level `.dll` filenames excluding `version.dll`) right after `post_init`, streaming-scanning each candidate file for `kOwnHostSignature` beforehand and refusing to `LoadLibraryExW` another copy of our own runtime host, then recording each loaded `HMODULE` for the dynamic `ModLoaderApi` / `ModLoaderNoticeBottom` / `ModLoaderVersion` forwarders and logging whenever a chainloaded module provides those third-party exports. Because `AddressOfEntryPoint` was restored in step 1 and `dt_host_ep_trampoline` ends with `jmp *dt_ep_address`, both EP-hooking third-party loaders and `DllMain`/worker-thread DLLs initialize cleanly outside the loader lock.
   - Jumps cleanly back to the restored `dirttown.exe` entry point.

## Plugin ABI v1 ([sdk/dt_mod_api.h](../sdk/dt_mod_api.h))

Every plugin exports:
```c
extern "C" __declspec(dllexport) uint32_t dt_mod_init(const DtHostApi* api);
```

Key `DtHostApi` capabilities:
- `exe_base`, `exe_image_size`, `exe_sha256`, `build_id`, `game_dir`, `mod_dir`
- `log(level, tag, message)`
- `resolve_rva(rva)` — ASLR-safe live address lookup
- `patch_bytes(rva, expected, replacement, length)` — verified small byte patch (idempotent if another plugin wrote identical bytes; cross-checked against all hook and patch tables for overlap and bounded by `kMaxHooks` returning `DT_MOD_ERR_LIMIT_REACHED`)
- `hook_call(call_site_rva, expected_target_rva, replacement_fn, out_orig_target)` — chainable 5-byte `E8 rel32` CALL or `E9 rel32` tail-JMP hook (preserving the original instruction opcode); multiple plugins hooking the same site chain cleanly
- `hook_sdl_thunk(thunk_rva, slot_rva, replacement_fn, out_orig_fn)` — chainable 7-byte indirect `48 FF 25 rel32` SDL3 dynapi thunk hook; emits a live-slot original trampoline (`mov rax, slot_addr; jmp [rax]`) that remains safe across `SDL_InitDynamicAPI` lazy table replacement
- `hook_jump(site_rva, expected, length, replacement_fn, out_continue_addr)` — mid-function 5-byte relative jump hook with explicit conflict detection (`DT_MOD_ERR_CONFLICT`)
- `register_graphics_row(callback, user_data)` — composable UI registration slot rendered at the bottom of **Settings → Graphics** so multiple mods can add Graphics controls without colliding on UI hook sites
- `register_mod_settings_section(title, callback, user_data)` (optional ABI v1 tail after `save_mod_choices`) — registers a titled live-settings section inside a native cream-paper **MOD SETTINGS** submenu accessible from both the **ESC Pause Menu** (`0x125CAEC -> 0x1307AE0` on `27184849`; `0x11F17FC -> 0x12950A0` on `27140130`) and the **Main Menu** (`0x128F9CB -> 0x17E1D00` on `27184849`; `0x121D922 -> 0x176E9C0` on `27140130`, chaining cleanly alongside In-game Mod Control's **MODS** button). Uses deterministic cursor-measured section pagination (`pack_mod_settings_pages`) with a compact `Prev` / `Page X / Y` / `Next` pager bar when >1 page so every registered section and the `Close` button always stay visible inside the `unit * 46.0f` modal constraint, foreground-gated (`GetForegroundWindow` via dynamic `user32.dll` lookup) rising-edge `ESC` closing that does not touch `GetAsyncKeyState` while closed, and explicit warning logging when skipped on unknown builds.
- `register_service(name, version, service_ptr)` / `query_service(name, min_version, out_version)` (optional ABI v1 tail after `register_mod_settings_section`, capacity 32) — transactional inter-mod service registry allowing framework plugins (`engine-sounds`, `vehicle-framework`) to expose versioned C vtables to dependent mods while preserving `dt_mod_init`-only PE exports; rolled back cleanly if `dt_mod_init()` fails.
- `register_post_init(callback, user_data)` (optional ABI v1 tail after `query_service`, capacity 32) — registers a callback invoked once after every enabled plugin has finished `dt_mod_init()` and trampoline memory is locked RX (W^X), letting service consumers bind providers regardless of load order; rolled back if `dt_mod_init()` fails.
- `read_mod_status(index, out_status)` / `save_mod_choices_ex(enabled, count, detail_out, detail_cap)` / `is_mod_settings_open()` / `set_mod_settings_open(open)` (optional ABI v1 tail after `register_post_init`, check `DT_HOST_HAS_FIELD`) — exposes full per-mod runtime state (`DtModStatus`: `id`, `name`, `enabled`, `loaded`, `skip_reason` from `DtModSkipReason` including `DT_MOD_SKIP_MISSING_PROVIDER = 7`, `detail`, `requires_csv`, `conflicts_csv`), saves mod choices while returning named conflict/dependency error messages in `detail_out` (and unlinking `dt_mods.ingame.toml.tmp` on failure), and lets in-game mod menus query/close the native **MOD SETTINGS** modal to prevent overlap.

The ABI v1 optional tail exposes `read_mod_choice(index, out)`, `save_mod_choices(enabled, count)`,
`read_mod_status(index, out_status)`, and `save_mod_choices_ex(enabled, count, detail_out, detail_cap)`.
Check `struct_size` / `DT_HOST_HAS_FIELD` before using these callbacks.
The host owns the installed mod list and validates the complete checkbox selection
against symmetric manifest conflicts (`DT_MOD_ERR_CONFLICT = 4`) and missing required
dependencies (`DT_MOD_ERR_MISSING_REQUIREMENT = 9`). The saved selection lives in `dt_mods.ingame.toml` and
is linked to the SHA-256 of the desktop configuration (if `dt_mods.toml` could not be read at startup,
in-game choice saving fails safely with `DT_MOD_ERR_STALE_CONFIGURATION` instead of writing an empty hash).
This keeps priorities and manual configuration intact and prevents an older running game from replacing
choices from a newer desktop deployment. Native hooks are installed during game
startup, so saved checkbox changes take effect on the next launch.

## Platform Notes

- **Windows**: `version.dll` beside `dirttown.exe` loads automatically via standard Windows DLL search order.
- **Linux / Steam Deck (Proton)**: Set Dirt Town's Steam Launch Options once to:
  ```
  WINEDLLOVERRIDES="version=n,b" %command%
  ```
  so Wine/Proton prefers the local `version.dll` proxy over its builtin stub.

## Nexus manual distribution

The GitHub release supplies the desktop manager and its importable packages.
Nexus uses one Runtime Only download and one manual-install ZIP per plugin.
Players put the runtime DLL next to `dirttown.exe` once, then copy the included
`mods/<id>/` folders into the game. Plugins are enabled by default unless a
saved selection disables them. In-game Mod Control provides the MODS/F6 menu
for changing the selection on the next launch. The desktop ZIP remains an option
for players using GitHub Releases.

DLSS and FSR each declare the other as a conflict. Install only one of them
for a manual setup. The menu rejects conflicting checkbox selections when
saving changes. A fresh manual installation starts enabled, so the page and
ZIP instructions tell players to remove the previous upscaler before
launching with a replacement. Vendor DLLs are supplied locally.

## Verification

- `tests/test_host_and_verify.py` compiles and runs [host/tests/test_host_core.cpp](../host/tests/test_host_core.cpp) under ASan+UBSan (covering FIPS SHA-256 vectors + `.dt_exe_hash.cache` PE extraction, serialization, every-field invalidation, and corrupt-cache rejection; JSON parsing up to `64 KiB`; dual-root `dt_mods/` + `mods/` deduplication and resolved path formatting; unknown-build survival for `allow_unknown_build` plugins and `post_init` callbacks; chainload list validation and race-free forwarder resolution; topological load ordering with `recommended`/`after` hints; cycle/conflict elimination; `read_mod_status` + required `providers` checks (`DT_MOD_SKIP_MISSING_PROVIDER`); `MISSING_REQUIREMENT` vs `CONFLICT` validation + `save_mod_choices_ex` named error messages; cross-table hook + `patch_bytes` overlap rejection; deterministic `MOD SETTINGS` section pagination; and transactional rollback) and builds `version.dll` from source via `host/build.py` (`-Wframe-larger-than=3072`), asserting `kernel32.dll`-only static imports and all 20 exports (`17` Windows `version.dll` exports `@1..@17` plus `ModLoaderApi @18`, `ModLoaderNoticeBottom @19`, `ModLoaderVersion @20`).
- Live offscreen Steam Proton RTX 2080 Ti full-modded verification confirmed `version.dll` v0.4.2 loading all 9 active plugins simultaneously (`core-optimizations`, `materials`, `multiplayer-optimizations`, `dlss`, `ingame-control`, `resolution-picker`, `outlines`, `tow-optimization`, `qh400-helicopter`: `call=129/512`, `jump=49/512`, `sdl=17/512`, `gfx_rows=4/64`, `mod_settings=3`) with zero errors against unmodified Build `27184849` `dirttown.exe`.
- On Steam Proton with an RTX 2080 Ti, the optional plugin opened the checkbox panel
  from the title-screen MODS button and F6. Applying choices enabled Resolution
  Picker and disabled Outline Toggle on restart. Disabling the menu plugin removed
  the MODS button and F6 panel on the following launch. The Steam executable
  matched its pinned SHA-256 throughout.
- A separate manual-install test on Steam Proton copied the runtime and files
  for three plugins into a stock build `27140130` fixture without a desktop
  deployment or `dt_mods.toml`. F6 saved a disabled Outline Toggle choice. On
  restart the runtime skipped Outline Toggle and kept In-game Mod Control and
  Resolution Picker active. All stock file checksums matched after the test.
- The six Nexus layouts extracted to independent mod folders, kept the tested
  DLLs and manifests byte-identical, and reproduced the same archive hashes.
