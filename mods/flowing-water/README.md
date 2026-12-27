# Dirt Town Flowing Water (`mods/flowing-water/`)

Standalone classic 2D flowing-water shader mod for **Dirt Town** (Steam App `5275590`, Builds `27700264`, `27634278`, `27601761`, `27535554`, `27489676`, `27427751`, `27397682`, `27366926`, `27314317`, `27290801`, `27267753`, `27184849` and `27140130`).

## Features

- **Classic 2-Phase UV Flow Advection**: Uses Dirt Town's real simulated 2D water velocity field (`TEXCOORD3`) with Valve-style dual-phase flow advection + exact `SampleGrad` mip derivatives (zero phase-wrap seams) and continuous crossing ripple layers.
- **Self-Contained Seamless 512×512 2D Water Texture (1.33 MiB VRAM)**: Synthesized deterministically in freestanding C++20 on a background thread during startup (~10 ms) with 10 periodic mip levels and 8× anisotropic repeat filtering:
  - `R, G`: Multi-scale Gerstner-trochoid wave normals (Toksvig-damped mips to eliminate horizon shimmer)
  - `B`: Domain-warped periodic toroidal Voronoi (`F2 - F1`) underwater caustic filament web
  - `A`: Organic cellular bubbly foam-lace web
- **Cheap High-Impact Water Shader Tricks**:
  - Perturbed live `V_0` analytical sky-horizon-sun Fresnel reflections
  - Dual-lobe sun specular sparkle glints
  - Shallow-to-deep Beer-Lambert color absorption + fake underwater dancing caustics
  - Animated shoreline lapping foam + rapids & cascade whitewater (while bypassing stock's expensive 18–36-tap streak loop)
  - Subtle backlit wave-crest subsurface scatter
  - Preserves stock sea ice, atmospheric fog, clustered headlights/work lamps, culvert clipping, and smooth G-buffer normals (zero outline flicker)
- **Zero-Reload Live Controls**:
  - **Settings → Graphics → Flowing Water**: `Classic 2D Flow` *(default)*, `Crisp Stream`, `Calm Glass`, `Stylized Retro 2D`, `Stock (Off)`
  - **MOD SETTINGS → FLOWING WATER**: Live tuning for Wave Ripples, Flow Speed, Shore & Rapids Foam, Underwater Caustics, Sun Sparkle, and Water Clarity, persisted atomically to `<game_dir>/dt_flowing_water.toml` (`DT_FLOWING_WATER=<preset>` launch override).
- **Zero Conflicts**: Coexists cleanly with `visual-overhaul`, `heavy-shaders`, `materials`, `dlss`, `fsr`, `outlines`, and all vehicle/optimization plugins (`+1` `Texture2D` sampler at `space2[1]`, `cb2` `WaterParams`).
