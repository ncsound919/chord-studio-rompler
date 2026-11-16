# UI Review — ChordStudio Plugin Suite

**Date:** 2026-11-06  
**Scope:** Temporal Delay, Nexus Reverb, Aero Amp, Percussion, Chop Station, Orchestra Synth  
**Review type:** Retroactive 6-pillar UI audit (GSD), followed by implementation of the findings  
**Verdict:** **21 / 24** — no blockers. All six editors use the shared React/WebView2 surface and pass a native rebuild plus pluginval strictness 10.

## Scores

| Pillar | Baseline | Final | Change |
|---|---:|---:|---|
| Copywriting | 3 | 3 | — |
| Visuals | 2 | 4 | +2 |
| Color | 3 | 4 | +1 |
| Typography | 3 | 3 | — |
| Spacing | 2 | 4 | +2 |
| Experience design | 2 | 3 | +1 |
| **Total** | **15** | **21** | **+6** |

Scoring: 4 excellent, 3 good, 2 needs work, 1 poor. No pillar is at 1 and there are no BLOCKER-level findings.

## What was wrong at baseline

- The scopes were largely decorative. Temporal's field did not communicate tap timing, Nexus's ellipse did not explain the feedback network, and Aero's cabinet was a placeholder.
- Five-knob panels wrapped into a 2-per-row layout, leaving visible holes and clipping values. Tight panels could push their first row over the panel header.
- Controls were pointer-only: no focus treatment, no keyboard semantics, and no UI error boundary.
- Surface treatments varied between flat panels, glowing scope dots, and soft radial backgrounds, which weakened the suite-wide visual language.

## Top 3 fixes (implemented)

### 1. Turn the scopes into functional data displays

- **Temporal:** rebuilt the tape-echo field as a stereo tap diagram. The first tap is emphasized, each repeat decays with feedback, and x1–x7 labels line up with the tap positions. Time, feedback, sync division, stereo field, and mix are readable from the plot.
- **Nexus:** replaced the flat ellipse with a mode-dependent polygon FDN topology: node plates D1–D8, concentric rings, cross-links, early-reflection dots, input/output buses, and a separate RT60 inset curve. The shape changes for Room, Hall, Plate, and Cathedral.
- **Aero:** replaced the placeholder cabinet with a speaker-count-aware vector cabinet, added the selected-model circuit/era spec, and gave Master Output a real dB scale.
- **Percussion:** rebuilt the pad bank with category rails, group labels, MIDI notes, and activity bars; added the pitch-envelope plot and a two-column oscillator/synthesis layout.
- **Orchestra:** retained the completed flat stage benchmark: 17 player chips, 5 section bands, live activity, count, and legends.

### 2. Fix incomplete-row composition without clipping

The old `center` implementation used a wrapping flex row. Its line box could exceed a tight panel and shift content over the panel header. It was replaced with a span-based grid:

- Centered grids use two tracks per slot.
- The first cell of an incomplete final row starts at the correct offset, placing a 2-item row at 1/3 and 2/3 of the content width.
- Rows stay in normal grid flow, so the layout no longer depends on flex line heights.
- Applied to Temporal Repeats/Tone/Image, Nexus Image/Output, and Chop Voice/Filter/Envelope. DOM geometry confirmed row centers at 530px/668px in a 412px grid (exact 1/3 and 2/3).

### 3. Make the controls operable and failure-safe

- Knobs are ARIA sliders with Arrow/Page/Home/End support, Shift for fine adjustment, and double-click reset.
- Toggles and segmented controls expose `aria-pressed`.
- Added a visible focus treatment and a UI error boundary around the React surface.
- This raises Experience Design from 2 to 3; a screen-reader end-to-end run is still outstanding.

## Pillar notes

**Copywriting — 3/4.** Labels are specific and free of filler: "Tape echo field", "Feedback delay network", "TS-808 circuit", "Bank A · 24 voices", "17 players on stage". The copy explains the instrument rather than decorating it. It is not yet distinctive enough for a 4.

**Visuals — 4/4.** The suite now has one engineered visual language: flat panels, vector signal diagrams, node plates, calibrated scales, and typographic data. The Orchestra stage remains the benchmark; Nexus now belongs beside it instead of reading as a wireframe.

**Color — 4/4.** Each plugin owns one accent (Temporal amber, Nexus blue, Aero amber, Percussion coral, Chop lime, Orchestra aqua) and uses it semantically for state, focus, and data. Surfaces stay in the navy/ink family. No rainbow decoration or competing gradients.

**Typography — 3/4.** Hierarchy is consistent: compact uppercase mono metadata, clear parameter names, tabular values. Some secondary labels are still 8px; they are legible at the target editor sizes but set the ceiling at 3 rather than 4.

**Spacing — 4/4.** The shared 8px rhythm, aligned parameter columns, centered incomplete rows, and corrected panel heights remove the previous holes and clipping. All six captures fit their exact editor dimensions without scrollbars.

**Experience design — 3/4.** Keyboard control, focus visibility, ARIA state, and an error boundary are now present. The remaining gap is live feedback where the bridge does not expose it (Percussion and Aero meters), plus no automated visual regression gate.

## Per-plugin result

| Plugin | Final state |
|---|---|
| Temporal Delay | Stereo tap field with decaying taps; Time/Repeats/Tone/Image balanced; 3+2 rows centered; no clipping at 1080×560. |
| Nexus Reverb | Polygon FDN topology with D1–D6 plates, cross-links, IN/OUT buses, RT60 inset; Output row centered; no clipping at 1080×610. |
| Aero Amp | Vector 4×12 cab, model circuit spec, master dB scale; tone stack and TS circuit aligned; no clipping at 1080×700. |
| Percussion | Category-coded pad bank with MIDI notes and group labels; pitch envelope; two-column synthesis; no clipping at 1080×600. |
| Chop Station | Waveform and slice grid; centered Voice/Filter/Envelope rows; no clipping at 1080×800. |
| Orchestra Synth | Flat stage, section bands, player chips, live activity and legends intact; no regressions at 1320×900. |

## Verification

- `node node_modules/typescript/bin/tsc --noEmit` → **0**
- `node node_modules/vite/bin/vite.js build` → **0**
- Final captures at the exact editor sizes, all inspected: `.deps/visual-audit/final-{temporal,nexus,aero,percussion,chop,orchestra}.png`
- Baseline captures: `.deps/visual-audit/review-*.png`
- Native five-pack rebuild (`.deps/build-new-plugins.bat`) → **0** (`.deps/build-new-final.log`)
- Aero rebuild (`.deps/build-aero.bat`) → **0** (`.deps/build-aero-final.log`)
- pluginval strictness 10, full run, all six → **SUCCESS**; 16–20s each. Every run completed `pluginval / Editor`, `Open editor whilst processing`, and `Editor Automation`, so the WebView2 editors were exercised, not just the DSP. Outputs: `.deps/pluginval-*-final.out`; logs: `.deps/pluginval-logs-final/`.

## Remaining risks

- The audit captures render the shared UI against the mock bridge. The native editors were rebuilt and pluginval hosted them, but the captures are not screenshots of a live DAW instance.
- Percussion and Aero have no bridge telemetry for live meters, so those regions are intentionally static.
- Typography still relies on 8–9px secondary labels; validate at 125% Windows scaling before treating that as final.
- No screen-reader end-to-end test or automated visual-regression baseline yet.

## Next three improvements

1. Expose Percussion pad activity and Aero input/output metering through the native bridge so the remaining static regions become live.
2. Add a bridge-disconnected/reconnecting state and cover it in the error boundary.
3. Raise the secondary-label floor and add a 125% DPI capture pass to lock typography before release.
