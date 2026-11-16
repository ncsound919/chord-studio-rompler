# ChordStudio FM engine — licensing notice

The FM engine in this directory (the **CS-6 chip**) is original ChordStudio code,
licensed GPL-3.0-or-later as part of ChordStudio.

It previously vendored a third-party DX7 engine (Dexed / msfa, with
EngineMkI and EngineOpl variants, Apache-2.0 and GPL-3.0-or-later). That code has
been **removed entirely** and replaced by an original implementation:

- `CSChip.{h,cpp}` — six-operator phase-modulation core with PolyBLEP saw/square
  oscillators, four-segment envelopes, a global LFO and a pitch envelope.
- `AlgorithmInfo.{h,cpp}` — the 16 routing topologies, the single source of truth
  shared by the render core and the UI diagram.
- `FMPatch.{h,cpp}` — the CS-6 parameter set and its text serialization.
- `ModEngine.{h,cpp}` — the modulation matrix (macros, LFOs, envelopes, slots).
- `FMSynth.{h,cpp}` — polyphonic wrapper and lock-free patch publishing.
- `PatchLibrary.{h,cpp}` — factory bank and `.cspatch` user-patch scanning.

No Yamaha DX7 SysEx, voice layout, or Dexed source is used. The signature,
algorithm, and parameter values of the factory bank and patch format are
ChordStudio's own.
