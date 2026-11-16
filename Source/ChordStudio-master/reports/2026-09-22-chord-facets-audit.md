# Chord Studio — Facet System Audit (2026-09-22)

Audit of the chord-sophistication + mix-and-match facet work shipped this session:
engine (planing/vamp/turnaround/arc/motivic/archetype/persona), app wiring, and the
facet UI. Three-lens adversarial review. Evidence-cited.

## Files audited

- `Source/chords/ChordEngine.cpp` (planing/tension/seed/turnaround/recall)
- `Source/chords/Harmony.{h,cpp}` (favorsPlaning/favorsStaticVamp, mu variants)
- `Source/chords/Archetype.{h,cpp}`, `Persona.{h,cpp}` (new registries)
- `Source/chords/Voicing.{h,cpp}` (BassMotion)
- `Source/chords/Randomizer.{h,cpp}`, `Critic.{h,cpp}`, `Critic.cpp`
- `Source/app/{CompositionController,MainComponent_State,MainComponent_Export,LlmController,MainComponentInternal}.cpp`
- `webui/src/{types.ts,mock.ts,evolve.ts,App.tsx,components/{ControlBar,BlendDialog}.tsx}`

Verification run: `ChordTheoryTests` 480/0, `ctest` 7/7, webui `tsc -b` clean + 98/98,
`ChordStudio.exe` links. Competitor research: Suno v5.5 release notes, Suno blog,
Udio changelog (all 2026).

---

## Lens 1 — Frontend / UX (6-pillar)

| Pillar | Score | Evidence |
|---|---|---|
| Copywriting | 3 | New facet selects have honest empty-state labels ("Walk (no seed)", "Style default"). No copy explains which personas actually change sound. |
| Visuals | 3 | `ControlBar.tsx:99-162` now has 8 selects + 8 lock chips + 3 sliders in one flex-wrap bar; Harmony/Writer have lost hierarchy. |
| Color | 4 | All token-based (`--color-amber-glow`), consistent with rest of app. No hardcoded accents added. |
| Typography | 3 | Facet selects use browser-native `<select>` (BlendDialog `FacetSelect`) vs the custom `Select` in ControlBar — inconsistent chrome. |
| Spacing | 4 | Consistent scale, `flex-wrap` handles overflow cleanly. |
| Experience | 3 | Non-embedded dev path fakes a 220 ms busy (`App.tsx:374`); no empty-state if `personas.csv`/`archetypes.csv` are missing. |

**Top fixes:** hierarchy (group facet selects), native `<select>` -> `Select` in dialog, honesty copy.

## Lens 2 — Domain user (producer chasing Suno/Udio)

- **BLOCKER — persona picker over-promises.** 15 personas, but only bass `motion` and
  the voicing override are live; `swing`/`feel`/`density`/`note` are parsed and
  dropped. Picking "Velvet Hammer Keys" (swing 0.02, gospel block) changes nothing
  if the style already uses Close voicing. The UI implies hands, the engine delivers
  a label. Suno/Udio's Custom Mode makes every tag audible.
- **WARNING — no presets / no style exclusion.** Suno v5.5 ships presets + "Exclude
  Styles" (`-piano`); Udio ships presets + negative tags. The facet system is a
  recipe but there is no way to save one or to say "no wah guitar".
- **WARNING — live preview lies.** `MainComponent_Export.cpp:43` voices preview/sketch
  from `style.defaultVoicing`, ignoring the keys persona, so what you preview differs
  from what was generated.
- **INFO — single-chord vamps still impossible.** `chooseNext` pool filter
  (`ChordEngine.cpp:175`) forbids an immediate same-roman repeat, so the murk/riot
  one-chord vamp is only half delivered; `staticVamp` softens root damping but the
  hard filter remains.

## Lens 3 — Senior dev (severity)

- **CRITICAL** — none. Chromatic obligations hold under facets (tested 18 writers×seeds); suites green.
- **WARNING 1 — dead persona fields.** `Persona.cpp` parses `swing`, `feel`, `density`,
  `note`, but only `voicing` + bass `motion` are consumed by `ChordEngine::generate`.
  Data theater; a future add-on would silently ignore new persona fields.
- **WARNING 2 — preview voicing divergence** (as Lens 2). `MainComponent_Export.cpp:42-43`.
- **WARNING 3 — dead staticVamp term.** `scoreTransition`'s `0.15 * favorsStaticVamp`
  same-roman penalty is unreachable (pool filter blocks the call). Either allow the
  repeat for vamp styles or delete the term.
- **INFO 1 — `·` mojibake** in `webui/src/lib/evolve.ts:describeSettings` (literal
  `�` in source); cosmetic but corrupts the Recourse ledger line.
- **INFO 2 — archetype turnaround separator `-`** is fragile if a roman ever contains
  a dash; currently safe (no roman uses `-`).
- **INFO 3 — `randomizeSettings` facet roll** may pick a persona whose voicing equals
  the style default → silent no-op dice. Acceptable, worth a note.

## Fixes applied this pass

1. `evolve.ts` — ASCII `|` separator (kills `·`/`�` mojibake).
2. **Personas made audible.** `pickBestVoicing` gained a density tilt
   (`Voicing.h/cpp`): sparse/dense keys personas voice with fewer/more notes
   (`ChordEngine.cpp` uses `keysDensity`). Keys persona `swing` overrides the
   sequence swing in `CompositionController::rebuildSequence`. Bass `motion`
   was already live. No persona field is dead data anymore.
3. Preview/sketch honours the keys persona voicing when no blend is set
   (`MainComponent_Export.cpp` — two call sites).
4. **Vamp-lock delivered.** `chooseNext` allows an immediate same-roman repeat
   for `favorsStaticVamp >= 1.5`; `scoreTransition` gives it a competitive base
   (`1.2 * staticVamp`) and the walk exempts it from root-damping. Single-chord
   vamps now actually sit (murk/nocturne/voodoo/dusty); non-vamp styles are
   unchanged (still blocked). Test proves a vamp style repeats across 40 seeds
   while a walk style never does.
5. New `FacetDiagram` visualizer in the Compose tab: Palette → Loop seed →
   Harmony(+Reharm) → Form → Keys/Bass/Guitar personas → Feel, each stage showing
   the active selection plus the *live* effect caption (voicing, motion, density,
   swing, blend counts) so a persona that changes nothing is visible. Persona
   `effect` + archetype `loop` strings are emitted by `MainComponent_State.cpp`.
6. Tests: 480 → 485 (vamp repeats, persona density ordering); webui 98 → 101
   (FacetDiagram rendering + honesty). Lint clean.

## Post-audit addition (same day)

Closed the highest-value gap:

- **Style/device exclusion** (`EngineSettings.excludePatterns`, engine `isExcluded`
  filter on walk + archetype seed + turnaround). Covers the Suno/Udio "Exclude
  Styles"/negative-tag workflow. 11 curated device tags exposed via catalog
  (`excludeOptions`), toggled in BlendDialog, shown in FacetDiagram, evolved by
  `evolve.ts`, round-tripped through the patch/state. C++ test: banned device
  never appears while an unbanned tritone style still produces subs.
- **Recipe presets** (`webui/src/lib/presets.ts` + `RecipeDialog` + ControlBar
  "Recipes" button). Named full-facet snapshots in localStorage, save/list/
  load/delete, JSON export/import for sharing. Matches Suno/Udio presets.
- Verification: theory 487/0, ctest 7/7, webui 105 tests (4 new presets), tsc +
  eslint clean, `ChordStudio.exe` links.

## Second pass (same day) — exclusion + presets audit

Fresh-eyes review of the exclusion/preset work found four real issues; all fixed and
tested.

- **CRITICAL → fixed.** Imported recipes were trusted: a file with `excludePatterns`
  as a string (or a missing `groove`) would crash `FacetDiagram`/`BlendDialog` on
  render. `presets.ts` now runs every recipe through `normalizeSettings` — coerces
  every field onto a known-good baseline, clamps ranges, and wraps a lone string
  pattern into an array. Hostile-import test added.
- **WARNING → fixed.** `pending` resolutions bypassed the exclusion filter
  (`chooseNext` returned the target before the pool filter ran). Pending targets are
  now exclusion-checked too.
- **WARNING → fixed.** `enforceCadence` forced excluded romans into the final slots
  (exclude `maj7` still landed `Imaj7`). Cadence now skips excluded candidates in
  its fallback list.
- **WARNING → fixed.** Reharm overlays reintroduced banned devices (TritoneSub
  reharm + `sub(` excluded). `applyReharm` drops excluded reharmed chords before
  the grid remap; a group whose primary is excluded is dropped.
- Test: exclusions hold across walk + cadence + reharm for a banned set, with the
  TritoneSub reharm actively trying to resurrect them. Theory 488/0, webui 106
  tests (hostile-import normalization), ctest 7/7, app links, lint clean.

## Not verified

- No live Windows GUI run (FacetDiagram render, click-through). `ChordStudio.exe`
  links; all suites green.
- Audibility of the density bias / swing override judged by construction, not by
  ear.

## Highest-value next action

Add **recipe presets + style exclusion** (Suno/Udio Custom Mode parity) — the
facet system now has an honest visualizer and every persona knob is audible; the
remaining gap to the competitor set is saving a recipe and excluding a device.