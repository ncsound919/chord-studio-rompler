# Audio Tools Finalization Plan

**Date:** 2026-10-10
**Target:** ChordStudio plugin suite (JUCE VST3 + WebView2 web UI)

## Architecture Pattern

All three plugins follow the overlay-fx pattern:
- `CMakeLists.txt` with `juce_add_plugin`, web UI embedded via `juce_add_binary_data`
- C++ DSP in `Source/PluginProcessor.cpp/.h`
- Web UI (React + Vite) in `ui/`, built to `ui/dist/`, served via WebView2
- Headless DSP tests in `tests/`

---

## 1. Aero Amp DSP → JUCE VST3

### Current State
- AssemblyScript WASM processor (`processor.wasm.ts`)
- 6 amp models (B15, SVT, Tweed 5F6, Plexi 1959, JCM 800, Twin Reverb)
- Biquad tone stack, tanh saturation, TS-808 overdrive
- No UI, no build system, no tests

### Target State
- JUCE VST3 plugin with custom web UI
- All 9 amp models (add AC30, Mark IIC+, Dual Rectifier)
- IR convolution cabinet sim
- Input/output metering, bypass, noise gate

### Implementation Steps

#### Step 1: Project Structure
```
plugins/aero-amp/
├── CMakeLists.txt
├── Source/
│   ├── PluginProcessor.h/.cpp
│   ├── PluginEditor.h/.cpp
│   ├── AmpModel.h/.cpp          # Amp model definitions
│   ├── ToneStack.h/.cpp          # Biquad tone stack
│   ├── TubeStage.h/.cpp          # tanh saturation + sag
│   ├── ConvolutionCab.h/.cpp     # Partitioned FIR IR convolver
│   └── Meter.h                   # Input/output metering
├── ui/
│   ├── package.json
│   ├── vite.config.ts
│   ├── index.html
│   └── src/
│       ├── App.tsx               # Amp selector, knobs, cab selector
│       ├── Knob.tsx
│       ├── Meter.tsx
│       └── ...
└── tests/
    └── AmpTests.cpp
```

#### Step 2: DSP Port
- Port `processor.wasm.ts` logic to C++
- Biquad filters → `juce::dsp::IIR::Filter<float>` or custom
- tanh saturation → `juce::dsp::FastMathApproximations::tanh`
- Parameter smoothing → `juce::dsp::SmoothedValue<float>`

#### Step 3: Web UI
- React app with amp/cab selectors, gain/bass/mid/treble/presence/master knobs
- Sag control, TS-808 toggle + controls
- Input/output VU meters
- Preset browser

#### Step 4: Missing Features
- Add AC30, Mark IIC+, Dual Rectifier models
- Implement partitioned FIR convolution for IR loading
- Add noise gate, bypass switch

---

## 2. SupaLevel → JUCE VST3

### Current State
- Next.js web app with AudioWorklet DSP (`supalevel-processor.js`, ~2000 lines, v1-v19)
- 24-Bark auditory masking model, Schroeder spreading, forward masking
- Minimum-phase gain reconstruction (cepstral method)
- Loudness-matched A/B (BS.1770-style K-weighting, gated)
- Learned tone estimation (per-Bark percentile tracker)
- Full web UI with spectrum analyzer, knobs, presets, snapshots

### Target State
- JUCE VST3 plugin with custom web UI
- Same DSP engine ported to C++
- Sidechain input
- Frequency range limiting
- DAW preset system

### Implementation Steps

#### Step 1: Project Structure
```
plugins/supalevel/
├── CMakeLists.txt
├── Source/
│   ├── PluginProcessor.h/.cpp
│   ├── PluginEditor.h/.cpp
│   ├── Dsp/
│   │   ├── Fft.h/.cpp             # Radix-2 FFT (port from JS)
│   │   ├── BarkModel.h/.cpp       # 24-Bark band mapping + spreading
│   │   ├── MaskingModel.h/.cpp    # Threshold computation + temporal masking
│   │   ├── GainComputer.h/.cpp    # Tame/recover/brighten/boost/tone
│   │   ├── MinPhase.h/.cpp        # Cepstral minimum-phase reconstruction
│   │   ├── LoudnessMatcher.h/.cpp # BS.1770 K-weighting + A/B matching
│   │   ├── ToneLearner.h/.cpp     # Per-Bark percentile tracker
│   │   └── SupaLevelEngine.h/.cpp # Main engine orchestrator
├── ui/
│   ├── package.json
│   ├── vite.config.ts
│   ├── index.html
│   └── src/
│       ├── App.tsx
│       ├── Spectrum.tsx          # Real-time spectrum analyzer
│       ├── Knob.tsx
│       ├── Meters.tsx
│       └── ...
└── tests/
    └── SupaLevelTests.cpp
```

#### Step 2: DSP Port
- Port `supalevel-processor.js` to C++ modules
- FFT → `juce::dsp::FFT` or custom radix-2
- Bark band mapping → lookup table
- Spreading function → precomputed linear gains
- Minimum-phase → cepstral fold + FFT + exp
- Loudness matcher → biquad K-weighting + gated ring buffer
- Tone learner → per-Bark asymmetric tracker

#### Step 3: Web UI
- Port the existing React UI from `plugins/supalevel/src/`
- Spectrum analyzer with real-time curves
- Knob deck (recover, tame, bias, brighten, boost)
- Engine switches (limit, link, min-phase, punch, ear-wt, loud-match, tone-learn, delta-auto)
- Presets, A/B banks, snapshots

#### Step 4: Plugin Features
- Sidechain input (aux bus)
- Frequency range limiting (draggable markers)
- DAW preset system via `juce::AudioProcessorValueTreeState`

---

## 3. Mixology → ChordStudio Mixing Agent

### Current State
- React/Express app with Gemini AI integration
- DSP engine (`audioEngine.ts`, ~1130 lines) — LUFS, biquads, compressor, limiter, FFT, onset/tempo
- Resolution engine (`resolutionEngine.ts`) — conflict resolution + ChordStudio RPC payloads
- Technique library + instrument presets (data tables)
- No actual ChordStudio connection, no mixing console UI

### Target State
- JUCE VST3 plugin that acts as a mixing console
- Real-time audio analysis (LUFS, spectrum, onset detection)
- ChordStudio JSON-RPC bridge for plugin chain control
- Web UI for mixing console with faders, EQ, dynamics

### Implementation Steps

#### Step 1: Project Structure
```
plugins/mixology/
├── CMakeLists.txt
├── Source/
│   ├── PluginProcessor.h/.cpp
│   ├── PluginEditor.h/.cpp
│   ├── Dsp/
│   │   ├── LufsMeter.h/.cpp       # ITU-R BS.1770-4 loudness
│   │   ├── Biquad.h/.cpp           # RBJ biquad
│   │   ├── Compressor.h/.cpp       # Feed-forward compressor
│   │   ├── Limiter.h/.cpp          # Lookahead brickwall limiter
│   │   ├── SpectrumAnalyzer.h/.cpp # FFT + spectral bands
│   │   └── OnsetDetector.h/.cpp    # Onset + tempo detection
│   ├── Engine/
│   │   ├── MixConsole.h/.cpp      # Track/bus management
│   │   ├── ChainResolver.h/.cpp    # Conflict resolution
│   │   └── ChordStudioBridge.h/.cpp # JSON-RPC client
│   └── Data/
│       ├── TechniqueLibrary.h/.cpp
│       └── InstrumentPresets.h/.cpp
├── ui/
│   ├── package.json
│   ├── vite.config.ts
│   ├── index.html
│   └── src/
│       ├── App.tsx
│       ├── MixingConsole.tsx      # Faders, pan, mute/solo
│       ├── SpectrumAnalyzer.tsx
│       ├── ChainVisualizer.tsx    # Plugin chain display
│       └── ...
└── tests/
    └── MixologyTests.cpp
```

#### Step 2: DSP Port
- Port `audioEngine.ts` to C++ modules
- LUFS measurement → biquad K-weighting + gated block energies
- Biquad → `juce::dsp::IIR::Filter<float>`
- Compressor/limiter → custom implementation
- FFT → `juce::dsp::FFT`

#### Step 3: ChordStudio Bridge
- JSON-RPC client over WebSocket or shared memory
- Send `insert_plugin`, `create_sidechain` commands
- Receive telemetry (LUFS, spectrum, onset) from ChordStudio

#### Step 4: Web UI
- Mixing console with per-track faders, pan, mute/solo
- Real-time spectrum analyzer
- Plugin chain visualizer
- One-click "Auto Mix" button that runs the resolution engine

---

## Priority Order

1. **SupaLevel** — Most mature DSP, highest value, clearest path to VST3
2. **Aero Amp DSP** — Simplest DSP, quick win, proves the pattern
3. **Mixology** — Most complex, requires ChordStudio bridge, longest timeline

## Shared Infrastructure

All three plugins should share:
- A common `PluginBase` class with web UI embedding via WebView2
- A common `WebEditorBase` with parameter sync protocol
- A common test harness for DSP validation
- A common preset system via `AudioProcessorValueTreeState`

## Risk Assessment

| Risk | Impact | Mitigation |
|---|---|---|
| DSP porting errors | High | Port module-by-module, test each against JS reference |
| WebView2 availability | Medium | Fallback to native JUCE UI if WebView2 unavailable |
| ChordStudio RPC instability | Medium | Queue commands, retry with backoff, local fallback |
| IR file format diversity | Low | Support WAV only, document limitation |
| CPU usage (SupaLevel STFT) | Medium | Profile, optimize hot loop, consider SIMD |
