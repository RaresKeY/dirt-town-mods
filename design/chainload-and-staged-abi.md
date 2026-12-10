# Universal Mod Loader via Chain-Loading & Staged ABI

> **Forward-looking ecosystem design (`2026-12-10`).** Complements the two-lane strategy in [design/official-modding-strategy.md](official-modding-strategy.md) and the implemented runtime/loader contracts in [specs/runtime-host.md](../specs/runtime-host.md) and [specs/mod-loader.md](../specs/mod-loader.md).

Chain-loading lets us run multiple independent mod loaders side by side instead of forcing every mod through one loader right away. On supported builds, we can chainload existing `version.dll` loaders together, and on newer or staging builds, survival mode keeps official mods, maps, overlays, and chainloaded loaders running while build-pinned native plugins catch up.

## Why not one mod loader right away?

Putting everyone on a single mod loader too early creates two problems:
- **Speculative generalization:** We end up cementing an API/ABI before we actually know what different mod systems need.
- **A single bottleneck:** Modders end up waiting on one loader maintainer to approve and implement every new hook or API change.

If we chain-load instead, people can progress in parallel and build the exact systems their mods need first. As each system matures, we pull what works into a shared ABI/API:

```text
V   S   F
|   |   |
|   |   |
|   ↓   |  v1 shared ABI
|       |
↓       |  v2 shared ABI
        |
        ↓  v3 shared ABI

V = Vehicles
S = Shaders
F = Farming
```

Building working production systems first and inferring ABI/API needs from them beats guessing five steps ahead.

## The glaring issue: overlapping areas

When multiple loaders or mods try to change the same game system, there is no way around handling it.

The idea is for the primary loader to split shared areas into smaller, composable pieces (fine-grained chained hooks, composable UI/settings slots, key-level TOML merging) while keeping full functionality. For the `N >= 3` `mods/` directory collision (where multiple third-party loaders scan `<game_dir>/mods/` simultaneously), our runtime host isolates native plugins into `dt_mods/` automatically and provides **opt-in per-DLL IAT `mods/` virtualization** (`[chainload_mods_dir]` in `dt_mods.toml` -> e.g. `dt_loader_mods/<loader>/`) so post-`DllMain` / EntryPoint-hooking loaders each see their own isolated `mods/` folder without modifying untouched black-box loaders by default (keeping `DllMain`-sync loaders on default `mods/`). Where the smallest pieces still collide in memory (such as two third-party loaders patching the same `ReadPackOrFile` prologue or hook site), we pick one winner by priority/load order or add custom compatibility handling. True hard conflicts (like disk-patching `dirttown.exe` or two mods making incompatible logic changes to the same system) will still need coordination or explicit conflict rules.

Chain-loading is not a silver bullet, and neither is an early speculative shared ABI. Running both in parallel lets emerging systems show us what actually needs to be generalized. (Full live testing across every third-party loader and mod combination is still ongoing, though static overlap across current loaders is small.)

## The real danger of settling into one ecosystem too early

If we lock into one loader ecosystem before things mature, we risk bottlenecking low-level progress and creating a gatekeeper instead of healthy competition. Players naturally want all their mods to work together. If one loader owns compatibility too early, modders building completely new systems (like a full farming modpack) lose room to experiment and lack a stage to prove their approach.

## Proposal: staged intake into a shared repo and official support

Set up a shared repository for a common mod loader, ABI, and documentation, maintained by trusted community modders as an unofficial modding foundation. This can be **purely community-driven without official dev support or hosting**—a community collective achieves essentially the same effect while keeping unsandboxed native DLL maintenance, security trust, and governance off the game developers' plate (a dev-backed GitHub org is optional, not required).

As mods, loader ABIs, and subsystems prove themselves in the wild, we intake the best ones into that shared repo. Official vanilla mod support (building on what is already happening with `format = 1` on staging) can then be informed by that repository, gradually trickling the most urgent, foundational core systems into the game's own architecture while native loaders keep covering areas outside the official sandbox.

In short:
`competition in uncharted areas -> intake proven winners into the shared community repo -> trickle core winners into official game modding support`

## How this aligns with the current SDK and official `format = 1`

This staged intake model already matches both the native SDK in this repository and Dirt Town's official modding direction:

1. **Additive, usage-driven native ABI (`sdk/dt_mod_api.h`):** `DtHostApi` stays on ABI v1 and grows strictly by appending optional tail fields guarded by `struct_size` / `DT_HOST_HAS_FIELD` only when real mods hit a concrete need (chainable hooks first, then shared `MOD SETTINGS` UI, then the inter-mod service registry + `post_init`, and now embedded commit ID and unique-match AOB/string-xref scanners for Staging builds). Likewise, larger domain systems (`dt.asset_overlay`, `dt.vehicle_framework`, `dt.engine_sounds`, `dt.controls_ui`; see [docs/PLUGIN_AUTHORING.md](../docs/PLUGIN_AUTHORING.md)) were built as real working mods first and promoted into versioned services once their shapes were proven.
2. **Complementary official sandbox (`format = 1`):** As outlined in [design/official-modding-strategy.md](official-modding-strategy.md), Dirt Town's official modding format is intentionally a declarative, sandboxed, classless machine system (Luau scripting, zero-texture `.mesh`, content-hashed multiplayer) rather than a native C/C++ plugin ABI, and it has already grown reactively around real modder builds (such as higher joint/part/mesh limits and `[camera]` support). Letting community loaders explore uncharted territory first, standardizing winners in a shared community repo, and trickling core engine primitives into official support keeps both lanes productive without holding either one back.
