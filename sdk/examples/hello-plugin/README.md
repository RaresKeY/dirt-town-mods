# Hello Dirt Town Plugin (`sdk/examples/hello-plugin/`)

Minimal copy-ready starter for authoring a freestanding Win64 C++20 native plugin targeting **Dirt Town Native Mod Loader (`version.dll`, ABI v1)**.

## What It Demonstrates
- Schema v2 `mod.json` with `multiplayer`, multi-build `supported_steam_builds` / `supported_exe_sha256`, and `allow_unknown_build: true`.
- Forward-compatible `DT_HOST_HAS_FIELD(api, ...)` checks on optional ABI v1 tail callbacks.
- Logging the detected `build_id` and `exe_sha256` prefix to `dt_mod_loader.log`.
- Load-order-independent inter-mod service binding via `register_post_init` + `query_service("dt.asset_overlay", 1, ...)`.
- Zero-CRT, `kernel32.dll`-only freestanding Win64 DLL compilation (`dt_mod_init`-only export).

## Build

Using Clang + LLD (default, zero Windows SDK required):

```bash
python3 sdk/examples/hello-plugin/build.py
```

Or using MinGW-w64:

```bash
python3 sdk/examples/hello-plugin/build.py --toolchain mingw
```

Verify imports (`kernel32.dll` only) and exports (`dt_mod_init` only):

```bash
llvm-objdump -p sdk/examples/hello-plugin/hello_plugin.dll | grep -E "DLL Name:|Export Table:|dt_mod_init"
```

## Install & Test

1. Copy `mod.json` and the built `hello_plugin.dll` into `<game_dir>/mods/hello-plugin/` (with `version.dll` beside `dirttown.exe`).
2. Launch Dirt Town and inspect `<game_dir>/dt_mod_loader.log` for `[hello-plugin]` lines showing your build ID and whether `dt.asset_overlay` v1 is active.

See [`docs/PLUGIN_AUTHORING.md`](../../../docs/PLUGIN_AUTHORING.md) for the complete authoring reference.
