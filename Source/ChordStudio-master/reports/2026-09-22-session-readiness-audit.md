# ChordStudio — Session-Readiness Audit (2026-09-22)

Purpose: verify the current tree (HEAD `a18bbe8`, two commits past the last
audited state) is safe to run in a studio session tonight. Three-lens review
focused on **what can actually go wrong live**, with every verification re-run
against the working tree rather than trusting prior notes.

**Verdict: SESSION-READY.** Everything that can be verified from this machine
is green. Two session-day cautions (audio device, empty progression library)
are workflow notes, not blockers.

---

## Verification — what actually ran on this tree

| Check | Result | Evidence |
|---|---|---|
| Release build (incremental) | **PASS**, BinaryData regenerated, no errors | build log |
| `ctest -C Release` | **7/7 pass**, 18.8 s | `chord_theory`, `chord_drums`, `chord_project`, `chord_audio_safety`, `chord_scanner`, `chord_midi`, `rompler_tests` |
| `npm run typecheck` | PASS | `tsc -b --noEmit` clean |
| `npm run lint` | PASS, `--max-warnings 0` | clean |
| `npm test` | **112 pass** across 21 files | incl. new `DrumsPanel.test.tsx` (banks E-H, filter/ADSR, chop) |
| `npm run build` | PASS | main chunk 530 kB (>500 kB advisory only), ORT wasm 14 MB |
| Playwright E2E vs real exe | **6/6 pass**, 22.5 s | real-engine state, generation round-trip, all tabs, keyboard, `.xpj` button, MPD226 surface |
| App boot | **PASS** | alive + responding at 8 s, 6 WebView2 child processes (UI rendered), no crash dump, clean shutdown |
| pluginval (Rompler) | PASS (from today's 10:56 log) | strictness 5, SUCCESS exit 0 |
| `data/` next to exe | PASS | scales/styles/writers/personas/archetypes CSV + patches/ README |

Working tree clean; branch `fix/audit-blockers-asan-tsan` in sync with origin.

## Lens 1 — Frontend / UX (6 pillars)

| Pillar | Score | Evidence |
|---|---|---|
| Copywriting | 3 | Honest empty/error copy (`DrumsPanel.tsx:399` "Empty layer — load or drop a one-shot", first-run detail text `FirstRunPanel.tsx:93`). No copy explains velocity layers. |
| Visuals | 3 | Pad grid is the clear focal point, hit-flash + selection ring; 8 bank buttons keyboard-operable. Right-click accent only exists as `title` (`DrumsPanel.tsx:573`). |
| Color | 4 | Token-only (`var(--color-amber-glow)`); no new hardcoded accents found this pass. |
| Typography | 2 | Effective scale is `10px`/`11px` throughout (`DrumsPanel.tsx:287,342,375,398`) — under the 12px floor. |
| Spacing | 2 | Arbitrary `[Npx]` values grew 226 → **264** (`grep '[Npx]'`), e.g. `h-[68px]` (`:368`), `gap-[1px]` (`:396`). No spacing scale. |
| Experience | 3 | Confirm on destructive ops, undo, `DrumsPanel.test.tsx` now exists (prior audit's gap closed). First-run is dismissible, not a trap. No keyboard shortcuts for pads/steps. |

**Overall 17/24** (up from 16/24 — the biggest UX gap of the prior audit, missing
`DrumsPanel.test.tsx`, is closed).

## Lens 2 — Domain user (producer in a session tonight)

- **WARNING — progression library ships EMPTY.** Prior audits claimed "42 MPC
  `.progression` files ship"; verified: **zero** in the tree, never committed,
  and **zero** in `Documents/MPC`. `progressions` is populated only by
  Import/Detect-MIDI (`ProgressionLibraryController.cpp:146,194`). Pad Perform
  Progression mode shows "No progressions" (`DrumsPanel.tsx:1108`) until you
  import one. For tonight: generate from the Compose tab, or import your own
  `.progression` / detect from MIDI. This is the single emptiest corner of the
  product and worth fixing with a starter bank.
- **WARNING — audio device is the one boot-time dependency.** The first-run
  panel and the no-device banner are honest, but if ASIO isn't configured on the
  studio machine the app boots silently with no sound. Verify the audio settings
  before you rely on playback.
- **WARNING — sample library is per-machine.** One-shots come from folders you
  add (`ProgressionLibraryController.cpp:25`). A machine that has never run the
  app has an empty drum browser until you point at a folder. Bring your kit
  folders.
- **WARNING (unchanged) — MPC `.xpm` interchange still has fidelity gaps.** The
  big ones from the prior audit were fixed (128 pads now honored, slice-region
  read, `<Instrument number>`, AudioRoute, filter/env/warp passthrough,
  `Sample*`-are-0 fallback). Remaining: `<Instrument number>` is written but
  genuine-MPC re-keying by it is unverified; `AudioRoute` is written as `2` for
  every pad while MPC writes `0` for pads 2+.
- **INFO — hardware pads stay at 64** (`kHardwarePadCount`) while the program
  model is 128; MPD226 mapping is correct. Pads 65–128 are reachable via the
  UI banks E–H but not from the hardware.
- **Not theater:** velocity layers render (low-velocity alt layer asserted in
  `DrumTests.cpp:600-642`), chop-to-pad is real amplitude slicing with
  transient alignment, the filter/ADSR is a real SVF + envelope, factory FM
  patches are code-authored (`PatchLibrary.cpp:154`). No fabricated numbers
  found.

## Lens 3 — Senior dev (severity)

- **CRITICAL — none proven.** App boots, stays alive, closes cleanly; no crash
  dump; suites green.
- **WARNING 1 — `.xpj` malformed-input coverage still missing.** No test
  references `.xpj`; `ProjectIoController` isn't in any test target
  (verification-report V5, unchanged). The code path is hardened
  (`ProjectIoController.cpp:389-438`: 64 MB cap, depth cap, `isSafeRelativePath`
  + containment) but unproven by a fixture.
- **WARNING 2 — no autosave / unsaved-changes prompt.** Grep for
  `beforeunload|isDirty|autosave` in `webui/src` returns nothing. A crash or a
  stray New/Load loses unsaved work silently (V8, unchanged).
- **WARNING 3 — no audio-thread allocation hook.** RT safety rests on
  inspection + ASan, not a runtime assertion (V7, unchanged). The new Sampler
  filter/ADSR code is clean by inspection: no allocs in `render()`
  (`Sampler.cpp:317-511`), Chamberlin `f` is bounded, retire FIFO moves samples
  off-thread.
- **WARNING 4 — persona/dead-field regression check.** The facet audit's
  dead-field fixes are verified green in this tree's tests (112 webui, 488+
  theory), and the app links.
- **INFO — `catch(...)` count dropped 27 → 17.** The two previously-flagged
  `AudioEngine.cpp` sites (`:1506`, `:1761`) are justified: both guard
  third-party plugin code / untrusted project blobs.
- **INFO — mock is fully gated.** `mock.ts` is dynamically imported and
  DEV-guarded (`App.tsx:180-198,421-435`); verified absent from the prod bundle
  (0 matches in `dist/assets/*.js`). Prior WARNING closed.
- **INFO — bundle advisory.** Main chunk 530 kB, ORT wasm 14 MB — startup
  weight on the embedded WebView is a risk to measure, not a proven problem.

## Top fixes (by value-to-session)

1. **DONE — seed a starter progression library.** `Source/music/ProgressionFactory.*`
   (pure C++, in `chord_theory`) converts a generated composition into an
   MPC-style `.progression` (voiced MIDI notes, Root/Normal roles, key/scale,
   consecutive repeats collapsed) and `generateStarterProgressions()` runs the
   real `ChordEngine` across six built-in style/writer/key combinations with
   explicit seeds (deterministic). `ProgressionLibraryController::
   seedGeneratedProgressions()` populates the library at startup (no-op once
   non-empty), called from `MainComponent` after `loadExternalData()` so the
   CSV styles can participate. Pad Perform's Progression mode and the library
   now start populated instead of showing "No progressions".
   Verified: theory 488 → **520 checks, 0 failures** (+32), ctest 7/7, app
   boots with seeded state, Playwright E2E 6/6.

2. **DONE — presets + customisable random generation.** Starters are marked
   `preset` in the state payload (`progressionsState()`), so the Pad Perform
   dropdown labels them "Preset · …" and they sit first. `generateRandomProgression`
   (`cs::RandomProgressionParams` in the factory; `ProgressionLibraryController::
   generateRandomProgression` + bridge route) pins whatever the user sets — key,
   scale, style, complexity — and rolls the rest through `randomizeSettings` +
   the real `ChordEngine`, appending and selecting the result. UI: "Random"
   button in the Pad Perform panel opens `RandomProgressionDialog` (Auto/pinned
   selects), which is what makes the presets "generative through the system".
   Verified: theory **540 checks, 0 failures**, ctest 7/7, webui 114 tests,
   lint + typecheck clean, bridge contract holds, E2E 6/6, app boots.
3. **DONE — Compose-tab parameterised randomize + genre changer.** The Dice
   area now opens `RandomizeDialog` (`Randomize…`): every field (key, scale,
   harmony, writer, complexity, reharm, tempo) has a **Lock/Roll** chip so you
   pin the parts you want and roll the rest, with an optional seed; it sends
   `randomize({ locks, overrides, seed })` (the native route keeps the legacy
   locks-only shape too). A **Re-voice** control (genre select over writers +
   `Apply genre`) calls `changeGenre`, which keeps the exact chord sequence and
   re-voices/re-arranges it: `ChordEngine::revoice` re-draws voicings and bass
   from the new style/personas, and `arrangementForGenre` swaps the track
   layout (jazz walks the bass, ballad sits on the root, funk strums harder,
   …), and the tempo adopts the genre's default (jazz 120, ballad 74) unless the
   caller pins one. "Same notes, different genre."
   Verified: theory **551 checks, 0 failures** (revoice keeps every chord
   spelling, changes voicings; genre arrangements and default tempos differ),
   ctest 7/7, webui **118 tests**, lint + typecheck clean, bridge contract
   holds, E2E 6/6, app boots.
4. **Document the audio-device + sample-folder pre-flight** for a fresh machine
   (a one-page "studio setup" note; the first-run panel already covers it in
   app).
5. **Add the `.xpj` malformed-input fixture** — cheap, closes the last V5 hole.
6. **Decide autosave/unsaved-prompt scope** — the only remaining data-loss path.
7. **Design-system pass** — 264 arbitrary `[Npx]` values and sub-12px type
   (carried from prior audit; cosmetic, not session-blocking).

## E2E coverage pass (this session)

Playwright now drives the real app well beyond tab-rendering. New suite
`webui/e2e/interactions.spec.ts` (shared `webui/e2e/helpers.ts`) presses real
controls and asserts engine round-trips:

- **Compose** — Generate; `Randomize…` dialog (lock a field, roll the rest);
  genre re-voice (same chord/section counts, tempo adopts the genre default).
- **Drums** — bank switch (A↔H), pad selection, pad knobs (filter cutoff
  round-trips), filter-shape select, pad trigger; step toggling, pattern
  select, pattern length 16→32, Play/Stop.
- **Sampling + chopping** — a synthesised 3-transient WAV is drag-dropped onto a
  pad (real `onDrop` path), the pad shows the sample and waveform, `Detect`
  finds slices, `Assign to pads` splits them out; `Normalize` + `Apply edit`
  round-trips.
- **Mixer** — track select (aria-pressed), role knob round-trip.
- **Synth** — operator knob round-trip.

Infra: real HTML5 drag-drop with a `File`/`DataTransfer`, range inputs driven
through the native value setter (React-compatible), per-spec CDP ports, and a
`taskkill /T` teardown so a lingering WebView2 cannot lock the next instance.

**Bug caught and fixed:** `StepSequencer::stepVelocity` returned the stored hit
velocity (0.85 default) even for **off** steps, and the UI derives step on/off
from `velocity > 0` — so every step rendered as on and the grid could not be
toggled. Now an off step reports 0 (`Source/drums/StepSequencer.cpp`), with a
regression check in `TheoryTests.cpp`. This is exactly the class of silent
UI/model divergence the E2E exists to find.

Verified: **15/15 Playwright** (9 interaction + 6 native), twice; theory
**555 checks, 0 failures**; drum tests **163 checks, 0 failures**; ctest 7/7;
webui 118 tests; lint + typecheck clean.

## Not verified

- Debug build and ASan/TSan runs on this exact HEAD (Release verified here;
  sanitizer CI is gated).
- Clean-VM installer smoke (V11), high-DPI/locale/non-ASCII-path matrix (V10) —
  need a human on a real desktop.
- Whether genuine MPC re-keys exported `.xpm` by the `<Instrument number>`
  attribute; `<AudioRoute>` divergence on re-import.
- Real audio output and MIDI hardware on the studio machine (app boots, but no
  interface can be exercised from here).
- ONNX next-chord latency in the embedded WebView (14 MB wasm).

## Highest-value next action

**Now closed: the empty-progression corner.** The library seeds itself from the
generation engine at startup, so Pad Perform Progression mode starts populated
on any machine. Remaining session-day checklist: (1) confirm the audio device
opens on the studio machine, (2) point at your sample folders, and (3) import
or detect any progression you specifically want tonight. The code is green; the
only live-session failure modes left are environment setup.