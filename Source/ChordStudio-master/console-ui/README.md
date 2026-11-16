# @chordstudio/console-ui

Console B controls, tokens and canvas visualisers shared by ChordStudio, the Rompler and Overlay FX.
Design reference: the "Console B · refined" page of the *ChordStudio UI Directions* canvas; spec in the project doc `console-b-ui-spec.md`.

## What's in it

| Export | What it does |
|---|---|
| Button sizing | Keys 36 px (44 for `.cs-key-lg` primaries), segments 34 px, never narrower than 44 px, 8 px between keys. Group titles grow to 38 px when they hold keys. Dense editing grids (step sequencer) mark cells `data-grid-cell` and keep ≥ 22 px rows. `npm run ui-audit` enforces all of it. |
| `Knob` | Vertical drag (200 px = full range), Shift ×0.1 fine (switchable mid-drag), double-click / Delete → default, wheel 2% (Shift 0.2%), arrows/PageUp/Home/End. Hit area = visual + 8 px. Value tooltip only on hover/drag. Cyan modulation ring + moving dot. `onGesture("start"/"end")` brackets host automation (JUCE begin/endChangeGesture). Sizes M 38 · L 50 · XL 66 · XXL 88; `s` is retired and renders at M. |
| `Slider` | Horizontal equivalent for extra parameters: same gestures, clicking the groove jumps. |
| `Scope` + `renderers.*` | DPR-aware canvas, rAF loop throttled to ~30 fps, never uses React state. Pass `getFrame` to feed live analysis (spectrum, GR, samples, playhead); omit it for the synthesised preview. Renderers: filter, eq, history, taps, waterfall, shaper, crush, wobble, vector, loud, adsr, lfo, wave, scope. |
| `Meter` | LED ladder updated by rAF with direct class writes (no re-renders). |
| `Face`, `Group`, `Module`, `Key`, `Seg`, `Led`, `Lcd`, `SidechainBadge`, `Bus`, `ConsoleRoot` | Surfaces and states: active / bypassed (dimmed, hatched, still editable) / sidechain / modulated. |
| `panels/*` | Real plugin panels: `DelayPanel`, `ReverbPanel`, `ModulatorPanel`, `VibeBoxPanel`, `MasterPanel`, `ChannelStripPanel` (each 1320×780, screen on the top half) plus `SamplerPanel` (MPC workflow: Record → Trim → Chop → Program → Sequence, 4×4 pads, banks A–H, Full Level, 16 Levels). |
| `store`, `panels/controls` | `ParamStore` + `ParamMap`: panels address controls by key; each plugin maps key → its parameter id. **Unmapped keys are not rendered**, and `PAction` buttons only appear when `store.hasAction(name)` — so controls whose DSP doesn't exist yet stay hidden without forking a panel. |
| `tokens`, `param` | Colours (tests keep `console.css` in sync and enforce AA contrast), knob scale, `ParamSpec` + `formatValue` / `toValue` / `toNorm` / `parseValue`. **Pass the plugin's JUCE `skew`** in the spec (`{ min, max, skew }`) — linear/log guesses put readouts, resets and knob travel in the wrong place for every skewed parameter. `parseValue` reads what people type into an editable knob ("1.2 kHz", "−3 dB", "1.5 s", "L20", option labels). |
| `createStateStore` | Store over a live host snapshot (`update(state)` on every push). Values you `set` show immediately and are held for the whole gesture, so stale pushes can't yank a knob back mid-drag; the next push after the gesture wins. |
| `specs` prop, `PGroup enable` | Every schema panel takes `specs` (key → `{ label?, def?, spec? }`) so the host's real ranges, skews and option lists replace the panel's guesses. A group with `enable="eqOn"` gets an LED + On/Off key and a dimmed, still-editable bypassed state when the host maps that key. |

Import `console.css` once at the app root and load the fonts (`font.googleCss`, or bundle Archivo + Share Tech Mono locally for the plugin builds — WebView2 may be offline).

## Sharing across repos

`src/` is the only source. `npm run sync` copies it into each target listed in `console-ui.sync.json` (into `<app>/src/console-ui/`, each file stamped "GENERATED") so overlay-fx keeps building as its own repo. `node scripts/sync-console-ui.mjs --check` fails if a copy was edited by hand — run it in CI.

## Test

```
npm test        # 68 tests: mapping/format, gestures, tokens + AA contrast, Knob/Slider, every renderer,
                #  every panel fully mapped and fully unmapped, key binding + gestures, actions, pads
npm run preview # Vite harness: http://localhost:5188/?p=delay|reverb|modulator|vibebox|master|strip|sampler
                #  &only=key1,key2 simulates a plugin that maps only those keys; sampler takes &mode=record|trim|chop|program|sequence
npm run shots -- /tmp/shots delay "sampler&mode=chop"   # Playwright screenshots of the harness
npm run ui-audit -- "http://localhost:5188/?p=strip"   # cramped-UI audit: hit targets <44×34, text overflow, overlaps, <8 px gaps, controls outside the frame
npm run typecheck
```
