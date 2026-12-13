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
- [ ] **Consider lossless compression for the bundled Engine Sounds banks.**
  An offline FLAC test preserved all 209 clips and projected an 18.99 MiB
  saving. The Windows All-in-One Bundle already exceeds 65 MiB with every
  WAV removed. [Bundled audio storage](specs/engine-sounds.md#5-bundled-audio-storage)

## Planned

- [ ] **Simplify where mods, saves, and mod data live.**
  The loader has a Mod Inbox for manual imports, Storage Locations for
  active mod, save, and profile paths, and an archive copy for kit upgrades.
  Both desktop frontends share provider paths and can find edited-map backups.
  Consolidate remaining loader-owned settings, mod data, and backups while
  resolving any paths Dirt Town or Steam Cloud requires. Detect older
  layouts and migrate safely without overwriting saves or sidecars, and
  verify that repeated upgrades leave
  no duplicate copies. Cover fresh installs and upgrades on Windows and
  Steam Deck/Proton.
  [Mod Inbox](specs/mod-library.md#mod-inbox)
  [Keep archives when changing kits](specs/mod-library.md#keep-archives-when-changing-kits)
  [Loader paths and save handling](specs/mod-loader.md)

- [x] **Keep the third-party DLL confirmation buttons visible in the Windows
  portable loader.** The footer keeps Cancel and the confirmation button in
  view, and long warning content scrolls. Both prompts passed with a long ZIP
  name at 100%, 150%, and 200% Tk scaling under Wine.
- [ ] **Playtest TX240 and S70 bump and rut clearance.**
  Nexus report “Getting stuck on small bumps” for Vehicle Framework
  `0.2.0-0.6.2` (Public–Staging) describes getting stuck over short obstacles.
  A separate Public report describes the S70 chassis catching on bumps and
  deeper ruts. Vehicle Framework now reshapes the TX240 track hull and S70
  underbody, adds suspension approach probes, and bounds loose-dirt drag.
  The host-side regression exercises the 16 cm terrain lip that could reach
  the old TX240 track box before any suspension probe.
  - Test low-speed forward and reverse travel over that lip and loose-dirt
    piles with implements raised. Check whether the leading track climbs
    first. Test the S70 chassis, bucket and track-frame clearance on bumps
    and ruts in wheeled and tracked configurations.
  - Confirm that hard obstacles still block both vehicles and the implements
    still dig normally.
- [ ] **Playtest the S70 bucket cutting fix on Public (`0.2.0-0.6.2` report).**
  The player reports that the bucket digs with its underside when moved down
  or up and fails to dig when driven forward. The fix checks the cutting
  edge's angle and travel relative to the ground before permitting
  excavation. In the general-purpose bucket, verify that a forward pass at a
  digging angle cuts and that underside contact alone leaves the soil intact.
- [ ] **Playtest S70 boom controls and chase camera hold.** Manual boom
  movement now disarms Float and Grade Follow, and bucket Auto-Level stays
  independent. Check that the boom holds on release with keyboard and gamepad,
  including light stick input, restored assist settings, and the BICS lock.
  The chase camera now keeps its aim after look input is released. For the
  Public `0.2.0-0.6.2` report, check while stopped and driving, including
  when using right mouse to dump the bucket. [Vehicle Framework](specs/vehicle-framework.md)
- [ ] **Playtest the TX240 cab door and dismount fixes.** The door now swings
  outward and the shared dismount path searches for a clear landing with
  bounded on-foot velocity. Check both cab heights.
  [TX240 playtest](specs/tx240-trencher.md#cab-door-and-dismount-verification)
- [ ] **Investigate the TX240 trailer board crash on build `27290801`.**
  Compare the reported `0.1.0-0.6.4` download with the later Vehicle
  Framework fixes and verify the F10 catalog separately.
  [TX240 crash follow-up](specs/tx240-trencher.md#forward-station-crash-on-build-27290801)
- [ ] **Measure desktop loader startup.** A player reported waiting a few
  minutes for the window to open. The loader now defers game inspection until
  after opening and retains checksum results between runs. Linux and both
  Windows v0.6.7 archives under Wine have first-layout and deferred-inspection
  timings. Check native Windows and Steam Deck.
  [Startup measurements](specs/mod-loader.md#desktop-startup)
- [x] **Add desktop mod search.** The Qt and Tk sidebars can filter the mod
  list by name alongside the existing multiplayer filters. Hidden mods keep
  their checkbox selections.
- [x] **Handle missing mods when importing a share code.** The preview lists
  missing versions, known download sources, and co-op requirements. Partial
  imports can resume after the missing mods have been added. Missing first-party
  mods trigger a pop-up linking to the All-in-One Bundle and individual GitHub
  releases. Groups starting with empty libraries can also share a bundled
  `.dtpack.zip`.
- [x] **Preview local loader and mod updates.** Open the official downloads
  on request or inspect a ZIP, extracted bundle, or Downloads folder before
  installing. [Update workflow](specs/mod-loader.md#update-from-a-bundle-or-local-downloads)
- [ ] **Playtest vanilla and modded save switching.** The opt-in switch resumes
  matching progress and keeps the active save when the loadout can share it.
  Verify repeated in-game transitions and live Steam Cloud sync.
  [Save switching](specs/mod-loader.md#vanilla-and-modded-save-switching)
- [ ] **Review [open GitHub issues](https://github.com/RaresKeY/dirt-town-mods/issues)
  when triaging player feedback.** Check each report against the affected
  build and current release. Track unresolved work in the relevant spec.
  Recheck [missing saves and game-format mods](https://github.com/RaresKeY/dirt-town-mods/issues/1)
  and [TX240 digging](https://github.com/RaresKeY/dirt-town-mods/issues/2).
  The graphics plugins defer settings reads until the renderer exists.
  TX240 and S70 now use the terrain protection layout for the active build.
- [ ] **Verify the shared portable download on Windows and Linux.** Check
  Steam launch, Apply and vehicle visibility from the same archive.
  [Portable loader and Steam](specs/mod-loader.md#portable-loader-and-steam)
- [ ] **Verify 4K scaling on native Windows.** Test the saved 100–200%
  scale preference with the mod list, checkboxes and dialogs.
  [Desktop accessibility](specs/mod-loader.md#desktop-accessibility)
- [ ] **Look into broader mod loader support.** Cover more package formats,
  existing installs, chainload removal, and provider-aware deployment of
  DTML and its mods.
  [Chainload import and removal](specs/mod-loader.md#chainload-import-and-removal)
  · [DTML compatibility](specs/mod-loader.md#dtml-and-community-mod-compatibility)
- **Two-lane strategy toward official supported modding ([design/official-modding-strategy.md](design/official-modding-strategy.md)).**
  As Dirt Town's official `format = 1` modding support (vehicles, attachments, custom maps, and upcoming Steam Workshop integration) evolves on `staging` and promotes to public builds, we keep two complementary lanes inside the Universal Mod Loader:
  - **Official Supported Lane (`<profile>/mods/` & `<profile>/sites/`):** custom maps, trailers/attachments, stock-style machines, and future Official Editions of our vehicles once required official primitives (such as custom track rendering, continuous-rotation joints, custom HUDs, and stabilized MP replication) ship.
  - **Native Mod Loader Lane (`version.dll`):** graphics/upscaling (`dlss`, `fsr`, `resolution-picker`, `outlines`), textures/shaders (`materials`, `heavy-shaders`, `visual-overhaul`, `flowing-water`), stock audio overhauls (`engine-sounds`), engine/co-op optimizations (`core-optimizations`, `multiplayer-optimizations`), `asset-overlay`, `ingame-control`, on-foot abilities (`ridge10-glider`), and full-featured PBR/HUD/physics native editions of complex vehicles.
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
  Core Optimizations supplies the local tow-chain solver.
- [ ] **Investigate co-op rejection at five players.** Two groups report
  “The hosts game is modified. Could not join” when a fifth player joins.
  One group reported matching mods and versions. The same player could
  join as the fourth after someone left. Repeat that sequence, then have
  the departing player rejoin as fifth. Compare host and joining client
  diagnostic ZIPs across attempts with `DT_MP_OPT_LOG=1` enabled.
  The offline slot checks passed the swap sequence. Isolate whether rejection follows
  the player count. Verify five players can stay connected and play.
- **16-player co-op live multi-peer testing.** Verify live 9–16 player Steam
  co-op joins, full-session rejection, reconnect slot reuse, `0xF1` 16-bit P2P
  mesh sync, `0xF2` slot 8–15 bed deposits, and crew-wide digging with
  `core-optimizations` and `multiplayer-optimizations`.
- [ ] **Playtest Core Optimizations with its integrated tow-chain solver.**
  Compare a loaded multi-chain scene on the supported builds with the solver
  enabled and with `DT_TOW_OPT=off`. Include a save/reload and matched co-op peers.
- **Cross-mod & vehicle-pack consolidation pass (TODO).**
  Continue consolidating active mod tracks (`vehicle-framework`, `s70-skidsteer`, `tx240-trencher`, `ridge10-glider`, `qh400-helicopter`, `visual-overhaul`, `flowing-water`, `core-optimizations`, `engine-sounds`) now that all 35 `tx240-trencher` assets and 8 media PNGs are shipped and `v0.6.0` docs/manifests are reconciled across all 21 mods: unify vehicle spec / `.qh4m` export pipelines into a single source of truth, evaluate retiring/merging legacy standalone shader packs (`materials`, `heavy-shaders`) and re-verify dual-build (`27184849` + `27140130`) live playtesting.
- **`vehicle-framework` 2.0 Jolt Dynamic physics, `.qh4m` runtime renderer, native GPU `GrainSystem` dirt, `TyreU_0` shader, S70 & TX240 (S70 & TX240 solo live-verified; 16p co-op & Baja playtest pending).**
  Shipped Vehicle Framework 2.0 Jolt Dynamic rigid bodies (`vehicle-framework` v0.2.0), `SplineLoopDef` closed track/chain/conveyor loops, clean exit-crash fix, repaired S70 Compact Skid-Steer (`s70-skidsteer` v0.2.0 with QH4M v2 PBR/bucket/cab repair & 22-link continuous tracks), and the 47-part STRATA TX240 Tracked Rock Trencher (`tx240-trencher` with real 7-sample rock-chain excavation and ballistic spoil arc) alongside the D3D12/SDL3 `.qh4m` renderer (`TyreU_0` tyre deflation + 8-zone `PaintState`), native GPU `GrainSystem` 3D dirt bucket/soil-cutting bridge, lockstep fixed-tick `World::step` + `render_interp_alpha` motion/camera smoothing, and 48 kHz spatial SFX mixer. Remaining follow-up is 16p co-op plus extended Baja Buggy / TX240 live playtesting.
- [ ] **Playtest Blueprint and Laser Grade Follow on S70 and TX240.**
  The S70 can follow grade with its bucket edge. The TX240 uses grade in
  Depth Hold for the trencher boom. Check placed grades, offset adjustments,
  and manual override and resumption. [Vehicle Framework](specs/vehicle-framework.md)
- [ ] **Verify fleet paint coverage and persistence.** Vehicle Framework
  includes the Quartz QH-400 in the Forward Station Paint tab, and the RIDGE 10
  has four persistent zones in Mod Settings. The TX240, S70, and Baja have
  updated paint assignments. Check their exterior zones, including attachments
  and cab roofs, from Forward Station Paint and Mod Settings. Verify reset to
  stock, save and reload, and coexistence with vanilla vehicle painting.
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

- [ ] **Offer verified Staging adapters for legacy mods.** The loader now previews
  build compatibility and can Apply the compatible subset. Use the first-party
  build profiles to pilot opt-in address translation for a third-party mod that
  hooks through the host. Show which packages can use a verified adapter and
  which need an author port. [Loader compatibility criteria](specs/mod-loader.md#planned-legacy-mod-compatibility-on-staging)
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
  - **Core Optimizations tow solver (Gen-1 and Gen-2 implemented; live qualification pending):**
    Gen-1 remains selected for `27140130` and `27184849`. The
    [Gen-2 runtime tables and hooks](mods/core-optimizations/src/tow_chain_opt.cpp)
    cover Staging `27267753`, `27290801`, and `27314317`, with the 4×4
    block-tridiagonal factor/solve lanes and allocation-free NodeContact sort.
    [Native solver tests](mods/core-optimizations/tests/test_gen2_solver.cpp)
    cover positive-definite and mixed-KKT chains, slack edges, singular edge
    cases, and contact-sort ordering. Heavy multi-chain and winch-around-tree
    gameplay still needs live profiling and parity checks. Further narrowphase
    caching, free-node assembly shortcuts, and geometric-stiffness acceleration
    remain profiling-led proposals.
  - **Core and Multiplayer Optimizations (Staging profiles implemented; live verification pending):**
    Both plugins already select executable-SHA-256 profiles for `27314317`,
    `27290801`, `27267753`, `27184849`, and `27140130`.
    [Core initialization](mods/core-optimizations/src/plugin_main.cpp) and
    [Multiplayer initialization](mods/multiplayer-optimizations/src/plugin_main.cpp)
    select those profiles; the manifests declare the same build set.
    Remaining qualification includes official Luau mod-sync interactions,
    fifth-player admission, a full 16-player lobby, upper-slot disconnect/reuse,
    and shared tow behavior on matching peer installations.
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
  - *Host diagnostics implemented; callback resilience pending*: the
    [runtime host](host/host.cpp) already extracts and logs the game's embedded
    12-hex commit ID from its `.rdata` section.
    [Host tests](host/tests/test_host_core.cpp) cover the supported layouts,
    ambiguous matches, and invalid hex. Fault-isolation guards around
    host-dispatched third-party UI callbacks remain an evaluation task and must
    preserve host state when a callback fails.
  - *`asset-overlay` survival implemented; authoring follow-ups pending*:
    unknown-build AOB reads already support full overrides, key-level `.toml`
    merges, `[[site_edit]]` application, and `MemoryBuffer` service overrides.
    The [shared pipeline tests](mods/asset-overlay/tests/test_asset_overlay.cpp)
    cover merge/edit composition and survival scratch-path handling.
    [Known boundaries](specs/asset-overlay.md)
    remain: virtual file/directory discovery through `findEntry`, `isDir`,
    and `listDir`, plus the native Asset Overlay settings UI, require a known
    build. Direct reads of new virtual/fallback files remain supported.
    Optional one-time read-path logging and standalone `mod.toml` drop-in
    discovery without the desktop loader are still authoring proposals.
  - *Native legacy `[[catalog]]` / third-party event-bus evaluation*: keep
    deprioritized behind the Two-Lane Official `format = 1` modding path plus
    `[chainload]` coexistence unless a concrete gap remains once official
    modding promotes to `public`.
