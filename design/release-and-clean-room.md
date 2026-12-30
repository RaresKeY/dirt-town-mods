# Release Readiness and Clean-Room Boundary

## Goals

1. Keep this public repository strictly clean-room: zero stock game files, zero
   third-party vendor binaries, zero credentials or personal identifiers, and
   zero private negative-guard fixtures inside tracked tests or scripts.
2. Keep build-support declarations synchronized across the loader, runtime host,
   plugin manifests, hook catalog, release packager, and public docs so new game
   updates never produce silent mismatches or unexpected plugin rejections.

## Why Plugins Fail Closed on New Game Builds

Native plugins hook version-specific engine locations and struct layouts. Each
`mods/<slug>/mod.json` declares `supported_steam_builds` and
`supported_exe_sha256`. On startup, both the desktop loader (`loader/core.py`)
and the runtime host (`host/host.cpp`) check `dirttown.exe` by SHA-256 and skip
pinned plugins when a build is absent from the manifest. This protects players
from crashes and save corruption when Steam pushes a new Public or Staging
branch build before every plugin has been ported and verified.

## Single Source of Truth for Policy

- `scripts/release_policy.py` defines:
  - `HELD_RELEASE_MOD_IDS`: audited plugins excluded from release downloads.
  - `PARTIAL_SUPPORT_BUILDS`: Steam builds whose verified native coverage is a
    deliberate subset of audited plugins (plus the built-in runtime host menu).
    Every build absent from this mapping must have full coverage across all
    audited plugins.
- `scripts/verify_plugin_offsets.py` imports `PARTIAL_SUPPORT_BUILDS` instead of
  maintaining a duplicate list.
- `scripts/build_release.py` formats the Runtime Only README build summary from
  `loader/verify.py` (`KNOWN_STOCK_BUILDS`, `KNOWN_BUILD_LABELS`) and
  `PARTIAL_SUPPORT_BUILDS` so release documentation cannot silently lag behind
  newly added builds.

## Automated Clean-Room & Recognition Checker

`scripts/check_release_readiness.py` runs in CI and before cutting any release:

- **Build & manifest parity**: checks `KNOWN_STOCK_BUILDS`,
  `KNOWN_BUILD_LABELS`, `verify_plugin_offsets.BUILD_SHAS`, every
  `loader/stock-files*.sha256` `dirttown.exe` entry, every `mods/*/mod.json`
  build/SHA array (matching `PARTIAL_SUPPORT_BUILDS`), `host/host_core.h`
  `supported_shas` array headroom (before hitting truncation limits),
  `loader/native-hook-catalog.json` release/build/mod parity, and public doc
  coverage (`README.md`, `PROVENANCE.md`, `specs/_readme.md`,
  `specs/mod-loader.md`).
- **Generic clean-room hygiene**: enforces allowlisted tracked binaries/media,
  valid headers (`.png`, `.qh4m`, `.wav`), absence of nested archives or
  forbidden game/vendor files in release ZIPs, All-in-One Bundle `#1`/`#2`
  top-of-downloads ordering plus `SHA256SUMS` coverage, and generic
  credential/home-path patterns without embedding any private literals.
- **Real-loader package recognition (`--dist <dir> --check-packages`)**: runs
  `loader.package_check.check_package()` on every standalone mod ZIP with its
  sibling dependency ZIPs to verify import classification, dependency closure,
  and compatibility across every declared build before publication.

## Planned Loader & Host Recognition Improvements (Next Minor Release)

1. **Expand `supported_shas` buffer before build #14**: increase
   `DiscoveredPlugin::supported_shas` in `host/host_core.h` from `1024` bytes to
   `4096` bytes and check the return value of `extract_json_array_raw_in()` so a
   manifest array overflow fails loudly instead of silently clearing the list.
   (Deferred past `v0.7.8` to preserve compiled host digest parity with the
   published `v0.7.8` hook catalog.)
2. **Actionable mismatch messages**: update `host/host.cpp` and `loader/core.py`
   skip/rejection strings to name the plugin's newest supported builds/branches
   (instead of only the legacy baseline `steam_build_id` `27184849` or a generic
   manifest-exclusion sentence).
3. **High-DPI Steam Installation panel ergonomics**: add scrolling or a balanced
   split layout for the Steam Installation section on ultrawide monitors using
   200% display scaling.
