# Official Modding Strategy & Two-Lane Architecture (Forward-Looking Design)

> **Living design document (Snapshot: `2026-12-09`).** Dirt Town's official vehicle/machine modding API is actively evolving on Steam's `staging` branch (`format = 1`). Limits, schemas, multiplayer behavior, and developer priorities are expected to change before and after public release. Re-evaluate the tables and porting triggers below whenever official builds or sample SDK updates ship, rather than treating staging rules as permanent constraints.

## 1. Strategic Thesis: Two Permanent Lanes

Dirt Town's official modding system and this repository's native `version.dll` plugin ecosystem serve **different, complementary roles**. Moving toward officially supported modding does **not** mean abandoning the Native Mod Loader; it means splitting content cleanly across two lanes managed side-by-side by the Universal Mod Loader ([specs/mod-loader.md](../specs/mod-loader.md)):

1. **Lane A — Official Supported Modding (`<profile>/mods/` & `<profile>/sites/`):**
   - Zero-patch-breakage across game updates, mod-removal-safe saves, official forward-station integration, built-in multiplayer content-code parity checks, and future Steam Workshop distribution.
   - Best home for **custom maps & site economies**, **trailers, buckets, and loader attachments**, **new stock-style machines**, and **Official Editions** of our custom vehicles once the official API exposes the primitives they need.
2. **Lane B — Native Mod Loader & Runtime Plugins (`version.dll`, `mods/` / `dt_mods/`, `dt_overlays/`):**
   - Permanent home for **everything outside the official sandbox**—graphics/upscaling, custom textures and shaders, stock-machine audio overhauls, CPU/GPU/netcode/16-player optimizations, non-destructive `data.pack` / TOML overlays, on-foot player abilities, and **Full/Native Editions** of complex vehicles that rely on PBR textures, custom cockpit HUDs/gauges, multi-seat IK, or bespoke terrain/physics mechanics.

The Universal Mod Loader (`v0.5.0+`) already bridges both lanes in one workflow: it classifies and deploys Native plugins, Official `format = 1` mods (`<profile>/mods/<id>/`), Custom Maps (`<profile>/sites/<name>/`), Overlays, Community packages, and Chainload/Proxy DLLs, while **update-safe survival mode** keeps Official mods, Maps, and survival-eligible packages running across newer game builds while pinned native DLLs wait safely for build updates. For the broader multi-loader coexistence rationale and staged ABI intake proposal, see [design/chainload-and-staged-abi.md](chainload-and-staged-abi.md).

---

## 2. How Dirt Town's Official Modding Approach Works (Observed `format = 1` Baseline)

Rather than exposing a native C/C++ plugin ABI or arbitrary asset/code overrides, Dirt Town's developer is building a **strictly declarative, classless, sandboxed machine format**:

- **Classless composition over fixed vehicle types:** Nothing in an item `.toml` declares "skid steer" or "helicopter." A machine is composed from orthogonal primitives:
  - `[[body]]` rigid bodies with `[[body.box]]` colliders, optional ground-cutting `edge`, and `grains` support (up to **33 bodies**).
  - `[[joint]]` (`hinge` or `slider`, up to **32 joints**) with `[joint.ram]` hydraulic drives.
  - `[tyres]` + `[[axle]]` (up to 16 axles) **or** `[tracks]` (2 belts; currently mutually exclusive with axles).
  - `[seat]` (1 seat max), `[camera]` (chase `distance_scale`, `work`/`drive` preset, `speed_full`, `elevation_offset_deg`), `[drive]`, `[hitch]` (`drawbar`), `[[mount]]` (`drawbar` or large-loader `bracket`; mutually exclusive with `[seat]`).
  - `[[bucket]]`, `[[intake]]` + `[[outlet]]` (up to 4 outlets; intakes currently restricted to bracket-mounted loader attachments), `[[recovery]]` tow eyes, `[[control]]` (including on-foot `foot` controls), `[[cylinder]]`/`[[link]]`/`[[rocker]]` automatic visual kinematics, and `[[sound]]` (up to 8 mono 16-bit PCM `.wav` files).
- **Dual-VM sandboxed Luau scripting (MP-safe by construction):**
  - `[script]` (`step(dt)`, ~60 Hz) runs **only on the peer simulating the machine** (owner/driver). Reads inputs, contacts, wheel soil telemetry, bucket loads, and chain pulls; applies drive/ram/force/torque/intake/outlet commands.
  - `[render]` (`render(dt)`) runs **on every peer** (driver + spectators) to drive audio. Deliberately isolated in a separate Luau state so it cannot read `[script]` globals—it reads only replicated/local `machine.*` state, forcing mods to behave consistently for remote watchers.
  - **Strict sandbox boundaries:** Own-machine-scoped only; no file, network, clock, `require`, terrain-mutation, or cross-machine APIs; script globals are **never saved or replicated** (scripts restart on load, late join, or driver handoff); hard CPU/instruction/memory ceilings (4 MB RAM, 20 ms/call, 150 ms/s) halt only the offending script while the machine continues.
- **Zero-texture, stock-aesthetic packed mesh format (`DIGM` `.mesh`):**
  - Authored as glTF 2.0 `.glb` and packed offline via the official packer into `DIGM` `.mesh`.
  - **Textures and images are deliberately disallowed** to preserve stock visual cohesion. Appearance uses `COLOR_0` vertex colors + fixed stock material slots (`paint`, `trim`, `rubber`, `steel`, `dark`, `glass`, `lamp`, `beacon`, `baked`, `mirror`) + up to 32 `[paint]` areas (`slot:area`).
  - Staging Dec 8 model caps: **16 MiB packed `.mesh`**, **1,024 parts**, **2,048 primitives**, **4,096 mirror tris**, **20 m** reach; item files 256 KB, scripts 64 KB, sounds 2 MB (~87 s total per mod), baseline JPEG cards `<item_id>.jpg` (`640×480`).
- **Fail-closed schema, safe saves, and content-hashed MP:**
  - Flat folder per mod under `<profile>/mods/<folder>/`, loaded once at startup. Any unknown key, missing required key, or out-of-range number rejects the whole mod (no silent clamping).
  - Removing a mod skips its machines without breaking saves and restores them when re-added (resetting joints to rest if topology changed).
  - Multiplayer computes an **8-hex-digit content code** across every file the game reads; mismatched mod sets or hashes refuse the join cleanly (no automatic download yet; Steam Workshop vehicle distribution is planned).
  - Modded vehicles/trailers/attachments currently spawn **free at the forward station** (loose objects like pallets do not appear on the station board).

---

## 3. Portfolio Plan: What Stays Native vs. What Moves / Dual-Ships

| Mod / Category | Planned Lane | Current Fit & Rationale |
|---|---|---|
| **Graphics & Upscalers** (`dlss`, `fsr`, `resolution-picker`, `outlines`) | **Lane B (Native permanently)** | Requires D3D12/swapchain/shader/settings hooks the official sandbox will never expose. |
| **Textures, Shaders & Environment** (`materials`, `heavy-shaders`, `visual-overhaul`, `flowing-water`) | **Lane B (Native permanently)** | Official format intentionally bans textures and exposes no shader/render pipeline hooks. |
| **Stock Audio Overhaul** (`engine-sounds`) | **Lane B (Native permanently)** | Official `[render]` only controls a mod machine's own sounds, not stock vehicles. (Clean-room WAV banks can still be reused inside Official Edition vehicles as mono PCM loops.) |
| **Engine, Physics & Co-op Optimizations** (`core-optimizations`, `tow-optimization`, `multiplayer-optimizations` / 16p) | **Lane B (Native; shrink only if devs upstream equivalents)** | Engine/netcode patches belong natively; retire individual patches only when stock builds adopt equivalent optimizations. |
| **Overlays & Mod Control** (`asset-overlay`, `ingame-control`) | **Lane B (Native permanently)** | Non-destructive `data.pack` / TOML overrides and native plugin toggling stay with the loader/runtime. |
| **On-Foot Player Abilities** (`ridge10-glider`) | **Lane B (Native permanently)** | Official API models station-spawned machines (`[seat]`), not on-foot jump deployment or prone harness character IK. |
| **Custom Maps & Site Economy** (future maps, `[loadout]` ore-delivery sites) | **Lane A (Official-first)** | Native `<profile>/sites/` and Steam Workshop map path; document and test against shipped editor/site TOML rules. |
| **Trailers, Buckets & Loader Attachments** (new & standalone packs) | **Lane A (Official-first)** | Natural sweet spot for `drawbar` / `bracket`, `foot` controls, cutting `edge`, `[[bucket]]`, and `[[intake]]`/`[[outlet]]`. |
| **S70 Compact Skid-Steer** | **Dual-Lane (Native VF now; Official Edition later)** | Official staging already demonstrates a tracked skid steer with cutting bucket, pin hitch, hydraulic visuals, and Luau engine audio. **Keep Native VF** for PBR textures, live digital/analog cab gauges, seated IK, custom quick-attach forks, and shop economy; **build an Official Edition** once official custom track rendering stabilizes (after the planned official Dozer example). |
| **Class-1 Baja Buggy** | **Dual-Lane (Native VF now; Official Edition candidate)** | Clean mechanical fit for `[tyres]` + `[[axle]]` + `[drive]` + `[camera]` + `[[recovery]]`. Official Edition trade-offs today: vertex-colored finish only, no open-cab external driver visibility yet, and no native winch primitive yet. |
| **Quartz QH-400 Helicopter** | **Dual-Lane (Native now; Official Edition candidate)** | Official staging proves script-driven flight (`:force()`/`:torque()`), cargo hook, and chase camera scaling. Official Edition trade-offs today: single seat only (no co-pilot), no custom collective/VSI HUD, no continuous-spin rotor joint (`-175..175°` hinge cap), and no persistent script state. |
| **STRATA TX240 Tracked Rock Trencher** | **Lane B (Native VF for the foreseeable future)** | Currently blocked on official API by: fixed 2-belt `[tracks]` (no custom track shoes/closed rock chains), `[[intake]]` restricted to bracket attachments (no self-propelled spoil conveyor), no continuous-spin driven chains, and no script terrain excavation outside box `edge` cutting. Re-evaluate only if those primitives arrive. |
| **Future Vehicles** (simple loaders, trucks, dozers, utility rigs) | **Evaluate Official-first, Dual-Ship if PBR/HUD/custom mechanics justify it** | Default to authoring assets dual-export-ready so every new vehicle can ship an Official Edition cleanly and optionally gain a Native VF Edition if rich PBR/HUD/physics features add clear player value. |

---

## 4. Dual-Export Authoring Rules (Future-Proofing New Assets)

Even while a vehicle ships first on the Native Vehicle Framework, author its source assets so exporting an Official `format = 1` edition requires **no geometry rebuild**:

1. **Coordinate frame & rest pose:** Metres, `+Y` up, `+Z` forward, `+X` machine left, origin on ground center, all joints at `0` at rest, every node and vertex within `20 m`.
2. **Clean glTF 2.0 hierarchy:** Unique node names (`<= 31` bytes), **no node scale or matrix transforms** (translation + unit quaternion only), no skins/glTF animations, indexed triangles with normals, outward-wound closed shells (back-face culling check enforced by packer).
3. **Joint-aligned nodes & hydraulic pins:** Organize the node tree to match the physical joint tree with each body node at its joint pivot; place `[[cylinder]]` barrel/rod origins at their pins (verifying rod stays inside barrel across full travel) and `[[link]]`/`[[rocker]]` origins at pin/hinge pivots.
4. **Wheel hub convention:** Model each distinct wheel as a root node centered on its hub with axle along `+X` (left-side orientation, outer face toward `+X`), within `±5%` of declared tyre radius and `<= 0.55×` width per side.
5. **Material slots + vertex color parity:** Keep clean material group boundaries matching Dirt Town's machine slots (`paint:<area>`, `trim`, `rubber`, `steel`, `dark`, `glass`, `lamp`, `beacon`, `baked`, `mirror`, max `32` paint areas, max `4,096` mirror tris) and maintain a clean `COLOR_0` vertex-color export path alongside the PBR/texture pipeline used for `.qh4m`.
6. **Audio & scripting portability:** Keep vehicle audio loops available as clean mono 16-bit PCM `.wav` assets (`0.05–10 s`, `<= 2 MB`, seamless loops, `<= 8` per item). Design official Luau behavior to be **stateless across save/reload/handoff** (derive state from joints/telemetry) and author `[render]` scripts strictly from replicated `machine.*` readings (accounting for network quantization: loads to `1/255`, coarser `joint_ask` above 7–10 joints, and child bodies reporting root velocity on watching peers).

---

## 5. Forward-Looking Watchlist & Evolution Triggers

Because Dirt Town's developers are actively expanding official modding (for example, quadrupling packed mesh limits from 4 MiB / 256 parts / 10 joints to 16 MiB / 1,024 parts / 32 joints plus `[camera]` within a single staging iteration), treat current gaps as **evolving checkpoints**, not fixed assumptions:

| Expected Developer Evolution | What to Watch | Action Trigger for This Project |
|---|---|---|
| **Official stock-style examples (starting with Dozer)** | First detailed tracked official example + track visual/shoe setup | Unblocks building a tracked official fixture and evaluating an S70 Official Edition. |
| **Official API promoted from `staging` → `public`** | Public Steam build ID, finalized `format = 1` (or `format = 2`) schema, and updated `dirttown.exe` | Update Universal Mod Loader survival/official detection if format bumps; update pinned native plugins separately for the new public build ID. |
| **Steam Workshop vehicle distribution & MP mod sync** | Automatic peer download / Workshop ID resolution vs. manual content codes | Align Official Edition packaging (`mod.toml` IDs, `640×480` baseline `.jpg` cards, clean flat folders) for direct Workshop publishing. |
| **Staging multiplayer vehicle replication fixes** | Resolution of remote hitched-trailer overshoot/clipping and articulated joint flips | Run a 2-player host/client parity check (vanilla baseline → custom trailer → articulated rig) before claiming Official Edition MP support. |
| **Continuous-rotation / driven visual joints** | Official support for spinning rotors, augers, chains, and conveyors beyond `-175..175°` hinges | Enables faithful QH-400 rotor visuals and opens a path toward conveyor/trencher machinery. |
| **Self-propelled `[[intake]]`/`[[outlet]]` & custom track rigs** | Lifting the bracket-attachment-only `[[intake]]` restriction (distinct from the 4-outlet cap); custom animated track shoes / 4-pod / half-track | Re-evaluate TX240 Trencher and multi-pod tracked vehicles for Official Edition viability. |
| **Custom HUD / widget construction** | Modder-constructed HUD/widget API (not yet committed) | Unlocks native-grade S70 cab readouts and QH-400 collective/VSI instrumentation on the official lane. |
| **Open-cab driver visibility vs. usable multi-seat** | Treat opt-in external driver rendering and usable second seats (`[[seat]]`) as two distinct capabilities | External driver rendering completes open-cab Baja; usable multi-seat unlocks QH-400 co-pilot play. |
| **Official shop economy, winches & custom coupler standards** | Mod pricing/progression, official winch support, custom attachment standards | Allows Official Edition packs to participate in career progression and share custom quick-attach tools instead of spawning free-only. |
| **Map editor QoL, loading optimizations & water/prop simulation** | Shipped copy/duplicate hotkeys, automated thumbnails, water-retaining props/pumps | Update map authoring templates and revisit water/site-economy mod ideas if supported primitives land. |
| **Upstreamed game optimizations or features** | Engine load-time improvements, terrain/netcode optimizations, or official settings matching a native plugin | Re-benchmark overlapping native plugins (`core-optimizations`, `tow-optimization`, `multiplayer-optimizations`) on each major public release and retire redundant hooks cleanly. |

---

## 6. Porting & Verification Gate (Before Publishing Any Official Edition)

1. **Isolate profiles:** Never mix `staging` official experiments with the supported paid-build native test profile. Maintain separate clean stock, official staging, and native preview profiles.
2. **Prove small fixtures before full vehicles:** Validate in order: (a) simple trailer/attachment or wheeled fixture → (b) reduced tracked fixture after the official Dozer example ships → (c) Official Edition of Baja, QH-400, or S70 → (d) complex machines like TX240 only if blocking primitives ship.
3. **Verify live, not just offline:** Passing `mod_build.py` and schema load checks does not verify physics contact, bucket cutting/leakage, camera feel, save/reload restoration, or host/client multiplayer replication. Test all of those live on the target branch before shipping.
4. **Protect the stable native flow:** Official Edition experiments must stay completely decoupled from stable native GitHub/Nexus releases so existing players on the public branch never experience regressions.
