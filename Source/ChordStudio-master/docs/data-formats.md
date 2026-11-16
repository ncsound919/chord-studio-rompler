# ChordStudio data formats

This page documents the files ChordStudio reads and writes, and how to extend
the app's musical data without a rebuild.

The source of truth is always the C++ parser. This document describes the
contract each format is expected to honour; if the code and this page disagree,
the code wins.

---

## `data/scales.csv`

Optional, additive scale dictionary, shipped next to the executable and loaded
at startup. Imported from [danigb/music-scale](https://github.com/danigb/music-scale)
(MIT).

```
# comments start with '#'
id,name,semitones
lydian,lydian,0;2;4;6;7;9;11
major,major,0;2;4;5;7;9;11
```

- `id` — stable identifier used in settings and the LLM schema.
- `name` — display name.
- `semitones` — `;`-separated semitone offsets from the root.

The built-in library lives in `Source/chords/Scale.cpp` and is always present.
Rows here add to it; an `id` that already exists is ignored, so the file cannot
silently redefine a built-in. `scripts/import-scales.mjs` generates this file
from upstream.

## `data/styles.csv`

Optional harmonic style profiles. Format (10 fields, in order):

```
id,name,secondaryDominants,tritoneSubs,borrowed,extensions,cadence,voicing,swing,tempo
```

- `id` — stable identifier; must not clash with a built-in.
- `name` — display name.
- the four weights — multipliers around `1.0`; `>1` favours that device, `<1`
  avoids it.
- `cadence` — `authentic | plagal | backdoor | deceptive`.
- `voicing` — `close | drop2 | drop3 | rootless | spread`.
- `swing` — `0.0` straight … ~`0.15` heavily swung.
- `tempo` — default BPM (must be `> 0`).

A row naming an unknown cadence or voicing, or with too few fields, is skipped
rather than partly applied. Lines beginning with `#` are comments.

Two **optional trailing weights** may follow `tempo`:

```
id,name,secondaryDominants,tritoneSubs,borrowed,extensions,cadence,voicing,swing,tempo[,planing,staticVamp]
```

- `planing` — multiplier for parallel chromatic slides (same chord family moved
  ±1–2 semitones, e.g. `B7→C7#11`, `Dm9→Db7`). `>1` leans into planing, `<1`
  avoids it. Default `1.0`.
- `staticVamp` — `>1` softens root-repeat damping so two-chord vamps can sit
  still (murk/nocturne/dusty loops); `<1` keeps the walk moving. Default `1.0`.

10-field rows (no trailing weights) keep loading with both defaults.

Example:

```
bossa,Bossa Nova,1.3,1.4,1.0,1.6,authentic,rootless,0.0,132,1.2,1.1
```

## `data/writers.csv`

Optional arrangement/writer profiles. Format (6 fields, in order):

```
id,name,form,styleId,flags,sectionLengths
```

- `id` — stable identifier; additive (existing ids ignored).
- `name` — display name.
- `form` — one of `AABA Classic`, `Verse/Pre/Chorus`, `Groove/Breakdown`,
  `Through-Composed`, `Dance Form`, `Jazz Standard`, `Neo-Soul`, `Ballad`.
- `styleId` — the harmonic style this writer defaults to (built-in or from
  `styles.csv`).
- `flags` — `;`-separated, from `meterShifts`, `keyChangeOnBridge`,
  `breakdownToGroove`, `extendedVampOutro`, `hornsAsHarmonyCarrier`,
  `chromaticInterludeModulation`. May be empty.
- `sectionLengths` — `;`-separated `Role=bars`, using the role names shown in
  the UI: `Intro`, `Verse`, `Pre-Chorus`, `Chorus`, `Bridge`, `Breakdown`,
  `Outro Vamp`, `Interlude`.

A row naming an unknown form, or listing no section lengths, is skipped.

Example:

```
slow_jam,Slow Jam,Ballad,rnb,extendedVampOutro,Intro=4;Verse=8;Chorus=8;Bridge=8;Outro Vamp=8
```

## `data/personas.csv`

Optional player-touch profiles, one row per instrumentalist. Format (8 fields,
plus 1 optional):

```
id,name,instrument,voicing,swing,tempoFeel,density,note[,motion]
```

- `id` — stable identifier; additive.
- `name` — display name.
- `instrument` — `keys | bass | guitar`.
- `voicing` — `close | drop2 | drop3 | rootless | spread`.
- `swing` — per-instrument swing `0.0` straight … ~`0.15` swung.
- `tempoFeel` — `laidback | pocket | driving` (free text).
- `density` — `sparse | medium | dense` (free text).
- `note` — one-line description of the touch.
- `motion` — bass only: `pocket | pedal | walk | counterpoint` (default
  `pocket`). `pocket` plays roots/fifths, `pedal` holds the root under moving
  upper chords, `walk`/`counterpoint` approach the next root chromatically.

A row with an unknown instrument or voicing is skipped.

Example:

```
counterpoint-pocket,Counterpoint Pocket Bass,bass,close,0.04,pocket,medium,harmonic counter-melody,counterpoint
smoked-glass,Smoked Glass Keys,keys,rootless,0.10,laidback,medium,wide spread extensions
```

The keys persona sets the comp voicing; a guitar persona colors alternate
chords against it. Setting one in `EngineSettings` overrides the style default
for that instrument only.

## `data/archetypes.csv`

Optional progression-loop seeds. Format (5 fields, in order):

```
id,name,romans,turnaround,feel
```

- `id` — stable identifier; additive.
- `name` — display name.
- `romans` — `;`-separated roman numerals (the engine's spelling) stating the
  loop's opening two chords verbatim; the walk varies the rest.
- `turnaround` — `-`-separated two-chord lead-in feeding the final cadence;
  `-` (or empty) means "use the style default".
- `feel` — `ballad | groove | chase` (free text).

Example:

```
world-loop,World Loop,vi9;bII7;vi9;ii9;iv9,ii9-iv9,groove
```

## `data/patches/*.cspatch`

User CS-6 FM patches for the Synth tab's patch browser. A `.cspatch` file is the
plain-text patch line written by the Synth tab's **Save .cspatch** button and
round-trips through the CS-6 patch parser.

Categorization:

- Files inside a subfolder are grouped as that folder's name
  (`data/patches/Bass/my_bass.cspatch` → category `Bass`).
- Files directly in `patches/` are categorized from keywords in the patch name
  (`BASS`, `PIANO`, `BELL`, `PAD`, `LEAD`, …).

Press **Rescan** in the patch browser after adding files. The factory bank is
compiled into the app and always available.

---

## `.cstudio` — project

The whole session as XML: mixer, plugins and synths, **plus the song and the
drum kit** (version 2):

```xml
<project version="2">
  <track index="0" gain="1" pan="0.5" mute="0" solo="0" name="...">
    <synth patch="..." name="..." mod="..."/>
    <slot id="..." name="..." bypass="0" state="..."/>
    <inserts>
      <slot .../>
    </inserts>
  </track>
  <master> ... </master>
  <submixes>
    <submix index="0" gain="1" pan="0.5"> ... </submix>
  </submixes>
  <song version="1">
    <settings keyPc="0" scale="major" styleId="..." writerId="..." tempo="92.5" seed="..." .../>
    <sections>
      <section id="..." name="Verse" role="verse" lengthBars="8" beatsPerBar="4" ...>
        <chord bar="1" beat="1" roman="I" root="0" spec="maj7" slash="-1" voicing="48,52,55,59" .../>
      </section>
    </sections>
    <arrangement> <role index="0" enabled="1" mode="..." .../> </arrangement>
    <groove density="0.5" sustain="0.5" strum="0" swing="-1" humanize="0.5"/>
  </song>
  <kit file="MySong_[ProjectData]/Kit.csk"/>
</project>
```

- Plugin state is base64 in the `state` attribute; synth patch/`mod` are the
  plain-text `.cspatch` encodings.
- `<song>` (`Source/music/SongFile.*`) stores the generator settings, every
  section with its chords and voicings, the per-role arrangement and the
  groove, so reopening a project restores the exact progression instead of
  regenerating it. Tempo is fractional. Loading validates and bounds every
  field (section/chord counts, note ranges); a malformed `<song>` is refused
  with a message rather than partially applied.
- `<kit file>` points at a `.csk` saved in the sibling
  `<name>_[ProjectData]/` folder. The path must stay inside the project's
  folder (no `..`, absolute or UNC paths).
- Routing and numeric fields are clamped on load (no self-source, in-range
  buses), and the number of plugin slots restored is capped.
- **Versioning.** v1 files (mixer only) still load: the song and kit are left
  as they are. A project whose `version` is higher than the running build's is
  refused with a message and no state is changed
  (`AudioEngine::ProjectLoadResult::tooNew`).
- **Autosave and recovery.** Every minute, a session with unsaved changes is
  written to `%APPDATA%/Chord Studio/autosave/Autosave.cstudio`. A session lock
  file marks a running session; if the lock is still there at the next launch
  (a crash), the UI offers **Restore** / **Discard**. A clean exit removes both.
  Quitting with unsaved changes asks Save / Don't Save / Cancel. Save and Open
  are refused while an export is running.

## `.csk` — ChordStudio drum kit

XML, root `<ChordStudioKit version="2">`:

- `<Program polyphony="…"><Pads><Pad index="…" note="…" …/>…</Pads><Channels>…</Channels></Program>`
- `<Patterns current="…"><Pattern index="…" length="…" swing="…" pad0="…" …/></Patterns>`
  where each `padN` value is a per-step velocity row (`0` off, `1`–`9` level).
- `<Chain mode="…"><Step pattern="…"/>…</Chain>`
- Each pad may carry a `samplePath` (relative to the kit folder) and/or embedded
  `sampleData` (base64); layers 2–4 are `<Layer index="…" samplePath="…">`
  children, so every velocity layer keeps its own sample. Saving a kit writes a
  sibling `<name>_[KitData]/` folder for samples that were dragged in or that
  lived outside the kit folder.
- Version 2 pads also carry the per-pad sound design: `filterType`,
  `filterCutoff`, `filterResonance`, `filterEnvAmount`, `csFilterShape`
  (0 = off, 1 = LP2, 2 = LP4, 3 = BP, 4 = HP, 5 = band-reject), the amp
  envelope `ampAttackMs`/`ampDecayMs`/`ampSustain`/`ampReleaseMs`, and
  `audioRoute`; primary and alt layers carry `sliceStart`/`sliceEnd`/`offset`.
  The full MPC passthrough surface also round-trips (so an MPC kit saved as a
  `.csk` and exported back to `.xpm` loses nothing): filter envelope, pitch
  envelope + amount, hold times, `velocityToStart`/`velocitySensitivity`/
  `VelocityTo*`, per-pad and per-layer randomization, `MuteTarget*`/
  `SimultTarget*`, warp (`warpTempo`/`bpmLock`/`warpEnable`/`stretchPct`),
  key range and the LFO.
  Version 1 kits load unchanged (the new fields take their defaults).
- MPC timing fields (all optional, defaults shown): each `<Pattern>` carries
  `stepsPerBeat="4"` (Time Correct grid: 2, 3, 4, 6, 8 or 12), and
  `swingDivision="16"` (8 or 16); `swing` is the MPC amount 0–1 (50–75 %).
  Shift Timing is stored per pad row as `nudgeN="0,0,-40,..."`, one value per
  step in ticks (960 per beat), clamped to half a step, and written only for
  rows that have a nudged step. Pads carry `glideMs` (mono glide time).
  Pattern length is 1–128 steps.

Loading clamps every field (polyphony, pitch, sends, filter/env values, pattern
length/swing), caps embedded sample data and chain length, and accepts only
kit-relative sample paths (no `..`, absolute or UNC entries), re-checking
containment after resolution, so a hostile file degrades to a message rather
than reading an arbitrary local file or probing a network share.

**Rendered MPC fields.** Every pad parameter above is now rendered by the
drum engine (previously many were import-preserved only): `send1`/`send2` feed
submix 1 and 2; the pitch envelope (±24 st), velocity modulation, LFO,
per-hit randomization, `offset`, key tracking (`keyTrack`/`rootNote`),
`SimultTarget*`/`MuteTarget*` (1-based pad numbers) and mono glide all shape
the sound. Pad `mute` and `solo` gate the trigger in `DrumEngine`, and `mute`
wins when a pad sets both.

## `.xpm` — MPC drum program

MPC program interchange. Despite the extension the container is XML
(`<Program>`) whose `<ProgramPads-v2.10>` element holds MPC's JSON pad payload;
ChordStudio also reads `<Instruments>` and `<PadNoteMap>`. The program model is
the full MPC surface: **128 pads x 4 velocity layers**.

- **Import** is defensive: pad indices are range-checked and every numeric field
  is clamped (velocity, pan, pitch, polyphony, mute group, sample start/end,
  loop points, root note, filter/env/warp values). All four `<Layer number="…">`
  elements are read (by `number`, not document order) with their own velocity
  window, sample name, `SampleFile` reference and **slice region**
  (`SliceStart`/`SliceEnd`/`SliceIndex`/`SliceLoop`).
- **Slice fallback.** Genuine MPC one-shots always write `SampleStart=0` and
  `SampleEnd=0` and put the playable region in `SliceStart`/`SliceEnd`. Import
  falls back to the slice extents when the sample fields are 0, so a trimmed or
  chopped MPC program plays its slice instead of a full-length one-shot.
- **Export** writes a valid MPC-shaped program so a kit can move to hardware;
  ping-pong loops are written as MPC's `LoopMode` 2, every `<Instrument>` carries
  its `number` attribute, and each pad writes its raw `AudioRoute`. Sample
  start/end are written as 0 with the region in the slice fields (MPC's own
  convention).
- **What is rendered vs. passthrough.** The sampler renders the pad's filter
  (`csFilterShape`, written as the namespaced `ChordStudioFilterShape`
  extension) and the amp envelope (`VolumeAttack/Decay/Sustain/Release/Hold`).
  MPC's raw `FilterType` index is preserved untouched and never guessed at;
  because it is opaque, a genuine MPC file (which has no
  `ChordStudioFilterShape`) whose pad carries active filter data defaults to a
  rendered LP4 on import so the filter actually closes — a kit that never
  touched its filter (Cutoff 1.0) stays inaudible. Since 2026-09-23 the engine
  also renders the pitch envelope, LFO, per-layer and per-pad randomization,
  `MuteTarget*`/`SimultTarget*`, `VelocityTo*`, sample `Offset`, key tracking,
  mono glide and `Send1`/`Send2` (into submix 1/2). Still round-trip-only (not
  rendered): warp (`WarpTempo`/`BpmLock`/`WarpEnable`/`StretchPercentage`),
  `AfterTouchToFilter` (no aftertouch source), the envelope curve percents and
  decay-type flags.

## `.progression` — MPC progression

JSON:

```json
{
  "progression": {
    "name": "Classic-Classic Major",
    "rootNote": "C",
    "scale": "Major",
    "recordingOctave": 4,
    "chords": [
      { "name": "Cmaj7", "role": "Normal", "notes": [60, 64, 67, 71] }
    ]
  }
}
```

Import requires a top-level object under either `progression` or MPC's
misspelled `progession` (three MPC factory files — `GuitarJazz1`,
`GuitarPop3`, `RhodesBallad` — actually ship the typo). An object with
`name`/`chords` and neither key is rejected with "Not a valid .progression
file".

Fields:

- `name`, `rootNote`, `scale`, `recordingOctave` — context metadata. `rootNote`
  is accepted as sharps (`"A#"`) or flats (`"Bb"`) and resolved to a pitch
  class; `scale` is an MPC display name (`"Major"`, `"Natural Minor"`,
  `"Pentatonic Minor"`, `"Chromatic"`) resolved to a ChordStudio scale id (the
  built-in library plus `scales.csv`). Unresolvable references resolve to empty
  rather than being guessed.
- `chords[].notes` — MIDI note numbers, the authoritative data for playback.
  Non-numeric entries are dropped. `chords[].name` is a free-text label (MPC
  writes `f` for flat, mixed case, dyads and 9-note voicings) and is **not**
  parsed musically.
- `chords[].role` — `Root`, `Normal`, `AboveRoot` or `BelowRoot`, the chord's
  octave placement relative to its root. The raw string is preserved for
  round-tripping, with a recognized kind exposed alongside it.

Export writes the same shape back, using the correctly spelled `progression`
key.

## `Pad Perform Settings.xml` — pad perform

ChordStudio's pad-perform settings, laid out like MPC's own file: a root
`<PadPerformSettings version="1">` whose children use MPC's keys. It is written
next to the app settings file (`%APPDATA%\Chord Studio\Pad Perform Settings.xml`),
reloaded at startup, and rewritten whenever a setting changes (the **Save**
button in Drums → Pad Perform writes it explicitly).

```xml
<PadPerformSettings version="1">
  <PadPerform.Type>ChromaticChords</PadPerform.Type>
  <PadPerform.ScaleType>harmonicMinor</PadPerform.ScaleType>
  <PadPerform.BaseNote>D#</PadPerform.BaseNote>
  <PadPerform.StartOctave>1</PadPerform.StartOctave>
  <PadPerform.ScaleBasedChord>2</PadPerform.ScaleBasedChord>
  <PadPerform.ChromaticChord>Dominant9</PadPerform.ChromaticChord>
  <PadPerform.ConstrainToScale>1</PadPerform.ConstrainToScale>
  <PadPerform.BankBehaviour>0</PadPerform.BankBehaviour>
  <PadPerform.Velocity>85</PadPerform.Velocity>
  <PadPerform.ProgressionName>Classic-Classic Major</PadPerform.ProgressionName>
</PadPerformSettings>
```

- `PadPerform.Type` — `Chromatic`, `Notes`, `Chords`, `ChromaticChords`,
  `Progressions` or `Custom` (MPC's type set). Chromatic/Notes map one pad per
  semitone / scale degree; Chords stacks a diatonic chord per degree;
  ChromaticChords applies `ChromaticChord` on each degree root; Progressions
  plays the selected `.progression`; Custom is resolved by the caller.
- `PadPerform.ScaleType` — a scale id (`scales.csv` or built-in). Blank follows
  the composition scale.
- `PadPerform.BaseNote` — a note name (`C`, `A#`, `Db`). Blank follows the
  composition key.
- `PadPerform.ScaleBasedChord` — `0` triads, `1` sevenths, `2` ninths.
- `PadPerform.ChromaticChord` — chord quality for ChromaticChords mode.
- `PadPerform.ConstrainToScale` — keep generated notes inside the scale.
- `PadPerform.BankBehaviour` — `0` continues the mapping across the four 16-pad
  banks, `1` restarts it at the top of each bank.
- `PadPerform.Velocity` — `1`–`127`.

Loading is defensive: out-of-range numbers are clamped, an unknown enum name
falls back to its default, and a malformed file reports an error rather than
throwing.

## `ChordStudioScanResult.xml` — plugin scan result

Written next to the app settings file after each plugin scan, so a scan can be
inspected without opening the app.

```xml
<ScanResult state="Ok" plugins="42" failed="1" timestamp="...">
  <PLUGIN .../>            <!-- one PluginDescription per discovered type -->
  <Failed file="C:\...\Bad.vst3"/>
</ScanResult>
```

`state` is `Ok`, `Crashed`, `Timeout` or `Fail`. A file appears under `Failed`
only when a batch failed and that individual file could not be scanned (it is
also blacklisted on the next scan).

## `.mid` — MIDI

Standard MIDI files are written for the arrangement
(`exportMidiFile`), drum patterns (`exportDrumMidi`) and sketches
(`exportSketch`), and imported for drum patterns (`importDrumMidi`). The writer
is verified by parsing its own output back in the test suite, so a malformed
length or wrong channel nibble is caught before shipping.

## `tokenToChord.ts` — model vocabulary

Not a user file, but worth stating because it is easy to mistake for one.
`webui/src/data/tokenToChord.ts` is the hand-maintained ChordSeqAI token
vocabulary and is paired with `webui/public/models/transformer_small.onnx`
(vocab `1035` = `1033` chord tokens + `START` + `END`). It is **not** generated
from `scales.csv`. `webui/src/data/tokenToChord.test.ts` asserts the pairing
against the ONNX file, so swapping one half alone fails CI.
