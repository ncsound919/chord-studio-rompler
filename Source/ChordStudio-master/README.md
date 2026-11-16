# ChordStudio

A desktop chord-progression studio: describe a mood, get a voiced, arranged
progression, then program drums over it, host your own VST3 instruments and
effects, mix, and export.

ChordStudio is a native JUCE application with a React UI rendered in an embedded
WebView2, backed by a pure-C++ music-theory core.

---

## What it does

- **Generation** — functional-harmony chord generation (secondary dominants,
  tritone subs, modal interchange, reharmonization) with style and writer
  profiles, song-form archetypes, and voice-leading-aware voicing.
- **Critique** — a scored analysis of the generated arrangement, with findings.
- **Chord detection** — import a MIDI file and auto-detect its key and chords
  ("Convert To Progression"); the result joins the progression library like any
  `.progression`.
- **Drums** — an MPC-style drum machine: 128 pads, a step sequencer, patterns and
  chaining, plus `.xpm` (MPC program) import/export. Each pad keeps MPC's four
  velocity layers through `.xpm`/`.csk`, the sampler plays the layer whose
  velocity window matches the hit, and pads carry a filter + amp ADSR. A Chop
  section slices a loaded sample by amplitude threshold and assigns the chops
  to pads (MPC Chop Mode).
- **Instrument hosting** — in-process VST3 instrument and effect hosting, with an
  out-of-process scanner so a crashing plugin cannot take the app down.
- **Internal synth** — a CS-6 six-operator FM engine (the "Synth" tab) with a
  patch browser and a `.cspatch` user bank.
- **Local LLM** — natural-language control of the generator via `llama.cpp` +
  MiniCPM. Optional; the app works without it.
- **ChordSeqAI** — an embedded ONNX next-chord model, run locally in the WebView
  via `onnxruntime-web`.
- **Hardware** — Akai MPD226 pad/knob/fader mapping with MIDI learn.
- **Export** — MIDI, WAV, MP3, AAC, per-track stems, and sample kits.
- **The ChordStudio Rompler** — a separate VST3 sampler instrument (`plugins/Rompler`).
- **Overlay FX** — six VST3 effects (Channel Strip, Modulator, Lo-Fi, Master, Reverb,
  Delay) under `plugins/overlay-fx`, built as their own CMake project
  (see its README). The installer offers all seven plugins.

## Architecture

```
Chord Studio.exe  (JUCE 8, MSVC)
├── Source/MainComponent.*        JUCE host Component: WebView + controller wiring
├── Source/app/*Controller.*      one class per subsystem (see docs/architecture.md)
├── Source/chords, music, drums   pure C++ theory/DSP core (no JUCE) — unit-testable
├── Source/audio                  engine, plugin host, sampler, FM synth
├── Source/llm                    llama-server discovery + client
├── Source/ui                     plugin window + synth bridge
└── webui/  (React + TypeScript + Tailwind, built by Vite)
    ├── embedded into the binary as JUCE BinaryData
    └── talks to C++ through the WebView native-function bridge
```

The UI and the native host communicate over a JSON-RPC-style bridge
(`webui/src/lib/bridge.ts` ↔ `Source/app/MainComponent_Bridge.cpp`). The native
side publishes state snapshots to the WebView as events; the WebView calls named
native functions and receives promises.

## Requirements

- **Windows 10 version 1809 (build 17763) or newer, x64**, including Windows 11.
  That floor is what the evergreen WebView2 Runtime supports, and the installer
  enforces it (`MinVersion=10.0.17763` in `installer/ChordStudio.iss`).
  ChordStudio is Windows-only today: WebView2, ASIO and the WebView2
  bootstrapper all tie it to Windows, and macOS is not in scope for 1.0.
- **Visual Studio 2022** (Desktop C++ workload) or Build Tools.
- **CMake** ≥ 3.22.
- **JUCE 8** source tree.
- **Node.js 18+** (builds the web UI).
- **WebView2 Runtime** (present on current Windows; otherwise install the
  evergreen bootstrapper).

## Build

```powershell
# 1. Point at your JUCE checkout (or set the JUCE_DIR environment variable).
cmake -S . -B build -DJUCE_DIR="C:/path/to/JUCE"

# 2. Build the app (this also builds the web UI via npm if webui/dist is absent).
cmake --build build --config Release

# The executable lands in build/ChordStudio_artefacts/Release/Chord Studio.exe,
# with ChordStudioScanner.exe and data/ copied next to it.
```

Useful options:

| Option | Default | Effect |
|---|---|---|
| `-DJUCE_DIR=<path>` | `$JUCE_DIR`, else a hard error | JUCE source tree. There is deliberately no built-in default: the old `C:/Users/User/Documents/JUCE` fallback only ever resolved on one machine and failed confusingly everywhere else. Set the env var or pass the flag. |
| `-DCHORDSTUDIO_BUILD_WEBUI=OFF` | `ON` | Skip `npm install && npm run build` at configure time (use when `webui/dist` already exists) |
| `-DCHORDSTUDIO_BUILD_PLUGINS=OFF` | `ON` | Skip the `plugins/` VST3 suite |

## Tests

```powershell
ctest --test-dir build -C Release --output-on-failure
```

Eight suites: `chord_theory` (theory core), `chord_drums` (`.xpm`/`.csk`
round-trip and render safety), `chord_project` (`.cstudio` round-trip /
reject-forward, `.progression` and Pad Perform parsing), `chord_audio_safety`
(the real-time snapshot handoff), `chord_midi` (MIDI writer/voice allocation),
`chord_scanner` (the out-of-process VST3 scanner's coordinator/worker IPC and
scan-result file), `chord_journeys` (end-to-end journeys — sidechain ducking,
submix routing, project save/restore) and `rompler_tests`. Run one with
`ctest --test-dir build -R chord_journeys`.

The web UI has its own suite:

```powershell
cd webui
npm install
npm run gen:routes    # regenerate nativeRoutes.generated.ts from the C++ table
npm run typecheck     # tsc -b
npm run lint          # eslint, fails on any warning
npm test              # vitest (unit + component)
npm run test:coverage # vitest with the coverage floor
npm run build         # production bundle into webui/dist
```

## Web UI development

`npm run dev` serves the UI in a browser against the in-memory mock
(`webui/src/lib/mock.ts`), so most UI work needs no native build. Inside the
WebView, the same code binds to the real backend.

## Repository layout

| Path | Contents |
|---|---|
| `Source/` | Native C++ (JUCE app, theory core, audio engine, tests) |
| `webui/` | React + TypeScript UI (built with Vite) |
| `plugins/` | VST3 targets: `Rompler/` (host build) and `overlay-fx/` (own CMake project, six effects) |
| `data/` | Runtime data shipped next to the exe: `scales.csv`, `styles.csv`, `writers.csv`, `patches/` |
| `docs/` | User guide, data formats, architecture |
| `.github/workflows/` | CI: C++ core (sanitizers), web UI, Windows app + JUCE |

## Documentation

- [`docs/user-guide.md`](docs/user-guide.md) — generating, drums, plugins,
  export, and the MPD226 mapping.
- [`docs/data-formats.md`](docs/data-formats.md) — the CSV profiles, `.cspatch`,
  `.xpm`, `.csk` and `.cstudio`.
- [`docs/architecture.md`](docs/architecture.md) — the `Source/app/*Controller`
  layout and the engine access pattern.
- [`ROADMAP-1.0.md`](ROADMAP-1.0.md) — the plan to 1.0.
- [`ROADMAP.md`](ROADMAP.md) — the historical audit-era phase plan.

## Contributing

See [`CONTRIBUTING.md`](CONTRIBUTING.md). ChordStudio is licensed under the
**GNU GPL-3.0-or-later**; see [`LICENSE`](LICENSE) for the app and
[`Source/audio/fm/NOTICE.md`](Source/audio/fm/NOTICE.md) for the FM engine
(also GPL-3.0-or-later).
