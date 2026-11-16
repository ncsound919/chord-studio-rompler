# ChordStudio architecture

This is the map for someone about to change the code. It complements the
[README](../README.md) (build/test) and [data-formats](data-formats.md).

---

## Layers

```
┌───────────────────────────────────────────────────────────────────┐
│ webui/  React + TypeScript + Tailwind, built by Vite              │
│   src/lib/bridge.ts    typed client for the native functions      │
│   src/lib/juce.ts      JUCE WebBrowserComponent JS binding        │
│   src/lib/mock.ts      in-memory backend for browser-only dev     │
└──────────────────────────┬────────────────────────────────────────┘
                           │  native functions + events
┌──────────────────────────┴────────────────────────────────────────┐
│ Source/app/  native host wiring                                   │
│   MainComponent_Bridge.cpp   the routing table (the seam)         │
│   MainComponent_*.cpp        the surviving God-object, split by TU│
│   *Controller.{h,cpp}        one class per subsystem              │
└──────────────────────────┬────────────────────────────────────────┘
                           │
┌──────────────────────────┴────────────────────────────────────────┐
│ Source/audio, ui, midi, llm   the JUCE-facing machinery           │
│   AudioEngine, Track, PluginSlot/PluginHost, Sampler, DrumEngine, │
│   fm/FMSynth, ui/SynthBridge, midi/MidiMapper, llm/Llama*         │
└──────────────────────────┬────────────────────────────────────────┘
                           │
┌──────────────────────────┴────────────────────────────────────────┐
│ Source/chords, music, drums, audio/Loudness  pure C++ core        │
│   no JUCE include, so it builds and tests with plain g++          │
└───────────────────────────────────────────────────────────────────┘
```

The pure core (`chord_theory`) is deliberately JUCE-free: it is unit-tested
standalone and under sanitizers, which is only possible because it includes no
JUCE headers. Keep it that way — if you need a `juce::` type there, the logic
belongs one layer up.

## The application object

`Source/MainComponent.{h,cpp}` is a `juce::Component` that owns the
`WebBrowserComponent`, the controllers, and the surviving cross-cutting state.
The former 4,900-line file is split by responsibility across translation units:

| TU | Responsibility |
|---|---|
| `MainComponent_Bridge.cpp` | the native-function routing table |
| `MainComponent_Generate.cpp` | generation, preview, export-sketch |
| `MainComponent_Drums.cpp` | drum-specific methods |
| `MainComponent_Hardware.cpp` | MPD226 input |
| `MainComponent_Plugins.cpp` | plugin/catalog-facing methods |
| `MainComponent_Files.cpp` | project files |
| `MainComponent_Library.cpp` | sample library / kit persistence |
| `MainComponent_Export.cpp` | MIDI/WAV/MP3/stems export |
| `MainComponent_State.cpp` | `buildState`/`buildCatalog`/`buildTracks` |

Helpers shared across those TUs live in `Source/app/MainComponentInternal.h` as
`inline` functions (not `static`, so there is one definition across TUs).

## Controllers

Subsystems are extracted into classes under `Source/app/`, each owning its state
and its worker pool:

| Controller | Owns |
|---|---|
| `CompositionController` | engine, settings, arrangement, groove |
| `DrumMachineController` | drum program/patterns/kit state |
| `HardwareInputController` | MPD226 mapping, selected track, pad modes |
| `LlmController` | llama-server/client, prompt interpretation |
| `PluginChainController` | plugin catalog, chains, plugin windows |
| `ProgressionLibraryController` | sample library, progressions, pad-perform |
| `ProjectIoController` | project save/load, export entry points |
| `SynthPatchController` | CS-6 patch library, audition |
| `RecourseBridge` | rating-service HTTP proxy |

Two patterns make this work without a tangle of references:

1. **`Callbacks` structs.** A controller never reaches into `MainComponent`
   state; the effects it needs (notify, push status, rebuild the UI snapshot)
   are injected as `std::function`s. This keeps each controller independently
   testable and prevents circular ownership.
2. **`AudioEngine*` access.** Controllers that need track state hold a raw
   `AudioEngine*`. Lifetime is safe by construction: the engine is a by-value
   member of `MainComponent` declared *before* the controllers, so it is
   destroyed *after* them, and the controllers are only ever used while the owner
   is alive. Do not turn this into a `shared_ptr`; the ordering guarantee is the
   point.

Async controller work (file dialogs, LLM, exports) hops back to the message
thread through `juce::MessageManager::callAsync` and guards on
`juce::Component::SafePointer` to the owner, so a completion that lands after
destruction is a no-op rather than a use-after-free.

## Audio engine

`Source/audio/AudioEngine.{h,cpp}` is the mixer graph: `kNumTracks` tracks, a
set of submixes, and a master bus, each with an optional instrument slot and an
ordered insert chain. A track can source its own instrument or another track's
multi-out bus, and route to master or a submix.

Two invariants define the threading model:

1. **The render lock.** `renderLock` guards the whole graph. The audio thread
   takes it with `ScopedTryLock` and outputs silence if it cannot (a bounce owns
   the graph). Message/background threads take it with `ScopedLock`
   (device start/stop, offline bounce, `prepareOffline`). Exactly one thread is
   inside `renderGraph` at a time, because `AudioProcessor::processBlock` is not
   re-entrant.
2. **The `RtPublisher` snapshot handoff** (`Source/audio/RtPublisher.h`). A
   chain is published as an immutable `shared_ptr<const Chain>`. The audio
   thread *borrows* it as a raw pointer for one block and never touches its
   refcount; retired chains are parked and released on the message thread by a
   `Timer`. The consequence is the rule that matters: **a plugin is never
   destroyed on the audio thread**, and the audio thread takes no locks for
   plugin access.

The audio callback path is deliberately allocation- and lock-free: buffers are
pre-sized in `prepare`/`prepareGraphBuffers`, MIDI queues are drained under a
`ScopedTryLock` with compaction that never frees, and per-block scratch objects
are reused members rather than locals.

### Plugin hosting

`PluginHost`/`PluginSlot` host VST3 in-process. Scanning is out-of-process via
`juce::ChildProcessCoordinator` (host) and `juce::ChildProcessWorker`
(`ChordStudioScanner.exe`): the host launches the scanner and exchanges
message-framed replies over JUCE's connection, which also heartbeats the child,
so a crashed or hung scanner is detected and isolated without taking down the
app. Batches that fail are re-run one file at a time and the offender is
blacklisted (JUCE's dead-man's-pedal file). The concrete protocol and the
durable `ChordStudioScanResult.xml` live in `Source/tools/ScannerProtocol.h`;
states are `Ok` / `Crashed` / `Timeout` / `Fail`. The scanner declares
per-monitor DPI awareness (VS `VS_DPI_AWARE=PerMonitor`) so plugin editors
query the correct scaling. Project load instantiates plugins asynchronously
through a bounded queue, and each step is wrapped so a throwing third-party
plugin degrades to "slot skipped" rather than an exception into the message
loop.

## The native ↔ web seam

One direction (UI → native) is the **routing table** in
`Source/app/MainComponent_Bridge.cpp`: a `{ name, NativeFunction }` array built
into the WebView options. Each entry validates its arguments, calls the owning
controller or the surviving `MainComponent` method, and resolves the JS promise
via `done(...)`.

The other direction (native → UI) is `webView->emitEventIfBrowserIsVisible(...)`
with named events (`stateChanged`, `tracksChanged`, `chainChanged`,
`drumsChanged`, `notify`, `exportBusy`, `llmStatusChanged`, …), subscribed on the
JS side through `bridge.ts`.

The route *vocabulary* is generated from that table:
`webui/scripts/gen-native-routes.mjs` reads the names out of
`MainComponent_Bridge.cpp` and writes `webui/src/lib/nativeRoutes.generated.ts`,
which types `call(name)` in `bridge.ts`. **After adding or renaming a native
function, run `npm run gen:routes` in `webui/`.** CI runs
`npm run check:routes` (the committed file must be current) and
`webui/src/lib/bridgeContract.test.ts` reads the actual routing table, asserts
the generated list matches, that each route is registered once, and that every
name the UI calls is registered. `webui/src/lib/bridge.test.ts` walks every
method on the JS client and asserts it invokes a native function of the same
name. **If you add or rename a native call, update the wrapper and regenerate**
— CI fails if the lists drift.

`webui/src/lib/juce.ts` implements the JUCE native protocol: it queues each call
with a promise id, registers a completion listener on the backend, and applies a
timeout so a dropped completion rejects instead of hanging forever.

## Build targets

| Target | Kind | Purpose |
|---|---|---|
| `chord_theory` | static lib | the JUCE-free theory/DSP core |
| `ChordStudio` | GUI app | the product |
| `ChordStudioScanner` | console app | out-of-process VST3 scanner (shipped) |
| `ChordStudioProbe` | console app | headless plugin-hosting developer tool |
| `ChordTheoryTests`, `ChordDrumTests`, `ChordProjectTests`, `ChordAudioSafetyTests`, `ChordMidiTests` | test exes | CTest suites |
| `plugins/Rompler` | VST3 + standalone | the Rompler instrument |

The web UI is embedded as `ChordStudioWebUI` (JUCE BinaryData) built from
`webui/dist`.

## Working on the codebase with two contributors

`ROADMAP-1.0.md` describes a two-job split with disjoint file ownership:
**Job A** owns the native/build/release paths (`Source/**`, `plugins/**`,
`CMakeLists.txt`, `.github/**`, `installer/**`, `scripts/**`, `data/**`) and
**Job B** owns `webui/**`, `docs/**`, `README.md`, `CONTRIBUTING.md` and
`ROADMAP*.md`. The seam between them is the routing table above. Keep that
boundary: stage explicit paths rather than `git add -A`, and put a bridge change
in the same commit as its JS client.
