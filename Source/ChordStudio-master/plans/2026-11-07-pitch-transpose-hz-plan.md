# Pitch / Transpose / Hz Knobs — Plan

**Goal:** Add three related controls at three scopes: Global, Per-Track, and Per-VST-Instrument.
- `Transpose` — integer semitones
- `Pitch` — fine pitch in cents (continuous)
- `Hz` — reference tuning A4 frequency

Using only established OSS tools already in the repo where possible. GitHub landscape reviewed 2026-11-07 — see §4bis.

> Status: PLAN ONLY — no code changes yet. Review and confirm before implementation.

---

## 1. What exists today

**Repo:** `ChordStudio-master` (JUCE 8 + React WebView2)

- **Mixer graph:** `Source/audio/AudioEngine.h` — 16 tracks + 8 submixes + master. Each `Track` (`Source/audio/Track.h`) has `gain`, `pan`, `mute`, `solo` as `std::atomic<float>` written on message thread, read lock-free on audio thread. This is the pattern to follow for new knobs.
- **VST hosting:** `Source/audio/PluginHost.h` / `PluginSlot.h` — in-process VST3 hosting, out-of-process scanner (`ChordStudioScanner.exe`). Instrument slot is per-Track via `Track::setInstrument()` + `RtPublisher<Chain>`.
- **Audio pitch/stretch:** `Source/third_party/signalsmith-stretch/` (MIT, header-only) already vendored and used for timeline clips (`StretchCache`, `ClipStreamer`). Also `Source/audio/SampleEdit.h` warp modes.
- **FM synth / sampler:** `Source/audio/fm/FMSynth.h` already has `masterTune` (cents) and detune. `Source/audio/Sampler.h` has per-layer tune.
- **UI knobs:** `webui/src/console-ui/Knob.tsx` — already supports `ParamSpec` (min/max, bipolar, fine drag with Shift, double-click edit, ARIA slider). Used by MixView, ChainView, SynthView, etc.
- **Project persistence:** `AudioEngine::createProjectState()` / `applyProjectState()` — XML with `kProjectFormatVersion = 2` in `Source/audio/AudioEngine.h:369`.
- **Bridge:** `Source/app/MainComponent_Bridge.cpp` → `webui/src/lib/bridge.ts` + `npm run gen:routes`.

No global/per-track/instrument pitch/transpose/Hz controls exist today. MIDI note numbers flow unmodified: `Sequence` → `Track::postMidi()` → `MidiBuffer` → `PluginSlot::processInstrument()`.

---

## 2. Definitions — what each knob does

These three words overlap in common DAW usage. Proposal:

| Knob | Range | Step | What it shifts | Implementation |
|---|---|---|---|---|
| **Transpose** | -48 … +48 st | 1 st | MIDI note numbers only | `midiNote += transpose`, clamp 0..127, note-off pairing preserved |
| **Pitch** | -1200 … +1200 cents (-12 … +12 st fine) or -100…+100 cents fine only? | 1 cent | Fine pitch: pitch-bend (MIDI 0xE0) for instruments + audio pitch-shift for samples/clips | MIDI: inject pitch-bend msg; Audio: `signalsmith-stretch` |
| **Hz** | 415.0 … 466.0 Hz, default 440 | 0.1 Hz | Reference tuning A4 → derived semitone shift: `cents = 1200 * log2(Hz/440)` | Pure maths, feeds into Pitch path; also drives `MidiMessage::getFrequencyForPitch()` where used |

**Total shift at any point in the chain:**
```
effectiveCents = (global.transpose + track.transpose + inst.transpose) * 100
               + (global.pitch + track.pitch + inst.pitch)
               + 1200*log2(hz/440) summed the same way
```
Global applies to everyone, Track applies to that channel, Instrument applies only to that VST instance's MIDI buffer. Additive, last-wins not needed.

**Open question:** Should Pitch be ±100c fine-only, or ±1200c wide? Recommend ±200c bipolar with coarse detune? Keep ±100c for v1.

---

## 3. Three scopes — where they live

### 3.1 Global (AudioEngine)
- New struct `PitchStack` in `Source/audio/AudioEngine.h`:
```cpp
std::atomic<int>   globalTranspose {0};
std::atomic<float> globalPitchCents {0.0f};
std::atomic<float> globalTuningHz {440.0f};
```
- Applied in `AudioEngine::scheduleTransport()` / `renderGraph()` — transforms `MidiBuffer` once before dispatch to tracks, and sets `StretchCache` ratio for clips.
- UI: MasterPanel / top bar (`webui/src/components/TransportBar.tsx` + `MasterPanel.tsx`). Three `Knob` instances.

### 3.2 Per-Track (Track)
- Same three atomics on `Track` (alongside `gain/pan/mute/solo` in `Source/audio/Track.h:190`).
- Applied in `Track::renderSource()` / `Track::noteOn/noteOff/playChord` — single choke point per track.
- UI: MixView channel strip (`webui/src/components/MixView.tsx`, `ChannelStrip`). Three mini-knobs per strip. Selected-track inspector for numeric edit.

### 3.3 Per-VST-Instrument (PluginSlot wrapper)
- New `PitchShift` helper in `Source/audio/PluginSlot.h` — wraps the hosted `AudioPluginInstance`. Does NOT modify the .vst3 file; sits between `Track::renderSource()` MIDI queue and `plugin->processBlock()`.
- One instance per instrument slot (Track instrument only, not inserts — inserts are effects and take no MIDI in this codebase). Stored in `Chain` snapshot so it publishes via `RtPublisher` like other chain edits.
- Applied as `MidiBuffer` transform just before `processInstrument()`.
- UI: ChainView instrument header (`webui/src/components/ChainView.tsx`). Three knobs when an instrument is loaded. Greyed when empty.

This gives **3 scopes × 3 params = 9 knobs** total, all following the existing `gain/pan` atomic pattern (message thread writes, audio thread reads, no locks on audio thread).

---

## 4. Established OSS tools evaluation

All chosen tools must be GPL-compatible with ChordStudio (GPL-3.0-or-later). Project policy already rejects Rubber Band (GPL-2.0/commercial) and libsndfile (LGPL fine but rejected in `VST DAW/docs/superpowers/research/2026-11-05-oss-acceleration.md`).

### 4.1 For pitch shifting — recommendation

| Tool | License | Realtime? | Verdict |
|---|---|---|---|
| **signalsmith-stretch** (already vendored, MIT) | MIT | Offline + streaming | **USE** for audio clips/samples. Already tested in this repo for `kAudioWarpRepitch`. |
| **libsamplerate (Samplerate)** | BSD-2 | Yes | **USE** as fallback for simple resample-based pitch (changes duration, cheap). ~200KB, stable, used by Audacity/Ardour. Good if stretch latency is too high realtime. |
| **JUCE `MidiMessage` / `MidiBuffer`** | ISC (JUCE) | Yes | **USE** for MIDI transpose/pitch-bend. No external dep. `juce::MidiMessage::getPitchWheelInSemitones()` + `pitchWheelInSemiTones()` exists. |
| **aubio** | GPL-3 | Yes | REJECT — GPL viral, heavy, redundant with signalsmith. |
| **Rubber Band** | GPL-2 / commercial | Yes | REJECT — already rejected in repo research; licence forces dual-store. |
| **Serd / LV2** | ISC | — | Not needed, VST3 only here. |

**Strategy:** MIDI path needs no DSP lib (trivial transform). Audio path (clips, sampler, drum pads) reuses `signalsmith-stretch` offline (bounce/export) and `libsamplerate` realtime only if you want live audio pitch-shift on inserts. Global/track/instrument pitch for VST instruments = MIDI-only in v1 (most VSTs ignore audio pitch-shift after instrument). No new DSP lib to vendor for v1.

### 4.2 For hosting / params / UI

| Concern | Tool |
|---|---|
| VST3 hosting | **JUCE 8** `AudioPluginFormatManager`, `AudioPluginInstance` — already used. No replacement. |
| Parameter store | `std::atomic<>` per knob (matches `Track::gain/pan`). Full `ValueTree` not needed for 9 floats. |
| UI knobs | Existing `webui/src/console-ui/Knob.tsx` + `param.ts` (`formatValue`, `toNorm`). No new UI lib needed. Tailwind already there. |
| Knob gesture | Existing drag/wheel/key handler in `Knob.tsx` (Shift = fine ×0.1). Reuse, don't vendor `JUCE Graphics` knobs. |
| State versioning | Existing `kProjectFormatVersion` bump 2→3 + XML attributes. |

No new npm/Cargo/build deps for v1. If you later want vocal-style formant-corrected shifting, add `signalsmith-stretch` realtime mode already there — no new licence.

### 4bis. GitHub landscape — more OSS tools scouted 2026-11-07

Prompt: *"lets look on github at more oss tools that can potentially be useful"* — searched GitHub for pitch/transpose/Hz/tuning/VST-host/knob-UI libs. All licences checked against ChordStudio GPL-3.0-or-later.

#### A. Audio pitch-shift engines (for `pitch` + `hz` audio path)

| Repo | Stars / Updated | Licence | What it does | Fit for ChordStudio |
|---|---|---|---|---|
| [Signalsmith-Audio/signalsmith-stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) | 570 ⭐, 24d 🟢 | MIT | Polyphonic pitch/time already vendored | **KEEP — primary choice.** Header-only, already in `Source/third_party/`. |
| [Signalsmith-Audio/dsp](https://github.com/Signalsmith-Audio/dsp) | 280 ⭐, 6d 🟢 | MIT | FFT, filters, delays, curves | **ADD — complementary.** Vendor `delay.h`/`fft.h` for Hz retune resonator if needed. Zero deps. |
| [trencrumb/SpectralShift](https://github.com/trencrumb/SpectralShift) | 15 ⭐ | MIT | JUCE + signalsmith-stretch 2D pitch/formant plugin | Reference only — shows canonical JUCE integration pattern. |
| [jurihock/stftPitchShiftPlugin](https://github.com/jurihock/stftPitchShiftPlugin) | 62 ⭐ | BSD (JUCE example) | STFT pitch-shift plugin (real-time) | Backup if stretch latency is too high. Check quality vs stretch. |
| [breakfastquay/rubberband](https://github.com/breakfastquay/rubberband) (official mirror) | — | GPL-2+ or commercial | Best-in-class time/pitch, used by Sonic Visualiser, DawDreamer | **Reject for product** unless you accept GPL (you are GPL-3 — actually compatible). Note: their own research rejected it for DLL/commercial reasons. `kushview/retuner` proves it works for A440→A432 conversion. |
| [kushview/retuner](https://github.com/kushview/retuner) | 32 ⭐ | GPL-3.0 | JUCE + Rubber Band A4 retuner: Source A4 380-460Hz → Target A4, preserves formants | **Steal UX pattern** for Hz knob: two-knob Source/Target A4 model. Don't copy code (GPL) — just UI semantics. |
| [falkTX/rubberband](https://github.com/falkTX/rubberband) | — | GPL-2+ | Fork with Speex resampler option | Reference only. |
| [libsamplerate](https://github.com/libsndfile/libsamplerate) ecosystem via DawDreamer | — | BSD-2 | High-quality SRC — cheap pitch-by-resample | **Optional add** for sampler playback-rate pitch. See DawDreamer dep list. |
| [mammut by kmatheussen](https://github.com/sudara/awesome-juce) | 30 ⭐ | — | Single-analysis FFT sound transform | Research only, not realtime. |
| [GRAME/faust](https://github.com/grame-cncm/faust) | 3188 ⭐, 21h 🟢 | Other (LGPL + custom) | DSP language → C++/JUCE/VST exporter. Used by DawDreamer for JAX-able DSP | **Possible Phase-2**: author `pitchshift.dsp` once, export to VST3 + web. Adds build dep (faustc). Not needed for v1. |

**Verdict:** Stay with `signalsmith-stretch` (already vendored) + maths for Hz. Consider Rubber Band offline-only for bounce if quality demands. Faust as future codegen path.

**After earshot + Plugin Doctor bench (2026-11-07):** split path — MIDI transpose, soxr/libsamplerate resample for one-shots, signalsmith-stretch for loops, Hz = maths via `tuning-library` pattern. Full evidence: `plans/pitch-test/REPORT.md`.

#### B. Tuning / Hz reference (A4 = 440 Hz) — microtuning stack

| Repo | Stars | Licence | Fit |
|---|---|---|---|
| [ODDSound/MTS-ESP](https://github.com/ODDSound/MTS-ESP) | 157 ⭐ | 0BSD | **Strongly relevant.** Master→client microtuning over IPC. Single C client `libMTSClient.h`. Lets any MTS-ESP master drive ChordStudio's Hz knob. Falls back to local 12-TET. |
| [jameshball/juce_mts_esp](https://github.com/jameshball/juce_mts_esp) | — | MIT | JUCE module wrapping MTS-ESP. `noteToFrequency()`, `retuningInSemitones()`, SysEx parse. **Use this pattern** if adopting MTS-ESP. |
| [surge-synthesizer/tuning-library](https://github.com/surge-synthesizer/tuning-library) | 108 ⭐, 22 forks | MIT | Header-only C++20 `Tunings.h`. SCL/KBM parsing, `frequencyForMidiNote()`. **Best maths lib for Hz knob** — MIT, no deps, used by Surge + Dexed. |
| [vsicurella/everytone-tuner](https://github.com/sudara/awesome-juce) | 17 ⭐ | Unlicense | MIDI microtuning plugin reference. |
| [vsicurella/SuperVirtualKeyboard](https://github.com/sudara/awesome-juce) | 50 ⭐ | Unlicense | Microtonal keyboard. Reference for per-track Hz UI keyboard. |
| [surge-synthesizer/tuning-workbench-synth](https://github.com/sudara/awesome-juce) | 48 ⭐ | GPL-3 | Simple microtonal synth — copy test harness ideas. |

**Verdict:** For v1 `Hz` knob = `440 * 2^((cents)/1200)` maths (5 lines). For v2 microtuning, vendor **`tuning-library` (MIT, header-only)** and optionally MTS-ESP client (0BSD). No dep needed day-1.

#### C. VST hosting / DAW reference architectures

| Repo | Stars | Licence | Why look |
|---|---|---|---|
| [DBraun/DawDreamer](https://github.com/DBraun/DawDreamer) | 1.3k ⭐ | GPL-3 | Python+JUCE DAW: VST3 host, automation, Faust, warp markers. GPL-compatible with you. Best reference for global/pitch automation model. |
| [kushview/element](https://github.com/kushview/element) | 1.8k ⭐ | — | JUCE VST3/CLAP/LV2 host. Reference for instrument-slot abstraction. |
| [Tracktion/tracktion_engine](https://github.com/sudara/awesome-juce) | 1458 ⭐ | — | Original JUCE engine. Reference for track/instrument separation. |
| [BurningTreeC/faderframe](https://github.com/BurningTreeC/faderframe) | — | — | Modern JUCE DAW using Signalsmith Stretch for warp/pitch. Proves stretch in DAW product. |

**Verdict:** No new host needed. Read DawDreamer automation code for Phase-2 lane automation.

#### D. Knob UI (React / Web UI — your stack)

| Repo | Licence | Fit |
|---|---|---|
| [cutoff/audio-ui](https://github.com/cutoff/audio-ui) | GPL-3 / Commercial dual | React `Knob`, `Slider`, `CycleButton`, `Keys` with audio param model (continuous/discrete/boolean). GPL-3 compatible, but you already have a working `Knob.tsx` — only adopt if you want filmstrip variants. |
| [Vybecode-LTD/stripkit](https://github.com/Vybecode-LTD/stripkit) | Free OSS | PNG → filmstrip sprite sheet for knobs. Exports JUCE/CSS/React loaders. Useful if you later skin the 9 knobs. |
| [iPlug3](https://github.com/iplug3) | — | Cross-platform plugin framework with themeable knobs. Reference only — you are JUCE + WebView2. |

**Verdict:** Keep existing `console-ui/Knob.tsx`. No migration.

#### E. Synthesis reference (if you want timbral pitch)

- [surge-synthesizer/surge](https://github.com/surge-synthesizer/surge) (GPL-3) — how Surge implements per-voice detune/gliding.
- [sinshu/surge](https://github.com/sudara/awesome-juce) `sst-filters` — split filters.
- [DaisySP](https://github.com/electro-smith/DaisySP) — DSP helpers.
- [mutabilis](https://github.com/sudara/awesome-juce) `Mutable Instruments` — review-only hardware DSP.

#### F. Web/audio transposition (JS side — for mock / preview)

- [danigb/pitch-transpose](https://github.com/danigb/pitch-transpose) — JS `transpose('E2','2M') => 'F#2'`. Tiny, part of tonal. Copy 20-line maths for `mock.ts`.
- [cutterbl/SoundTouchJS](https://github.com/cutterbl/SoundTouchJS) (312 ⭐) — WebAudio pitch/time. Only if you add browser-only preview without native build.

### 4ter. Revised recommendation after GitHub sweep

**Keep (day-1, zero new deps):**
- `signalsmith-stretch` (vendored) — audio pitch
- JUCE `MidiBuffer` — MIDI transpose/pitch-bend
- `surge tuning-library` maths pattern (5 lines, MIT) — Hz → cents
- Existing `Knob.tsx` — UI

**Vendor next if scope grows (all header-only, MIT/0BSD):**
1. `surge-synthesizer/tuning-library` — for SCL/KBM + proper Hz table (optional v2)
2. `Signalsmith-Audio/dsp` — FFT/delay helpers
3. `jameshball/juce_mts_esp` pattern — if you want external MTS-ESP masters to drive Hz

**Explicitly skip:**
- Rubber Band for realtime (use offline only if needed; GPL ok but binary size + latency)
- aubio (GPL viral)
- Faust codegen for v1 (adds toolchain)

**Revised file list additions:**
- `Source/third_party/tuning-library/Tunings.h` (submodule, MIT) — *only if* microtuning wanted
- `docs/oss-stack.md` — table of above with links + licences (new file)

---

## 5. Data-flow design

```
Global Stack (AudioEngine) ──┐
                             ├─→ MidiBlockTransform (Track::renderSource)
Track Stack (per Track) ─────┤       ↓
                             │   transpose notes ±N
Instrument Stack (per slot) ─┘   inject pitch-bend = pitchCents + hzOffset
                                 ↓
                           MidiBuffer → PluginSlot::processInstrument()
                                 ↓
                           VST3 processBlock()

Audio clips: Global+Track pitch → StretchCache ratio (signalsmith-stretch, offline)
Sampler/FM: Global+Track+Instrument → FM `masterTune` cents + sampler playback rate
```

- All transforms happen in **one helper**: `Source/audio/PitchStack.h` (new, pure C++, no JUCE include — keeps `chord_theory` JUCE-free per `docs/architecture.md`).
- Audio thread reads atomics once per block, writes transformed `MidiBuffer` into reused `renderMidi` member (already in `Track.h:292` to avoid per-block alloc).
- Note-off tracking: use `MidiBuffer` conversion that pairs on/off by note number *after* transpose (store transposed note as key).

---

## 6. Persistence & bridge

- **XML:** Add `<pitch global transpose=... pitchCents=... tuningHz=.../>` under `<project>`, `<pitch track=... instrument=.../>` under each Track. Bump `kProjectFormatVersion` 2→3. Old projects load with defaults (0/0/440). Forward-compat `tooNew` guard already exists.
- **Bridge routes (new, 6-9):** `setGlobalPitch`, `setTrackPitch`, `setInstrumentPitch` (each takes `{transpose, pitchCents, tuningHz}`). After adding, run `npm run gen:routes` (required per `docs/architecture.md:160`). Update `bridge.ts` wrappers.
- **Events:** Reuse existing `tracksChanged` / `stateChanged` snapshots; add `pitchChanged` if UI needs live peer updates.
- **Automation:** v1 stores static values only. Lane automation is a follow-up (uses existing `Automation.h` slot) — out of scope for this plan unless you want it.

---

## 7. UI placement

| Scope | Where | Component |
|---|---|---|
| Global | Transport bar right side + MasterPanel top | `TransportBar.tsx` (3 small knobs) |
| Per-Track | MixView strip footer (3 mini knobs) + inspector for numeric Hz edit | `MixView.tsx`, `ChannelStrip` |
| Per-Instrument | ChainView instrument header row | `ChainView.tsx` |

All use existing `Knob` with:
- Transpose: `spec={min:-48,max:48,step:1,units:'st'}`, bipolar, default 0
- Pitch: `spec={min:-100,max:100,step:1,units:'¢'}`, bipolar, default 0
- Hz: `spec={min:415,max:466,step:0.1,units:'Hz'}`, default 440, `editable=true` for typing 442.5

Responsive: global knobs always visible; track/instrument knobs hidden when track empty / no instrument loaded.

---

## 8. Phased implementation (2-3 days if done serially)

**Phase A — Core model (0.5 day):**
- Create `Source/audio/PitchStack.h/.cpp` pure C++ (Maths + `applyToMidiBuffer()`), unit tests in `Source/tests/` (`chord_theory` target).
- Wire `std::atomic` fields into `AudioEngine` + `Track` + `PluginSlot` wrapper.

**Phase B — MIDI path (0.5 day):**
- Insert transform in `Track::renderSource()`, `postMidi()`, `transportMidi()`.
- Pitch-bend injection via JUCE `MidiMessage`.
- Test: note-on C4 + transpose +12 → C5 reaches VST (mock processor).

**Phase C — Audio path (0.5 day):**
- Wire global+track pitch into `StretchCache` for clips; `FMSynth::masterTune` for internal synth.
- Test offline bounce vs live mix parity (must match — see `AudioEngine::resetForOfflineRender` invariant).

**Phase D — Persistence + Bridge (0.5 day):**
- Bump `kProjectFormatVersion`, add XML read/write, add bridge routes, run `gen:routes`, update `bridgeContract.test.ts`.

**Phase E — UI (0.5-1 day):**
- Add 9 `Knob` placements, `ParamSpec`s, mock backend in `webui/src/lib/mock.ts` for browser-only dev, Vitest coverage.
- MPD226 MIDI learn hookup (optional, uses existing `HardwareInputController`).

**Phase F — Hardening:**
- `ctest -C Release`, `npm run typecheck && npm test`, sanitizer build for `chord_theory`, project round-trip test for v2→v3 migration.

---

## 9. Risks & mitigations

- **Note-off mismatch** if transpose changes mid-note → snapshot transpose per block, pair offs by transposed number.
- **Pitch-bend conflict** with host VSTs that use bend for modulation → document; prefer MIDI transpose for large shifts, pitch-bend only for fine cents.
- **Audio stretch latency** (signalsmith ~2048-4096 frames) → v1 limits realtime audio shift to clips/sampler offline; VST instrument pitch is MIDI-only realtime.
- **WebView bridge drift** → mandatory `npm run gen:routes` after each native function add.

---

## 10. Open questions for you

1. Confirm Pitch range: ±100 cents (fine only) or ±1200 cents (wide)? 
2. Should Transpose/Pitch/Hz at Global level also shift drum pads + audio clips, or only melodic tracks?
3. Per-VST instrument scope: instrument slot only, or also each insert effect slot?
4. Do you want these 9 knobs automatable / MIDI-learnable in v1, or static values first?
5. Target project: ChordStudio-master only, or also port to `VST DAW/` (ncsound) plugin host?

---
*Generated from codebase exploration of `C:\Users\Asus\Desktop\Plugins\ChordStudio-master` — no code changed.*
