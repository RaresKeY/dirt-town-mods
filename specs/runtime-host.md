# Runtime Plugin Host & SDK (`version.dll`, ABI v1)

## Status & Scope

- **Version**: `0.4.0` (`DT_HOST_API_VERSION = 1`)
- **Owning sources**: [sdk/dt_mod_api.h](../sdk/dt_mod_api.h), [host/host.cpp](../host/host.cpp), [host/version_proxy.S](../host/version_proxy.S), [host/sha256.h](../host/sha256.h), [host/version.def](../host/version.def), [host/kernel32.def](../host/kernel32.def), [host/build.py](../host/build.py).
- **Purpose**: Provide a single lightweight DLL-proxy runtime host owned by Dirt Town Native Mod Loader so stock `dirttown.exe` is never modified on disk and any number of independent native plugins (`mods/<id>/*.dll`) can load and compose cleanly at startup.

## Why `version.dll`

- `dirttown.exe` imports `VERSION.dll` directly (`GetFileVersionInfoA`, `GetFileVersionInfoSizeA`, `VerQueryValueA`), and `version.dll` is not a Windows `KnownDLL`.
- The compiled `version.dll` (~35 KiB) is freestanding Win64 C++20/x86-64 with **zero CRT** and **zero network imports** (`kernel32.dll` is its sole import DLL).
- All 17 standard Windows `version.dll` exports are transparently forwarded to `%SystemRoot%\System32\version.dll` via tail-jump stubs in [host/version_proxy.S](../host/version_proxy.S).

## Loader-Lock-Safe Bootstrap Flow

1. Inside `DllMain(DLL_PROCESS_ATTACH)`, the host verifies the host process basename is `dirttown.exe` and installs a 14-byte indirect jump trampoline (`FF 25 00 00 00 00 <addr>`) at the executable's PE `AddressOfEntryPoint` — avoiding `LoadLibraryW` calls under the Windows DLL loader lock.
2. When the main thread begins executing `dirttown.exe`, `dt_host_bootstrap()` runs before instruction 0 of the game:
   - Immediately restores the original 14 bytes of `AddressOfEntryPoint` and flushes the instruction cache.
   - Pre-warms all 17 `System32\version.dll` function pointers.
   - Opens `<game_dir>/dt_mod_loader.log` (and mirrors entries to `OutputDebugStringA`).
   - Computes the SHA-256 of `dirttown.exe` on disk (matching `7de2c857...` -> `build_id = "27184849"`, `2c00bcf7...` -> `build_id = "27140130"`, or `"unknown"` on newer builds).
   - Allocates a W^X near-exe trampoline slab within ±2 GiB of `exe_base` so 5-byte relative `CALL`/`JMP` patches reach any plugin DLL regardless of ASLR placement.
   - Discovers every `<game_dir>/mods/<id>/mod.json`, parses optional `<game_dir>/dt_mods.toml` (`[enabled]` and `[priority]`), sorts plugins by descending priority then lexicographical `id`, merges a matching in-game checkbox selection, checks per-mod `stock_exe_sha256` / `supported_exe_sha256` / `allow_unknown_build` guards, loads each enabled plugin DLL with `LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH)`, and invokes `dt_mod_init(&api)`.
   - Selects the **Settings → Graphics** tail hook per known build (`27184849`: `0x12D99E7 -> 0x130A2A0`, `row_height` at `caller_rsp + 0xC4`; `27140130`: `0x12675AE -> 0x1297860`, `row_height` at `caller_rsp + 0x50`) and falls back on unknown builds to a fail-closed `.rdata`/`.text` signature scan (`\0Mirrors\0` + unique `E8 rel32; 48 8D 0D disp32` + indirect `row_height` pointer slot) only if a plugin registers a Graphics row.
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
- `patch_bytes(rva, expected, replacement, length)` — verified small byte patch (idempotent if another plugin wrote identical bytes)
- `hook_call(call_site_rva, expected_target_rva, replacement_fn, out_orig_target)` — chainable 5-byte `E8 rel32` CALL or `E9 rel32` tail-JMP hook (preserving the original instruction opcode); multiple plugins hooking the same site chain cleanly
- `hook_sdl_thunk(thunk_rva, slot_rva, replacement_fn, out_orig_fn)` — chainable 7-byte indirect `48 FF 25 rel32` SDL3 dynapi thunk hook; emits a live-slot original trampoline (`mov rax, slot_addr; jmp [rax]`) that remains safe across `SDL_InitDynamicAPI` lazy table replacement
- `hook_jump(site_rva, expected, length, replacement_fn, out_continue_addr)` — mid-function 5-byte relative jump hook with explicit conflict detection (`DT_MOD_ERR_CONFLICT`)
- `register_graphics_row(callback, user_data)` — composable UI registration slot rendered at the bottom of **Settings → Graphics** so multiple mods can add Graphics controls without colliding on UI hook sites

The ABI v1 optional tail exposes `read_mod_choice(index, out)` and
`save_mod_choices(enabled, count)`. Check `struct_size` before using these callbacks.
The host owns the installed mod list and validates the complete checkbox selection
against manifest conflicts. The saved selection lives in `dt_mods.ingame.toml` and
is linked to the SHA-256 of the desktop configuration. This keeps priorities and
manual configuration intact and prevents an older running game from replacing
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
for changing the selection on the next launch.

`scripts/build_nexus_release.py` takes the checked Runtime Only ZIP, plus an
input ZIP and full source commit for each plugin. It copies the runtime ZIP
byte-for-byte and preserves each mod's manifest, native binary and declared
assets under its own `mods/<id>/` folder. Review `listings.json` and
`SHA256SUMS` before upload. One release batch uses one Nexus page per plugin
and lists Runtime Only as a requirement. The desktop ZIP remains an option
for players using GitHub Releases.

DLSS and FSR each declare the other as a conflict. Install only one of them
for a manual setup. The menu rejects conflicting checkbox selections when
saving changes. A fresh manual installation starts enabled, so the page and
ZIP instructions tell players to remove the previous upscaler before
launching with a replacement. Vendor DLLs are supplied locally.

## Verification

- `tests/test_host_and_verify.py` builds `version.dll` from source via `host/build.py` and asserts `kernel32.dll`-only imports and all 17 `version.dll` exports.
- Live Steam Proton RTX verification confirmed `version.dll` running unmodified stock `dirttown.exe` with `mods/dlss/dlss.dll` AND a second simultaneous plugin chaining `SDL_DestroyGPUDevice` and registering a shared Graphics row (`Host bootstrap complete: 2 plugin(s) active.` + `NvAPI_D3D12_LaunchCubinShader: OK`).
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
