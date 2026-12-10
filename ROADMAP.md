# Dirt Town Mods Roadmap

[Current downloads and release notes](https://github.com/RaresKeY/dirt-town-mods/releases)

## Recent Release Milestones

- [x] **Unified Mod Loader, Chainload API Forwarding & Non-Destructive Overlays (`v0.5.0`).**
  - **Runtime host (`version.dll`)**: Added dynamic `ModLoaderApi`, `ModLoaderNoticeBottom`, and `ModLoaderVersion` exports forwarded to chainloaded third-party loaders (`20` exact exports, `kernel32.dll`-only static imports), dual-root `dt_mods/` + `mods/` native plugin discovery for namespace isolation, and unknown-build survival for `allow_unknown_build` plugins and `[chainload]` modules.
  - **Asset & TOML Overlay (`asset_overlay.dll` v0.2.0)**: Added ordered overlay roots (`dt_overlays/order.toml`), priority-ordered full-`.toml` key-level merging, in-memory `[[site_edit]]` patching (`dt_overlays/site_edits.toml`), expanded index capacities, and a fail-closed AOB `ReadPackOrFile` survival fallback (`allow_unknown_build: true`).
  - **Universal Loader Core, GUI (PySide6 + `tkinter`) & CLI**: Added universal drag-and-drop / multi-ZIP classification across **Native**, **Native Shaders**, **Official 0.2.0** (`<profile>/mods/`), **Custom Maps** (`<profile>/sites/`), **Overlay / TOML**, **Community**, **Chainload DLL** (`version.dll`), and **Proxy DLL** (`winmm.dll`) archives; contextual install-health & migration banner with 1-click foreign DLL import; Steam branch/build & `%APPDATA%` profile auto-detection with update-safe survival deploy; `▲`/`▼` overlay load ordering & key-level conflict detection; named profiles; inline `.toml`/`.ini` config editor (`Edit Config…`); and strict zero-PII diagnostics scrubbing.
- [x] **BC7 `.dtmat` v2 compression & deduplicated all-mods bundle.**
  Migrated `materials.dtmat` from uncompressed `RGBA8` (`213.3 MiB` raw / `128.8 MiB` zipped) to GPU block-compressed **BC7** (`BC7_RGBA_UNORM_SRGB` / `BC7_RGBA_UNORM`, `53.3 MiB` raw / `43.2 MiB` zipped, 4× lower VRAM) with a single unified `mods/materials/materials.dtmat`, bringing the Linux all-mods bundle to `72.0 MiB` and the Windows portable all-mods bundle down from `275.7 MiB` to `80.2 MiB`.
- [x] **Materials release rule — Multi-build `.dxilpatch` lockstep (`27184849` + `27140130`)**:
  Whenever `materials.dtmat` or any material shader changes, rebuild and bundle `.dxilpatch` deltas for every build declared in `mods/materials/mod.json` (`27184849` + `--legacy-materials 27140130`) from the exact same atlas before tagging a release; `scripts/build_release.py` now enforces a fail-closed multi-build `.dxilpatch` coverage check (`verify_shader_pack_multi_build_coverage`) unless `--allow-single-build-dev` is passed (see `specs/materials.md`).
- [ ] **Optional `engine-sounds` audio footprint trim**: evaluate compressed or lower-footprint audio storage to bring the Windows portable all-mods bundle below `65 MiB`.

## Planned

- [x] **Keep the third-party DLL confirmation buttons visible in the Windows
  portable loader.** The footer keeps Cancel and the confirmation button in
  view, and long warning content scrolls. Both prompts passed with a long ZIP
  name at 100%, 150%, and 200% Tk scaling under Wine.
- [ ] **Fix the TX240 trencher and S70 skid-steer getting stuck on small bumps.**
  Nexus report “Getting stuck on small bumps” for Vehicle Framework
  `0.2.0-0.6.2` (Public–Staging). Reproduce in-game over low terrain lips and
  small loose-dirt piles with the implements raised, in forward and reverse.
  A separate S70 report for `0.2.0-0.6.2` on the Public branch also describes
  getting stuck when the chassis touches bumps or deeper ruts. Check both
  wheeled and tracked S70 setups over bumps and through ruts.
  - A host-side check of `v0.6.2` found that a 16 cm terrain lip can overlap
    the TX240's solid track box before any suspension probe reaches it. Use
    that lip to check which shape hits first and whether the leading track
    can climb. On the S70, check the track frames, chassis and bucket clearance.
    Compare solid terrain with loose dirt to isolate any separate grain drag.
  - Verify both vehicles can cross the reproduced obstacles at low speed
    without getting wedged. Add a regression case and check that hard obstacles
    still block the vehicles and the implements still dig normally.
- [ ] **Fix S70 bucket cutting on the Public branch (`0.2.0-0.6.2`).**
  The player reports that the bucket digs with its underside when moved down
  or up and fails to dig when driven forward. Reproduce those movements with
  the general-purpose bucket. Verify that the cutting edge digs on a forward
  pass at a digging angle and that underside contact alone leaves the soil intact.
- [ ] **Fix S70 camera recentering on the Public branch (`0.2.0-0.6.2`).**
  Check which camera modes pull the view back to center after the player aims
  elsewhere. Verify that the affected modes hold the chosen view after look
  input is released, while stopped and while driving.
- [ ] **Speed up desktop loader startup.** A player reported waiting a few
  minutes for the loader window to open. Measure cold and repeat launches
  from the extracted Windows portable loader and All-in-One Bundle first.
  Use those timings to reduce the work before the window becomes responsive,
  and check startup on Linux and Steam Deck for shared improvements.
- [ ] **Add a search bar to the desktop mod loader** so players can filter the
  mod list by name.
- [ ] **Handle missing mods when importing a share code.** Show which mods and
  versions are missing, where to get them when a source is known, and which
  missing mods are required for co-op. Decide when to allow a partial profile
  and how to resume the import after the player adds the missing mods. Offer a
  bundled `.dtpack.zip` as a sharing option for groups starting from a clean install.
  - [ ] When the loader detects missing first-party Dirt Town mods in a share
    code, show a pop-up listing them with links to the All-in-One Bundle and
    the latest GitHub releases for individual mod downloads.
- [ ] **Look into an Update button for the loader and mods.** Offer the official
  bundle download, a local ZIP or folder, and detection of downloaded updates.
  [Update workflow](specs/mod-loader.md#update-from-a-bundle-or-local-downloads)
- [ ] **Look into seamless vanilla → modded → vanilla save switching.** Keep
  playing the same save where compatible and resume the latest progress on
  either side when a mod needs separate saves. [Save switching](specs/mod-loader.md#vanilla-and-modded-save-switching)
- [ ] **Look into broader mod loader support.** Cover more package formats,
  existing installs, and third-party loader setups. [Investigation list](specs/mod-loader.md#more-universal-loader-support)
- **Two-lane strategy toward official supported modding ([design/official-modding-strategy.md](design/official-modding-strategy.md)).**
  As Dirt Town's official `format = 1` modding support (vehicles, attachments, custom maps, and upcoming Steam Workshop integration) evolves on `staging` and promotes to public builds, we keep two complementary lanes inside the Universal Mod Loader:
  - **Official Supported Lane (`<profile>/mods/` & `<profile>/sites/`):** custom maps, trailers/attachments, stock-style machines, and future Official Editions of our vehicles once required official primitives (such as custom track rendering, continuous-rotation joints, custom HUDs, and stabilized MP replication) ship.
  - **Native Mod Loader Lane (`version.dll`):** graphics/upscaling (`dlss`, `fsr`, `resolution-picker`, `outlines`), textures/shaders (`materials`, `heavy-shaders`, `visual-overhaul`, `flowing-water`), stock audio overhauls (`engine-sounds`), engine/co-op optimizations (`core-optimizations`, `tow-optimization`, `multiplayer-optimizations`), `asset-overlay`, `ingame-control`, on-foot abilities (`ridge10-glider`), and full-featured PBR/HUD/physics native editions of complex vehicles.
- **More Windows playtesting.** Test live gameplay on native Windows with DLSS
  and several mods enabled together. The portable loader already passes a
  Windows launch check.
- **More detail on terrain and loose material.** Add an optional graphics mod
  for finer surface detail on dirt, gravel, and other ground materials.
- **More detail on machines and scenery.** Add a separate texture pack for
  materials such as painted metal, tires, and vegetation, with an in-game
  switch. Both graphics packs are planned as installs through the Mod Loader.
- **Co-op tow-chain networking hysteresis (Implemented in `multiplayer-optimizations`; live session test pending).**
  Added dual-build (`27184849` + `27140130`) soft-take lease hysteresis (`0.5 s → 3.0 s`
  for tow/winch-attached machines, preserving immediate host-seat priority) and bounded
  15-tick `0x31` `line_pull` handoff carryover in `mods/multiplayer-optimizations/src/mp_chain_net_opt.{h,cpp}`
  (strictly separate from the local tow-chain solver in `tow-optimization`).
- **16-player co-op live multi-peer testing.** Verify live 9–16 player Steam
  co-op joins, full-session rejection, reconnect slot reuse, `0xF1` 16-bit P2P
  mesh sync, `0xF2` slot 8–15 bed deposits, and crew-wide digging with
  `core-optimizations`, `multiplayer-optimizations`, and `tow-optimization`.
- **Unified core + tow optimizations mod evaluation (TODO).** Later evaluate
  combining `core-optimizations` and `tow-optimization` into one combined
  optimizations mod once both optimization tracks stabilize.
- **Cross-mod & vehicle-pack consolidation pass (TODO).**
  Continue consolidating active mod tracks (`vehicle-framework`, `s70-skidsteer`, `tx240-trencher`, `ridge10-glider`, `qh400-helicopter`, `visual-overhaul`, `flowing-water`, `core-optimizations`, `engine-sounds`) now that all 35 `tx240-trencher` assets and 8 media PNGs are shipped and `v0.6.0` docs/manifests are reconciled across all 21 mods: unify vehicle spec / `.qh4m` export pipelines into a single source of truth, evaluate retiring/merging legacy standalone shader packs (`materials`, `heavy-shaders`) and optimization plugins (`core-optimizations` + `tow-optimization`), and re-verify dual-build (`27184849` + `27140130`) live playtesting.
- **`vehicle-framework` 2.0 Jolt Dynamic physics, `.qh4m` runtime renderer, native GPU `GrainSystem` dirt, `TyreU_0` shader, S70 & TX240 (S70 & TX240 solo live-verified; 16p co-op & Baja playtest pending).**
  Shipped Vehicle Framework 2.0 Jolt Dynamic rigid bodies (`vehicle-framework` v0.2.0), `SplineLoopDef` closed track/chain/conveyor loops, clean exit-crash fix, repaired S70 Compact Skid-Steer (`s70-skidsteer` v0.2.0 with QH4M v2 PBR/bucket/cab repair & 22-link continuous tracks), and the 47-part STRATA TX240 Tracked Rock Trencher (`tx240-trencher` with real 7-sample rock-chain excavation and ballistic spoil arc) alongside the D3D12/SDL3 `.qh4m` renderer (`TyreU_0` tyre deflation + 8-zone `PaintState`), native GPU `GrainSystem` 3D dirt bucket/soil-cutting bridge, lockstep fixed-tick `World::step` + `render_interp_alpha` motion/camera smoothing, and 48 kHz spatial SFX mixer. Remaining follow-up is 16p co-op plus extended Baja Buggy / TX240 live playtesting.
- **Blueprint / Laser Grade Grid Follow (`s70-skidsteer` & `tx240-trencher`).**
  Add vanilla dozer-style blueprint/laser grade-grid follow support to the **S70 Compact Skid-Steer** (bucket cutting-edge grade follow) and **STRATA TX240 Tracked Rock Trencher** (angled trencher boom underside grade follow) in the next feature wave.
- **Make all vehicles paintable (TODO).**
  Extend full multi-zone repainting parity across every modded and vanilla vehicle so nothing is excluded or partially unpaintable: include external-plugin vehicles such as the **Quartz QH-400 Helicopter** in the Forward Station Paint tab (currently skipped by the `is_external_plugin` filter in `vehicle-framework`), add paint-zone tint support and persistence for the **RIDGE 10 Hang Glider** (`ridge10-glider`), audit and unify every exterior painted zone across **STRATA TX240**, **S70 Skid-Steer**, and **Class-1 Baja Buggy** (including attachments and cab roofs) in both the Forward Station Paint tab and **MOD SETTINGS**, and verify seamless coexistence with Dirt Town's vanilla vehicle painting.
- **GitHub Releases all-in-one loader + all-mods bundle ZIP (Implemented).**
  `scripts/build_release.py` now auto-discovers every plugin and shader pack
  under `mods/*/mod.json` (so newly added mods are packaged automatically) and
  builds optional all-in-one bundle ZIPs (`dirt-town-all-mods-bundle-*-windows-x64.zip`
  and cross-platform `dirt-town-all-mods-bundle-*.zip`) alongside standalone
  archives, pre-staging every mod under `mods/<id>/` while excluding vendor
  DLLs and stock game files and keeping conflicting or vendor-DLL mods such as
  `dlss` vs `fsr` unchecked and selectable by default.

### Mod and map ideas

- [ ] **Factories.** Add buildable factories for material production.
- [ ] **Conveyors.** Move materials between machines and storage with belts.
- [ ] **Automation and logic mod.** Let players control machines and conveyors
  with signals and logic rules.
- [ ] **Material processing mod.** Add machines that combine inputs and turn
  raw materials into new products.
- [ ] **New map with quests.**
- [ ] **New grain types.** Add new loose materials to Dirt Town's physical
  grain simulation.
- [ ] **Full farming overhaul mod.** Rework farming from planting and crop care
  through harvest.

## Backwards & Forwards Compatibility (TODO)

Release `v0.4.0` added **backwards compatibility** across Steam builds `27184849`
and `27140130` (multi-build `supported_exe_sha256` / `supported_steam_builds`
manifests, dual-build RVA & struct-offset tables in native plugins,
archived `stock-files-27140130.sha256` alongside `stock-files.sha256`, and
per-build `.dxilpatch` selection with SHA-256 fallback for unchanged shaders)
plus **fail-closed forwards compatibility** in `version.dll` (`allow_unknown_build`
opt-in and a unique `.rdata`/`.text` signature scanner for the **Settings → Graphics**
tail hook). Release `v0.5.0` extends this with **update-safe survival mode** across
the runtime host, `asset-overlay` v0.2.0 (fail-closed AOB `ReadPackOrFile` fallback),
and universal loader deployment so Official `0.2.0` mods, custom maps, overlays,
community packs, and chainloaded proxies keep working on newer builds such as
Staging `0.2.0+` while pinned native DLLs wait safely for an update.

Deeper forwards compatibility for pinned native gameplay/rendering plugins across
arbitrary future Dirt Town updates was intentionally kept fail-closed rather than
heuristic, because the `27140130 → 27184849` update shifted multiple internal
structs and mid-function register allocations (`Settings`, `Renderer +0x48`,
`ChainLine +0x10`, `World +0x20..+0x580`, `Net +0x20..+0x48`, `jitter_view`
`R15 → R14`, `mesh_draw` `RDI → RBP`, `SteamIdClear` `RSI/RAX → R12/RBX`,
`BedDepositApply` `R13 → R12`, and `LookupSteamIdBySlot` control flow). Planned
next steps:

- [ ] **Offer verified Staging compatibility for legacy mods.** Add a read-only
  compatibility preview, then let players opt in to a verified adapter for an
  eligible legacy package. Use the first-party build profiles to pilot address
  translation for one third-party mod that hooks through the host. Show which
  packages can use an adapter and which need an author port. [Loader TODO and compatibility criteria](specs/mod-loader.md#planned-legacy-mod-compatibility-on-staging)
- **Forward-looking update policy & Staging (`27267753+`) dual-generation compatibility (TODO).**
  > **Note for all future `staging` and public update ports:** When a new Dirt Town
  > update rewrites an engine subsystem (such as Steam `staging` build `27267753` /
  > commit `48a77946f76f` replacing the legacy tow-chain solver with a unified
  > tow-chain & winch solver), **do not backport or override the new stock design
  > with legacy hooks**. Instead, **layer forward-looking optimizations on top of
  > the new architecture** while keeping **dual/multi-generation support** inside
  > the same plugin (e.g., Gen-1 active on `27140130`/`27184849` alongside Gen-2
  > on `27267753+`) until older public builds retire. Prefer whole-function entry
  > hooks and unique AOB signatures over fragile mid-function register/offset sites
  > so rapid `staging` hotfixes survive with minimal churn.
  - **`tow-optimization` (Gen-1 + Gen-2 dual backend):** Keep the existing Gen-1
    backend intact for `27140130` & `27184849`. For `staging` (`27267753+`) and
    newer builds, first profile stock's remade unified tow/winch solver live on
    heavy multi-chain and winch-around-tree fixtures, then build a **Gen-2
    backend layered on top of stock's 4×4 block-tridiagonal mixed-KKT + Jolt
    `SolveVelocityConstraint` architecture** rather than replacing it:
    1. Pure-math AVX2+FMA 4×4 block-tridiagonal factor/solve (symmetry +
       slack-edge 3×3 fast path; zero game-struct offsets).
    2. Reusable narrowphase & contact acceleration layered onto the new node
       collision pass (zero-div heightfield decoding + Voronoi triangle
       closest-point, analytic primitive closest-point / bounded GJK cache, and
       zero-alloc AVX2 cycle-permuted stable contact sort).
    3. Assembly fast path skipping `P_i(M_i + K_i)P_i` triple products on free
       (`0`-contact) nodes plus AVX2+FMA geometric stiffness assembly.
  - **`core-optimizations` & `multiplayer-optimizations` (staging profile + live verification):**
    Most targeted GPU timestamp/grain/ground/CPU-sim and MP terrain-diff /
    dirty-block / ghost / 16-slot functions carry forward structurally on
    `27267753`; add a `27267753+` profile alongside `27184849` & `27140130` in
    the same DLLs after auditing net-struct offsets around official Luau mod-sync
    handshake changes and verifying live.
  - **All other native plugins & host (`version.dll`, `dlss`, `fsr`, `outlines`, `resolution-picker`, `materials`, `qh400-helicopter`, `vehicle-framework`):**
    Keep update-safe survival active while `staging` iterates; once a target
    staging/public build stabilizes, run `scripts/verify_plugin_offsets.py`,
    retire any hooks superseded by upstream changes, and layer new build profiles
    cleanly alongside existing supported builds so one release works across both.
- **Reuse the `DtHostApi` v1 resolver for build-tolerant plugins (TODO).** Use
  the existing optional signature and string-xref scanners to evaluate stable
  SDL3 dynapi thunks, ImGui/miniz helpers, and simple call sites. Require a
  verified call contract before a plugin opts into `allow_unknown_build`.
- **Automated offline struct-offset & register verifier (Implemented: `scripts/verify_plugin_offsets.py`).**
  Checked-in developer tool (plus CI `--self-test` in `tests/test_plugins_freestanding.py`)
  that parses dual-build `27184849` + `27140130` C++ profile structs, audits every
  `hook_call`, `hook_jump`, and `patch_bytes` site, checks zero overlaps/cross-plugin
  collisions and host hook limits, and verifies critical disassembly struct-offset
  contracts (`Pkt0C`, `Ground::terrain_revision`, `World`, `GrainSystem`, `ChainEntry`,
  `Peer`, `Net`) against any local `dirttown.exe`. Extend to cover all plugins'
  trampoline register contracts in a future pass.
- **Install-time DXIL IR detail re-injection (TODO).** For future updates where
  stock shader hashes change while DXIL input/output signatures stay stable
  (as occurred for 6 of 25 shaders on `27184849`), evaluate shipping clean-room
  HLSL detail modules + local DXIL IR composition so shader packs can adapt
  without waiting for a new `.dxilpatch` delta release.
- **Third-party loader coexistence & overlay survival follow-ups (TODO).**
  `v0.5.0`–`v0.6.0` now cover dynamic 4-export chainload forwarding (`ModLoaderApi`,
  `ModLoaderNoticeBottom`, `ModLoaderVersion`, `ModLoaderMachineDisplay` `@18..@21`),
  two-stage PE EntryPoint bounce pre-chainloading (running both `DllMain`-hooking
  and EP-hooking third-party loaders on pristine `.text` before native plugins),
  standalone Runtime Only `dt_chainload_*.dll` auto-discovery with explicit `= false`
  veto, fail-closed external `E8`/`E9` `hook_call` chaining on verified known builds
  (covering shared Build `27184849` camera/audio/Forward Station/ImGui call sites),
  dual-ABI `LoadLibraryExW` thread isolation, `dirttown-vr.dll` UI caller-site
  preservation, `dt_mods/` namespace isolation across third-party launchers,
  `asset-overlay` unknown-build `FF 25`/`E9` tail-anchored VFS chaining, and
  `%APPDATA%` `.modloader` marker preservation. Remaining items to look into:
  - *Live multi-loader verification*: live-test chainloaded third-party
    `version.dll` loaders plus third-party code mods alongside our full plugin
    stack in an isolated test environment.
  - *Host diagnostics & callback resilience*: extract Dirt Town's embedded
    12-hex commit build ID from `.rdata` in `version.dll` for unknown-build
    logging/diagnostics, and evaluate fault-isolation guards around
    host-dispatched third-party UI callbacks.
  - *`asset-overlay` survival & authoring polish*: evaluate key-level `.toml`
    merges and `[[site_edit]]` application during unknown-build AOB survival
    mode (currently loose-file path redirects only), an optional one-time
    `read <path>` discovery log toggle for mod authors, and optional standalone
    `mod.toml` drop-in discovery when running without the desktop loader.
  - *Native legacy `[[catalog]]` / third-party event-bus evaluation*: keep
    deprioritized behind the Two-Lane Official `format = 1` modding path plus
    `[chainload]` coexistence unless a concrete gap remains once official
    modding promotes to `public`.
