# Job B — Web UI, UX, and documentation

Owner: one AI (TypeScript / React / docs).
**Writes:** `webui/**`, `docs/**`, `README.md`, `CONTRIBUTING.md`,
`CODE_OF_CONDUCT.md`, `ROADMAP*.md`, `JOB-B-webui.md`.
**Never writes:** `Source/**`, `plugins/**`, `CMakeLists.txt`, `.github/**`,
`installer/**`, `scripts/**`, `data/**` — those belong to Job A.

Goal: make the product understandable and pleasant to use, and turn a GPL code
drop into a project someone can build and contribute to.

Status key: `[x]` done, `[~]` partial, `[ ]` open.

---

## B1. Web UI hygiene (do first, S-M)

- [x] **`webui/src/data/tokenToChord.ts`** — decided: **hand-maintained** port of
      the upstream ChordSeqAI vocabulary, not generated from `scales.csv` (the
      chord strings are not derivable from the model or the scale library). Added
      a provenance banner (pairs with `public/models/transformer_small.onnx`,
      vocab 1035 = 1033 tokens + START + END) and a test that reads the model's
      real output dimension and asserts the pairing, so swapping either half
      alone fails CI. *(Phase 1b.)*
- [x] **Zero ESLint warnings** and the lint script fails on warnings
      (`eslint . --max-warnings 0`). Fixed 5 `react-hooks/exhaustive-deps`
      warnings in `App.tsx`, `PatchBrowser.tsx`, `PluginBrowser.tsx`,
      `RatingPanel.tsx`. `coverage/` added to ESLint ignores.
- [x] **Vitest coverage baseline** for the pure logic (`bridge.ts`, `mock.ts`,
      `drums.ts`, `errors.ts`) with a non-regression threshold
      (`@vitest/coverage-v8`, `npm run test:coverage`, floor 95/95/90/95).
      Measured 96.8% stmts / 98.8% branches / 95.7% funcs.
- [x] **README.md**: what ChordStudio is, the JUCE + WebView2 + React
      architecture, build steps (`JUCE_DIR`, `npm run build`, `cmake --build`),
      how to test, and a pointer to `ROADMAP-1.0.md`. *(Phase 1d.)*
- [~] **CONTRIBUTING.md** and **CODE_OF_CONDUCT.md** written. Issue/PR
      templates are blocked: they live in `.github/`, which Job A owns — see
      "Needs from Job A".

Tests added: `bridge.test.ts` (13 + a whole-surface name contract),
`mock.test.ts` (mockInterpret), `drums.test.ts` (fileToBase64),
`tokenToChord.test.ts` (model pairing), `src/test/onnx.ts` (dependency-free ONNX
vocab reader), plus component a11y tests: `focus.test.ts` (source guard),
`ChainPanel.test.tsx`, `TrackStrip.test.tsx`, `MpdPanel.test.tsx`,
`AlgorithmDiagram.test.tsx`, `ChordGrid.test.tsx`. Suite went 46 → 83 tests.

## B2. UX polish & accessibility (M)

- [x] **Focus visibility.** Audited: 19 bespoke `<select>`/`<input>` controls set
      `outline-none` with no replacement, silently opting out of the global
      `:focus-visible` rule. Removed the bare `outline-none` across
      `ChainPanel`, `TrackStrip`, `SynthPanel`, `DrumsPanel`, `ModDrawer`,
      `MpdPanel`. Added `focus.test.ts`, a source guard that fails if any
      component suppresses the outline without drawing its own `focus:ring`.
- [x] **Accessible names on icon-only controls.** `ChainPanel` insert glyphs
      (`UI`, `Byp`, `↑`, `↓`, `×`), `MpdPanel` learn buttons (now
      "Learn K1" / "Learn ▶" rather than a dozen identical "Learn"s),
      `ModTarget` remove, `SketchPanel` chip remove ("Remove Cmaj7"), and the
      `AlgorithmDiagram` operator nodes ("Operator 1, carrier"). Each pinned by a
      test.
- [x] **Keyboard navigation through the core flow.** Track selection in
      `TrackStrip` is now a real `aria-pressed` button (was a click-only
      `<div>`); the card is a labelled `role="group"`. Sketch-chip removal was a
      non-focusable nested `role="button"` — restructured into two sibling
      buttons. `AlgorithmDiagram` operators accept Enter/Space. Dialogs already
      trap focus and `PatchBrowser` closes on Escape. *A manual end-to-end
      keyboard pass on the built app is still recommended before calling this
      done.*
- [~] **Empty / loading / error states.** `ChordGrid` now uses `EmptyState`
      ("No progression yet" + how to fix it) instead of bare grey text; the
      sample-browser file list explains an empty folder. Primitives are tested;
      `PluginBrowser`, `PatchBrowser`, `SketchPanel`, `ChainPanel` and `PromptBar`
      already had states. Still to audit by eye: no audio device, and each panel
      in a real session.
- [ ] **First-run experience**: pick an audio device, point at a sample folder,
      generate something. Needs a product decision (audio-device state is not in
      `AppState`; the LLM-bundling question is still open in ROADMAP-1.0). A
      Header tooltip now explains the audio step as a stopgap.
- [~] **Help affordances**: tooltips on the theory settings in `ControlBar`
      (key, scale, harmony, writer, complexity, reharmonize, tempo, bars,
      sections), a one-line explanation on the Critique panel, and Header
      tooltips for audio settings / generate / A-B rate. Still open: the synth
      operator and drum panels' dense controls.

## B3. Documentation (S-M)

- [x] `docs/user-guide.md`: generating, the seven workspaces, drums, plugins,
      export, and the MPD226 mapping.
- [x] `docs/data-formats.md`: `scales.csv`, `styles.csv`, `writers.csv`,
      `.cspatch`, `.xpm`, `.csk`, `.progression`, `.cstudio`, and the
      token/model pairing.
- [x] `docs/architecture.md`: the `Source/app/*Controller` layout, the
      `AudioEngine*` access pattern, the `RtPublisher` handoff, and the bridge
      seam.
- [x] `docs/README.md` index, linked from the README.

## Acceptance for Job B

- [~] A keyboard-only user can complete generate → edit → export. *(Known
      blockers fixed and covered by tests: track selection, sketch-chip removal,
      algorithm operators, focus visibility. A manual pass on the built app is
      the remaining confirmation.)*
- [~] Every panel has empty/loading/error states. *(Primitives done; the
      panels flagged above still need a by-eye audit.)*
- [x] A new developer can clone, build and run from the README alone.
- [x] `npm run lint` is warning-clean; `npm test` has a coverage floor.

## E2E harness (2026-09-21)

- `webui/e2e/native.spec.ts` + `webui/playwright.config.ts` drive the **real**
  app: Playwright launches the built executable with WebView2 remote debugging
  enabled and attaches to its embedded page over CDP (`npm run test:e2e`). No
  `npx playwright install` — it connects to the app's own WebView2.
- Made CI-safe: the MIDI test no longer requires an `MPD226` to be attached (a
  runner has none) — it asserts the device surface renders, accepting either a
  device chip or the "No MIDI inputs detected." empty state.
- Wired into the Windows `app` job in `ci.yml`, after Build, pointing
  `CHORDSTUDIO_EXE` at the RelWithDebInfo exe. It is `continue-on-error` for now
  (GUI E2E on a hosted runner is environment-sensitive); promote to a hard gate
  once it is proven stable there.
- The first local run caught a real defect (double-encoded punctuation in the
  header summary), fixed with encoding-proof escapes and guarded by a test.

## Needs from Job A

All previously-listed items are resolved:

- **Issue/PR templates** — added by Job A under `.github/` (`bug_report.md`,
  `PULL_REQUEST_TEMPLATE.md`).
- **LICENSE mismatch — RESOLVED.** Root `LICENSE` is now the verbatim
  GPL-3.0-or-later text; README/CONTRIBUTING match `NOTICE.md`.
- **Version single-source — RESOLVED.** CMake is the source of truth;
  `webui/package.json` tracks it (both `0.3.0`) and CI's `meta` job fails on
  drift.

## Notes for the reviewer

- `webui/node_modules` was incomplete on arrival (declared `jsdom` and
  `@testing-library/*` were not installed); `npm install` fixed it. New dev
  dependencies added: `@vitest/coverage-v8`, `@types/node` (for the ONNX reader
  test).
- Root `.gitignore` gained `webui/coverage/`. That file is not owned by either
  job; flagging it rather than editing silently. It is a build artefact path and
  needs ignoring either way.
- Node 24 / npm 11 reports `allowScripts` blocked postinstall for `esbuild`;
  install/build/test all succeeded regardless, so it is noted, not worked
  around.

## Audit fixes (2026-09-20)

Post-B adversarial audit findings, fixed:

- **Slider focus (CRITICAL).** `index.css` set `outline: none` on
  `input[type="range"]`, whose specificity outranks the global `:focus-visible`,
  so every slider had no focus ring. Removed it and added an explicit
  `input[type="range"]:focus-visible`. `focus.test.ts` now also scans
  `index.css` for bare `outline: none`, which is what previously slipped past
  the JSX-only guard.
- **Keyboard audition (BLOCKER).** `ChordGrid` auditioned on double-click, so
  Enter/Space could never play a chord. A pad activation now selects **and**
  auditions (`ChordGrid.test.tsx` pins it), matching the user guide.
- **CI coverage gate (CRITICAL).** The webui CI job ran `npm test`; the
  coverage floor never gated anything. Now runs `npm run test:coverage` (Job A
  path, applied).
- **Bridge contract (WARNING).** Added `bridgeContract.test.ts`, which reads the
  real routing table in `Source/app/MainComponent_Bridge.cpp` and asserts every
  name the UI calls is registered; the docs' "a mismatch fails CI" claim is now
  true. `CONTRIBUTING.md` and `architecture.md` updated to describe it.
- **Unhandled rejections (WARNING).** `App.tsx`'s fire-and-forget
  `void backend.x()` calls now go through a `fire()` helper that surfaces
  failures as a toast.
- **Doc corrections.** `data-formats.md` (`.progression` shape; reject-forward
  described as planned but implemented), `README.md`/`architecture.md` (test
  lists), `Header.tsx` comment and `user-guide.md` (MIDI export stays enabled
  during a bounce), `ModTarget` (dropped invalid `role="button"` over
  interactive descendants).

Deferred, with reason:
- **First-run experience** — needs the audio-device-state product decision.
- **`title` tooltips are hover-only** — reachable only by pointer; a proper fix
  is visible hint text or `aria-describedby` across several controls.
- **`AlgorithmDiagram` operators use `role=button` on `<g>`** — inconsistent AT
  support; a real fix is mirroring operators as HTML buttons or a listener.
- **`registeredFunctions()` in `juce.ts`** is unused now that the contract test
  reads the C++ table directly.
