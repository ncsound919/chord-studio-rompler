# Section 2 verification pass — 2026-09-21

Run against the working tree on branch `fix/audit-blockers-asan-tsan` (HEAD
`acbc67b`) plus the uncommitted H10 work (pad solo) and the V1 fixes below.
Logs for every automated item are under `logs/` next to this file.

The tree was **not** clean at the start (contrary to the readiness file's
"working tree clean" note): `ci.yml`, `README.md`, `DrumEngine.*`,
`DrumTypes.h`, `DrumTests.cpp`, `docs/data-formats.md`,
`docs/readiness-checklist.md`, `installer/ChordStudio.iss` and `DrumsPanel.tsx`
were modified. Those changes are the pad-solo/send-docs work and were included
in this verification.

| # | Item | Status | Evidence |
|---|---|---|---|
| V1 | Native Debug + Release, zero warnings, suites | **PASS** (after fixes) | `logs/V1-*-build.log`, `logs/V1-*-ctest.log` |
| V2 | Web UI typecheck / lint / test / coverage / build | **PASS** | `logs/V2-webui-*.log` |
| V3 | pluginval strictness 5 on Rompler | **PASS** | `pluginval-logs/`, exit 0 |
| V4 | Playwright E2E against the real app | **PASS** (6/6) | `logs/V4-playwright-e2e.log` |
| V5 | Malformed-input matrix | **PARTIAL** | see gaps |
| V6 | Round-trip matrix | **PASS** (automated coverage) | `V1-*-ctest.log` |
| V7 | RT safety: ASan + hook + soak | **PARTIAL** | `logs/V7-asan-*.log` |
| V8 | Data safety | **PARTIAL** | see gaps |
| V9 | Docs truth | **PASS** (velocity layers, send/solo) | source inspection |
| V10 | Accessibility + environment | **PARTIAL** | E2E keyboard test; rest manual |
| V11 | Clean-VM smoke | **NOT RUN** | manual, needs a clean VM |

---

## V1 — Native build and tests

Two failures found and fixed before the pass could be signed off:

1. **Debug `ctest` segfaulted** on `chord_theory` and `chord_drums`
   (`0xC00000FD`, STATUS_STACK_OVERFLOW). Root cause: several test translation
   units construct `fm::FMSynth` on the stack; the sanitizer build already got
   `/STACK:16777216` for exactly this reason, but plain Debug exes kept the 1 MB
   MSVC default and overflowed. Release only survived because the optimizer
   shrinks the frames. Fix: `CMakeLists.txt` now applies `/STACK:16777216` to
   every MSVC test target, not just instrumented ones.
2. **Warnings** (Debug only; the incremental Release build had not recompiled
   the file):
   - `C4456` × 4 in `Source/tests/TheoryTests.cpp` (`comp` shadowed the outer
     `comp` at lines 627/713/858/906). Renamed the inner locals.
   - `JUCE_DISPLAY_SPLASH_SCREEN` deprecation warning. JUCE 8 ignores the macro
     and emits a compiler warning whenever it is defined
     (`juce_gui_basics.cpp:60`). Removed the define from all first-party targets
     (root + Rompler CMakeLists).
   - `C4127`/`C4458` from vendored `signalsmith-linear/stft.h` leaked through
     the existing `#pragma warning` guard in `plugins/Rompler/Source/StretchStage.h`;
     added those two numbers to the disable list.

After the fixes:

- Release: build exit 0, **zero warnings**, `ctest -C Release` **7/7 pass**
  (10 s) — including `rompler_tests`.
- Debug: build exit 0, **zero warnings**, `ctest -C Debug` **7/7 pass** (37 s).

Note: the readiness file says "6 ctest suites"; there are **7**
(`rompler_tests` is the extra one). README's "Seven suites" is the correct count.

## V2 — Web UI

- `npm run typecheck` clean, `npm run lint` clean at `--max-warnings 0`.
- `npm test`: **16 files, 89 tests passed**.
- `npm run test:coverage`: **97% statements, 98.88% branches, 96.15% functions,
  97% lines**, thresholds met.
- `npm run build`: exit 0. One advisory (non-failing): main JS chunk 506.94 kB
  exceeds Vite's 500 kB warning threshold.

## V3 — pluginval

Replicated the CI step locally (pluginval `v1.0.4`, SHA-256 verified) against
`build/plugins/Rompler/Rompler_artefacts/Release/VST3/Chord Studio Rompler.vst3`:
`--strictness-level 5 --validate-in-process` → **SUCCESS, exit 0**. Log in
`pluginval-logs/`. (Not run: the Debug VST3 bundle; CI validates every bundle.)

## V4 — Playwright E2E

`npm run test:e2e` with `CHORDSTUDIO_EXE` pointed at the Release exe: **6/6
passed** in 11.6 s. Covers real-engine state (not the mock), generation
round-trip, every workspace tab, keyboard activation of Generate, the `.xpj`
import entry point, the absence of the demo banner, and the native MIDI device
surface. This is the strongest signal in the pass; note CI still marks this job
`continue-on-error` (readiness item 1.2).

## V5 — Malformed-input matrix

Covered by the suites:

- `.xpm` / `.csk`: missing, empty, garbage, wrong root, truncated, oversized —
  `DrumTests.cpp` malformed corpus; path-hostile via `isSafeRelativePath`
  (drive, UNC, POSIX absolute, `..`) unit-tested in `ProjectTests.cpp:624-633`.
- `.cstudio`: empty, hostile, trimmed, reject-forward, partial-apply.
- `.progression`, pad perform, `.mid`, `.cspatch`: malformed cases present.
- Depth/size caps exist in code (`safe::xmlDepthExceeds`,
  `safe::parseXmlFile`, per-format byte caps, `kMaxBeats`, ChordDetector hop
  budget).

Gaps (no test, code is hardened but unproven by a fixture):

- **`.xpj` malformed input** — zero tests reference `.xpj`; `ProjectIoController`
  is not compiled into any test target, so the only coverage is "the button
  exists" in E2E.
- **Deeply-nested XML** — no fixture exercises `kMaxXmlDepth`, so the cap is
  unverified.
- **Oversized `.xpj`/`.cstudio`** — caps exist; no oversized fixture at the new
  64 MB bound.

## V6 — Round-trip matrix

Automated and green: `.cstudio` (round-trip/reject-forward/partial),
`.progression`, pad perform, `.csk` (incl. alt-layer name, velocity window,
loop mode + crossfade, amp envelope, and **primary + alt samplePath**),
`.xpm` (four layers, ping-pong, crossfade, envelope, `number`-attribute
layers), `.cspatch`. A low-velocity hit is asserted to render the **alt layer's
own audio** (`DrumTests.cpp:600-642`), and the per-layer UI exposes a layer
selector (`DrumsPanel.tsx:selectedLayer`).

## V7 — RT safety

- ASan (`build-asan`, `CHORDSTUDIO_SANITIZE=address`, test-only targets):
  **6/6 suites pass**.
- The 10-pass deterministic offline-render soak is in `ProjectTests.cpp`
  (non-silent, byte-identical across passes).
- **Gap:** the "debug-only allocation hook on the audio thread" does not exist
  (no allocation guard anywhere in `Source/audio`). RT safety still rests on
  inspection plus ASan, not on a runtime assertion.
- **Gap:** the 1-hour RSS soak was not run; it remains manual.
- Documented residual still present: `mixBuffer.setSize(..., avoidReallocating=true)`
  in `AudioEngine.cpp:1113` can reallocate if the output channel count grows.

## V8 — Data safety

- Overwrite warnings: present on every save chooser (`warnAboutOverwriting` ×9).
- Minidumps: `CrashHandler` writes to
  `%APPDATA%\Chord Studio\crashes\` and is installed from `Main.cpp:16`.
- **Gap:** no autosave and no unsaved-changes prompt exist (grep for
  autosave/isDirty/beforeunload returns nothing). A crash or a stray
  "New/Load" loses unsaved work silently.
- Restart-after-crash: not exercised (would require crashing the app).

## V9 — Docs truth

- Velocity layers: README/CHANGELOG/data-formats claims now match the binary
  (per-layer decoded samples, per-layer `.xpm`/`.csk` sample paths,
  `number`-attribute import, per-layer UI editing).
- Import-preserved fields: `send1`/`send2` are documented as passthrough and
  not surfaced as controls (`DrumTypes.h`, `docs/data-formats.md:156-177`);
  pad `mute`/`solo` are live and tested.
- `README.md:99` "Seven suites" is correct; the readiness file's "6" is not.
- Minor: `docs/readiness-checklist.md` was rewritten locally; it no longer
  matches this file's numbering.

## V10 — Accessibility + environment

- Automated: E2E keyboard test (focus + Enter reaches the Generate handler);
  focus/aria component tests exist (`focus.test.ts`, `ui.test.tsx`); the layer
  selector uses `aria-pressed`.
- **Manual, not run:** high-DPI / fractional scaling, non-English locale,
  non-ASCII paths, paths over `MAX_PATH`. These need a human on a real desktop.

## V11 — Clean-VM smoke

Not run. Requires a clean Windows VM (no dev tools) and the installer, per
`docs/release-checklist.md`. Cannot be produced from this working tree.

---

## Next actions

1. Decide whether V5's `.xpj` gap is closed by adding a `ProjectIoController`
   test target, or accepted as E2E-only.
2. Add the debug allocation hook (V7) or explicitly accept inspection + ASan.
3. Decide autosave/unsaved-prompt scope for 1.0 (V8) — currently absent.
4. Run V10 and V11 by hand on a clean machine.
5. Readiness item 1.2: drop `continue-on-error` from the E2E job (locally it is
   6/6 green) or state it as advisory in the release notes.
