# Dirt Town Class-1 Baja 1-Seater Buggy Mod (`baja-buggy`)

Standalone Dirt Town vehicle pack (`baja_buggy.dll`, requires `vehicle-framework`) adding the **Class-1 Baja 1-Seater Turbo Buggy** (`dt_buggy_maverick`).

## Included Assets
- **Mesh (`assets/buggy_1seater.qh4m`)**: 43-part articulated QH4M v2 CAD mesh (`122,868` triangles, `46` chunks, canonical `+X` left / `+Y` up / `+Z` forward, 4-corner articulated double wishbones, coilovers, tie rods, rear CV half-shafts, in-barrel ventilated disc brakes, 29" forged beadlock knobby tyres with `r <= 0.194 m` rigid rims, steering wheel, cockpit RPM/boost gauges, dual radiator fans, roof LED lightbar, and swinging rear tow ring).
- **Custom Engine Bank (`assets/audio/banks/utv_turbo_i3/`, 17 WAVs)**: Self-contained clean-room 48 kHz mono PCM16 900cc Turbo I3 CVT bank driven directly by `vehicle-framework`'s embedded 48 kHz engine synthesizer (zero dependency on `engine-sounds`).
- **Spatial Off-Road & Suspension SFX (`assets/audio/sfx/buggy/`, 12 WAVs)**: Clean-room 48 kHz mono PCM16 bypass coilover compression, heavy landing bottom-out, droop rebound clack, gravel & dirt drift loops, turbo wastegate flutter BOV, rally handbrake ratchet, gear shift clunk, twin electric radiator fans, chromoly chassis impact, sport horn, and beadlock tyre air-down hiss.
- **Physics & Equipment**: Long-travel coilover suspension (`340 mm` front / `380 mm` rear), front powered 20 m recovery winch + rear tow hitch + cage lift eye, dual undercarriage toggle (custom 29" beadlocks vs stock truck tyres), and 5-zone custom paint via `vehicle-framework`.
