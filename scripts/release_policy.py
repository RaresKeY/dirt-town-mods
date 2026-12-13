"""Distribution holds shared by package construction and release receipt auditing."""

# Resolution Picker remains under review after Nexus file 630. Keep source/profile
# auditing and direct developer builds available, but do not distribute any variant.
HELD_RELEASE_MOD_IDS: frozenset[str] = frozenset({"resolution-picker"})
