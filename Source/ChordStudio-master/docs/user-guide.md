# ChordStudio user guide

ChordStudio generates a chord progression, lets you inspect and edit it, program
drums over it, host instruments and effects, and export the result.

If you have not built the app yet, start with the [README](../README.md).

---

## The first five minutes

1. Launch **Chord Studio**. If this is the first run, open **Audio settings**
   (top bar) and pick your output device and driver (ASIO is supported on
   Windows; ASIO4ALL works if your interface has no native ASIO driver).
2. In the **Compose** tab, either press **Generate** to start from the defaults,
   or type a description in the prompt bar (for example *"F# minor, slow, soulful,
   simple triads"*) and submit it. The local model turns the description into
   generator settings.
3. Press a chord in the grid to hear it, and use the controls in the **Control
   Bar** to change key, scale, harmony style, writer, complexity, reharmonization
   and tempo. Toggle a lock next to a field to keep it fixed while you randomize.
4. Move to **Drums** to drop a kit onto the pads, then **Chain** to load a VST3
   instrument on a track.
5. Export from the top bar: MIDI, WAV, MP3, AAC, stems or a sample kit.

Generation is cheap and non-destructive: **Generate** and **Randomize** replace
the current progression, so try a few before settling.

---

## Workspaces

The tab bar switches between seven workspaces, each with a hint line. Press
**1**–**7** to jump directly (when focus is not in a text field).

### Compose

- **Prompt bar** — describe the music in plain language. The local LLM is
  optional and starts on first use; the badge shows its state (idle, ready,
  interpreting, unavailable). Without it, generate from the settings directly.
- **Control Bar** — key, scale, harmony **style**, **writer**, complexity,
  reharmonization, tempo, voicing blend, and the randomize **locks**.
- **Chord grid** — every chord in the arrangement, grouped by section. Click to
  select and audition; the detail panel shows the roman numeral, symbol, voicing
  and role.
- **Blend** dialog — weight how much each style/writer contributes.

#### Convert a MIDI file to a progression

In the Drums tab's **Pad Perform** panel, **Detect MIDI** imports a Standard MIDI
File and detects its key and chords. Each harmonic block becomes a chord of the
imported progression, named (e.g. `Cmaj7`, `Am`, `F/A`) with its detected voicing
and a detected key/scale. The result joins the progression library like any
imported `.progression`, and the toast reports the chord count and detected key.
Melodic and bass parts are used; GM drum channel 10 is ignored. Detection needs a
few clearly-voiced chords — dense passing motion is filtered out.

### Sketch

A next-chord assistant backed by the embedded ChordSeqAI model. Seed it with the
current progression (or type chords), and it suggests likely continuations with
probabilities. Preview a chord and export the sketch as MIDI.

### Drums

An MPC-style drum machine:

- **8 banks of 16 pads** (128 total). Drop an audio file onto a pad, or load from
  your sample library.
- **Step sequencer** with per-step velocity, sample-exact timing (960 ticks per
  beat) and record quantization:
  - **Grid** (MPC Time Correct): 1/8, 1/8T, 1/16, 1/16T, 1/32 or 1/32T.
    **Steps** offers whole bars of that grid, up to 128 steps.
  - **Swing** in MPC percent: 50 % is straight, 66 % is a triplet feel, 75 %
    is the maximum; swing applies on a 1/8 or 1/16 grid.
  - **Nudge** (Shift Timing): click a step, then move it early or late by up to
    half a step. Nudged steps show a blue outline.
- **Patterns and chaining**: eight patterns, chained into an arrangement.
  Pattern changes happen on the exact sample the previous pattern ends.
- **Pad program** (right-hand panel), the MPC Program Edit parameters, all
  audible: filter and amp envelope; **pitch envelope** (±24 st, for 808 drops
  and kick "punch"); **velocity** to level, pitch, cutoff, start and pan; an
  **LFO** (free or tempo-synced) on pitch, cutoff, level and pan; per-hit
  **humanize** (random pitch, level, pan, start, cutoff); mono **glide**;
  **sends** to submix 1 and 2; **keytrack** with a root note; and **simult** /
  **mute** pad lists (type pad numbers, e.g. `5, 9`).
- **Chop**: slice a loop by **Threshold** (transients), **Regions** (equal
  slices) or **BPM** (a beat grid at the loop's tempo), then **Assign to pads**.
  Samples are played through a band-limited resampler, so pitched-up hats and
  pitched-down chops stay clean.
- **Kit files** — save/load the whole kit as `.csk`, and import/export MPC
  `.xpm` programs.

### Critique

A scored critique of the current arrangement, with findings and a score delta
from the previous generation. Use it to spot weak transitions, repetition, or
voice-leading problems.

### Mix

Per-track level, pan, mute/solo and role, plus the **MPD226** mapping panel
(below). Select a track to target it with the Chain and Synth tabs.

### Synth

The internal **CS-6** six-operator FM engine, used when a track has no VST3
instrument:

- Operator levels, algorithm (16 topologies, shown in the algorithm diagram),
  envelopes and the global LFO.
- A **modulation matrix** (macros, LFOs, envelopes, velocity, aftertouch and
  more) in the mod drawer.
- A **patch browser**: factory sounds baked into the app, plus user `.cspatch`
  files from `data/patches/`. **Rescan** re-reads the folder.
- Undo/redo for patch edits (**Ctrl+Z** / **Ctrl+Shift+Z**).

### Chain

Instrument and effect routing:

- **Scan VST3** to populate the plugin catalog (the scan runs in a separate
  process, so a misbehaving plugin can't take the app down).
- Load an **instrument** on the selected track.
- Build an **insert** chain (effects), reorder or bypass slots.
- **Master** and **submix** inserts, channel routing for multi-output
  instruments, and **project** save/load (`.cstudio`). A project stores the
  song (settings, chords, arrangement, groove) and the drum kit as well as the
  mixer, so reopening it restores the same progression. **Save\*** means there
  are unsaved changes. Save and Open are unavailable while an export runs.

The app autosaves unsaved work every minute. If it closes unexpectedly, the next
launch offers to **Restore** that session. Quitting with unsaved changes asks
whether to save first.

---

## MPD226 / hardware

In the **Mix** tab, the MPD panel shows the current MPD226 mapping and supports
MIDI **learn**: click a target, then move the hardware control.

- **Pads** — play chords, or drum pads when the drum bank is active.
- **Note repeat**: hold a pad with note repeat engaged. Rates are 1/4 … 1/32T
  and lock to the sequencer's swing and bar grid. **Full level** plays every hit
  at full velocity. **16 Levels** spreads the selected pad over 16 pads, each
  one step of a parameter you choose: velocity, tune, filter, layer, attack or
  decay.
- **Knobs** — context-sensitive by knob bank (generation, groove, voicing).
- **Faders** — track levels; switch the fader bank to reach later tracks.
- **Switches** — generate, fader bank, export MIDI, panic.
- **Transport** — play/generate, stop/panic, record.

---

## Export

From the top bar:

| Export | What you get |
|---|---|
| **MIDI** | The arrangement as a `.mid` file |
| **WAV** | A rendered stereo bounce |
| **MP3** / **AAC** | Encoded bounces (requires `ffmpeg` on `PATH`) |
| **Stems** | One WAV per track, plus a **Drums** stem |
| **Samples** | The drum kit's samples, written out as WAVs |

Every bounce plays the drum pattern (or chain) from bar 1 at the song tempo and
stops it at the song end, so drums line up with the chords whatever the live
drum transport was doing. Plugin latency is compensated for tracks and drums
alike. The file is written to a temporary copy and only replaces the target
when every write succeeds.

Tempo accepts decimals (for example 92.5 bpm); type it into the field next to the
Tempo slider.

While a bounce runs, the bounce controls (WAV / MP3 / AAC / Stems / Kit) disable
and a busy indicator shows; when it finishes you get a success or failure
notification. MIDI export stays available (it writes synchronously, without the
render lock). Only one bounce runs at a time.

---

## The local LLM (optional)

Prompt interpretation uses a local `llama.cpp` server with a MiniCPM model. The
app discovers the server automatically; if it is not present, the prompt bar
shows "unavailable" and everything else works normally. Relevant environment
variables:

- `CHORDSTUDIO_LLM_MAXTOKENS` — cap on the response budget (the model is a
  reasoning model; too low yields an empty reply).

---

## Files the app reads and writes

See [data-formats.md](data-formats.md) for the full list. In short:

- Projects: `.cstudio`
- Drum kits: `.csk`, MPC programs `.xpm`
- Progressions: `.progression`
- Synth patches: `.cspatch`
- MIDI: `.mid`

Hostile or truncated files are meant to degrade to an error message, never a
crash. If a file does crash the app, please report it (see
[CONTRIBUTING](../CONTRIBUTING.md)) with the file attached.
