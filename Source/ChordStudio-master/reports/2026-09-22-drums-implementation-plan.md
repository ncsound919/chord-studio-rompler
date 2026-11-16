# Implementation Plan — MPC-Parity Drums + Sampling

Session 2026-09-22. Companion to `reports/2026-09-22-drums-mpc-audit.md`.
Goal: close the drum/sampling gap to the installed MPC 2.10 in the fewest,
most verifiable steps. Nothing here is speculative: every phase lands on code
that already exists and is validated against the real MPC files on this machine
(`Documents/MPC/patteer_[ProjectData]/*.Drum.xpm`).

---

## 1. Files we will touch (by layer)

**Model (pure C++)**
- `Source/drums/DrumTypes.h` — the heart. `DrumLayer`/`DrumPad` gain filter,
  ADSR, slice, warp, randomization, mute/simult-target fields; `kDrumPadCount`
  64 → 128 with a separate hardware constant.
- `Source/drums/DrumProgram.{h,cpp}` — default program over 128 pads; velocity-
  layer helpers unchanged.
- `Source/drums/StepSequencer.{h,cpp}` — pad-array width follows the new pad
  count (still 64 steps).

**Interchange**
- `Source/drums/XpmFile.cpp` — read every field the real MPC writes
  (`Slice*`, `Warp*`, filter, 3 envelopes, LFO, randomization, `MuteTarget*`,
  `SimultTarget*`, per-pad `AudioRoute`), write `<Instrument number="N">`, and
  stop truncating at pad 64.
- `Source/drums/DrumKitFile.{h,cpp}` — `.csk` v2 (new pad/layer attrs; loader
  reads v1 with defaults).

**Audio**
- `Source/audio/Sampler.{h,cpp}` — per-voice state-variable filter + amp ADSR
  (attack/decay/sustain/release) replacing the current attack+release-only env;
  slice-region playback (Phase 2 reuses this).
- `Source/audio/SampleEdit.{h,cpp}` (no change in Phase 1; Phase 2 adds
  `SampleChopper`).
- `Source/audio/DrumEngine.cpp` — 128-pad arrays; wire filter/env params into
  `startVoice`.

**App wiring**
- `Source/app/DrumMachineController.{h,cpp}` — `state()` publishes new fields;
  `setPad` patches them; new RPCs (`chopSample`, etc.) in Phase 2.
- `Source/app/MainComponent_Bridge.cpp` — bridge routes for new RPCs.
- `Source/app/HardwareInputController.cpp` — MUST keep MPD226 at 64 pads; use a
  new `kHardwarePadCount` so the 128-pad model does not leak into hardware maps.

**Web UI**
- `webui/src/types.ts` — `DrumLayerState`/`DrumPadState`/`DrumState` gain the
  new fields (filter, ADSR, slice, warp, bank count).
- `webui/src/components/DrumsPanel.tsx` — banks E–H, filter section, amp-env
  section, chop section (Phase 2).
- `webui/src/lib/bridge.ts` — new RPC surface.
- `webui/src/lib/drums.ts` — bank helpers (4 → 8).
- `webui/src/lib/mock.ts` — mock drum state keeps shape parity.

**Tests**
- `Source/tests/DrumTests.cpp` — real-MPC round-trip now asserts filter/env/
  slice/warp values; filter attenuation + ADSR sustain render checks; 128-pad
  import keeps pads 65+.
- New `webui/src/components/DrumsPanel.test.tsx` (currently absent — the
  biggest panel has no component test).
- `webui/src/lib/bridgeContract.test.ts`, `mock.test.ts` updates.

---

## 2. Research notes (what the plan is built on)

- **MPC stores play regions in `Slice*`, not `Sample*`.** The real
  `Program 001.Drum.xpm` writes `<SampleStart>0</SampleStart><SampleEnd>0</SampleEnd>`
  alongside `<SliceStart>0</SliceStart><SliceEnd>13162</SliceEnd>`. ConvertWithMoss
  (git-moss/ConvertWithMoss, `MPCKeygroupCreator.java`) confirms the writer
  contract: `LAYER_SLICE_START = zone.getStart()`, `LAYER_SLICE_END = zone.getStop()`,
  `SliceLoop` 1 = forward loop, 3 = reversed. Implication: **import must fall
  back to `SliceStart/SliceEnd` when `SampleStart/SampleEnd` are 0**, or every
  trimmed/chopped MPC program plays full-length. (In the user's three programs
  every slice starts at 0, so this is a fidelity fix, not a present bug.)
- **MPC drum-program filters** are a typed menu — LP 4-pole, LP 2-pole, BP, HP,
  band-stop, comb, etc. (MPC Software User Guide §Program Edit Mode: "select a
  filter… Lowpass 4 Pole"; appendix "Complete list of all filter types"). The
  `.xpm` `FilterType` int is an opaque index (real files show `2`). Plan: store
  the raw int as passthrough and render the common LP4/LP2/BP/HP/BR with a
  hand-rolled per-voice state-variable filter; un-mapped types fall back to a
  documented low-pass.
- **Envelopes** in MPC are the standard ADSR with curve/decay-type params per
  stage (`.xpm`: `VolumeAttack/Decay/Sustain/Release`, `VolumeAttackCurve`,
  `VolumeDecayType`, plus parallel Filter and Pitch envelopes). The codebase
  convention is hand-rolled DSP (no `juce::dsp` anywhere; `Loudness.cpp:14-56`
  hand-rolls biquads, `Sampler.cpp` already does per-sample envelope increments),
  so the filter/ADSR follow that pattern — real-time-safe, zero allocation.
- **Chop (MPC Sample Edit → Chop Mode)** is amplitude-threshold transient
  detection ("Threshold… lower the threshold, the more slices", User Guide) with
  auto pad assignment (slice N → pad N). Best practice for our first pass:
  short-time RMS envelope → adaptive threshold → peak picking with a minimum
  slice length → snap starts to a zero crossing for click-free playback.
  Non-destructive: each slice is a `[start,end)` range on the same `Sample`
  (exactly the `Slice*` fields from Phase 1), so chop data round-trips to MPC.

---

## 3. Phase 1 — Lossless interchange of the user's existing MPC kits

The audit's highest-value action. The fixtures are on this machine and the test
suite already imports the real `.xpm`, so every step is verifiable without a GUI.

### 3.1 Model (`DrumTypes.h`)
- `kDrumPadCount` 64 → **128**; add `kHardwarePadCount = 64` for MPD226.
- `DrumLayer` additions:
  - Filter: `filterType` (raw int passthrough), `cutoff01` (0..1), `resonance01`
    (0..1), `filterEnvAmount` (passthrough), `velocityToFilter`, `velocityToStart`.
  - Amp envelope: keep `attackMs/releaseMs`; add `decayMs`, `sustain` (0..1),
    `holdMs`, curve percents (passthrough).
  - Slice: `sliceStart`, `sliceEnd` (authoritative play region when
    `sampleStart/sampleEnd` are 0), `sliceIndex`, `sliceLoop`, `sliceLoopCrossfade`.
  - Warp passthrough: `warpTempo`, `bpmLock`, `warpEnable`, `stretchPct`.
  - Randomization passthrough: `pitchRandom`, `volumeRandom`, `panRandom`,
    `offsetRandom`.
- `DrumPad` additions: `muteTargets[4]`, `simultTargets[4]` (passthrough),
  `audioRoute` (read/write raw), `filterKeytrack`, `afterTouchToFilter`,
  `velocitySensitivity`, `velocityToPan`, `randomizationScale`, plus the per-pad
  filter block that lives at instrument level in the `.xpm`.
- **Honesty rule** (matches the existing `send1/send2` precedent in
  `docs/data-formats.md:226-232`): anything read/written but not yet rendered
  (pitch envelope, LFO, randomization, mute/simult targets, warp) is documented
  as passthrough in `data-formats.md`, not silently exposed as if it sounded.

### 3.2 Parser (`XpmFile.cpp`)
- Import: read the full field inventory; **pad count → 128**; slice fallback
  rule; clamp everything (existing pattern, `XpmFile.cpp:337-352`).
- Export: write `<Instrument number="N">`, per-pad `AudioRoute` (mirror the
  reference file: pad 1 `2`, pads 2+ `0`), all new fields with the same shapes
  MPC writes. Keep the namespaced `ChordStudio*` extension pattern for anything
  MPC has no native encoding for.

### 3.3 Renderer (`Sampler.{h,cpp}`)
- Add per-voice `StateVariableFilter` (Chamberlin-style, coefficients updated per
  sample when cutoff is envelope-modulated — cheap and stable) and a 4-segment
  amp ADSR replacing the 2-segment env. Init in `startVoice`, no allocation.
- Cutoff 0..1 maps to 20 Hz..(0.45×sr) log-spaced; resonance clamped to avoid
  self-oscillation blow-up.

### 3.4 Kit format (`DrumKitFile.{h,cpp}`)
- `.csk` → version 2 with the new pad/layer attributes; loader accepts v1
  (missing attrs → current defaults), keeping the existing containment checks.

### 3.5 Wiring + UI
- `DrumMachineController.state()`/`setPad`, `MainComponent_Bridge.cpp`,
  `types.ts`, `DrumsPanel.tsx` (filter + amp-env sliders, banks E–H),
  `bridge.ts`, `drums.ts`, `mock.ts`.
- `HardwareInputController.cpp` switches to `kHardwarePadCount`.

### 3.6 Tests
- DrumTests: real-file round-trip asserts filter/env/slice/warp values survive;
  128-pad import keeps a pad at index 100; slice-fallback: an `.xpm` with
  `SampleStart=0/SampleEnd=0` + `SliceStart=5000/SliceEnd=20000` imports as
  5000..20000; SVF attenuates above cutoff (sine-on/cutoff-off energy);
  ADSR sustain holds. `bridgeContract` + mock parity. New `DrumsPanel.test.tsx`
  for filter/env/bank interactions.

**Exit criteria:** `ChordDrumTests.exe` green incl. new checks; real
`patteer_`/`sadd one` kits import with no pad/settings loss; re-export parses in
MPC (manual check, or at least field-shape parity with the reference file).

---

## 4. Phase 2 — Chop-to-pad (the defining MPC workflow)

### 4.1 `Source/audio/SampleChopper.{h,cpp}` (new, pure DSP, no JUCE deps)
- `struct SliceRange { int start; int end; };`
- `std::vector<SliceRange> detectSlices(const Sample&, float threshold01,
  int minGapSamples)` — RMS envelope (fixed hop), adaptive threshold
  (fraction of the running peak, matching MPC's amplitude-threshold semantics),
  peak-picking with min slice length, zero-crossing snap at slice starts.
- `assignSlicesToPads(...)` — slice N → pad N (MPC A01, A02, …); each pad
  stores `sliceStart/sliceEnd` on the shared sample (non-destructive).

### 4.2 Wiring
- `DrumEngine`/`SamplePool`: no new audio path — pads reference the same
  `SamplePtr` with a slice range; the Phase 1 renderer already honours slice
  regions.
- `DrumMachineController` + bridge RPC `chopDrumSample(pad, {threshold, minGap})`
  returning the slice list; `assignSliceToPad(sliceIndex, targetPad)`.
- `DrumsPanel.tsx`: Chop section — threshold slider, live slice-count preview,
  slice markers on the existing waveform strip (`DrumsPanel.tsx:390-404`),
  "Assign to pads" button.

### 4.3 Tests
- Chopper unit tests: synthetic 8-transient buffer → 8 slices; below-threshold
  noise → 0; min-gap merging. Round-trip: chop → assign → export `.xpm` →
  re-import keeps slice regions.

**Exit criteria:** a dropped drum loop can be chopped to pads and sequenced in
the existing step grid in under a minute.

---

## 5. Phase 3 — Step-sequencer depth + 16 Levels (deferred)

- Note probability / ratchet (MPC 2.10 headline), per-step note length,
  triplet/32nd resolution, and 16 Levels (one sample across 16 pads by
  velocity/tune/pan). Not started until Phases 1–2 are green; low risk, mostly
  `StepSequencer.h` + UI.

---

## 6. Explicitly out of scope (this pass)

- Per-pad insert FX (MPC's 12 DrumPadEffects: RingMode, BitCrush, Bass
  Enhancer…) — large DSP surface, needs a per-pad effect chain; passthrough
  only in Phase 1.
- Live sampling/recording into pads (MPC Sampler/Looper) — needs input-routing
  work in `AudioEngine`.
- Real-time per-pad warp/pitch (MPC's headline) — offline stretch exists
  (`SampleEdit.cpp:42-70`); per-pad tempo-lock is a separate DSP effort.

## 7. Risks / things to verify as we go

- **128-pad ripple** — `kDrumPadCount` is referenced in ~10 files; split the
  hardware constant first and grep every use.
- **`FilterType` enum** is opaque; if a real kit's type maps outside our SVF
  subset we degrade to LP and say so in the UI (honesty rule).
- **`<Instrument number>` / per-pad `AudioRoute`** on re-import into MPC is
  unverifiable without MPC itself; we mirror the reference file exactly and
  note it.
- **Payload size**: 128 pads × 4 layers in the state JSON is heavier; the mock
  and `bridgeContract` tests must stay in sync (they already catch drift).

## 8. Suggested order of work

1. `DrumTypes.h` model + `kHardwarePadCount` split (one mechanical commit).
2. `XpmFile.cpp` read/write (validated by the existing real-file test).
3. `.csk` v2 + controller/state/bridge/types/mock parity.
4. `Sampler` filter + ADSR render (validated by new DrumTests).
5. `DrumsPanel.tsx` UI for filter/env + banks E–H + `DrumsPanel.test.tsx`.
6. Phase 2 chopper.