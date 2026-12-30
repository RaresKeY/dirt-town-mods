# Dirt Town Visual Overhaul (`visual-overhaul`)

**Install the desktop Universal Mod Loader first.** Import the original ZIP, select Visual Overhaul and use **Apply to Steam**. The desktop loader rebuilds shaders from your local game files. The official mod menu and Runtime Only cannot perform this step.

For more visible tire tracks, choose **Mod Settings → Visual Overhaul → Custom Presets → Natural Soil**. It uses the game's terrain and loose soil, with lighter contact shadows and less color bounce. Vehicle finishes, trees and grass stay enhanced. To compare the same trail with the default look, switch back to Full Heavy. Neither choice changes your save.

Unified freestanding Win64 visual runtime and multi-lane shader pack for **Dirt Town** (Steam App `5275590`, Builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849` and `27140130`).

Combines Heavy PBR + on-the-fly CPU GeoVert8 vehicle wear, 1K Clean PBR vehicles, hex anti-tiled 1K PBR terrain/foliage/particles, pure-HLSL procedural ground & particles, selectable Grass modes (including zero-GPU-cost **Disabled (Hidden / +FPS)**), embedded SM 6.2 screen-space GTAO + sun contact shadows + colored bounce, user-editable TOML presets, and true dynamic VRAM unloading into one plugin (`visual_overhaul.dll`).

## Categories & Per-Lane Shader Routing

| Category | Modes | Shader Lane | Atlas VRAM |
|---|---|---|---|
| **Vehicles** | `Heavy PBR + Wear` / `1K Clean PBR` / `Stock` | `shaders/` (+ GeoVert8) / `shaders_clean/` (no GeoVert8) / Stock | 1K BC7 / 1K BC7 / 0 |
| **Ground & Terrain** | `1K PBR` / `Procedural` / `Stock` | `shaders/` / `shaders_procedural/` / Stock | 1K BC7 / 0 / 0 |
| **Particles & Soil** | `1K PBR` / `Procedural` / `Stock` | `shaders/` / `shaders_procedural/` / Stock | 1K BC7 / 0 / 0 |
| **Foliage & Trees** | `1K PBR` / `Stock` | `shaders/` / Stock | 1K BC7 / 0 |
| **Grass** | `v5 3D Blades` / `Tileable 1K` / `Stock` / `Disabled (Hidden / +FPS)` | `shaders/` (`grass_vs`+`grass_fs`+`grass_tuft_fs`) / `shaders_clean/` (`grass_fs`+`grass_tuft_fs`, stock `grass_vs`) / Stock / Draw-Skip (`0.00 ms`) | 1K BC7 / 1K BC7 / 0 / 0 |
| **GTAO & Contact** | `Auto (Follow Graphics)` / `Fast (Half-Res)` / `High (Half-Res)` / `Ultra (Full-Res)` / `Off` | Embedded SM 6.2 Compute + Composite | 0 MiB when Off |
| **Edge Wear** | `Off` / `Subtle` / `Standard` / `Heavy` | Live `cb3` (`VisualParams`, Heavy vehicles only) | — |
| **Glass Polish** | `On` / `Off` | Live `cb3` (`VisualParams`, Heavy vehicles only) | — |
| **Outline Polish** | `Editorial` / `Stock` | `shaders/outline_fs.dxil` / Stock (cooperates live with `outlines.dll` via `"dt.heavy_shaders"` v1) | 0 |
| **Quality Scaling** | `Auto (Follow Graphics)` / `Full (Ultra)` | Live `cb3` fades, hex-LOD, aniso tier, and Auto GTAO | — |

## Built-In & User-Editable Presets

Built-in presets selectable in **Settings → Graphics** and **MOD SETTINGS → VISUAL OVERHAUL**:

- **Full Heavy** *(default)*: Heavy PBR + Wear vehicles, 1K PBR ground/particles/foliage, v5 3D grass blades, GTAO Auto, Wear Standard, Glass On, Editorial Outlines, Quality Scaling Auto.
- **Clean 1K (Light)**: 1K Clean PBR vehicles (no GeoVert8 CPU baking or slot extension), 1K PBR ground/particles/foliage, v5 3D grass, GTAO Off (0 GTAO RTs), Wear Off, Glass Off, Stock Outlines.
- **Target Look**: Heavy PBR + Wear vehicles, 1K PBR ground/particles/foliage, v5 3D grass, GTAO High, Wear Standard, Glass On, Editorial Outlines.
- **Vehicles + AO**: Heavy PBR + Wear vehicles, Stock world/particles/foliage/grass, GTAO Auto, Wear Standard, Glass On, Editorial Outlines.
- **Procedural (0 VRAM)**: Stock vehicles/foliage/grass, Procedural ground & particles, GTAO Off — **0 MiB GPU atlas VRAM + 0 MiB GTAO VRAM**.
- **Performance (No Grass)**: Stock vehicles/foliage, Procedural ground & particles, **Grass Disabled (Hidden / +FPS)**, GTAO Off — **0 MiB atlas + 0 MiB GTAO + 0.00 ms grass GPU cost**.
- **Stock (Off)**: Master disabled, GTAO Off, instant bypass and full dynamic resource release.

### Custom TOML Presets (`presets/*.toml`)
Drop up to 16 `.toml` files into `mods/visual-overhaul/presets/` to add custom selectable presets. Five editable templates ship with the pack.
- `natural-soil.toml`
- `clean-meadow.toml`
- `heavy-industrial.toml`
- `performance-no-grass.toml`
- `procedural-zero-vram.toml`

## True Dynamic VRAM & GPU Unloading

- **Material Atlas (`materials.dtmat`)**: Background prefetch only starts when at least one atlas-backed category (or external atlas pack) is active. Switching to a zero-atlas preset (`Procedural (0 VRAM)`, `Performance (No Grass)`, or `Stock (Off)`) waits for GPU idle, reloads shaders, and immediately frees `albedo_tex` and `normal_tex` (**0 MiB VRAM**). Re-enabling any 1K PBR category lazily re-uploads `materials.dtmat`.
- **GTAO Render Targets**: Whenever resolved GTAO is `Off` (manual `Off`, `Master = Off`, or `Auto` on Low graphics), all 5 `RGBA16F` render targets are immediately released (**0 MiB VRAM**, `0.00 ms` Pass D).
- **GeoVert8 Geometry Analysis**: Skipped completely when `Vehicles` is not `Heavy PBR + Wear` (0 CPU bake cost and 0 MiB GeoVert8 VRAM; leaving Heavy releases companion GPU VBs immediately while switching into Heavy mid-session materializes GeoVert8 for all already-loaded meshes cleanly). Standalone `1K Clean PBR` works with or without `vehicle-optimization`.

## Grass: Disabled (Hidden / +FPS)

Tracks `grass_vs` and `grass_tuft_fs` shader handles at creation time and flags matching graphics pipelines. When **Grass = Disabled (Hidden / +FPS)** is active, tracked grass draw calls (`SDL_DrawGPUPrimitives`, `SDL_DrawGPUIndexedPrimitives`, `SDL_DrawGPUPrimitivesIndirect`) are skipped at `0.00 ms` GPU cost while `scrub_vs` bushes/shrubs/flowers and all terrain/gameplay remain 100% intact. Switching between **Stock** and **Disabled (Hidden / +FPS)** requires **zero shader reload** and takes effect on the next frame.

## Configuration & Environment Overrides

- Persisted atomically to `<game_dir>/dt_visual_overhaul.toml`.
- On first launch (when `dt_visual_overhaul.toml` does not yet exist), automatically performs a one-way fallback import from existing `dt_heavy_shaders.toml` or `dt_materials.toml` if present.
- Lock a preset at launch via `DT_VISUAL_OVERHAUL=<preset>` (`full`, `clean`, `target`, `vehicles_ao`, `procedural`, `performance`, `off`, or any custom preset filename stem from `presets/`).

## Cross-Mod Compatibility

- **Conflicts**: `materials`, `heavy-shaders` (Visual Overhaul supersedes both).
- **Recommended**: `vehicle-optimization` (cooperates automatically via `"dt.vehicle_opt"` v1/v2 baked-bevel service and priority-independent shader routing).
- **Outlines**: Publishes `"dt.heavy_shaders"` v1 so `outlines.dll` switches live between Editorial polish and fast 0-copy pipelines without restarting.
- **External Packs**: Discovers third-party `dt_mods/<pack>/mod.toml` and `mods/<pack>/mod.toml` shader/atlas packs (strictly skipping plugin directories and `mod.json`-only folders).

## Standalone Installation

```bash
python3 install.py install --game "/path/to/Dirt Town"
python3 install.py status --game "/path/to/Dirt Town"
python3 install.py uninstall --game "/path/to/Dirt Town"
```

## Building from Source

```bash
python3 mods/visual-overhaul/build.py --dxc /path/to/dxc --out visual_overhaul.dll
# or using an unpacked DXC directory (bin/dxc + lib/):
python3 mods/visual-overhaul/build.py --dxc-dir /path/to/dxc-unpacked --out visual_overhaul.dll
```
