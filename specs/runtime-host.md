# Runtime Plugin Host & SDK (`version.dll`, ABI v1)

## Status & Scope

- **Version**: `0.7.9`
- Build identity comes from [the generated SDK table](../sdk/dt_stock_builds.h). Each plugin selects its own validated layout. An explicit boolean `allow_unknown_build` allows runtime discovery or a service-only client to proceed through the remaining startup checks. It supplies no hook addresses.
- The runtime reads up to 4095 bytes of supported digests per plugin. Duplicate build-field keys, malformed digests, invalid opt-ins and oversized arrays reject that manifest and log a warning. An unsupported plugin reports the running build and an update or branch change as the next step.
- Staging 5 [27700264](../loader/stock-files-27700264.sha256) uses game commit `d92831bb5c11`. Full verification checks 139 files. The runtime and all 20 audited native plugins have build-specific profiles and standard Win64 PE metadata. On `27700264`, engine `std::vector` layouts retain `{data, size, cap}` (`vec_size_abi`), `World` sub-blocks sit behind heap pointers (`0x910` grade, `0xDF58` hold pairs, `0xDF60` chains, `0xE018` credits, `0x14A38` tool owners and floor heights), and the graphics hook reads row height indirectly through caller stack offset `0x178` with RBX checked.
- Staging 4 [27634278](../loader/stock-files-27634278.sha256) uses game commit `778e4f870e24`. Full verification checks 139 files. The runtime and all 20 audited native plugins have build-specific profiles and standard Win64 PE metadata. On `27634278`, engine `std::vector` layouts retain `{data, size, cap}` (`vec_size_abi`), several `World` sub-blocks moved behind heap pointers (`0x950` grade, `0xDF98` hold pairs, `0xDFA0` chains, `0xE058` credits), and the graphics hook reads row height indirectly through caller stack offset `0x188` with RBX checked.
- Staging 4 [27601761](../loader/stock-files-27601761.sha256) uses game commit `c0b48cb517ec`. Full verification checks 139 files. The runtime and all 20 audited native plugins have build-specific profiles and standard Win64 PE metadata. On `27601761`, engine `std::vector` layouts switched to `{data, size, cap}` (`vec_size_abi`), and the graphics hook reads row height indirectly through caller stack offset `0x188` with RBX checked.
- Public and Staging 3 [27535554](../loader/stock-files-27535554.sha256) share game commit `8bc760ee0dcf` and 139 stock files. The verified native profiles cover 8 entries (built-in host menu plus Asset Overlay, Flowing Water, Outlines, Visual Overhaul, standalone Materials and Heavy Shaders, and the legacy In-Game Control menu). Other plugins retain their earlier build restrictions on `27535554`.
- Staging 3 [27489676](../loader/stock-files-27489676.sha256) uses game commit `6b14b4017d86`. Full verification checks 139 files. The runtime and all 20 native plugin builders have build-specific profiles and standard Win64 PE metadata.
- Staging 3 [27427751](../loader/stock-files-27427751.sha256) uses game commit `a6b08be93651`. Full verification checks 139 files. The runtime and all 19 downloadable native plugins (17 bundled + 2 standalone graphics alternatives) have build-specific profiles.
- Staging 3 [27397682](../loader/stock-files-27397682.sha256) uses game commit `2d4db417ddf2`. Full verification checks 139 files. The runtime and all 17 bundled native plugins have build-specific profiles.
- On 27535554 the graphics hook checks RBX and reads the row height through the pointer at caller stack offset `0x188`.
- Builds 27489676, 27427751, 27397682, and 27366926 pass the Graphics settings pointer in RBX at the tail call. The runtime validates the register before installing a graphics row.
- Public [27366926](../loader/stock-files-27366926.sha256) uses game commit `25c710534b58`. The loader verifies 139 stock files. The runtime and all 17 bundled native plugins have build-specific profiles. (`DT_HOST_API_VERSION = 1`)
- **Owning sources**: [sdk/dt_mod_api.h](../sdk/dt_mod_api.h), [host/host_core.h](../host/host_core.h), [host/host_mods_menu.h](../host/host_mods_menu.h), [host/host.cpp](../host/host.cpp), [host/version_proxy.S](../host/version_proxy.S), [host/sha256.h](../host/sha256.h), [host/version.def](../host/version.def), [host/kernel32.def](../host/kernel32.def), [host/build.py](../host/build.py), [host/tests/test_host_core.cpp](../host/tests/test_host_core.cpp).
- **Purpose**: Provide a single lightweight DLL-proxy runtime host owned by Dirt Town Native Mod Loader so stock `dirttown.exe` is never modified on disk, any number of independent native plugins (`dt_mods/<id>/*.dll` or `mods/<id>/*.dll`) can load and compose cleanly at startup, and chainloaded third-party `version.dll` loaders retain full compatibility.

## Why `version.dll`

- `dirttown.exe` imports `VERSION.dll` directly (`GetFileVersionInfoA`, `GetFileVersionInfoSizeA`, `VerQueryValueA`), and `version.dll` is not a Windows `KnownDLL`.
- The compiled `version.dll` is freestanding Win64 C++20/x86-64 (`-Wframe-larger-than=3072`, 64-bit word `memcpy`/`memset`/`memmove`) with **zero CRT**, **zero debug-output imports** (`OutputDebugStringA` is not imported), and **zero network imports** (`kernel32.dll` is its sole import DLL).
- Persistent multi-kilobyte host tables live in a single `VirtualAlloc`-allocated `HostHeapState` initialized during Phase 1 bootstrap, and transient startup/hashing/discovery buffers use scoped `VirtualAlloc`/`VirtualFree` allocations. This keeps `.data` `VirtualSize` under 64 KiB and `SizeOfImage / FileSize` well below `2.0x`.
- Both `host/build.py` and all 20 `mods/*/build.py` scripts link standard Win64 PE metadata via [scripts/pe_metadata.py](../scripts/pe_metadata.py): a zero-SDK `llvm-rc` `VS_VERSION_INFO` `.rsrc` resource (`CompanyName = "Small Loop Works"`, `ProductName = "Dirt Town Universal Mod Loader"`), `/release` valid PE CheckSum, deterministic contemporary `/timestamp` (honoring `SOURCE_DATE_EPOCH`), and `/version:<maj>.<min>`, without `/cetcompat` so runtime hooking remains safe on Windows 11 CET systems.
- The DLL exports **21** symbols:
  - `@1..@17`: All 17 standard Windows `version.dll` exports, transparently forwarded to `%SystemRoot%\System32\version.dll` via tail-jump stubs in [host/version_proxy.S](../host/version_proxy.S).
  - `@18..@21`: Dynamic chainload compatibility forwarders (`ModLoaderApi`, `ModLoaderNoticeBottom`, `ModLoaderVersion`, `ModLoaderMachineDisplay`) implemented directly in freestanding `host/host.cpp` so third-party code mods querying `<game_dir>\version.dll` via `GetProcAddress` bind seamlessly to a chainloaded third-party mod loader. Each forwarder scans loaded `[chainload]` handles (with a race-free `GetModuleHandleW` fallback across configured `[chainload]` names while a module's `LoadLibraryExW` is still in flight, and self-module/self-pointer rejection to prevent recursion), returning `nullptr` / `0.0f` / `nullptr` / `0` when no chainloaded DLL exports that symbol. During `LoadLibraryExW` of a native `mod.json` plugin on the bootstrap thread (`g_native_load_tid == current_win64_tid()`), `ModLoaderApi` temporarily returns `nullptr` so dual-ABI plugins bind cleanly via `dt_mod_init()` and participate in `DtHostApi` hook chaining/rollback while third-party loader worker threads continue receiving the forwarded `ModLoaderApi`.

## Loader-Lock-Safe Bootstrap Flow

1. Inside `DllMain(DLL_PROCESS_ATTACH)`, the host verifies the host process basename is `dirttown.exe`, acquires a per-PID process-wide single-instance named event (`Local\DirtTownNativeModLoaderHost_<pid_hex>` via `CreateEventW` + `GetLastError() == ERROR_ALREADY_EXISTS`) so a second copy of the runtime host never double-hooks the process, and installs a 14-byte indirect jump trampoline (`FF 25 00 00 00 00 <addr>`) at the executable's PE `AddressOfEntryPoint` — avoiding `LoadLibraryW` calls under the Windows DLL loader lock.
2. When the main thread begins executing `dirttown.exe`, two-stage EntryPoint bootstrap runs before instruction 0 of the game:
   - **Phase 1 (`dt_host_bootstrap_phase1`)**:
     - Pre-warms all 17 `System32\version.dll` function pointers and verifies that if another `version.dll` module is already loaded (`primary != g_self_module`) and carries our host signature (`"Dirt Town Native Mod Loader runtime host"`), this secondary copy restores `AddressOfEntryPoint` and exits cleanly without touching `dt_mod_loader.log` or re-initializing plugins.
     - Opens `<game_dir>/dt_mod_loader.log` (`WriteFile`-only logging, without `OutputDebugStringA`), extracts the read-only 12-hex embedded build commit ID from `.rdata` (`extract_embedded_commit_id()`, e.g. `6b14b4017d86` on Staging 3 `27489676`, `48a77946f76f` on Staging `27267753`, `9b728dc85f75` on `27184849`), and computes the SHA-256 of `dirttown.exe` on disk using the verified sidecar cache (`<game_dir>/.dt_exe_hash.cache`, `<2 ms` cache hit), logging `SHA-256`, `build`, and `commit`.
     - Parses optional `<game_dir>/dt_mods.toml` `[chainload]` (`"foo.dll" = true`, `"foo.dll" = false` explicit veto, and `auto_discover = true|false`), optional opt-in `[chainload_mods_dir]` (`"foo.dll" = "dt_loader_mods/foo"` safe relative directory under `<game_dir>`, rejecting `mods`/`dt_mods`/`dt_overlays`/traversal/drive letters/device names), and `[ui]` (`mods_menu = true|false`, `hotkey = "auto"|"f6"|"f7"|"f8"|"none"`, `suppress_trust_warning = true|false`), applies base-hash-matched `<game_dir>/dt_mods.ingame.toml` `[chainload]` and `[ui]` overrides **before** auto-discovery (preserving desktop `[chainload_mods_dir]`), and deterministically auto-discovers standalone `<game_dir>/dt_chainload_*.dll` drop-in files (case-insensitive sorted, honoring explicit `= false` vetoes and up to 16 active slots while tracking up to 32 discovered/configured/disabled/failed entries for the in-game `Chainload` tab, streaming-scanning every candidate for `kOwnHostSignature` and refusing to load another copy of our own runtime host).
     - When no `[chainload]` DLLs are active, immediately restores `AddressOfEntryPoint` and falls directly into Phase 2.
     - When one or more `[chainload]` DLLs are active, writes a 14-byte jump to `dt_host_ep_phase2_trampoline` at `AddressOfEntryPoint` and pre-chainloads all configured/auto-discovered sibling DLLs **first** on 100% pristine `dirttown.exe` `.text` memory (logging all 4 forwarded exports: `ModLoaderApi`, `ModLoaderNoticeBottom`, `ModLoaderVersion`, `ModLoaderMachineDisplay`). When a chainloaded DLL has an opt-in `[chainload_mods_dir]` entry, Phase 1 ensures its relative target directory exists and runs bounds-checked PE32+ Import Address Table (IAT) patching (`patch_pe64_iat_for_vfs`) strictly on that foreign DLL (zero `dirttown.exe` or system-DLL patching; zero RWX memory via 16 pure-RX templated slot thunks) across 28 Win32 file/directory/DLL APIs (`CreateFileW/A/2`, `FindFirstFile[Ex]W/A`, `GetFileAttributes[Ex]W/A`, `CreateDirectoryW/A`, `RemoveDirectoryW/A`, `DeleteFileW/A`, `MoveFile[Ex]W/A`, `CopyFile[2]W/A`, `LoadLibrary[Ex]W/A` imported from `kernel32.dll`, `kernelbase.dll`, `api-ms-win-core-file-*`, or `api-ms-win-core-libraryloader-*`). Each slot rewrites `<game_dir>\mods[\...]`, `\\?\<game_dir>\mods[\...]`, `\\?\UNC\...\mods[\...]`, and relative `[.\]*mods[\...]` to the slot's isolated folder and recursively IAT-patches child DLLs loaded from that folder via `LoadLibrary*`. Unconfigured chainloaded DLLs remain untouched black boxes; DLLs exporting `ModLoaderApi` emit a diagnostic warning because `DllMain`-sync loaders scan `mods/` before post-load IAT patching completes. If any chainloaded DLL installed its own PE EntryPoint hook (modifying `AddressOfEntryPoint`), Phase 1 returns `1` so `dt_host_ep_trampoline` bounces through `dt_ep_address` — executing the third-party loader's EP hook(s) (with IAT `mods/` isolation already active) on pristine `.text`, which then restore `dt_host_ep_phase2_trampoline` and transfer control back into Phase 2.
   - **Phase 2 (`dt_host_bootstrap_phase2`)**:
     - Immediately restores the original 14 bytes of `AddressOfEntryPoint` and flushes the instruction cache.
     - Allocates the 256 KiB W^X near-exe trampoline slab (`kMaxHooks = 1024`, `kMaxMods = 256`, `kConfigCapacity = 64 KiB`), discovers native plugins in `<game_dir>/dt_mods/<id>/mod.json` then `<game_dir>/mods/<id>/mod.json` (performing read-only detection of loose unextracted `*.zip` files directly inside either root and skipping superseded legacy `ingame-control` plugins when `[ui] mods_menu = true`), installs the shared host UI hooks cleanly on verified known builds (`27290801`, `27267753`, `27184849`, `27140130`) whenever `[ui] mods_menu = true` (even with 0 plugins or 0 `MOD SETTINGS` sections; logging a single `DT_LOG_WARN` on unknown builds while keeping plugins and chainloading active), applies `dt_mods.toml` `[enabled]`/`[priority]` and `dt_mods.ingame.toml`, resolves conflicts/dependencies/topological order, wraps `LoadLibraryExW` with `g_native_load_tid`, invokes `dt_mod_init(&api)` inside a `HookTransaction`, locks the trampoline slab RX (W^X), initializes the built-in **MODS** panel with its resolved hotkey, fires `post_init` callbacks, flushes `dt_mod_loader.log`, and jumps cleanly to the restored `dirttown.exe` entry point.

### Avatar crash checks

On 27267753, 27290801 and 27314317 the host checks for known QH-400, Vehicle
Framework and RIDGE 10 DLLs with incompatible avatar or terrain access
before loading a native plugin. File size only selects a possible match.
An exact SHA-256 match skips the plugin and records an update message.
Hard dependents still require a successfully initialized provider.

On all builds the host checks the Resolution Picker file under Nexus
review before native initialization, including renamed copies. Size
alone never excludes a plugin. The loader's [compatibility checks](mod-loader.md)
use the same digest.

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
- `hook_call(call_site_rva, expected_target_rva, replacement_fn, out_orig_target)` — chainable 5-byte `E8 rel32` CALL or `E9 rel32` tail-JMP hook (preserving the original instruction opcode); multiple plugins hooking the same site chain cleanly. When a pre-chainloaded third-party loader already patched `call_site_rva` on a verified known build (`27290801` / `27267753` / `27184849` / `27140130`), `hook_call` verifies fail-closed that the stock 5 bytes on disk at `call_site_rva` match `(opcode, expected_target_rva)` and that the live target is committed executable memory outside our trampoline slab, then chains `*out_orig_target` onto the live third-party detour (with transactional rollback restoring the exact external stub bytes).
- `hook_sdl_thunk(thunk_rva, slot_rva, replacement_fn, out_orig_fn)` — chainable 7-byte indirect `48 FF 25 rel32` SDL3 dynapi thunk hook; emits a live-slot original trampoline (`mov rax, slot_addr; jmp [rax]`) that remains safe across `SDL_InitDynamicAPI` lazy table replacement
- `hook_jump(site_rva, expected, length, replacement_fn, out_continue_addr)` — mid-function 5-byte relative jump hook with explicit conflict detection (`DT_MOD_ERR_CONFLICT`)
- `register_graphics_row(callback, user_data)` — composable UI registration slot rendered at the bottom of **Settings → Graphics** so multiple mods can add Graphics controls without colliding on UI hook sites. Uses `dt_host_graphics_row_trampoline` (`RSI = settings_ptr`) on `27184849` / `27140130` and `dt_host_graphics_row_trampoline_rbx` (`RBX = settings_ptr`, direct row height `0xBC`) on Staging `27290801` (`0x1265017 -> 0x128EE50`) and `27267753` (`0x1222C57 -> 0x124E650`); unknown-build `scan_graphics_tail_hook()` also classifies the preceding 3-byte `movl %eax, disp8(%rsi|%rbx)` instruction fail-closed via `detect_graphics_settings_reg()` before selecting the safe trampoline.
- `register_mod_settings_section(title, callback, user_data)` (optional ABI v1 tail after `save_mod_choices`) — registers a titled live-settings section inside a native cream-paper **MOD SETTINGS** submenu accessible from both the **ESC Pause Menu** (`0x11FA724 -> 0x128C660` on `27290801`; `0x11BE564 -> 0x124BE60` on `27267753`; `0x125CAEC -> 0x1307AE0` on `27184849`; `0x11F17FC -> 0x12950A0` on `27140130`) and the **Main Menu** (`0x12257A9 -> 0x175A600` on `27290801`; `0x11E564E -> 0x171B080` on `27267753`), where **NATIVE MODS** appears alongside the stock `mods` button on both Staging builds. Public and Legacy use their existing title-screen hooks (`0x128F9CB -> 0x17E1D00` on `27184849`; `0x121D922 -> 0x176E9C0` on `27140130`, chaining cleanly alongside In-game Mod Control's **MODS** button). Uses deterministic cursor-measured section pagination (`pack_mod_settings_pages`) with a compact `Prev` / `Page X / Y` / `Next` pager bar when >1 page so every registered section and the `Close` button always stay visible inside the `unit * 46.0f` modal constraint, foreground-gated (`GetForegroundWindow` via dynamic `user32.dll` lookup) rising-edge `ESC` closing that does not touch `GetAsyncKeyState` while closed, and explicit warning logging when skipped on unknown builds.
- `register_service(name, version, service_ptr)` / `query_service(name, min_version, out_version)` (optional ABI v1 tail after `register_mod_settings_section`, capacity 64) — transactional inter-mod service registry allowing framework plugins (`engine-sounds`, `vehicle-framework`) to expose versioned C vtables to dependent mods while preserving `dt_mod_init`-only PE exports; rolled back cleanly if `dt_mod_init()` fails.
- `register_post_init(callback, user_data)` (optional ABI v1 tail after `query_service`, capacity 256) — registers a callback invoked once after every enabled plugin has finished `dt_mod_init()` and trampoline memory is locked RX (W^X), letting service consumers bind providers regardless of load order; rolled back if `dt_mod_init()` fails.
- `read_mod_status(index, out_status)` / `save_mod_choices_ex(enabled, count, detail_out, detail_cap)` / `is_mod_settings_open()` / `set_mod_settings_open(open)` (optional ABI v1 tail after `register_post_init`, check `DT_HOST_HAS_FIELD`) — exposes full per-mod runtime state (`DtModStatus`: `id`, `name`, `enabled`, `loaded`, `skip_reason` from `DtModSkipReason` including `DT_MOD_SKIP_MISSING_PROVIDER = 7`, `detail`, `requires_csv`, `conflicts_csv`), saves mod choices while returning named conflict/dependency error messages in `detail_out` (and unlinking `dt_mods.ingame.toml.tmp` on failure), and lets in-game mod menus query/close the native **MOD SETTINGS** modal to prevent overlap.
- `translate_ui_render_call` is an optional lookup at the end of ABI v1. Check `DT_HOST_HAS_FIELD` before using it. Supply a known source executable SHA-256, caller RVA and original target for one of the four verified UI render calls. The host returns the corresponding caller and target for the running build. Unknown builds, mismatches and ambiguous roles fail with cleared outputs. RIDGE 10 checks the translation against its own table before installation. Older hosts use the plugin table alone. This lookup cannot authorize a DLL or patch a call. Build restrictions and the normal transactional call check still apply.
- `exe_commit_id` / `find_pattern(section_name, bytes, mask, length, out_rva)` / `find_rdata_string_xref(ascii_literal, out_ins_rva, out_str_rva)` (optional ABI v1 tail after `set_mod_settings_open`, check `DT_HOST_HAS_FIELD`) — exposes the read-only 12-hex embedded build commit ID (`""` if absent) and fail-closed unique-match PE section AOB (`mask == NULL` for exact bytes; `mask[i] == 0` wildcard) and `.rdata` NUL-terminated string + `.text` RIP-relative `LEA` (`48 8D ?? disp32` / `4C 8D ?? disp32`) xref scanners (`DT_MOD_OK` iff exactly 1 match, `DT_MOD_ERR_BYTES_MISMATCH` on 0, `DT_MOD_ERR_CONFLICT` on >=2).

The ABI v1 optional tail exposes `read_mod_choice(index, out)`, `save_mod_choices(enabled, count)`,
`read_mod_status(index, out_status)`, and `save_mod_choices_ex(enabled, count, detail_out, detail_cap)`.
Check `struct_size` / `DT_HOST_HAS_FIELD` before using these callbacks.
The host owns the installed mod list and validates the complete checkbox selection
against symmetric manifest conflicts (`DT_MOD_ERR_CONFLICT = 4`) and missing required
dependencies (`DT_MOD_ERR_MISSING_REQUIREMENT = 9`). A `requires_versions` minimum
is evaluated on the corresponding hard dependency during planning, in-game
selection validation and initialization. A provider with an absent or
unparseable version cannot satisfy a minimum. The manifest field does not
change the `DtHostApi` ABI. [Manifest version rules](mod-loader.md#versioned-dependencies)

A `requires_services` declaration names a hard dependency and a minimum
service version. Planning uses the dependency's `provides_services` metadata.
Before loading the dependent DLL, the host requires the matching service from
that provider's successful initialization transaction. `register_service` runs
on the thread executing `dt_mod_init`. The host records the provider internally
and discards its registrations if initialization rolls back. The existing ABI
still exposes global name and version lookup with `query_service`.
[Manifest service rules](mod-loader.md#native-service-requirements)

The saved selection lives in `dt_mods.ingame.toml`
(both `[enabled]` and optional `[chainload]` overrides) and is linked to the SHA-256 of the desktop
configuration (if `dt_mods.toml` could not be read at startup, in-game choice saving fails safely with
`DT_MOD_ERR_STALE_CONFIGURATION` instead of writing an empty hash).
This keeps priorities and manual configuration intact and prevents an older running game from replacing
choices from a newer desktop deployment. Native hooks and chainloads are installed during game
startup, so saved checkbox changes take effect on the next launch.

## Built-in MODS Menu & Standalone Loader Controls ([host/host_mods_menu.h](../host/host_mods_menu.h))

- **Unified UI Hooks & Mutual Exclusivity**: The built-in **MODS** panel and native **MOD SETTINGS** submenu share a single set of 6 UI call hooks (`render_sites[0..3]` respecting `should_hook_mod_settings_render_site()` to preserve `dirttown-vr.dll`'s site-1 caller check, `title_site`, and `pause_end_card_site`). Hooks are never installed twice, and opening either modal automatically closes the other.
- **`[ui]` Configuration & Conflict-Free Hotkey**: Optional `[ui]` keys in `dt_mods.toml` control built-in UI behavior:
  - `mods_menu = true | false` (default `true`): When `true`, `version.dll` provides **UNIVERSAL MODS** on newer title screens and **MODS** on older title screens and in the pause menu plus the toggle hotkey, and supersedes legacy `dt_mods/ingame-control/` / `mods/ingame-control/` plugins via `should_skip_superseded_plugin()` (logged at `DT_LOG_INFO`) to avoid duplicate **MODS** buttons or a self-uncheck trap. When `false`, built-in **MODS** hooks are omitted unless a plugin registers `MOD SETTINGS`, and legacy `ingame-control` plugins load normally with full ABI v1 compatibility.
  - `hotkey = "auto" | "f6" | "f7" | "f8" | "none"` (default `"auto"`): In `auto` mode, `resolve_mods_menu_hotkey_vk()` selects **`F8`** (`0x77`) whenever any third-party chainload DLL loaded successfully (avoiding collisions with community loaders that bind `F6`/`F10`, `Insert`/`F7`/`F5`, or `Insert`) and **`F6`** (`0x75`) when running standalone; `"none"` disables the keyboard shortcut (buttons only). The resolved hotkey is logged at startup and shown in the MODS panel hint bar.
  - `suppress_trust_warning = true | false` (default `false`): Suppresses the non-blocking amber trust notice banner and `Off -> On` status-bar reminder inside the in-game `Chainload` tab (also toggled via the in-game `"Don't warn again"` checkbox and persisted under `[ui]` in `dt_mods.ingame.toml`).
- **Multiplayer Badges, Co-op Loadout Summary & Filtering**: `parse_plugin_manifest()` parses `"multiplayer"` (`{"scope", "note"}` or string shorthand, normalizing legacy `host_only`/`host_or_all`/`may_desync` to `AllPlayers` and `unsynced` to `SoloOnly`). Each mod row shows a calm MP badge (`Client`, `All Players`, `Solo`) alongside its live runtime status badge, a compact **Co-op Loadout** bar summarizes the live draft selection (`AllPlayers > SoloOnly > ClientOnly > Unknown`), and a **Filter** cycle button (`All` / `Client` / `All Players` / `Solo` / `Issues`) filters visible rows without mutating checkboxes of hidden mods.
- **One-Click `Fix Deps`**: When any checked mod has an installed unchecked dependency, the **Fix Deps** button calls `resolve_missing_dependencies()` to compute the transitive `requires` closure on a temporary copy, atomically verifying zero symmetric conflicts and zero uninstalled dependencies before updating the draft selection.
- **Interactive `Chainload` Tab & Non-Blocking Trust Notice**: Switches between `Mods` and `Chainload`, listing every auto-discovered `dt_chainload_*.dll` and configured `[chainload]` sibling DLL with its live status (`Loaded`, `Disabled`, `Failed`), an optional `IAT` pill and `IAT mods/ -> <rel_dir>` detail line when opt-in `[chainload_mods_dir]` virtualization is active, and a checkbox saved to `[chainload]` in `dt_mods.ingame.toml` (loaded in Phase 1 before `auto_discover_chainload_dlls()`). Manual `dt_chainload_*.dll` drop-ins continue loading on boot without any blocking gate; inside the `Chainload` tab, an amber trust notice banner with a persisted `"Don't warn again"` checkbox and an amber `Off -> On` status-bar reminder inform players that third-party DLLs run with full system access.
- **`No Provider` Guidance & Unextracted ZIP Warning**: Plugins skipped with `SkipReason::MissingProvider` display a distinct **`No Provider`** badge and actionable detail (`Place <filename> beside dirttown.exe`) in `UNIVERSAL MODS`, and the host also registers a read-only setup notice in **MOD SETTINGS** (plus a read-only **Settings → Graphics** row for upscaler plugins such as `dlss` / `fsr`) showing the missing provider filename and placement path so players see clear setup instructions even when a plugin could not initialize. During Phase 2 discovery, read-only `FindFirstFileExW` scanning counts loose `*.zip` files directly inside `dt_mods/` or `mods/` (`g_unextracted_zip_count`, never opening or executing ZIPs) and displays a warning in `dt_mod_loader.log` and the MODS panel banner.
- **One-Click `Export Diag` (`dt_diagnostics.txt`)**: Formats a bounded, privacy-scrubbed diagnostics report via `format_diagnostics_report()` (host version, build ID, `dirttown.exe` SHA-256, embedded 12-hex `exe_commit_id`, active hotkey, hook/service counts, Co-op summary, chainload entries and states including relative `iat_mods_dir` / `iat_slots` when active, unextracted ZIP count, and per-plugin ID, root, MP scope, enabled/loaded/skip status, requires, conflicts, and missing provider — strictly scrubbing filesystem paths, drive letters, usernames, and Steam account IDs) and writes `<game_dir>/dt_diagnostics.txt` atomically (`dt_diagnostics.txt.tmp` -> `MoveFileExW`).

### Mod Settings usability

The host ties MOD SETTINGS and MODS opened during Pause to the stock
pause footer. On gameplay render site 1, the first frame without that
footer closes the panel before drawing, even when a short Escape tap falls
between key polls. Loading and transition sites 0 and 2 and title site 3
also end a pause-owned panel. Closing MODS discards unsaved choices.
Opening from the title screen, a gameplay hotkey or the settings API
outside Pause does not require a footer.

Mod Settings groups each mod under a paper header and keeps section content
above the pager and Close button. Pagination uses the available display
height. Before all registered sections have been measured the footer shows
only the current page number. It adds the total once all heights are known.
Vehicle Framework presents controls and audio in distinct rows, and
the QH-400 auto-spawn explanation has its own line.

The Mods and Chainload detail boxes reserve a fixed height for wrapped text
so hovering entries does not move their controls. The newer Public and Staging title screens
use **Universal Mods** for the loader button alongside the game's built-in
Mods button.

Paper buttons pass a zero extra-width adjustment on Staging builds
`27267753`, `27290801` and `27314317`. Public `27184849` and Legacy `27140130` use
the five-argument call.

- [ ] Verify the controls and footer at small game window sizes from both the
  main menu and pause menu. Check that the label fits and opens Universal Mods,
  and that the pager and Close button stay in place when hovering varied notes.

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
saved selection disables them. The built-in MODS menu is now built directly into
`version.dll` (`Runtime Only`) — accessible from the Main Menu, ESC Pause Menu,
or F6 (auto-F8 with chainload) — for changing mod and chainload selections for
the next launch without requiring a separate menu plugin. The desktop ZIP remains
an option for players using GitHub Releases.

DLSS and FSR each declare the other as a conflict. Install only one of them
for a manual setup. The menu rejects conflicting checkbox selections when
saving changes. A fresh manual installation starts enabled, so the page and
ZIP instructions tell players to remove the previous upscaler before
launching with a replacement. Vendor DLLs are supplied locally.

## Crash follow-up

- [ ] **Reproduce and resolve the three `crash_local` reports.** Use a copied
  profile and matching game builds to check each failure separately.
  - On Public `27184849`, leave a loaded site with custom vehicles and check
    whether Vehicle Framework destroys Jolt bodies after physics teardown.
  - On Public `27184849`, load Flower Hill and compare D3D12 graphics pipeline
    creation with Core Optimizations' async PSO compiler enabled and disabled.
  - On Staging `27290801`, resume a copied Flower Hill save containing
    custom vehicles and verify that Vehicle Framework and QH-400 restore and
    run. Check RIDGE 10 deployment and terrain probes during flight.
    The three plugins supply the 16-byte normal output required by all three
    Staging builds. Public and Legacy use the height-only call.

## Third-party startup verification

The Chainload tab reports `Loaded` when `LoadLibraryExW` succeeds.
The host also records the available forwarded exports. DTML's own log
reports its game build, initialization and package discovery.

- [ ] **Verify the DTML initialization and mod discovery sequence.** With
  DTML `2.4.0` on `27290801`, check DLL load, which exports forward,
  a fresh DTML log for the correct executable, and a working
  DTML-owned F10 or code mod feature. Compare the supported upstream
  standalone setup before adding Asset and TOML Overlay or Vehicle
  Framework. Check for duplicate initialization, overlapping file-read or
  station hooks and failures to bind DTML's code API. Expose the Windows
  load error for a failed DLL and enough detail to tell a mapped DLL
  from a functioning provider.
  [Desktop compatibility cases](mod-loader.md#dtml-and-community-mod-compatibility)

  Two private, input-free Wine comparisons used the same stock Staging
  `27290801` executable and the official DTML `2.4.0` DLL, directly as
  `version.dll` and behind the `v0.6.9` Runtime Only host. Both lanes
  initialized DTML once, discovered the packaged companions and the same
  manifest-only fixture, found Luau, and installed tick, frame, and spawner
  hooks. The chainloaded host forwarded all four DTML exports and completed
  bootstrap. The copied stock and deployed files retained their hashes.
  Both lanes stopped during Wine GLX context creation and reported that the
  Steam client was unavailable. The comparison still needs a menu or site
  run to exercise F10, code mods, and updates between DTML versions.

## Verification

Run automated in-game UI and Proton tests in a headless compositor with a
private game profile. Capture the private display. Follow the desktop loader's
permission requirement for mouse and keyboard input. [Desktop loader
verification](mod-loader.md#verification)

- `tests/test_host_and_verify.py` compiles and runs [host/tests/test_host_core.cpp](../host/tests/test_host_core.cpp) under ASan+UBSan and builds `version.dll` from source via `host/build.py` (`-Wframe-larger-than=3072`), asserting `kernel32.dll`-only static imports (excluding `OutputDebugStringA`), all 21 exports (`17` Windows `version.dll` exports `@1..@17` plus `ModLoaderApi @18`, `ModLoaderNoticeBottom @19`, `ModLoaderVersion @20`, `ModLoaderMachineDisplay @21`), valid non-zero PE CheckSum, realistic non-zero `TimeDateStamp` (`>= 2026`), non-zero `ImageVersion`, `.rsrc` `VS_VERSION_INFO`, `.data` `VirtualSize < 64 KiB`, and `SizeOfImage / FileSize < 2.0`.
- Two isolated Wine `--version` runs on stock Public `27184849` checked the
  version floor through real host startup. A synthetic add-on requiring
  `1.2.0` was skipped while the provider at `1.1.0` initialized. Updating only
  the provider's manifest version to `1.2.0` let both initialize in dependency
  order. The provider and add-on DLLs were identical across the two runs.
- Four additional isolated Public `--version` runs checked declared service
  requirements against actual registrations. The Wine DLL trace showed that
  the consumer loaded only when the named provider registered service version
  `2`. It stayed unloaded when the service was absent, registered at version
  `1`, or registered at version `2` by a different plugin. In the passing case,
  the provider initialized first and the consumer read the registered service.
- On Staging `27290801` in headless Proton at 1920×1080 and 125% UI scale,
  **Universal Mods** opened from the title screen. The Mods pager stayed put
  when hovering different entries. The Vehicle Framework SFX control changed
  from 60% to 50% and back. The settings pager could reach QH-400, and its
  auto-spawn explanation and Close button were both visible. A copied
  Flower Hill save loaded with Vehicle Framework, S70, QH-400, and RIDGE 10
  enabled. A small viewport and an active QH-400 sidecar remain unchecked.
- On Public `27184849` in headless Proton, Flower Hill restored saved custom
  vehicles with Core Optimizations, Vehicle Framework, S70, and TX240
  active. Leave Site returned to the main menu and the game exited with no
  new crash report. Core recorded 130 graphics cache hits, zero graphics
  worker calls, 37 compute worker calls, and 15 completed prewarm jobs.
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
