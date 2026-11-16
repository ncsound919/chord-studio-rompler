# ChordStudio — everything needed for full readiness

Single source of truth for what stands between the current tree and a shippable
1.0. Current revision: 2026-09-30. Dated history below is preserved as evidence;
only the “Verified state,” “Readiness verdict,” and currently actionable items
describe the present tree.

- Scope bar: `ROADMAP-1.0.md` → "What 'finished' means".
- Release-day mechanics (tag, workflow, artifacts, announce): `docs/release-checklist.md`.
- Job split and file ownership: `JOB-A-native.md`, `JOB-B-webui.md`.

Effort key: **S** ≈ a day · **M** ≈ several days · **L** ≈ a week or more.

**Rule:** an item is checked only when its verification command passes on the commit
being tagged. Intention is not evidence. Every fix lands with a test that fails before it.

---

## 0. Verified state — 2026-09-30

Branch `fix/audit-blockers-asan-tsan`, HEAD `4dcf428`, pushed to origin. CI
outcome is unknown at the time of writing: the push is fresh and no CI result
for this commit has been checked.

Tracked tree: clean. The scratch listed below was *untracked in the author's
working copy* but had in fact been committed to the repo by a bulk
"Push all uncommitted changes" (`6f0e65c`) — `docs/readiness-checklist.md`
previously described it as "outside the release", which was wrong. As of
2026-10-04 it has been removed from the index and the disk, and `.gitignore`
now covers it so a bulk commit cannot re-admit it:
`_to_delete/` (~10 MB of archives of a deleted directory), `Claude outputs/`,
the duplicate root `console-b-*.png` screenshots, the orphaned root `automix/`
scratch tree (the real package is `packages/automix`), a stale
`webui/coverage-run.txt` describing tests that no longer exist from a different
machine, `plugins/Rompler/webui/dev-server.log` and `.openhub/` tool state.
`plugins/overlay-fx/` was already ignored. None of it was evidence.

Confirmed against the current tree and today’s local runs (not prior notes):

| Area | State |
|---|---|
| Phase 1 blockers **B1–B9** | All structurally closed. B5 replaced the shared single-producer FIFO with two dedicated `TriggerQueue`s (message + render) drained per block; B9 restores plugin state before the slot is published. |
| Phase 2 hardening **H1–H9** | All closed. |
| **H10** leftovers | **Closed.** `.csk` alt-layer `samplePath`, `.xpm` `number`-attribute layers and ping-pong round-trip were already done; pad-level `solo` is now honoured by `DrumEngine` and exposed in the pad editor, covered by nine checks in `DrumTests.cpp`. |
| Controller extraction | Done — nine controllers under `Source/app/`, `MainComponent` reduced. |
| Test suites | Root CMake wires **7** ctest suites: `chord_theory`, `chord_drums`, `chord_project`, `chord_audio_safety`, `chord_scanner`, `chord_midi`, `chord_journeys` (`CMakeLists.txt:617-623`). Rompler `rompler_tests` exists only when the plugin build is enabled; overlay-fx tests are not wired into the default build. |
| Web UI gates | Local Windows run, 2026-09-30: `npm run typecheck` clean, `npm run lint` clean at `--max-warnings 0`, `npm test` **36 files / 248 tests passed**, `npm run test:coverage` passed with statements 91.6%, branches 78.75%, functions 64.97%, lines 91.6%, and `npm run build` passed with main chunk `577.01 kB`. The suite logs expected jsdom canvas `getContext` stderr noise; there were no test failures. Do not reuse the older “16 files / 32 components / 169 / 243 tests” counts. |
| Automix gates | Local Windows run, 2026-09-30: `npm --prefix packages/automix run typecheck` clean and `npm --prefix packages/automix test` **15 files / 89 tests passed**. `node console-ui/scripts/sync-console-ui.mjs --check` passed and `git diff --check` passed. |
| CI | `JUCE_REF` pinned to `8.0.14`. Jobs are: core, webui, automix, console-ui, rompler-webui, app, sanitize, tsan, tsan-app, meta. The Playwright real-app E2E step is deliberately advisory (`ci.yml:296-307`); everything else is gating in the workflow file, including both TSan jobs. |
| Release engineering | Inno Setup installer, `release.yml` on `v*`, `CrashHandler` minidumps, `CHANGELOG.md`, version single-sourced from CMake (`0.3.0`, matched by `webui/package.json`). |
| Docs | README, CONTRIBUTING, CODE_OF_CONDUCT, and `docs/` (architecture, data-formats, user-guide, release-checklist) all exist. `tokenToChord.ts` now carries a provenance banner. |

**Net:** the correctness and release-engineering tracks are substantially done. What
remains is dominated by *verification on real hardware* and a short tail of feature
and UX gaps. Nothing below is a rewrite.

**Quick-win pass, 2026-09-21.** Sections 1.2, 1.3, the templates item in 3 and
decision 7 were closed in one sitting. `npm run typecheck` and `npm run lint` are
clean after those edits, and the pure-C++ suites still pass under ASan/UBSan
(`chord_midi` 75 checks, `RtPublisherTests` 13 checks). The new `DrumTests.cpp`
solo block and the two JUCE-side source changes are **unverified until 1.1 runs** —
they are C++ that no compiler has seen.

**Audit-fix pass, 2026-09-23** (`reports/2026-09-23-deep-audit.md`, fix status at
the end of that report). Uncommitted in the working tree. Verified on Linux against
JUCE 8.0.14 with GCC: `chord_theory` 576 checks, `chord_drums` 297, `chord_project`
210, `chord_midi` 75, `RtPublisherTests` 13, all green; web UI typecheck, lint and
169 Vitest tests with the coverage floors green. **Not verified:** the MSVC/Windows
build, the running app and UI by hand, and pluginval. Those remain 1.1 / V3.

**Hardening + automix pass, 2026-09-29/30** (uncommitted in the working tree).
Evidence is Linux, GCC 13, JUCE 8.0.14, unless marked Windows. Every fix below
has a test that failed before it.

| Area | What changed | Evidence |
|---|---|---|
| Locale | Style/persona CSV parsers used `std::atof` (honours `setlocale`; a hosted VST3 can switch it): `1.5` read as `1` under de_DE/fr_FR. Now `cs::num::parseDouble` (`std::from_chars`). | TheoryTests locale block (8 checks failed before) |
| `.progression` import | Accepted out-of-range and NaN notes. Now range-checked; `recordingOctave` clamped. | Malformed matrix |
| V5 malformed-input matrix | Deterministic mutation sweep (~300-400 mutants each): `.mid`, `.progression`, pad-perform, song XML, `.xpm`, `.csk`, FM patch, mod config, MIDI map. No throw, no hang (per-mutant < 20 s), every rejection has a message, everything accepted round-trips. | ProjectTests / DrumTests / TheoryTests |
| Sanitizers | `ChordJourneyTests` was missing from the sanitizer loop (TSan could not link it). DrumTests needed ~7.6 MB of stack under ASan; the suite now runs on a 64 MB-stack thread. | project/drums/journeys pass under ASan+UBSan; TSan clean on project, drums, J9, J11 |
| Test environment | `AssertionCounter` skips JUCE's ALSA-sequencer assertion when `/dev/snd/seq` is absent, and tolerates `juce_*` parser assertions only inside `HostileInputScope`; the app's own assertions still count. Journeys get `data/` copied beside the binary, so results no longer depend on the launch folder. | Self-checks in ProjectTests |
| Build | `ProjectIoController.cpp` used `SafePointer` on a non-Component (did not compile). | Linux build |
| Automix wire format | The CLI dropped each IR's channel count and a plain `JSON.stringify` sends it as an array, so the host rejected every real session. `serializeOverlaySession()` is now the one way to send a session. | TS-written session: 3 failures before, 0 after (`CHORDSTUDIO_AUTOMIX_SESSION`) |
| Automix IRs | A reverb naming an IR the session did not carry now fails the apply instead of passing dry. IR headers are bounded (1-2 ch, 8-384 kHz). At apply time the host writes under `<project-root>/Automix/IR` (`OverlaySession.cpp:469-507`, `MainComponent_Automix.cpp:56-63`); save carries scratch IRs into `<project>_[ProjectData]/Automix/IR`; load repairs moved-project IRs (`ProjectIoController.cpp:156-201`, `AutomixAssets.h:78-96`). The pre-save scratch root can fall back outside the project folder, so “never Documents” is no longer claimed. | ProjectTests 18b/18c |
| Automix in the app | New: host stem capture (`automixCaptureStems`, mono 24 kHz, J15), `buildHostSession()` (drums as the balance anchor, input trim for pre-fader inserts, fader overflow into the strip), `runAutomix()` with the loudness loop, and an Automix group in Mix (profile, target, Run, Revert). | J15; automix 89 tests on 2026-09-30; webui 248 tests plus coverage gate on 2026-09-30; Console B UI audit 0 issues |
| Default headroom | Default master 0.85 → 0.75. J13 now requires every default song+beat to peak below -1 dBFS: full soak (30 styles x 3 seeds) max -1.2 dBFS (was -0.1). | J13 full soak |

Known, not fixed: UBSan reports a signed overflow inside **JUCE's** JSON parser
(`juce_JSON.cpp:263`) on a 19-digit integer. Upstream; the CI sanitizer job is ASan-only.

Automix follow-up (2026-09-30, researched against Mix Assistant's "hear the whole
session, or a representative amount of each track" guidance, MPC's per-pad
program mixer, and common 808/kick ducking practice of 2-6 dB, a few ms in and
~80-150 ms out):

| Area | What changed | Evidence |
|---|---|---|
| Whole-song analysis | The capture renders the whole song per stem (capped at 10 min), measures where each stem is active (0.5 s blocks, -45 dBFS), and keeps a 60 s budget of 6 s windows chosen to cover every stem (`chooseAnalysisWindows`), the same windows for every stem. A song under the budget is analysed whole. | J15 (whole: 10.5 of 10.4 s; long: 2 windows, 12 of 83.5 s, equal lengths) |
| Drum machine | One stem per drum-machine output channel that has a sample, named after its pads, so "Kick" classifies as a kick. Automix sets each channel's volume/pan (`drumChannels` in the session, snapshotted for revert). A drum channel carrying EQ/compression now renders into a dedicated submix (`DrumChannel::outputSubmix`, `DrumEngine::render` routes post-volume/pan; submix fader at √2 undoes the submix centre-pan law) and its chain runs there with the same input trim tracks get; channels with no free submix keep reporting their processors as a gap. | J15; ProjectTests 23/24; automix host-session tests; J18 real graph (routed == direct at −3.01 dB, √2 restores unity, submix-gain-0 == channel mute) |
| Ducking | New host ducker (`Ducker`, pure C++): 40-150 Hz key, peak envelope, reduction above threshold capped at depth, gain lane delayed by the ducked channel's latency. Keyed by a drum channel (tap in `DrumEngine::render`, drums now render before the channels) **or by a mixer track** (Phase B runs inserts first, then snapshots post-insert pre-duck keys, then ducks and routes; the gain delay covers the latency difference). Automix maps drum-keyed and track-keyed ducks onto it, each threshold translated from the key stem into its key domain; saved with the project. The Mix workspace shows and edits every track's ducking (key source, key channel, depth, threshold, attack, release) through `setTrackMix`. | TheoryTests ducker checks (depth, band, delay shift, block-size invariance, NaN); J16 real graph: -6.0 dB right after each kick, 0.00 dB between; J17: a track key ducks by the depth like a drum key; project save/load; MixView duck tests |

Review fixes (2026-09-30, from the brutal-honesty review):

| Finding | Fix | Evidence |
|---|---|---|
| Stems ran through the master chain, so a master limiter squashed each stem alone | `RenderOptions::applyMaster = false` for stems; `buildHostSession` treats baked master as unity and says when it moves the master fader | J15: master pulled down 20 dB leaves every stem identical |
| Capture held every whole-song stem in memory (up to ~2.3 GB) | Pass 1 streams each render through `MonoStreamResampler` into a 16-bit temp file while measuring activity; pass 2 reads back only the chosen windows; stems go to the UI one at a time | ProjectTests: streaming matches one-shot resample (max diff < 1e-3) |
| Silent playback for minutes, no progress, no cancel | `automixProgress` per stem; `automixCancelCapture` stops the bounce within one block (`RenderOptions::cancel`) and never applies; capture timeout is now inactivity-based; the panel shows "Listening n/N name" and a Cancel key | J15 cancel; webui cancel/progress tests |
| Automix drum levels landed as one undo entry per channel | One `SetDrumChannels` op, one program edit, one undo step | ProjectTests 23: one Undo restores every drum level |
| A muted/soloed-out track's ducker froze | Hidden tracks run `idleDuck` on the key | code path; ducker suite |
| Re-running automix overwrote the IR a saved project uses | IR files named by content (`plate-<fnv32>.wav`) | overlay-wire test |
| Engine in the startup bundle | Automix panel loads on demand | main bundle 668 KB -> 577 KB |

Still reported, not applied: ducks whose key is neither a drum channel nor a
host track (a combined-drum-stem key, or an unknown stem). Overlay plugins
still expose no sidechain bus of their own; the host-side ducker above is the
sidechain path. Live playback still pauses while stems render (the bounce owns
the graph); the UI says so.

Corrections to earlier findings (2026-09-22/23 reports): the starter progression
library is seeded (`MainComponent.cpp`), and the automix host wiring has tests
(`ProjectTests.cpp`). Neither finding needs action.

v1 project loading is no longer “keep the old song/kit plus a warning.” The tree
now has `CompositionController::resetSong()`, `DrumMachineController::resetKit()`,
and a Save/Don’t Save/Cancel prompt before opening over unsaved work
(`ProjectIoController.cpp:253-260`, `:374-428`). Status: implemented in code,
**not yet proven by a dedicated test, MSVC build, CI run, or hand run**.

Windows/native verification on this exact tree is still open: MSVC build + ctest,
`pluginval`, Playwright against the real app, the clean-VM smoke, an in-app
automix run on real Overlay FX plugins (and ducking by ear), DPI, `MAX_PATH`,
non-ASCII paths, the hand keyboard pass, one real CI run for commit `4dcf428`,
and everything in section 4.

---

## 1. Blocking — cannot cut an RC without these

### 1.1 Build and run the native tree on Windows (**M**) — the single biggest risk

The current commit has been pushed, but no CI result for `4dcf428` has been
checked. Until CI or a local MSVC run passes, treat the native changes at this
commit as unproven.

- [ ] `cmake -S . -B build -DJUCE_DIR=...` && `cmake --build build --config Release`, **zero warnings**, Debug and Release.
- [ ] `ctest --test-dir build -C Release --output-on-failure` — all **7 root suites** green (`chord_theory`, `chord_drums`, `chord_project`, `chord_audio_safety`, `chord_scanner`, `chord_midi`, `chord_journeys`); Rompler tests when the plugin build is enabled.
- [ ] Local Windows web/automix evidence is already in for this tree: typecheck, lint, tests, coverage and build are green (see section 0). Do not re-mark them unknown.
- [ ] Launch the app: generate → drums → host a VST3 → export. Smoke, by hand.

Until this passes, treat every recent native fix as unproven.

### 1.2 CI gating — configured, pending one green run (**S**)

- [ ] Both TSan jobs have no `continue-on-error`, so the workflow treats them as
      gating. One nearby comment still calls `tsan-app` “not a gate”; that comment
      is stale and should be corrected. If TSan proves flaky rather than
      race-finding, fix the flake rather than quietly restoring `continue-on-error`.
- [x] The Playwright real-app E2E **step** stays advisory by decision, not by
      neglect: a hosted runner has no audio or MIDI hardware, so red there does not
      reliably mean the app is broken. The comment in `ci.yml` says so, and the
      gating end-to-end check is the manual clean-VM smoke pass. Say this in the
      release notes.
- [ ] One fully green CI run for commit `4dcf428`, including the first MSVC build
      of this tree.

### 1.3 Inert persisted fields — resolved (**S**)

- [x] **Pad `solo`** — implemented. `Snapshot::anyPadSolo` is derived on the message
      thread in `DrumEngine::publish()` (so the audio thread does not rescan 64 pads
      per trigger) and enforced in `handleTrigger` beside pad `mute`; `mute` wins when
      a pad sets both. Mute and Solo checkboxes added to the `DrumsPanel` pad editor —
      the native `setDrumPad` route already accepted both fields.
      *Known limitation:* like pad mute, solo gates the **trigger**, so a voice already
      sounding keeps sounding. Correct for one-shots, visible on a looping pad. Move to
      mix-time gating if that turns out to matter.
- [x] **Pad `send1` / `send2`** — now rendered (2026-09-23): the sends feed
      submix 1 and 2, latency-aligned with the submix path, and the pad editor
      exposes them. Covered by `MpcParityTests` (sends). The earlier
      passthrough-only decision is superseded.

### 1.4 Environment matrix smoke checks (**S**) — ROADMAP Track 3's last open item

Never done, and each is a classic Windows-app embarrassment:

- [ ] High-DPI / fractional display scaling (WebView2 sizing).
- [~] Non-English locale (decimal comma vs. point in every float parser). Linux: CSV parsers locale-free and tested under de_DE/fr_FR (2026-09-29). Windows run still open.
- [ ] Non-ASCII sample and project paths.
- [ ] Paths over `MAX_PATH`.

---

## 2. Verification pass — run on a clean machine, keep the logs

Do not cut an RC before every line here is signed off with evidence attached.

- [ ] **V1 Native** — Debug + Release, zero warnings, 7 root ctest suites. *(= 1.1)*
- [x] **V2 Web UI** — `typecheck`, `lint`, `test`, `test:coverage` (thresholds enforced in `vitest.config.ts`), `build`. Local Windows evidence on 2026-09-30 is green; CI still has to repeat it for the pushed commit.
- [ ] **V3 Plugins** — `pluginval` strictness 5 on the Rompler.
- [ ] **V4 E2E** — Playwright against the real app, green rather than merely run.
- [~] **V5 Malformed-input matrix** *(Linux 2026-09-29: `.mid`, `.progression`, pad-perform, song, `.xpm`, `.csk`, patch, mod config, MIDI map; `.cstudio`, `.xpj`, `.wav`, `.cspatch` and path-hostile cases still open)* — for `.cstudio`, `.xpm`, `.csk`, `.progression`,
      `.mid`, `.xpj`, `.wav`, `.cspatch` × {missing, empty, truncated, wrong root,
      oversized, deeply nested, path-hostile}. Every cell degrades to a message.
- [ ] **V6 Round-trip matrix** — project, kit, progression, pad perform, patch, `.xpm`:
      save → load → save, compare structure. Include the alt-layer and ping-pong cases.
- [ ] **V7 RT safety** — ASan build plus a debug-only allocation hook on the audio
      thread; plugin load/unload and export while playing; 1-hour soak sampling RSS.
      One documented residual stands: `mixBuffer` growth.
- [ ] **V8 Data safety** — overwrite warnings, autosave, unsaved-changes prompt,
      minidump lands in `%APPDATA%\Chord Studio\crashes\`, restart-after-crash.
      *(2026-09-23: autosave, session-lock crash recovery, the quit prompt and the
      atomic export write are implemented; the file-level parts are covered by
      `ProjectAcceptanceTests` J3/J4. The prompts and the restart path still need
      a hand run on Windows.)*
- [ ] **V9 Docs truth** — every claim in README / CHANGELOG / `docs/` matches the
      binary. Pay special attention to velocity layers and to anything in 1.3.
- [ ] **V10 Accessibility and environment** — keyboard-only pass, visible focus rings,
      plus the 1.4 matrix.
- [ ] **V11 Clean-VM smoke** — full `docs/release-checklist.md` smoke section, then
      uninstall and reinstall.

---

## 3. Finish-quality work — the gap between "works" and "finished"

Not crash-class, but 1.0's own bar (ROADMAP Track 4) asks for them.

- [x] **Empty / loading / error states for every panel** (**M**). All named cases are
      covered: generate-before-composition (`ChordGrid` `EmptyState`), scan in progress
      (`PluginBrowser`), empty library (`PatchBrowser` / sample browser), LLM off
      (`PromptBar`), and **no audio device** — `AppState` now carries `audioDevice` /
      `audioDeviceReady` and `App` shows a `Callout` with an Audio-settings action.
      The by-eye pass on every panel in a live session folds into V10.
- [x] **Keyboard navigation and focus order** (**M**). The remaining click-only
      controls are real buttons, the new first-run and banner controls are keyboard
      operable (`FirstRunPanel.test.tsx` pins Enter activation), and an E2E test drives
      Generate from focus + Enter. The manual keyboard-only pass on the built app is
      V10's job.
- [x] **First-run experience** (**M**). A persisted `firstRun` flag drives a
      dismissible three-step `FirstRunPanel` (audio device → sample folder → generate)
      wired to the existing routes; the flag is cleared via the `dismissFirstRun`
      route and stored in the app settings file.
- [x] **Help affordances** (**S**). Theory settings already had them; the synth
      operator/analog controls and the drum pad controls now carry `title` help plus
      stable `aria-label`s (`PARAM_HINTS` / `DRUM_PARAM_HINTS`).
- [x] **Undo/redo scope decision** (**S**). **Decided: scope 1.0 to destructive
      actions, answered by confirmation rather than a project-level undo stack.**
      Drum/synth undo is unchanged; clear track / clear pad / clear pattern / load kit
      / load project now confirm first. Recorded in `ROADMAP-1.0.md` Track 4.
- [x] **Issue and PR templates** (**S**). Bug report and PR templates already
      existed; added `feature_request.md` and an `ISSUE_TEMPLATE/config.yml` pointing
      at the README and the data-format docs.
- [x] **Plugin-scan hang fixture** (**S**). Added a test-gated scanner hang mode
      (`CHORDSTUDIO_SCANNER_TEST_HANG`) plus a shrunk watchdog (`CHORDSTUDIO_SCANNER_IDLE_MS`);
      `ScannerTests` asserts a hanging worker is detected, the file is blacklisted, and
      a non-Ok state is written. Fixture self-terminates so it cannot orphan.

---

## 4. Owner decisions — blocking, and not mine to make

Tracks 6 and 7 stay parked until 1 and 2 are answered.

1. [ ] **Platform scope for 1.0.** Windows-only (recommended — WebView2, ASIO and the
       bootstrapper already tie it there), or macOS in scope? macOS is a multi-milestone
       effort (WebKit backend, AU/VST3, notarisation, installer), not a checkbox.
2. [ ] **Plugin suite scope.** Ship the Rompler validated by `pluginval` only
       (recommended), or build the mixing suite (LUFS → EQ → comp/limiter → saturation)?
       `Source/audio/Loudness.cpp` is already tested DSP if the answer is the suite.
3. [ ] **Plugin code sharing.** Do plugins link `chord_theory` or stay standalone?
4. [ ] **LLM bundling.** Ship MiniCPM in the installer (huge), download on first use, or
       stay bring-your-own? Drives installer size and first-run UX.
5. [ ] **Crash reporting destination.** Self-hosted minidumps or a third-party service,
       given the GPL stance and user privacy.
6. [ ] **Pricing.** Distribution is resolved — 1.0 ships **unsigned**, signing is a
       post-1.0 follow-up — but pricing is still open.
7. [x] **Minimum Windows version documented and pinned** — Windows 10 1809
       (build 17763) x64, the evergreen WebView2 Runtime's own floor. Enforced by
       `MinVersion=10.0.17763` in `installer/ChordStudio.iss` and stated in the
       README. *(This does not settle decision 1: it documents the Windows-only
       status quo rather than ruling on macOS.)*

---

## Readiness verdict — 2026-09-30

**Score: 4/10 — not RC-ready.** The scale is release readiness, not code quality:
10 means the release gate below could be executed now.

Why it is not lower: the checks that can run locally are green with no new
failures. Web UI and automix gates pass on Windows, console-ui copies are in
sync, `git diff --check` is clean, tracked files are clean, and versions match
(`0.3.0` in both `CMakeLists.txt` and `webui/package.json`).

Why it is not higher:

- No CI result for pushed commit `4dcf428` has been checked.
- Native MSVC build + all 7 root ctest suites, `pluginval`, real-app Playwright,
  clean-VM smoke, DPI/`MAX_PATH`/non-ASCII paths, keyboard pass, in-app automix
  and ducking checks are all still open.
- Section 4 owner decisions are still open.
- The branch is pushed but not merged, and `CHANGELOG.md` still blocks tagging
  with `## [Unreleased]`.
- The new v1 reset/prompt path is implemented but has no dedicated test and no
  hand run.

Component view: implementation/test backing **7/10**; verification completeness
**3/10**; release hygiene and owner decisions **3/10**.

## 5. Release gate

- [ ] Sections 1 and 2 fully closed, each fix carrying a test that failed first.
- [ ] Section 4 decisions recorded in `ROADMAP-1.0.md`.
- [ ] Section 3 either done or explicitly cut, with the cuts in the release notes.
- [ ] Known issues written into the release notes: unsigned-installer SmartScreen
      warning, bring-your-own LLM, deliberately advisory real-app E2E, anything
      deliberately cut in 1.3 or 3.
- [ ] Branch `fix/audit-blockers-asan-tsan` merged to the default branch (pushed,
      not merged).
- [ ] Move the release section out of `CHANGELOG.md` `Unreleased`, then run
      `docs/release-checklist.md`.

---

## 6. Deliberately out of scope for 1.0

Recorded so they are choices, not oversights. These cap the product's ceiling
against Scaler 2 / Captain Chords, but none of them is a readiness blocker.

- Content library depth — the single biggest competitive gap.
- Audio (as opposed to MIDI) key and chord detection — a DSP project of its own.
- A documented export-to-DAW workflow, or a VST3 build of the app itself.
- Modulation and key-change guidance.
- Installer code signing.
- macOS.

---

## Command reference

```powershell
cmake -S . -B build -DJUCE_DIR="C:/path/to/JUCE"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure

cd webui
npm ci
npm run typecheck
npm run lint
npm test
npm run test:coverage
npm run build
npx playwright test
```
