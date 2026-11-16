# Overlay FX — VST3 suite

A small, uniform family of VST3 effects built on JUCE 8, in one repository.
Six plugins, one shared core, one visual language (dark graphite + cyan accent,
thin strokes, soft glows, live visualisers).

| Plugin | What it is |
|---|---|
| **Overlay Channel Strip** | Comp + EQ + Saturation + Utility, for every mixer channel. 4-band EQ with selectable shapes (bell / shelf / notch / band-pass / all-pass) and cascade slopes (12/24/36/48 dB/oct), HPF/LPF, **per-band dynamic EQ** (threshold, range, shared attack/release), a program-style compressor with **lookahead, hold, range cap, amount, auto release, auto gain and a sidechain EQ**, oversampled saturator, width/mono, plus deterministic mix templates. |
| **Overlay Modulator** | Eight modulation effects with per-effect on/off toggles: ring mod, filter mod, chorus, flanger, phaser, tremolo, auto-pan, rotary. Shared LFOs with selectable waveform. |
| **Overlay Lo-Fi** | Six-module colouriser (Noise, Wobble, Distort, Digital, Space, Magnetic) with a Magnitude macro and a **user sample upload** (button or drag-and-drop) for noise/texture sources. |
| **Overlay Master** | Mastering chain in the documented order (EQ → saturation → dynamics → dynamic EQ → imager → maximizer → dither) plus **reference A/B** (load tracks, loudness-match, monitor against your mix), LUFS readout, per-platform loudness targets. The maximizer is a **true-peak limiter with 2x–16x oversampling** (inter-sample peaks caught, not just sample peaks) with a true-peak read-out; the dynamic EQ band has selectable shape/slope and user attack/release. |
| **Overlay Reverb** | **IR/convolution.** A ~1.2 s exponential-decay factory IR is synthesized when no file is loaded, so the first load is wet; loading a file replaces it. The path is stored in state (the factory IR itself is generated, not embedded). Quality selects the partitioning strategy (zero-latency / `NonUniform{256}` / `NonUniform{1024}`) with latency reported to the host. Predelay, low/high cut, tilt, width and a short modulated delay wrap the fixed space. |
| **Overlay Delay** | Six real per-mode DSP paths (Digital, Tape, BBD, Pitch, Reverse, Ghost), four L/R topologies (Single, Dual, PingPong, Ratio), a Schroeder diffusion chain, program-dependent ducking, drive in the feedback loop, and tempo sync. |

Format: **VST3 only** (by choice — no AU/CLAP).

## Build

Requires CMake 3.22+, a C++20 compiler (built with MSVC 19.44 / VS 2022), and JUCE.

JUCE is resolved from `-DJUCE_DIR=<path>` (or `JUCE_DIR` env), defaulting to
`C:/Users/User/Documents/JUCE`; if absent it is fetched from GitHub at tag `8.0.14`.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target OverlayChannelStrip_VST3
cmake --build build --config Release --target OverlayModulator_VST3
cmake --build build --config Release --target OverlayRetroColor_VST3
cmake --build build --config Release --target OverlayMaster_VST3
cmake --build build --config Release --target OverlayReverb_VST3
cmake --build build --config Release --target OverlayDelay_VST3
```

Artifacts land under `build/plugins/<plugin>/<Name>_artefacts/Release/VST3/`.

## Test

```powershell
cmake --build build --config Release --target fx_core_tests
ctest --test-dir build -C Release --output-on-failure
```

## Validate

All six pass `pluginval` at strictness level 5:

```powershell
pluginval --strictness-level 5 --validate "<path to>.vst3"
```

## Install

```powershell
powershell -ExecutionPolicy Bypass -File scripts/install.ps1
```

Copies the built VST3 bundles into your VST3 folder (use `-UserScope` for
`%USERPROFILE%\VST3`, otherwise `%COMMONPROGRAMFILES%\VST3`, which needs admin).

## Architecture

```
libs/fx_core/        shared static library
  include/fx/        theme, OverlayLookAndFeel, Controls (Knob/Toggle),
                     Biquad, DynamicEq, Compressor, Limiter, Saturator,
                     Lfo, ModDelay, FftAnalyzer, Params
  src/               OverlayLookAndFeel.cpp, FftAnalyzer.cpp
plugins/             one target per plugin (VST3)
tests/               fx_core_tests (CTest)
```

Every plugin reuses `fx::OverlayLookAndFeel` and `fx::theme`, which is what keeps
the family visually consistent.

## Deterministic mix templates

The Channel Strip ships fixed, recallable starting points derived from documented
engineering practice (not reproductions of anyone's chain):

`Init`, `Modern Rap Lead Vocal`, `Pop Lead Vocal`, `808 Weight`, `Kick Punch`,
`Drum Bus Glue`, `Mix Bus Glue`.

Preset names are functional by design. No engineer or artist name appears in the
plugins or their presets.

## Honest limitations

- **VST3 only.** No AU/CLAP.
- **Dynamic EQ** is implemented as a time-varying gain on a reference-gain
  filter delta. At the band centre the effective gain is exact (static +
  dynamic); the shape away from centre is an approximation, and for non-gain
  shapes (cut / notch / band-pass) the dynamic value simply scales the cut
  depth. Attack and release are shared across the Channel Strip bands.
- **Maximizer** is a zero-latency feed-forward true-peak limiter: the detector
  and gain run in the oversampled domain (so inter-sample peaks are caught), but
  it does not pre-delay the audio for lookahead — only the oversampling filter
  contributes latency, which is reported to the host.
- **Compressor lookahead** adds real latency (up to the set lookahead) and is
  reported to the host; it is zero by default.
- **Dither** adds TPDF noise sized to the target bit depth; it does not implement
  full noise-shaped requantisation (the host still writes the float output).
- **LUFS** is an approximate K-weighted short-term/momentary reading, not a
  certified BS.1770 implementation.
- **Reference monitoring** loops the loaded reference and loudness-matches to the
  selected target; it is not transport-synced to your DAW and is not a full
  Metric-AB feature clone.
- **Space** in Overlay Lo-Fi is an algorithmic reverb (Freeverb-family); the
  dedicated **Overlay Reverb** is the IR/convolution design.
- **Overlay Reverb** is a fixed convolution space: the wrapper controls do not
  parameterise or damp the *room*. A ~1.2 s exponential-decay factory IR is
  synthesized when no file is loaded, so the first load is wet; loading a file
  replaces it. Stereo IRs are convolved per channel; full 4-path true stereo
  (LL/LR/RL/RR) is a documented follow-up. Reverse and normalise reload the IR;
  IR length truncates it.
- **Overlay Delay** implements real per-mode DSP. Pitch mode uses a fixed
  perfect-fifth shift in the feedback loop, and Ghost mode a fixed +7 Hz
  single-sideband shift; neither has a dedicated interval control. The
  EchoBoy-style 16-tap Rhythm mode is **not** implemented — it is a follow-up.
- **Filters** are RBJ biquads (no analog-modelled nonlinear filter cores).
- These are credible, validated tools, but they are not emulations of any
  commercial plugin or hardware.

## License

GPL-3.0-or-later, consistent with the rest of the Overlay/Uplift audio stack.
