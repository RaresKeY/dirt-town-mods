"""Distribution holds and partial-build policy shared by tooling and release audits."""

# Resolution Picker remains under review after Nexus file 630. Keep source/profile
# auditing and direct developer builds available, but do not distribute any variant.
HELD_RELEASE_MOD_IDS: frozenset[str] = frozenset({"resolution-picker"})

# Steam builds whose native plugin support covers only a verified subset of plugins
# (plus the built-in runtime host menu). Any build absent from this mapping is expected
# to have full coverage across all audited native plugins.
PARTIAL_SUPPORT_BUILDS: dict[str, frozenset[str]] = {
    "27535554": frozenset({
        "asset-overlay",
        "flowing-water",
        "materials",
        "heavy-shaders",
        "visual-overhaul",
        "outlines",
        "ingame-control",
    }),
}
