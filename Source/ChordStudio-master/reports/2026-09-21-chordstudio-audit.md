# ChordStudio — Three-Lens Audit (2026-09-21)

Scope: native JUCE 8 C++ host + React/TypeScript WebView2 UI + `ChordStudioScanner.exe`
VST3 scanner + Rompler VST3. Method: product-audit three lenses, evidence-cited,
competitor-anchored. No `AGENTS.md`/`UI-SPEC` exists, so the UI is audited against
WCAG 2.1 and the skill's 6 pillars, and the product against its own README /
`ROADMAP-1.0.md` bar and against the category leaders.

## Verification (what actually ran)

- C++ `ctest --test-dir build -C Release`: **7/7 passed** (`chord_theory`,
  `chord_drums`, `chord_project`, `chord_audio_safety`, `chord_midi`,
  `chord_scanner`, `rompler_tests`), total ~9 s.
- Full native build: **zero compiler warnings**.
- Web UI (`webui/`): `npm run typecheck` clean, `npm run lint` (`--max-warnings 0`)
  clean, `npm test` **89/89 passed**.
- Not run: `npm run build` bundle, Playwright E2E, macOS, clean-VM install,
  `pluginval`, sanitizer jobs.

## Lens 1 — Frontend / UX (6 pillars)

| Pillar | Score | Evidence |
|---|---|---|
| 1. Copywriting | 3 | Domain-specific labels (`Import .progression`, `Save Pad Perform`), real empty state (`ChordGrid.tsx` "No progression yet"), error copy via `describeError`. Dense `title=`-only help; no per-panel empty/error copy yet (ROADMAP Track 4 open). |
| 2. Visuals | 3 | Clear focal points; icon-only controls are labelled and asserted (`ChainPanel.test.tsx`, `focus.test.ts`). |
| 3. Color | 3 | Palette is tokenized in `index.css` (`--color-studio-*`, `--color-amber-glow`); 4 accent families (amber/emerald/rose/sky) over a zinc/studio base. `rgba(255,138,0,…)` glows in `ui.tsx:12`, `ChordGrid.tsx:59-61` hardcode the amber token's RGB. |
| 4. Typography | 2 | Type is effectively `text-[10px]`/`text-[11px]` — both below the 12px floor for dense body text; no semantic type scale. |
| 5. Spacing | 2 | **226** arbitrary `[Npx]` Tailwind values across `webui/src` — no consistent spacing scale. |
| 6. Experience | 3 | Loading/error/retry paths tested (`App.test.tsx`); focus/aria tests exist. Child-panel `void backend.x()` failures were user-invisible (fixed below). Mock state ships in the bundle. |

**Overall: 16/24 (~67%).**

## Lens 2 — Domain user (working songwriter/producer)

Category leaders: **Scaler 2** (Plugin Boutique) and **Captain Chords** (Mixed In Key),
plus DAW-integrated workflows and Akai MPC's progression/pad-perform.

- **BLOCKER — content depth.** Scaler 2 ships *600+ chord sets incl. 200+ artist sets
  and 400+ genre/mood sets*; Captain Chords ships *68 famous progressions*. ChordStudio
  ships 42 MPC `.progression` files plus procedural generation and user-editable
  `styles.csv`/`writers.csv`. A songwriter's fastest path — "drop in a known good
  progression" — is thin. *This is the single biggest product gap.*
- **BLOCKER — no audio/MIDI key detection.** Scaler 2 detects key/scale/chords from
  audio and MIDI; MPC has "Convert To Progression" from a MIDI track. ChordStudio
  requires manual key/scale entry and imports drum MIDI only.
- **BLOCKER — not a DAW plugin.** Scaler/Captain live in the DAW and drag MIDI in.
  ChordStudio is a standalone host; moving ideas out is file export. A real workflow
  difference, not a bug.
- **WARNING — no modulation system.** Scaler's headline is modulation pathways
  (Neo-Riemannian, mediants, circle-of-fifths). ChordStudio has reharmonization but no
  key-change guidance.
- **WARNING — arp is offline-only; pattern bank deferred** (own CHANGELOG: bank is
  "phase 2"). No live arpeggiator.
- **WARNING — optional dependencies are first-run cliffs.** The local LLM
  (bring-your-own `llama.cpp`) and the Recourse rating backend both degrade honestly
  (offline / unreachable) but leave a user without a model or without Recourse in a
  half-powered state with no in-app explanation of what to install.
- **Not theater:** ratings are real Elo via Recourse; the ONNX next-chord model and
  the FM synth are real DSP; exports are real files. No fabricated numbers found.

## Lens 3 — Senior dev

- **CRITICAL:** none proven.
- **WARNING — invisible failures from child panels.** `main.tsx` logs unhandled
  rejections to `console.error`, which the comment itself notes is invisible in the
  embedded WebView; panels call `void backend.*()` fire-and-forget (50 sites). A failed
  import/export/pad-perform write showed nothing. **Fixed:** `App.tsx` now routes
  unhandled rejections through the toast path, with a regression test.
- **WARNING — doc truth:** `README.md:91` claimed "Six suites" while seven exist.
  **Fixed.**
- **WARNING — synthetic state in the shipped bundle:** `App.tsx:16` imports
  `mockState`/`mockInterpret` unconditionally; used only when `!embedded`, but shipped
  in the WebView bundle. Not user-visible; low impact.
- **WARNING — broad `catch(...)`:** 27 sites; the codebase pattern is "degrade to an
  error", and most report, but a few (`AudioEngine.cpp:1416`, `:1662`) deserve a
  swallow audit.
- **INFO:** `rgba` glow magic numbers bypass the amber token; 226 arbitrary spacing
  values; `webui/src/data/tokenToChord.ts` is 77 KB hand-maintained (ROADMAP Track 1
  already flags it); `Source/tests/TheoryTests.cpp` is 87 KB.

## Readiness

**74% toward shipping a trustworthy 1.0** (the app's own bar in `ROADMAP-1.0.md`:
"the features that exist are trustworthy and deliverable end to end" — not FL/Scaler
parity).

Rubric (weighted): correctness/security/robustness 25% × 82 · feature completeness
25% × 78 (vs its own roadmap; **35** vs Scaler/Captain) · UX/accessibility/design
system 20% × 60 · test/verification maturity 15% × 78 · release readiness 15% × 68.

Separately: **~63% toward market-competitive readiness** — the feature-completeness
term at 35 (content library, detection, plugin/DAW integration) is what pulls it down.
That gap is strategic, not a bug list.

## Fix list

**MUST (fixed this pass)**
1. Surface unhandled native rejections (`webui/src/App.tsx`) + regression test.
2. Correct the README test-suite claim (`README.md:91`).

**SHOULD (scoped, not done blind)**
3. Design-system pass: replace 226 arbitrary `[Npx]` values with a spacing scale and
   raise sub-12px type to `text-xs`+ — requires visual review; mass blind edits risk
   regressions.
4. Tokenize the amber glow (`--color-amber-glow` RGB) and drop the `rgba(255,138,0,…)`
   literals.
5. Gate `mock.ts` behind `import.meta.env.DEV` so synthetic state is not bundled.
6. Audit the `catch(...)` swallow sites in `AudioEngine.cpp`.
7. Per-panel empty/loading/error states (ROADMAP Track 4).

**STRATEGIC (named, not session-fixable)**
8. Content library (chord sets / progressions) — the top competitive gap.
9. Audio/MIDI key+chord detection.
10. DAW plugin form (VST3/AU) or a documented export-to-DAW workflow.
11. Modulation/key-change guidance.

## Not verified
Bundle size/perf, real-webview rendering/contrast measurement, screen-reader pass,
clean-VM install, macOS, sanitizer runs, Recourse/LLM live behavior.

## Addendum (post-audit)

- Implemented **Convert To Progression (MIDI)**: `Source/chords/ChordDetector.*` (pure segmentation, chord naming, Krumhansl-Schmuckler key detection), `Source/music/MidiChordImport.*` (`juce::MidiFile` -> `Progression`), the **Detect MIDI** button in the Pad Perform panel, a bridge route, and tests (Theory 446, Project 50 incl. a real `juce::MidiFile` round-trip). Lens-2 BLOCKER *no key/chord detection* is now half closed for MIDI.
- **Audio detection remains out of scope**: a credible chroma/chord-recognition pipeline is a large DSP effort; shipping a stub would be theater.
- Lens-1 SHOULD-FIX design-system pass and the remaining strategic gaps (content library, DAW plugin form, modulation) are unchanged.

