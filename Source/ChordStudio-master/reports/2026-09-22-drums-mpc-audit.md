# ChordStudio — Drums + Sampling vs. Installed MPC Software (2026-09-22)

Scope: audit the drum-programming and sample functions against the MPC software
installed on this machine (`C:\Program Files\AKAI Professional\MPC`, app version
2.10.0.82, confirmed by the `<Application_Version>` in the user's own
`Program 001.Drum.xpm`), to size the gap to "works like an MPC" and pick the
fastest path there. Three-lens adversarial review, evidence-cited against the
real MPC files and the official MPC 2.x user guide.

## Files audited

- `Source/drums/{DrumTypes,DrumProgram,XpmFile,StepSequencer,VoiceAllocator}.{h,cpp}`
- `Source/audio/{DrumEngine,Sampler,SampleEdit,SampleLibrary}.{h,cpp}`
- `Source/app/MainComponent_Bridge.cpp` (drum RPC surface)
- `Source/tests/DrumTests.cpp`
- `webui/src/components/DrumsPanel.tsx` (1110 lines), `webui/src/lib/drums.ts`,
  `webui/src/types.ts` (`DrumLayerState`/`DrumPadState`/`DrumState`)
- Real MPC data on disk: `Documents/MPC/patteer_[ProjectData]/` and
  `sadd one_[ProjectData]/` — `*.Drum.xpm`, `*.sxq`, `.xal`, project folders
- Official MPC user guide v2.10/v2.15 TOC + workflow text (inmusicbrands PDFs)

## Verification (what actually ran)

- `ChordDrumTests.exe` (Release): **79 checks, 0 failures**.
- `DrumTests.cpp:38-48` imports the user's real
  `Documents/MPC/patteer_[ProjectData]/Program 001.Drum.xpm` and asserts pad 1's
  sample name round-trips — the .xpm parser is validated against genuine MPC
  output, not just its own exports.
- Parsed all 3 real `*.Drum.xpm` files: 128 `<Instrument>` blocks, `<PadNoteMap>`
  (128 notes, matching `kMpcPadNotes` exactly), `SliceEnd` up to 13.4M samples,
  `SliceStart` always 0 in these files (see Lens 3 W1).
- Not run: live GUI click-through, `npm test`, C++ suites other than drums.
  Prior audit (2026-09-21) had the full matrix green (7/7 ctest, 89/89 webui).

---

## Lens 1 — Frontend / UX of the Drums panel (6 pillars)

| Pillar | Score | Evidence |
|---|---|---|
| Copywriting | 3 | Honest empty states ("Empty layer — load or drop a one-shot", "No one-shots found in these folders"), the velocity-layer overlap warning is genuinely useful (`DrumsPanel.tsx:152-170`), `DRUM_PARAM_HINTS` titles decode MPC jargon. No copy tells a newcomer what a velocity layer is, or that pads are capped at 4 banks. |
| Visuals | 3 | Clear focal point (pad grid), hit-flash + playhead ring, waveform strip. Everything else is `text-[10px]`/`text-[11px]` — readable but dense; the right-click=accent affordance exists only as a `title` tooltip (`:573`). |
| Color | 4 | Entirely token-based (`var(--color-amber-glow)`, `studio-*`, `emerald`). No hardcoded accents introduced. |
| Typography | 2 | Effective type scale is `10px`/`11px` (below the 12px floor), no semantic hierarchy (`:281, :369, :336`). |
| Spacing | 2 | Arbitrary values throughout: `h-[68px]` (`:362`), `w-[290px]` (`:592`), `gap-[2px]` (`:551`), `w-12`/`w-14` (`:552,:1068`). |
| Experience | 2 | Undo (`:617`), confirm dialogs on destructive ops (Load kit `:324`, Clear pattern `:433`, Clear pad `:610`) — good. But **no `DrumsPanel.test.tsx`** (only `drums.test.ts`, `bridgeContract.test.ts` cover it), no keyboard shortcuts for pads/steps, and the step grid maxes at 64 sixteenths. |

**Overall: 16/24** (consistent with the app-wide 16/24 in the 2026-09-21 audit).

---

## Lens 2 — Domain user (a producer who already owns MPC)

The reference workflows are the ones the installed MPC ships: chop a loop, assign
to pads, program patterns, per-pad sound design. Evidence: official guide §Drum
Loops & Chop Mode ("Threshold… every transient peak… each slice is automatically
assigned to a pad"), §Sampler, §16 Levels, plus the real `.xpm` field inventory
below.

- **BLOCKER — no chopping/slicing at all.** MPC's defining act (Chop Mode:
  Threshold / Region / Manual / BPM → slices → pads → auto note events) has no
  counterpart. ChordStudio's "Trim start/end %" (`DrumsPanel.tsx:736-739`) is a
  single manual crop of one pad, not a sample-slicer. This is the single fastest
  workflow to "feels like an MPC" and it is absent.
- **BLOCKER — no recording into pads.** MPC Sampler mode records from input
  (Sample/Slice/Pad Tap/Pad Hold) and Looper. ChordStudio is load-a-file only.
- **BLOCKER — 64 pads vs MPC's 128.** Real files carry 128 `<Instrument>` blocks
  and an 8-bank PadNoteMap; ChordStudio stops importing at pad 64
  (`XpmFile.cpp:329-330`) and the UI shows banks A–D (`DRUM_BANKS`,
  `drums.ts:3`). A kit that uses pads 65–128 loses them on import.
- **WARNING — no per-pad sound design.** The real `.xpm` per-pad carries a
  filter (Type/Cutoff/Resonance/EnvAmt + ADSR curves), three envelopes
  (Volume/Filter/Pitch), an LFO, 8 `DrumPadEffect` slots and 12 MPC insert
  effects (RingMode, BitCrush, Bass Enhancer per official release notes).
  ChordStudio pads expose level/pan/pitch/gate/mute/polyphony only
  (`DrumsPanel.tsx:669-726`); the filter/env/LFO/effect data is dropped.
- **WARNING — no per-pad warp/time-stretch.** MPC 2's headline is "Realtime
  Time-Stretch and Pitch-Shifting" and `.xpm` stores `WarpTempo/BpmLock/
  WarpEnable/StretchPercentage`. ChordStudio stretches whole samples offline
  (`SampleEdit.cpp:42-70`, signalsmith) but has no tempo-locked pad warp, and
  those fields round-trip as fixed constants (`XpmFile.cpp:239-242`).
- **WARNING — loop editing is engine-only.** The model + Sampler fully support
  loop / ping-pong / equal-power crossfade (`DrumTypes.h:44-48`,
  `Sampler.cpp:206-329`) and DrumTests prove they render (`DrumTests.cpp:145-179`),
  but `DrumLayerState`/the panel expose no loop controls — imported loops play
  but cannot be set, adjusted, or even seen.
- **WARNING — step sequencer is 16th-only, 4 banks.** MPC 2.10 ships Note
  Probability + Note Ratchet, 16 Levels, per-step note length, triplets/32nds,
  and a Timing Correct window. ChordStudio has swing, per-step velocity,
  record-quantize, and an 8-pattern chain (`DrumsPanel.tsx:444-588`) — solid
  basics, none of the 2.10 era additions.
- **WARNING — MPC chop fidelity on import.** `SliceStart/SliceEnd/SliceLoop*`
  are written on export (`XpmFile.cpp:95-99`) but never read; MPC stores chop
  extents there. **Unverified** against the user's files (every `SliceStart` is
  0 in the three installed programs), but the fields are provably dropped.
- **INFO — Pad Perform is present and matches MPC** (Chromatic/Notes/Chords/
  ChromaticChords/Progressions + `.progression` import, `DrumsPanel.tsx:845-1011`).
  That is genuine MPC-parity surface — the strongest existing match.

**Not theater:** velocity-layer selection by hit velocity
(`drumLayerIndexForVelocity`), mute groups, mono/polyphony enforcement, gate vs
one-shot, swing, chain mode, record-quantize, and offline trim/fades/normalize/
DC-removal/stretch are all real, tested behavior. No fabricated numbers found.

---

## Lens 3 — Senior dev (severity)

- **CRITICAL** — none proven. The strongest candidate (slice fields dropped on
  import) is downgraded because the user's actual files write `SliceStart=0`
  everywhere; it remains a WARNING.
- **WARNING 1 — `.xpm` write-only fields.** `Slice*` and `Warp*` are emitted
  (`XpmFile.cpp:95-99`, `:239-242`) but the import path (`readLayerXml`,
  `:110-148`) reads neither, nor `MuteTarget*`, `SimultTarget*`, per-pad filter/
  envelope/LFO, or per-layer `PitchRandom/VolumeRandom/PanRandom/OffsetRandom`.
  An MPC kit edited in ChordStudio and returned to MPC would silently revert
  those values — contradicts the README's "come back with its values intact".
- **WARNING 2 — export omits the `<Instrument number="N">` attribute** genuine
  MPC files always carry (`writeInstrument` → `:453` creates the element with no
  attribute). Self-round-trip works (import is document-order), but whether MPC
  re-keys pads by that attribute is unverified.
- **WARNING 3 — 128→64 pad truncation on import** (`XpmFile.cpp:329-330`). Data
  loss is silent for programs using banks E–H.
- **WARNING 4 — no `DrumsPanel.test.tsx`.** The largest panel in the app has no
  component test; `bridgeContract.test.ts` covers the RPC, not the interaction
  (layer select, overlap warning, drop flow, chain UI).
- **WARNING 5 — dead keytrack.** `rootNote`/`keyTrack` are parsed and stored
  (`XpmFile.cpp:131-132`, `DrumTypes.h:51-52`) but never used in rendering —
  `Sampler.cpp:136-141` derives pitch from `pad.pitch + tuneCoarse + tuneFine`
  only. Data theater.
- **WARNING 6 — UI/model split on loop & envelope.** `attackMs/releaseMs`,
  `loopStart/loopEnd`, `loopMode`, `loopCrossfadeSamples` exist in
  `DrumLayer` and render correctly but are absent from `DrumLayerState`
  (`types.ts:394-407`) and the panel. Two maintained-but-unreachable feature
  surfaces.
- **INFO 1 — AudioRoute divergence.** ChordStudio exports `<AudioRoute>2</AudioRoute>`
  for every instrument (`:156`); genuine MPC writes `2` for instrument 1 and `0`
  for instruments 2+ (`Program 001.Drum.xpm:158,186`). Re-import routing
  behavior unverified.
- **INFO 2 — `send1`/`send2`** passthrough is documented and honest
  (`docs/data-formats.md:226-232`); MPC has 4 sends wired to return channels,
  ChordStudio has none.

---

## Competitive parity matrix (drums/sampling)

| Capability | MPC 2.10 (installed) | ChordStudio | Gap |
|---|---|---|---|
| Pads per program | 128 (8×16) | 64 (4×16) | medium |
| Velocity layers per pad | 4 (real) | 4 (model + render) | ✓ parity |
| .xpm import/export | — | yes, round-trips user's real file | ✓ parity (with W1/W2 caveats) |
| Pad Perform | yes | yes (5 modes, .progression) | ✓ parity |
| Mute group / mono / polyphony / gate | yes | yes | ✓ parity |
| Swing / chain / record-quantize | yes | yes | ✓ parity |
| Step grid | 16th + 32nd + triplets, note length | 16th only | medium |
| Chopping (threshold/region/manual/BPM) | yes | **no** | large |
| Record sample into pad / Looper | yes | **no** | large |
| Per-pad filter + ADSR + LFO | yes | **no** | large |
| Per-pad insert FX (12) | yes | **no** | large |
| Realtime warp / pitch (per pad) | yes | offline only | medium |
| Loop edit UI | yes | engine-only | medium |
| 16 Levels | yes | **no** | medium |
| Note probability / ratchet | 2.10+ | **no** | medium |
| Per-layer randomization | yes | **no** | small |

---

## Top fixes (fastest path to "works like an MPC")

1. **Interchange fidelity first** — read the real `.xpm` the user already owns:
   honor 128 pads, read `Slice*`, per-pad filter/envelope/LFO, and the warp
   block; write `<Instrument number>` and per-pad `AudioRoute` as MPC does. The
   fixtures are already on disk (`Documents/MPC/patteer_[ProjectData]/`), so
   this is testable against genuine files in one session. Highest correctness
   ROI: "import my existing MPC kits losslessly."
2. **Chop-to-pad** — threshold transient slicing (the DrumEngine's
   `samplePeaks` path already reads decoded buffers), auto-assign slices to
   pads, keep it non-destructive (SliceStart/SliceEnd per pad). This is the
   defining MPC workflow and the biggest perceived-feature jump.
3. **Per-pad filter + envelope render** — data already crosses the `.xpm`
   boundary; wire `FilterType/Cutoff/Resonance` + volume ADSR into the Sampler
   voice and expose sliders. No new file formats needed.
4. **Loop controls in the UI** — surface `loopStart/loopEnd/loopMode/crossfade`
   on the selected layer; the engine already renders them.
5. **16 Levels** — spread one sample across 16 pads by velocity/tune/pan; small,
   high-flavor, MPC-exclusive.

## Not verified

- Whether genuine MPC re-keys exported programs by the missing
  `<Instrument number>` attribute, and whether `<AudioRoute>2</AudioRoute>`
  on all pads changes routing on re-import.
- `Slice*` import breakage (user's current files have `SliceStart=0`).
- Live GUI click-through of the panel; `npm test` this session.

## Highest-value next action

**Make the user's existing MPC kits round-trip losslessly** (128 pads + Slice +
filter/envelope/warp read + faithful export) — the fixtures are on this machine
and the tests already import the real file, so it is the cheapest, most
verifiable win and directly serves "cut down the time to working like an MPC".
Chopping is the second ticket.