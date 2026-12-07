# Dirt Town Mods Roadmap

[Current downloads and release notes](https://github.com/RaresKeY/dirt-town-mods/releases)

## Planned

- **More Windows playtesting.** Test live gameplay on native Windows with DLSS
  and several mods enabled together. The portable loader already passes a
  Windows launch check.
- **More detail on terrain and loose material.** Add an optional graphics mod
  for finer surface detail on dirt, gravel, and other ground materials.
- **More detail on machines and scenery.** Add a separate texture pack for
  materials such as painted metal, tires, and vegetation, with an in-game
  switch. Both graphics packs are planned as installs through the Mod Loader.
- **Co-op tow-chain networking audit (TODO).** Investigate tow-chain behavior,
  ownership handoffs, and multi-peer sync overhead in co-op sessions (kept
  separate while tow-chain solver optimizations proceed independently).
- **16-player co-op live multi-peer testing.** Verify live 9–16 player Steam
  co-op joins, full-session rejection, reconnect slot reuse, avatar sync, and
  bed/terrain updates with `core-mp-optimizations` and `tow-optimization`.
- **Unified optimizations mod evaluation (TODO).** Later evaluate combining
  `core-mp-optimizations` and `tow-optimization` into one combined optimizations
  mod once both optimization tracks stabilize.
