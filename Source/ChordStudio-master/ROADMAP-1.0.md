# ChordStudio — Roadmap to 1.0

Written 2026-09-20, after the Phase 1a controller extraction landed
(`cfc70c2`). This is the forward plan from the current state to a shippable
1.0. The audit-era phase plan and its rationale live in `ROADMAP.md`; that
document is now historical for Phases 0-2 and still current for Phase 3.

Effort key: **S** ≈ a day, **M** ≈ several days, **L** ≈ a week or more.

---

## What "finished" means

1.0 is done when all of these are true:

- A musician can download a **signed installer**, install on a clean Windows
  machine, and launch the app with its bundled runtime pieces present.
- They can generate a progression, program drums, host a VST3, mix, and
  export MIDI/WAV/MP3/stems **without reading anything else**.
- **No data-loss or crash-on-malformed-input bugs**: every file the app reads
  (`.cstudio`, `.xpm`, `.progression`, `.csk`, `.mid`) round-trips, and a
  truncated/hostile file degrades to a message, never a crash or a silent
  corrupt save.
- Projects saved by a newer build are rejected with a clear message, not
  half-loaded.
- The audio thread is provably real-time-safe (no locks/allocs on the audio
  path), including while plugins load and export runs.
- Every panel has empty / loading / error states, and the app is usable
  keyboard-only.
- CI is green on every push and a release is one tagged build away.

"Finished" does **not** mean feature-parity with FL Studio. It means the
features that exist are trustworthy and deliverable end to end.

---

## Where we are (2026-09-20)

**Done**

- Phase 1a — `MainComponent` (4,852 lines) split into nine controllers under
  `Source/app/`; 127 method definitions → 17, routing table + I/O exception
  guards in the same commit.
- Phase 1c — exception guards at the untrusted-input boundaries.
- Phase 2 (2a-2f) — chord-progression system: expansion reharmonization,
  per-section reharm, exact voice-leading, pad-perform types, generation
  lookahead, user-authorable styles/writers.
- CI at `.github/workflows/ci.yml`: core tests under TSan/ASan/UBSan, webui
  typecheck+lint+test+build, and a Windows app+JUCE build with `ctest`.
- `LICENSE` (GPL-3.0-or-later), `data/` CSVs, a working `Rompler` VST3
  instrument under `plugins/`.

**Open**

- Phase 1b — webui hygiene (`tokenToChord.ts` unreviewed, lint warnings).
- Phase 1d — no README, no build docs.
- Everything in Tracks 2-5 below: release engineering, hardening, UX,
  documentation.
- Phase 3 direction is unresolved (see Track 6).

---

## Two parallel jobs

The tracks below are split into two jobs with **disjoint file ownership**, so
two AIs can work at the same time without clobbering each other. Each job has
its own checklist file; treat it as the source of truth for progress.

| | Job A — native/release | Job B — webui/docs |
|---|---|---|
| Checklist | [`JOB-A-native.md`](JOB-A-native.md) | [`JOB-B-webui.md`](JOB-B-webui.md) |
| Writes | `Source/**`, `plugins/**`, `CMakeLists.txt`, `.github/**`, `installer/**`, `scripts/**`, `data/**` | `webui/**`, `docs/**`, `README.md`, `CONTRIBUTING.md`, `ROADMAP*.md` |
| Tracks | 2, 3, 6, 7 (+ Track 1's CI pin) | 1 (webui/docs), 4, 5 |
| Focus | crash/data-loss, RT-safety, installer, signing, plugins | states, a11y, onboarding, README, data-format docs |

**Hard rule:** never edit a path owned by the other job. The seam between them
is the WebView bridge: the native-function routing table in
`Source/app/MainComponent_Bridge.cpp`. If Job B needs a new native call, it
records the request in `JOB-B-webui.md` and Job A implements it — neither side
edits the other's files.

### Coordination protocol

1. **Scope every `git add`.** Never `git add -A` in a shared tree — that stages
   the other job's in-flight work. Stage explicit paths only
   (`git add Source/ plugins/ CMakeLists.txt`).
2. **Best setup: separate worktrees.** Running both AIs in one working
   directory means uncommitted edits collide. Prefer
   `git worktree add ../ChordStudio-b -b job-b` so each job has its own tree
   and branch, merged via PR. If both must share one tree, commit small and
   often so the tree is rarely dirty.
3. **One commit, one job.** Don't batch A and B changes into a single commit;
   `git bisect` and review both depend on the boundary.
4. **Keep `ROADMAP-1.0.md` frozen** except by agreement. Each job tracks its
   own progress in its own `JOB-*.md`.

---

## Track 1 — Close the roadmap debt (S, do first)

Cheap, unblocks everything else, no product decisions.

- [ ] **README.md** at the root: what ChordStudio is, the JUCE + WebView2 +
      React architecture, build steps (`JUCE_DIR`, `npm run build`,
      `cmake --build`), how to run the tests, pointer to this roadmap.
      *(Phase 1d.)*
- [ ] **Review `webui/src/data/tokenToChord.ts`** (4,148 lines) and either
      document it as generated (banner + the generation command) or convert it
      to a generator from `data/scales.csv`. Correctness risk while
      hand-maintained. *(Phase 1b.)*
- [ ] **Zero the ESLint warnings** and set the lint job to fail on warnings.
- [ ] **Pin `JUCE_REF`** in CI to a released tag instead of `master`.
- [ ] **CONTRIBUTING.md + issue/PR templates** — cheap, and this is GPL open
      source.

## Track 2 — Release engineering (M-L)

Nothing ships without this. Depends on Track 1.

- [x] **Single version source.** Done 2026-09-20: CMake is the source of truth,
      `webui/package.json` aligned to it, enforced by the `meta` CI job.
- [x] **Installer.** Done 2026-09-20: `installer/ChordStudio.iss` (Inno Setup)
      bundles the app, scanner, `data/`, the WebView2 bootstrapper and the VC++
      runtime. Built by the release workflow.
- [x] **Code signing — 1.0 ships unsigned (decided).** The release workflow
      signs only if certificate secrets are configured; adding one is a
      post-1.0 follow-up.
- [x] **Release workflow.** Done 2026-09-20: `.github/workflows/release.yml`
      builds and packages on a `v*` tag.
- [x] **Crash reporting / minidumps.** Done 2026-09-20: `CrashHandler` writes a
      minidump to `%APPDATA%\Chord Studio\crashes\` on an unhandled exception.
- [x] **Changelog / release notes.** Done 2026-09-20: `CHANGELOG.md` and
      `docs/release-checklist.md`.

Progress note (Track 3 / A2) — done, see `JOB-A-native.md`: malformed-input
corpus for `.xpm`/`.csk`/`.progression`/`.cstudio`, project-version
reject-forward, RT-safety audit, scanner watchdog, and a soak test.

## Track 3 — Stability & correctness hardening (M-L)

This is the credibility of "finished". Depends on nothing external.

- [x] **Malformed-input test corpus.** Done 2026-09-20 (`DrumTests.cpp`,
      `ProjectTests.cpp`): missing/empty/garbage/wrong-root/truncated/oversized
      `.xpm`/`.csk`, plus `.progression` and `.cstudio` cases.
- [x] **Project format versioning.** Done 2026-09-20: `applyProjectState`
      reject-forwards newer versions and reports `notAProject`; round-trip and
      partial-application tests in `ChordProjectTests`.
- [x] **Audio-thread safety audit.** Done 2026-09-20 (inspection): non-blocking
      try-lock, no allocation/lock/file-I/O on the callback; `RtPublisher` is the
      only cross-thread channel. One documented residual (mixBuffer growth).
- [~] **Plugin scan hardening.** Done 2026-09-20: crash re-run + isolation and a
      new idle watchdog so a hung plugin can't stall the scan. The automated
      hang-fixture test is deferred (needs a deliberately-hanging plugin target).
- [x] **Soak test.** Done 2026-09-20: 10-pass offline render asserting
      determinism and non-silence. RSS watching remains manual.
- [ ] **WebView2 / DPI / non-ASCII / long-path** smoke checks on a scaled
      display and a non-English locale. Not yet done.

## Track 4 — UX polish & accessibility (M)

The difference between "works" and "finished". Best done after Track 3 so
screenshots in docs are final.

- [x] **Empty / loading / error states** for every panel (generate before any
      composition exists, plugin scan in progress, library empty, LLM off, no
      audio device). The no-audio-device case rides in `AppState` and shows a
      banner; the by-eye pass is V10.
- [x] **Keyboard navigation and focus order** across the React UI; visible
      focus rings; `aria-label`s on icon-only controls. Covered by component
      tests and a keyboard E2E; the manual keyboard-only pass is V10.
- [x] **Undo/redo scope — DECIDED 2026-09-21: destructive actions only, and by
      confirmation rather than a project-level undo stack.** Drum edits and synth
      params keep their own undo (they are frequent and cheap). The destructive
      actions that have no undo — clear track, clear pad, clear pattern, load
      kit, load project — now ask for confirmation before running, which is the
      S-sized answer. A general project-level undo/redo remains out of scope for
      1.0 (it would be an **L**, and needs a command model the mixer does not
      have).
- [x] **First-run experience**: pick audio device, point at a sample folder,
      generate something — the "first five minutes". Dismissible guided panel,
      persisted flag.
- [x] **Help affordances** (tooltips for the theory settings; a short "what do
      these knobs do"). Extended to the synth and drum controls.

## Track 5 — Documentation & community (S-M)

- [ ] User guide: generating, drums, plugins, export, the MPD226 mapping.
- [ ] Data-file docs: `scales.csv`, `styles.csv`, `writers.csv` formats, the
      `.cspatch` format, and how to add a style/writer without a rebuild.
- [ ] Architecture doc pointing at `Source/app/*Controller.h` and the
      `AudioEngine*` access pattern.
- [ ] `docs/` folder (currently absent), linked from README.

## Track 6 — Plugin suite / Phase 3 (needs a product decision)

Current state: `plugins/Rompler` is a working VST3 **instrument**.
`ROADMAP.md` Phase 3 originally scoped a **mixing** suite starting with the
already-tested `Source/audio/Loudness.cpp` (LUFS meter).

The owner must choose:

- **6a. Scope** — finish just the Rompler as a shippable plugin, or build the
  mixing suite (LUFS meter → EQ → compressor/limiter → saturation)?
- **6b. Quality gate** — each plugin must pass **`pluginval`** in CI
  (industry-standard host-compatibility check) before it counts as done.
- **6c. Code sharing** — do the plugins link `chord_theory`, or stay fully
  standalone?

Recommended: ship the Rompler validated by `pluginval` for 1.0, and treat the
mixing suite as post-1.0 unless the app's own mixing is a headline feature.

## Track 7 — Platform scope (needs a decision)

ChordStudio is Windows-only today: WebView2, ASIO, and the WebView2
bootstrapper tie it there. Decide explicitly:

- **Windows-only for 1.0** (recommended — cheapest path to a *finished* 1.0),
  and revisit macOS later; or
- **macOS in scope for 1.0** — this is a large, cross-cutting change
  (WebKit backend, AU/VST3, notarisation, installer) and should be its own
  multi-milestone effort, not a checkbox.

---

## Milestones

| Milestone | Exit criteria | Tracks |
|---|---|---|
| **M0 — Repo hygiene** | README, docs, zero-warning lint, pinned JUCE, formats documented | 1 |
| **M1 — Trustworthy beta** | malformed-input corpus + round-trip tests green, RT-safety audit, scanner hardening, crash reporting | 3 |
| **M2 — Installable beta** | signed installer built by CI on a tag, version single-sourced, first-run works on a clean VM | 2 |
| **M3 — Content complete** | every panel has empty/loading/error states, keyboard-usable, onboarding, user guide | 4, 5 |
| **1.0** | all of Track 1-5 done, Track 6/7 decisions executed, no known crash/data-loss bugs | 6, 7 |

Suggested order: **M0 → M1 → M2 → M3 → 1.0**. M2 can start in parallel with M1
since it doesn't touch the same code.

---

## Decisions needed from the owner (blocking)

1. **Platform scope for 1.0** — Windows-only, or macOS too? (Track 7)
2. **Plugin suite scope** — Rompler only, or the mixing suite, for 1.0?
   (Track 6)
3. **Distribution & pricing** — free GPL binary, paid signed build, or both?
   *Resolved 2026-09-20: the 1.0 installer ships **unsigned** (no certificate);
   signing is a post-1.0 follow-up.* Pricing is still open.
4. **LLM bundling** — does the MiniCPM model ship with the installer (huge),
   download on first use, or stay bring-your-own? Affects installer size and
   first-run UX.
5. **Crash reporting** — self-hosted minidumps or a third-party service, given
   the GPL/open-source stance and user privacy.

Until 1 and 2 are answered, Tracks 6-7 stay parked and everything else can
proceed.
