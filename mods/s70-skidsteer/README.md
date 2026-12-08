# Dirt Town S70 Compact Skid-Steer Mod (`s70-skidsteer`)

Standalone Dirt Town vehicle pack (`s70_skidsteer.dll`, requires `vehicle-framework`, recommends `engine-sounds`) adding the **S70 Compact Skid-Steer Loader** (`dt_skidsteer_compact`).

## Included Assets
- **Mesh (`assets/skidsteer_compact.qh4m`)**: 27-part articulated QH4M v2 CAD mesh (`58,274` triangles, `34` chunks, canonical `+X` left / `+Y` up / `+Z` forward, `12-16.5` deflation-ready tyres with `r <= 0.219 m` rigid steel rims, coaxial telescoping lift & tilt cylinders, sloped A-pillar cab door, flush windshield wiper, air-ride cab seat, 2-axis ISO joysticks, foot pedals, cooling fan, and roof amber strobe beacon).
- **Custom Engine Bank (`assets/audio/banks/skidsteer_diesel_i4/`, 17 WAVs)**: Clean-room 48 kHz mono PCM16 2.4L 4-cylinder hydrostatic turbo-diesel bank registered automatically with `dt.engine_sounds` (`idle/mid/high/overrun` ext+cab, `start/stop`, twin-pump hydrostatic drive whine, turbo spool/relief, governor bark, chevron gravel scrub).
- **Spatial Mechanical & Cab SFX (`assets/audio/sfx/skidsteer/`, 15 WAVs)**: Boom raise/lower, bucket tilt, hydraulic relief stall, bucket dirt scrape, ground slam, end-stop clonk, quick-attach pin lock, cab door open/close, BICS lap-bar latch, wiper sweep, OSHA reverse safety beeper, dual-tone horn, and tyre air-down hiss.
- **Physics, Controls & Collision**: Hollow 6-panel bucket collision (`100%` open interior cavity), `mount = "tyre"` deflation with 3 pressure presets (`310 / 220 / 140 kPa`), Quick-Attach Bucket XOR Pallet Forks swap, dual undercarriage toggle (12-16.5 HD wheels vs stock Bandvagn tracks), and Dirt Town-inspired Classic / Farm-Sim / Track-Levers / Gamepad / Dual-Stick ISO controls via `vehicle-framework`.
