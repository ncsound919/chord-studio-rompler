# ChordStudio UI/UX refinement plan

- **Date:** 2026-10-15
- **Scope:** the WebView2 UI in `webui/` (shell, panels, controls). Not the audio engine,
  not the preset content.
- **Inputs:** the operator's beatmaking session report ("layout is confusing", "knobs,
  faders and sliders all over the place", "some functions are hard to see … things go
  off screen"), measured layout audits against the running app, and the vendor manuals
  for the two reference products (MPC 2.10, and audio-plugin UI convention generally).

**Rule for this document:** every claim about ChordStudio is a measurement taken
2026-10-15 and carries a number or a `file:line`. Where I could not measure something,
it says so. Nothing here is a taste assertion dressed as a finding.

---

## 1. What was measured

| Measurement | Value | How |
|---|---|---|
| Styling mechanism | **880** inline `style={{}}` vs **26** Tailwind `className` uses | regex over `webui/src/**/*.tsx` |
| Arbitrary `[Npx]` Tailwind values | **9** | same |
| Distinct font sizes | **13**, from 10px to 30px, no scale | `fontSize:` literals |
| Font-size distribution | **11px ×79, 12px ×38, 13px ×16**; everything ≥14px totals **16 uses** | same |
| Design tokens available | 17 colour tokens + 2 font-family tokens | `console-ui/console.css` |
| Workspace pane, Compose (before) | **24px** tall, 344px content | CDP audit, `scripts/audit-layout.mjs` |
| Unreachable controls (before) | **2** (`Plugin UI`, `Play selected chord`) | same |
| Workspace pane, now | 217px (Compose/Sketch/Critique), 466px elsewhere, 0 unreachable | same |

**Correction to a prior claim.** The 2026-09-21 audit recorded "226 arbitrary `[Npx]`
Tailwind values". Measured today it is **9**. That figure has been repeated since
without re-checking; treat it as retired.

---

## 2. What is already right — do not rebuild

`webui/src/console-ui/` is a real, coherent hardware-console design system:

- `console.css` defines a complete token set — surface ramp (`--cs-bg`, `--cs-panel`,
  `--cs-panel-hi/lo`, `--cs-well`, `--cs-track`, `--cs-edge`), text ramp (`--cs-text`,
  `--cs-label`, `--cs-muted`), a single accent (`--cs-value: #ff8a00`) with a hot
  variant, a distinct LCD pair (`--cs-lcd-text` on `--cs-lcd-bg`), a modulation accent
  (`--cs-mod: #3cd6dd`), and `--cs-danger`.
- Two faces with clear jobs: **Archivo Variable** for UI, **Share Tech Mono** for values.
- Real primitives: `Knob`, `Slider`, `Lcd`, `Surface`, `Scope`, `Meter`, `Pads`,
  `ErrorBoundary`, plus `tokens.ts` and `interaction.ts`.

That is a better starting point than most plugin UIs. The problem is not the language;
it is that **the app shell does not speak it**. 880 inline styles against 26 classnames
means every panel re-decides its own spacing, size and colour by hand, and the token
ramp is bypassed. "All over the place" is the predictable output of that.

So: **consolidation, not redesign.** The plan below adopts what exists and removes the
second dialect.

---

## 3. Diagnosis, by principle

### 3.1 Typography — the single largest defect

Human factors: at a typical desktop viewing distance (~60–75 cm), 11px is below the
comfortable reading floor for sustained text; 12px is the common minimum for dense UI,
13–14px for anything read rather than glanced.

Measured: **11px is the dominant size (79 uses)**, and sizes ≥14px total 16 uses across
the whole app. The scale is `10,11,12,13,14,15,16,17,18,20,22,26,30` — that is not a
scale, it is a list of numbers that happened.

Consequence, visible in the running app: every label ("SOURCE", "SUB 1 GAIN", "empty")
carries the same visual weight as the values, so nothing recedes and the eye has no
entry point. Density is achieved by shrinking everything instead of by removing things.

**Principle to apply — a modular scale with roles, not sizes.** Define four roles and
use only those: `label` (11px, +0.08em tracking, uppercase, `--cs-label`), `body`
(13px, `--cs-text`), `value` (13px, `--cs-font-mono`, `--cs-value`, tabular figures),
`title` (15–17px, weight 600). Anything that needs a fifth size needs a different
layout instead. Result: 13 sizes collapse to 4.

### 3.2 Spacing and the geometric grid

There is no spacing unit. Padding/gap values are typed per element (`padding: 12`,
`gap: 8`, `gap: 10`, `padding: "0 10px"`). Without a unit, vertical alignment drifts,
and the eye reads drift as disorder even when each element is individually fine.

**Principle — an 8px baseline grid with a 4px half-step.** All padding, gap, and control
heights are multiples of 4. Control heights become a small set: 28 (compact), 36
(default), 48 (primary). This is what makes two panels built by different people line
up. It is also what makes "off by 2px" impossible.

**Geometric proportion.** Panels currently take whatever flex gives them (Channel 1 and
Master are ~500×220 and ~500×180 in a 1600×982 window, with the entire lower-left half
empty). For a rack-style UI the useful proportion is the **rack unit**: a panel's height
is a small integer multiple of a base row height, and a panel's width is a whole number
of columns. That gives the "everything is one machine" read the MPC screen has, and it
makes the empty quadrant disappear because the grid fills it by construction.

### 3.3 Optical principles

Mathematical centring is not perceptual centring. Two specific cases here:

- **Knobs and circular controls** always look ~1px low when centred by their bounding
  box, because the eye reads the visual mass, not the box.
- **Text inside a filled button** needs its baseline nudged, not its box centred — the
  descender space makes boxes centre high.

`console-ui/Knob.tsx` and `Surface.tsx` already do some of this. The shell's raw
`<button>`s (`App.tsx`, `ChainView.tsx`) do not, so buttons in the DICE row and buttons
in the console panels sit differently. **Fix: no raw `<button>` outside the kit.**

**Alignment over symmetry.** The eye locks onto shared edges. Currently the
`CHANNELS & ROUTING` label is left-aligned while `SET INSTRUMENT / ADD INSERT / SAVE* /
OPEN / IMPORT .XPJ` is right-aligned on the same row, so there is no vertical edge to
follow. Pick one column grid and align every row to it.

### 3.4 Gestalt grouping and the "one screen per mode" rule

The four Gestalt levers are proximity, similarity, common region and closure. The UI
currently uses **none** deliberately: the DICE panel is a wall of ~28 mixed controls
(dropdowns, sliders, buttons, chips) in one undifferentiated block, and the earlier
audit measured that block competing with the workspace for height until the workspace
was 24px tall.

Audio-plugin convention is the opposite and is worth copying: **a plugin editor is one
screen per mode**, with modes selected by a tab strip, and inside a mode at most one
level of grouping. MPC's own Sample Edit does exactly this — Trim / Chop / Program are
three modes with the *same* panel skeleton and different controls.

**Fix:** the DICE control set is not one panel, it is four — Key/Scale, Harmony
(style/writer/blend), Feel (tempo/bars/sections/swing), and Voice (touching/voicing).
Use **common region** (a single bordered group with a title) for each, **similarity**
(one control type per row) and **proximity** (8px inside a group, 24px between groups).
That alone converts a wall into four readable blocks without deleting a single feature.

### 3.5 Colour, contrast and the console convention

The palette is already disciplined: one accent (`#ff8a00`), one modulation accent
(`#3cd6dd`), one danger. Two problems:

1. **The accent is used for both "value" and "call to action".** `GENERATE` is the
   primary action; every knob value is the same orange. When everything that matters is
   orange, nothing does. Reserve the solid accent fill for the single primary action per
   screen; values get accent *text* on the dark well, not fills.
2. **Contrast was never measured against WCAG.** `--cs-label #a9a59c` on `--cs-panel
   #1c1c1f` is the borderline case for 11px text. This needs an actual contrast pass —
   the repo already has a test asserting panel text passes WCAG AA
   (`console-ui/src/test/core.test.ts > tokens > text colours pass WCAG AA`), so the
   check exists; it needs to cover the shell's inline colours too, which it cannot today
   because they are inline.

**Console convention to adopt:** the LCD/well treatment means "this is a number the
machine is reporting", and it must always be monospace with tabular figures so digits
do not jitter as values change. Currently values are monospace in the kit and
proportional in the shell.

### 3.6 Control ergonomics — knob vs slider vs fader

This is the "knobs, faders and sliders all over the place" complaint, and it is a real
design error rather than a stylistic one. Currently the same *kind* of parameter is
sometimes a knob and sometimes a slider (`SUB 1 GAIN` is a slider; the drum channel
volume is a knob; the fader in Mix is a fader).

Human factors, and the convention every DAW/plugin follows:

- **Fitts's law** — acquisition time grows with distance/target size. Large targets for
  things you hit often and by muscle memory.
- **Precision vs target size** — a knob's linear drag travel is independent of its
  diameter, so a small knob can still be precise; but a *fader* is a position control,
  so its resolution is its length.

Adopt one mapping, applied everywhere:

| Parameter kind | Control | Why |
|---|---|---|
| Level / fader (track, submix, master) | **fader**, full travel, + dB readout | position is meaningful; matches hardware |
| Continuous shaping (EQ gain/Q, drive, mix, tone) | **knob** | no meaningful absolute position; drag travel gives precision |
| Time / range with a visible span (trim start/end, loop) | **slider** over the waveform | the position *is* the parameter |
| Discrete / enumerated (mode, scale, key) | **select or segmented** | never a knob |

That table removes the arbitrariness, and it is checkable in review.

### 3.7 Geometry of an embedded plugin window

Constraints specific to this product:

- The host is a JUCE `WebBrowserComponent`; the page's viewport **is** the window and
  `body{overflow:hidden}` (`index.css`) is deliberate. So every vertical budget is
  zero-sum — which is exactly how the Compose workspace got to 24px.
- Plugins are expected to re-layout at discrete sizes, not to be fluid web pages. The
  app should pick a **minimum supported viewport** and treat anything below it as a
  scroll case rather than by squeezing.
- The window is DPI-aware (`VS_DPI_AWARE PerMonitor`); text at 11px on a 150% display is
  effectively 7–8 CSS px of stroke weight and will look thin. This is a further argument
  for the 4-role type scale at 11/13/13/15 **rem**, not px.

**Decision (mine, reversible):** minimum supported inner viewport **1024×680**. Below
that, panels scroll rather than compress. The layout spec already enforces the floor at
200px per workspace pane.

### 3.8 Motion, states and feedback

- No hover/press feedback outside the kit; raw buttons are inert.
- No consistent focus ring outside the global `:focus-visible` rule (which does exist
  and is good).
- Transitions are absent in the shell, so state changes snap.

Audio-plugin convention: 120–180ms on hover/press, `transform`/`opacity` only, and a
visible pressed state (`translateY(1px)` / `scale(0.98)`). The kit already has the
tokens for this; the shell just does not use them.

### 3.9 Information architecture and Hick's law

Hick's law: decision time rises with the log of the number of alternatives. The export
row exposes 7 destinations (MIDI/WAV/MP3/AAC/STEMS/KIT/AUDIO-MIDI) plus A/B RATE plus
GENERATE, all as equal-weight chips. That is 9 choices of equal weight on the most
prominent row in the app.

**Fix:** one primary action (GENERATE), a grouped "export" control that opens the
destinations (they are related — common region), and the transport row separated from
the action row.

---

## 4. The plan

Ordered by visual impact per unit of risk. Each stage is independently shippable and
independently verifiable.

**Stage 0 — instrument the work (half a day).**
Extend `scripts/audit-layout.mjs` and `e2e/layout.spec.ts` with two more assertions, so
every later stage is measured rather than eyeballed: (a) **font-size census** — fail if
a size outside the four allowed roles appears; (b) **alignment census** — for each named
panel, collect the left edges of its direct children and fail if more than 2 distinct
columns appear. This is what stops the design drifting back.

**Stage 1 — typography and spacing tokens (1–2 days, highest impact).**
Collapse 13 sizes to 4 roles; add `--cs-space-1..6` (4/8/12/16/24/32) and route every
inline `padding`/`gap` through them. No layout change, no feature change — purely the
scale. This alone is the largest single improvement and it is the lowest risk.

**Stage 2 — one control kit (2–3 days).**
Delete every raw `<button>`, `<select>` and hand-rolled slider from `App.tsx`,
`ChainView.tsx`, `MixView.tsx`, `ComposeControls.tsx`; replace with `Key`, `Seg`,
`Slider`, `Knob`, `Lcd`, `Readout`. Apply the knob/slider/fader mapping from §3.6.

**Stage 3 — the rack grid (2–3 days).**
Introduce a column grid and a rack-unit row height. Re-lay the Chain and Mix panels onto
it so Channel / Master / Submix cards share a left edge and a height rhythm. This is
what removes the empty quadrant.

**Stage 4 — regroup the generator (1–2 days).**
Split the DICE wall into the four regions in §3.4. Collapse the generator to a strip by
default on Compose (the existing `Hide controls` toggle becomes `Controls ▾` with the
four region titles visible), so the workspace keeps its height.

**Stage 5 — colour discipline and contrast (1 day).**
One solid-accent primary action; values become accent text in the well; run a WCAG AA
pass over *all* rendered text (extend the existing tokens test to walk the live DOM in
the e2e lane rather than the token table only).

**Stage 6 — states and motion (1 day).**
Hover/press/focus on every control, 140ms transitions, disabled states that read as
disabled.

**Stage 7 — the chop workstation (separate, engine-adjacent).**
Not a styling item. The measured gap against the MPC manual (Chop Mode, manual
pp. 153–161) is: `+Slice` at the playhead during playback; tap-an-unlit-pad to drop a
marker while the sample plays; split / combine-with-previous / remove-all; `Link
Slices`; the Convert-To matrix (today only "Chop → pads" exists); `Create Events`;
`Crop Samples`; `Patched phrase`; `Pad Audition` One Shot/Note On; cue playhead +
`>Play`; per-sample `Detect BPM` / `Detect Key`. The engine already has all four chop
modes (`Source/audio/SampleChopper.h:24`), so this is workflow surface, not DSP.

---

## 5. Verification

Every stage must ship with something that fails without it.

1. **Existing floor.** `e2e/layout.spec.ts` — workspace pane ≥200px, zero unreachable
   controls. Already negative-controlled.
2. **New: token-only styling.** A test that scans `webui/src/**/*.tsx` and fails on a
   `fontSize:` literal outside the allowed roles, or a `padding`/`gap` literal not on
   the 4px grid. (Text scan, so it runs in the fast vitest lane.)
3. **New: live contrast.** In the e2e lane, walk the rendered DOM, compute each text
   node's contrast against its resolved background, fail below 4.5:1 (3:1 for ≥18px).
   Must be negative-controlled by injecting an intentionally low-contrast node.
4. **New: control-type census.** Fail if a parameter in the §3.6 table is rendered with
   the wrong control type — checkable because the kit primitives carry roles.
5. **Manual, once per stage.** Screenshot each tab at 1024×680 and 1600×982 and compare
   against the previous stage. `scripts/audit-layout.mjs --shots` already produces these.

A stage is not "done" until (2)–(4) pass **and** the negative control has been seen to
fail.

---

## 6. Non-goals, and what this plan does not fix

- **Not a visual redesign.** The console kit's language is good; it is being applied.
- **Not the audio engine.** "Chords cut off at odd points", "synth sounds low quality",
  "patches have no distinguishment", "progressions don't make musical sense" and
  "response is slow" are **not** addressed here and were not measured. Three of them are
  engine/voice-allocation issues, not UI. They need their own pass with audio evidence.
- **Not mobile / responsive.** This is a fixed-window desktop plugin-adjacent app.
- **Not the plugin editors themselves.** The Overlay FX / Rompler / Mixology editors are
  separate JUCE+WebView2 projects with their own `console-ui` copies (kept in sync by
  `console-ui/scripts/sync-console-ui.mjs`). They inherit the same tokens, so Stage 1
  and 2 apply to them too — but through the sync tool, deliberately, not by editing
  copies.

---

## 7. Honest status

- Measured this session: the styling/typography/space facts in §1, the layout numbers,
  and the chop gap against the manual.
- **Not** measured: contrast ratios, actual rendering at 150% DPI, screen-reader
  traversal, and whether the grouped DICE layout reads better to the operator — that
  last one is a taste call that needs their eyes on a screenshot, not my assertion.
- Nothing in this plan has been implemented yet beyond the layout fix already landed
  (workspace 24px → 217px, unreachable controls 2 → 0).
