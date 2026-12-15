# Repeatable checks

Start with the smallest layer that covers the changed behavior. Use a new output directory outside the checkout for each run. The runner saves a full log and a JSON receipt, then removes its temporary build and test files.

```sh
python3 scripts/run_checks.py --profile quick --out ../dirt-town-checks/quick-001 --require-no-skips
python3 scripts/run_checks.py --profile loader --out ../dirt-town-checks/loader-001 --require-no-skips
CXX=clang++ python3 scripts/run_checks.py --profile native --out ../dirt-town-checks/native-001 --timeout 1800 --require-no-skips
```

| Profile | Purpose | Requirements |
|---|---|---|
| `quick` | Steam/profile discovery, Apply input validation and recovery journal, installed-mod status, save-set round trips, dependency rules, native-hook audit, Workshop discovery, mod library, diagnostics and release holds | Python standard library; no game, display or compiler |
| `loader` | Quick checks plus broader import, deployment, rollback, saves, backups, package, update, provider and compatibility workflows | Python standard library |
| `native` | Existing host/plugin Win64 builds and C++ behavior suites | Clang/LLD/LLVM cross-tools; native Clang C++20 with matching ASan/UBSan runtimes on Linux |
| `desktop` | Both frontend flows, dialogs and recovery actions | PySide6, Tk and a private display |
| `full` | Existing complete unittest discovery, including packaging and asset checks | All dependencies above plus the requirements reported by individual tests |

`--list` shows exactly which modules a profile selects. The quick and loader profiles are deliberate subsets, not a replacement for complete discovery. `CXX` selects the compiler for the host-core, individual native plugin suites and Flowing Water tests; it does not replace the Win64 cross-compiler. An explicit unavailable compiler fails the affected test.

Use Clang with its matching sanitizer runtimes for the full native profile: some production headers use Clang-specific builtins. GCC can run selected portable suites, but it cannot qualify the complete native profile. Missing ASan/UBSan libraries are a toolchain failure; keep sanitizers and warnings-as-errors enabled.

The 27 native plugin suites have separate unittest methods, so a reported failure can be rerun without compiling every other suite. For example:

```sh
PYTHONPATH=tests:loader CXX=clang++ python3 -m unittest \
  test_plugins_freestanding.TestAllPluginsFreestanding.test_host_mp_terrain_opt -v
```

Receipts contain the commit, a digest of local changes, platform/Python, test IDs, timings, skips, failures, command and exit status. Failure and error tracebacks are flushed to the log immediately, including failed subcases, so a later compile cannot hide the diagnosis until the suite ends. A changed source tree during a run makes its qualification incomplete. A successful process with no collected tests cannot pass. `--require-no-skips` makes missing-toolkit and other skipped cases a failed qualification gate. Exit124 means timeout; the runner stops its child process tree and removes its own temporary directory. Existing output directories are never overwritten.

## Desktop checks

Use the project's offscreen visual-run workflow. On Linux, verify that the selected display is private to the test, then set `DT_TEST_PRIVATE_DISPLAY=1` and `DISPLAY` for the command. The runner forces Qt's offscreen backend. The marker confirms an already-created private display; it does not create or validate one. Do not point Tk at an interactive desktop. Keep the display alive until the tests exit and stop only the display process created for that run.

```sh
DT_TEST_PRIVATE_DISPLAY=1 DISPLAY=:YOUR_PRIVATE_DISPLAY \
  python3 scripts/run_checks.py --profile desktop --out ../dirt-town-checks/desktop-001 --require-no-skips
```

## Relating checks to gameplay

| Automated evidence | Follow-up in the game |
|---|---|
| Steam library ownership and profile discovery | Launch through the selected Steam installation; confirm the expected existing saves and bindings are visible. A successful URI handoff does not establish game startup. |
| Save-set and backup byte-preservation checks | Use a copied profile to save, return to vanilla, resume and restore. Qualify Steam Cloud separately. |
| Exact-byte native-hook audit and complete role mapping | Confirm the exact game/plugin hashes in runtime logs. The report is a preview; it does not make an unsupported native DLL executable. |
| Audio fallback/readiness and replacement DSP checks | Compare Off, Blend and Replace at idle and throttle; correlate bounded audio diagnostics with what is heard. |
| Multiplayer admission and protocol bounds | Verify matched real peers at the fourth/fifth and maximum-slot boundaries, departure/reconnect and full-session rejection. Synthetic callbacks cannot establish Steam transport behavior. |
| Shader/material and GUI layout checks | Inspect the intended scene and preset or dialog at the target resolution. Compilation and screenshots of another scene cannot establish rendered parity. |

### Native plugin smoke checks

Use a fresh copy of the exact stock files and a disposable profile for each configuration. Disable Steam Cloud for the test account and verify the stock checksums before and after each run. Keep input confined to the private game window. Stop the sequence if the active window, executable, resolution or expected scene changes.

1. Verify the host build ID and active plugin count. Open **UNIVERSAL MODS** on the title screen and check all pages. The stock **MODS** button opens official packages. The built-in manager replaces the legacy In-game Mod Control plugin.
2. Load Flower Hill. For Engine Sounds, use Replace and record starter engagement, sustained idle, throttle, return to idle and engine shutdown on two stock vehicles. Check that replacement stays ready when the starter disengages above the running threshold. Check for zero voices after shutdown. Keep a separate listening check for the audible mix.
3. Exercise standalone Materials without Vehicle Optimization, then with it. Verify the stock and optimized vertex layouts both reach gameplay without pipeline failures. Compare the same camera view for grass, dirt and gravel. Check Visual Overhaul and Heavy Shaders in separate runs.
4. Test each upscaler separately with a verified local provider. Confirm the render and output sizes from logs across a quality switch. Record native fallback separately from active upscaling. Exit through the menu and verify a clean shutdown.

For each live check retain a compact receipt covering source revision, exact game build/hash, mod hashes, copied-profile identity without account IDs, scenario, expected/observed result, relevant log excerpt and only necessary screenshots. Record unavailable builds, hardware and real peers as unverified. Keep those limits in release notes.
