# ChordStudio Plugin Audit — Findings Ledger

**Date:** 2026-10-11 (ecosystem upgrade 2026-10-12) · **Scope:** every folder under
`plugins/` · **Verdict:** 4 plugins build and are discovered by the host; 3 folders are
not plugins; 1 library was fixed.

Reproduce a finding before trusting it; every claim below was executed, not inferred.

## Classification

| Folder | Kind | State |
|---|---|---|
| `Rompler` | VST3 instrument | builds; 211 checks pass; scanned |
| `aero-amp` | VST3 effect | fixed (deps) + builds; scanned |
| `mixology` | VST3 effect | **implemented from scratch** + ecosystem-integrated; scanned |
| `supalevel` | VST3 effect | **implemented from scratch**; scanned |
| `overlay-fx` | 6x VST3 | out of scope this pass (operator deprioritised) |
| `Open Mic/mic-preamp-modeler` | C++ library | fixed a real hang; not a VST3 |
| `808 designer` | docs only | not a plugin |
| `Aero Amp DSP` | Flowstone/WASM reference | not a plugin |
| `Percussion-VST-main` | web app | not a plugin |
| `temporal delay` | 37 MB archive file | not a plugin |

## Defects found and fixed

### F1 — mixology could not configure (13 missing C++ sources) · high
`plugins/mixology/CMakeLists.txt` declares `juce_add_plugin(Mixology)` with 13
`Source/*.cpp` files; none existed, and `ui/` was empty. Fixed by implementing all 13
files, a Vite WebView2 UI, and a test suite from the TypeScript DSP.

### F2 — supalevel could not configure (10 missing C++ sources) · high
`Source/Dsp/Fft.h` was the only file present; 10 sources missing. Fixed by implementing
all modules from `public/worklets/supalevel-processor.js`.

### F3 — `aero-amp/ui` pinned a non-existent dependency · high
`lucide-react@^0.450.0` does not exist (skip 0.449.0 -> 0.451.0). Bumped to `^0.554.0`;
added the `package-lock.json` that the CMake `npm ci` step requires.

### F4 — all three untracked plugins used `BUILD_TESTING` without enabling CTest · medium
`if(BUILD_TESTING) add_subdirectory(tests)` with nothing defining `BUILD_TESTING`, so a
standalone configure silently skipped the whole suite. Added `include(CTest)`.

### F5 — Open Mic `SaturationStage::process()` hangs before `prepare()` · high
`chunk = min(numSamples - done, maxBlock_ = 0) = 0` and `done += chunk` never advances:
an unbounded loop on the audio thread. Guarded + regression test + ctest TIMEOUT.

### F6 — SupaLevel engine emitted silence on the left channel · high
The OLA emit loop advanced the ring write index only for channel 1, so channel 0 received
one sample per frame. Caught by the latency test; rewritten to write both channels.

### F7 — SupaLevel reported latency disagreed with the measured delay · medium
Pipeline delay is `prefill (1024) + OLA group delay (768) = 1792`. Decoupled and set to
the measured value.

### F8 — aero-amp compiler warnings (2 classes) · low
`Meter.h:12` member-name shadowing (C4458); `PluginProcessor.cpp:63` unused
`samplesPerBlock` (C4100). Cosmetic; not fixed.

## Ecosystem integration (2026-10-12 upgrade)

Mixology originally queued invented RPC (`insert_plugin`, `create_sidechain`) that no
host reads. It now speaks ChordStudio's real mixing contract:

- **`Data/ChordStudioCapabilities.h/.cpp`** — the real ecosystem surface: the six Overlay
  FX plugins, the mixer routes (`PluginChainController.h`), the six headless agent
  commands (`HeadlessBridge.cpp`), the engine limits (16 tracks / 8 submixes / 12
  inserts; `AudioEngine.h`, `Track.h`) and the duck defaults (`Ducker.h`).
- **`Engine/OverlaySessionWriter.h/.cpp`** — maps each resolved technique to a real
  Overlay FX plugin + parameter ids and emits a `chordstudio.overlay-session/v1`
  document (the host's `automixApplySession` input; `OverlaySession.h`).
- **`Engine/ChordStudioBridge`** — emits the host vocabulary (`automixApplySession`,
  `gen.regenerate`, `io.render_wav`, `io.export_stems`, `io.export_midi`,
  `session.sequence_summary`).
- **`Engine/ChainResolver`** — its payload is now real mixer routes
  (`addInsertFromCatalog`, ...), not invented method names.
- Verified: `MixologyTests` 54/0 including a structural check that the emitted session
  has the host schema, names only catalogued Overlay FX plugins, uses real parameter ids,
  and keys the 808 duck to the lead-vocal track. The host scanner still enumerates the
  rebuilt Mixology.

## Test results (all measured)

| Suite | Result |
|---|---|
| `RomplerTests` | 211 checks, 0 failures |
| `MixologyTests` | 54 checks, 0 failures; 0 allocations / 400 processBlock |
| `SupaLevelTests` | 17 checks, 0 failures; 0 allocations / 400 processBlock |
| `mpm_tests` | 24 cases / 2333 assertions; ctest 2/2 |
| `chord_theory` | 699 checks, 0 failures |
| `chord_project` | 434 checks, 0 failures |
| `chord_midi` | 75 checks, 0 failures |
| `chord_audio_safety` | 13 checks, 0 failures |
| **`chord_host_plugins`** | **36 checks, 0 failures** (host <-> plugin integration gate) |

## Verification re-run, 2026-10-15 (fresh build, all sectors)

Everything above was rebuilt from source in `build-beatready` (Release,
`CHORDSTUDIO_BUILD_PLUGINS=ON`); every pre-existing build directory was stale.
Measured this pass:

| Sector | Result |
|---|---|
| `chord_theory` | 699 checks, 0 failures |
| `chord_drums` | 434 checks, 0 failures |
| `chord_project` | 434 checks, 0 failures |
| `chord_audio_safety` | 13 checks, 0 failures |
| `chord_scanner` | 43 checks, 0 failures |
| `chord_midi` | 75 checks, 0 failures |
| `chord_journeys` | **168 checks, 6 failures** (J6 ×4, J18 ×2) — **pre-existing**, fails on the 2026-10-07 build too; NOT root-caused |
| `rompler_tests` | 211 checks, 0 failures |
| `chord_host_plugins` | 36 checks, 0 failures (with `CHORDSTUDIO_PLUGIN_DIR` + `CHORDSTUDIO_REQUIRE_PLUGINS=1`; both negative controls bite) |
| `MixologyTests` | 54 checks, 0 failures |
| `SupaLevelTests` | 17 checks, 0 failures |
| `webui` (vitest) | 40 files, 282 tests, 0 failures; typecheck, lint, check:routes, check:agent-commands, build all clean |
| `packages/automix` | 15 files, 92 tests, 0 failures |
| `console-ui` | 10 files, 156 tests, 0 failures; sync `--check` clean |
| `plugins/Rompler/webui` check | clean |
| overlay-fx `build/` ctest | 3/3 passed |
| overlay-fx DSP/contract | `OverlayFxDspTests` 109, `OverlayFxMasterTests` 63, `OverlayFxContractTests` 74, `DelayShifterTests` 7 — 0 failures |
| `mpm_tests` | ctest 2/2 passed |

**Bundle hashes changed** (staged + recorded in `manifest.json`): Rompler
`3C27DE3915918EA5`, Aero Amp `1C264680A64EAF37`, Mixology `0DB6CC6C6B5C3F21`,
Supa Level `985D40E33F22D15C`.

### Defects found this pass

- **D1 (high, fixed)** — `ChordStudioProbe` did not link: its hand-mirrored
  `target_sources` list omitted `Source/music/Timeline.cpp`, so
  `AudioEngine.cpp`'s call to `cs::computeDrumSegments` gave LNK2019 + LNK1120
  while every other target built. Fixed by linking `chord_theory` in the root
  `CMakeLists.txt`.
- **D2 (high, fixed 2026-11-06)** — `ChordStudioProbe`: `STRIP FAIL:
  OverlayChannelStrip: state did not stick: "chainOrder" wanted
  "EQ,Dynamics,Saturation" got ""`. Root cause: the host wrote a bare
  `<PARAMETERS>` blob to a hosted VST3, but JUCE's VST3 wrapper exposes
  `<VST3PluginState><IComponent>base64(plugin state)</IComponent>` and silently
  ignores any other shape; its parameters are also plain
  `AudioProcessorParameter`s, so the old `RangedAudioParameter` verification
  skipped every value. `applyAndVerifyInstanceState` now merges the instance's
  `<PARAM>` values and state properties into the state the plugin returns,
  re-wraps it for VST3, and verifies the unwrapped state
  (`Source/audio/OverlaySession.cpp`). Covered by a wrapper-envelope regression
  test in `ProjectTests.cpp`; the real `ChordStudioProbe` now prints
  `overlay automix: PASS`.
- **D3 (medium, fixed)** — overlay-fx's `CMakeLists.txt` used
  `find_program(NPM_EXECUTABLE NAMES npm npm.cmd)`, which resolves the
  extensionless `npm` bash script and fails `execute_process`. The root
  `CMakeLists.txt` already documents and fixes this; the same guard is now applied.
  Note the cached `find_program` result must be purged from `CMakeCache.txt` or the
  fix appears not to work.
- **D4 (medium, fixed)** — `plugins/overlay-fx/tests/dsp/DspTests.cpp` tap-tempo
  check asserted `|t - 250| < 15 ms` after `juce::Thread::sleep(250)`. `sleep`
  guarantees *at least* the delay, so the check measured the OS scheduler; it
  failed 6 times in 10 runs on a 1-core host. Now measures the interval on the
  plugin's own clock and asserts the derived tempo matches it (loose bound on the
  environment, tight bound on the behaviour). Proven with a negative control.
- **D5 (medium, fixed)** — `console-ui/scripts/sync-console-ui.mjs --check` failed
  on a clean tree. All 30 content copies matched; only the three `VERSION` hashes
  were stale, because the hash input changed in commit `494b6f3`
  (`readFileSync(f)` → `lf(readFileSync(f, "utf8"))`). Fixed by `npm run sync`.

### Install location (for real use)

The four bundles are installed at
`%LOCALAPPDATA%\Programs\Common\VST3\ChordStudio\`. This is one of the two paths
JUCE's `VST3PluginFormatHeadless::getDefaultLocationsToSearch()` returns, so the
host's `scanPlugins` catalogue finds them — proven by catalogue count **22 → 26**
through the real `PluginHost`. Note the path is `Common\VST3`, not
`Common Files\VST3` (the latter is the *system* path and is not writable by the
user, so the per-user one is the correct target).

**Verified:** `pluginval` is available at `.deps/pluginval/pluginval.exe` and every
bundle installed here has a passing run: Aero Amp at strictness 10; Mixology,
Supa Level and Chord Studio Rompler at strictness 5. Plugin hosting is also
proven by `chord_host_plugins` plus `ChordStudioProbe`'s
instantiate/processBlock/state round-trip — a different claim.


## Host integration gate (the release gate)

`Source/tools/HostPluginTests.cpp`, registered as ctest `chord_host_plugins`, closes
the Step-4 gap in `plans/2026-10-11-chordstudio-plugin-audit.md`. It uses the host's
own `PluginHost`/`AudioEngine` (not a mock):

1. **Direct hosting** — instantiate each built VST3, run `processBlock`, check the
   output is finite and the plugin exposes state, then round-trip that state.
2. **Graph integration** — load each effect as a master insert and render the
   arrangement to WAV, proving audio flows through the plugin and the insert is in
   the path.

Verified run (bundles from `plugins/audit/vst3/`):

```
  Mixology.vst3: Mixology in=2 out=2 latency=0
  Aero Amp.vst3: Aero Amp in=2 out=2 latency=0
  Supa Level.vst3: Supa Level in=2 out=2 latency=1792
  Chord Studio Rompler.vst3: Chord Studio Rompler in=0 out=2 latency=0
baseline peak: 0.05155
  Mixology.vst3 render peak: 0.03645   (in path: changes the mix)
  Aero Amp.vst3 render peak: 0.26410   (in path: amp drive)
  Supa Level.vst3 render peak: 0.05155 (in path; default params are near-transparent)
36 checks, 0 failures
```

Honest skip/fail: with no `CHORDSTUDIO_PLUGIN_DIR` the test SKIPS (exit 0) and says
so; `CHORDSTUDIO_REQUIRE_PLUGINS=1` makes a missing fixture FAIL, so the release gate
cannot pass by omission. `scripts/build-plugin-suite.ps1` builds and stages the four
bundles.

## Host integration proof

The host's own out-of-process VST3 scanner enumerated every built plugin (exit 0):

```
DESC <PLUGIN name="Aero Amp"            format="VST3" uniqueId="b96f5ae7" ...>
DESC <PLUGIN name="Mixology"            format="VST3" uniqueId="c57765e6" ...>
DESC <PLUGIN name="Supa Level"          format="VST3" uniqueId="cb835dd8" ...>
DESC <PLUGIN name="Chord Studio Rompler" format="VST3" uniqueId="f9749f54" ...>
END
```

Command: `ChordStudioScanner.exe <plugin.vst3> [...]`
(`ChordStudioScanner` is the same binary the host launches to populate its catalogue;
see `Source/tools/ScannerMain.cpp:112-141`, the legacy one-shot CLI.)

## Honest scope notes

- **`overlay-fx` is covered by the 2026-11-06 non-six pass** — its contract suite is
  76/76, all six bundles pass pluginval, and the real-VST3 automix probe passes;
  D2 is fixed. It remains exercised by `scripts/verify-plugins.ps1` and CI.
- **The ports are faithful core implementations, not the full v19 feature set.** SupaLevel
  ships Bark masking + temporal masking + the excess-normalised gain rule + cepstral
  min-phase + stereo link + delay-matched bypass/delta + a K-weighted loudness-matched
  A/B. Deferred (documented in `plans/2026-10-12-mixology-supalevel-port-design-brief.md`):
  multi-slot punch deep-look-ahead, trim-solo chain/tent width, the integrated (20 s)
  matcher ring, the per-band onset history strip, per-band trim solo UI. Mixology's
  inter-plugin masking IPC remains a v2 non-goal (needs host shared-bus plumbing).
- **No live audio-render proof inside a running ChordStudio session** — pluginval
  now covers VST3 validation (see above), and `ChordStudioProbe` instantiates,
  renders and round-trips every built bundle. The remaining verification rung is a
  full session render named in `plans/2026-10-11-chordstudio-plugin-audit.md`.

## Non-six plugin pass, 2026-11-06

Scope: the VST3 projects outside the six ChordStudio plugins — Overlay FX,
Mixology, Supa Level, Rompler and VoxStudio. Read-only source review plus the
native suites and pluginval on the built bundles.

| Project | Result |
|---|---|
| Overlay FX | `OverlayFxContractTests` 76 checks, 0 failures (including the host-shaped state test); pluginval strictness 5 SUCCESS on all six bundles |
| Mixology | 54 checks, 0 failures; pluginval strictness 5 SUCCESS |
| Supa Level | 17 checks, 0 failures; pluginval strictness 5 SUCCESS |
| Rompler | 211 checks, 0 failures; pluginval strictness 5 SUCCESS |
| VoxStudio | 431/439 on the first full run; 2 real failures and 6 node checks not started (ctest resolved a Git-Bash shim as `node`). Both Sola failures fixed, 6 node checks pass with `C:/tools/node/node.exe`; pluginval strictness 10 SUCCESS |

**VS1 (medium, fixed)** — `SolaPitchShifter::latencySamples()` returned a
hardcoded 4096 while `reset()` stored a stale `5 * period + 4` value that no
caller read; two tests still expected the period-derived latency and failed. The
fixed pre-roll is now one `kPreRollSamples` constant used by the accessor, the
initial phase and `reset()`; the tests check that contract. Both affected tests
pass, and `rvm_core_tests` rebuilds clean with `/W4 /WX`.

Host verification after D2: `ChordProjectTests` 441 checks, 0 failures;
`ChordStudioProbe` against the six real Overlay bundles reports
`strip automix state applied and verified`, a reverb convolution tail of
0.028656, and `overlay automix: PASS`.
