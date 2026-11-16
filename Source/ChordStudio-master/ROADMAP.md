# ChordStudio Roadmap

> **Forward plan:** the plan to a finished, shippable 1.0 lives in
> [`ROADMAP-1.0.md`](ROADMAP-1.0.md). This file is the audit-era phase plan:
> historical for Phases 0-2, still current for Phase 3.

Status as of the audit on 2026-09-18. This is a living plan, updated as phases
land. ChordStudio is open source (GPL-3.0-or-later, per `Source/audio/fm/NOTICE.md`)
and the standard we're building to is MPC/FL Studio-level: stable, fast,
professional-feeling.

Three phases, in order. Each is meant to land as its own sequence of small,
reviewable commits, not one big rewrite.

---

## Phase 0 — Audit findings (done)

- Repo had no version control at all. Fixed: `git init`, initial snapshot
  commit, then a fix commit.
- `Source/audio/fm/AlgorithmInfo.cpp` failed to compile standalone (bare
  `size_t` with no header actually declaring it in that TU). Fixed.
- `chord_theory` (the pure-C++ theory core) builds clean and its test suite
  passes: 193 checks, 0 failures, verified by actually compiling and running
  it with g++.
- `webui`'s `tsc -b` was failing: `AppState` requires `padPerformChordType`/
  `padPerformOctave`, `mock.ts`'s dev state didn't have them. Fixed.
- Verified 2026-09-20 with a real Windows+JUCE build (VS2022 BuildTools,
  MSVC 17.14, `cmake --build build --config Debug`): all targets link,
  including `Chord Studio.exe` with the split MainComponent TUs, and
  `ctest` passes 4/4 (`chord_theory`, `chord_drums`, `chord_audio_safety`,
  `rompler_tests`). `ChordDrumTests` needs no separate step anymore.

---

## Phase 1 — Structural fixes

### 1a. Break up `MainComponent`

> **Status: DONE (2026-09-20). All nine controllers extracted, plus step 0's
> translation-unit split.**
> Step 0 split `MainComponent.cpp` by responsibility, with shared helpers in
> `Source/app/MainComponentInternal.h`. The extraction then moved state and
> methods into nine controllers under `Source/app/`:
> `RecourseBridge`, `LlmController`, `SynthPatchController`,
> `PluginChainController`, `ProgressionLibraryController`,
> `CompositionController`, `DrumMachineController`, `HardwareInputController`,
> `ProjectIoController`. Each landed as its own MSVC-build-verified change.
>
> On the access pattern: none of the controllers take ownership of the
> `AudioEngine` member itself. They each hold an `AudioEngine*` (the
> "shared-access pattern" this section called for settling early), because
> moving the member would require rewriting ~100 call sites across subsystems
> that still live on `MainComponent`. That member move is a mechanical
> follow-up now that every consumer is behind a controller.
>
> `MainComponent::` definitions are down from 127 to 17. What survives on
> `MainComponent` is the constructor/destructor, the `pushState`/`pushTracks`/
> `notify` plumbing, `timerCallback`, `paint`/`resized`, the surviving
> aggregator builders (`buildState`/`buildCatalog`/`buildTracks`), the
> `playPad`/`previewChord`/`exportSketch` audio/export routines, and the
> controller wiring in the constructor. The controller wiring still references
> the concrete controllers, so the per-instance callbacks now fire through
> those controllers.
>
> Native-function routing table: DONE 2026-09-20. `buildWebOptions` is now a
> 97-row `std::pair<const char*, NativeFunction> routes[]` table plus a
> four-line registration loop, instead of a 600-line `.withNativeFunction`
> chain. Verified by extracting the 95 call names `webui/src/lib/bridge.ts`
> actually invokes and confirming every one is present in the table.
>
> Verified by MSVC Debug build + `ctest` (5/5) at every step.

`Source/MainComponent.cpp` was 4,852 lines / 130+ methods in one class. It owns
UI wiring, the WebView JSON-RPC bridge, chord generation, the plugin chain,
the drum machine, MPD226 hardware input, sample library, project I/O, MIDI
export, and the local-LLM integration, all as private methods on one God
object. Nobody can safely change one subsystem without re-reading the whole
file. This has to happen before the chord-progression upgrade and the VST3
work, both of which will otherwise mean more edits piling into this file.

The method names already group themselves by prefix — that's the extraction
map, read directly off `Source/MainComponent.h`:

| New class | Owns (state) | Takes over (methods) |
|---|---|---|
| `LlmController` | `llmServer`, `llmClient`, `llmLock`, `llmError`, `llmBusy`, `llmPool` | `warmUpLlm`, `interpretPrompt`, `finishInterpret`, `buildLlmSystemPrompt`, `buildLlmSchema`, `sanitizeLlmSettings`, `describeLlmPatch`, `setLlmError`, `buildLlmStatus` |
| `PluginChainController` | `audio` (AudioEngine), `pluginWindows` | `loadVst3IntoSelectedTrack`, `showPluginUI`, `scanPlugins`, `loadInstrumentFromCatalog`, `addInsertFromCatalog`, `addMasterInsertFromCatalog`, `addSubmixInsertFromCatalog`, `removeSubmixSlot`, `setSubmixLevel`, `removeSlot`, `moveSlot`, `setSlotBypass`, `showSlotUI`, `setChannelRouting`, `buildChainState`, `slotWindowKey`, `closeTrackWindows` |
| `SynthPatchController` | `patchLibrary`, `patchRootPath`, `auditionGeneration` | `loadSynthPatch`, `saveSynthPatch`, `pushSynth`, `auditionLibraryPatch` |
| `CompositionController` | `engine`, `settings`, `composition`, `critique`, `sequence`, `arrangement`, `groove` | `regenerate`, `rebuildSequence`, `applySettingsPatch`, `randomize`, `previewChord`, `exportSketch`, `buildComposition`, `buildCritique`, `buildRoleControls`, `applyRoleParam`, `syncArrangementToMixer`, `buildSequenceSummary` |
| `ProgressionLibraryController` | `sampleLibrary`, `progressions`, `currentProgression`, `padPerform`, `padPerformMode`, `padPerformChordType`, `padPerformOctave` | `importProgression`, `exportProgression`, `setProgression`, `buildProgressions`, `setPadPerform*`, `addSampleFolder`, `removeSampleFolder`, `loadLibrarySample`, `buildSampleLibrary` |
| `DrumMachineController` | drum kit/pattern state currently on `MainComponent` (pads, patterns, kit file state) | every `*Drum*` method: `importDrumProgram`/`exportDrumProgram`, `triggerDrumPad`, `loadDrumSampleIntoPad`, `uploadDrumSample`, `setDrumPad`, `setDrumChannel`, `clearDrumPad`, `buildDrumPeaks`, `pushDrums`, `drumPlay`/`drumStop`/`drumRecord`, `toggleDrumStep`, `clearDrumPattern`, `setDrumSwing`, `setDrumPatternLength`, `exportDrumMidi`, `setDrumStep`, `selectDrumPattern`, `setDrumChain(Mode)`, `setDrumQuantize`, `editDrumSample`, `undoDrumEdit`, `resolveKitSamples`, `saveDrumKitFile`/`loadDrumKitFile`, `importDrumMidi`, `transportTick` |
| `HardwareInputController` | `midiMapper`, `selectedTrack`, `faderBank`, `knobBank`, `repeatClock`, `padMode`, `noteRepeat`, `fullLevel`, `sixteenLevel`, `noteRepeatDivision`, `selectedDrumPad`, `padHeld`, `lastPadVelocity`, `eraseMode` | `handleHardwarePad(Release)`, `handleFunction`, `repeatTick`, `setPadMode`, `setNoteRepeatDivision`, `applyTrackFader`, `applyKnob`, `setKnobBank`, `handleSwitch`, `handleTransport`, `selectTrack`, `buildMidiMap`, `applyMidiMapPatch`, `pushMidiMap` |
| `ProjectIoController` | `lastProjectFile`, `chooser` | `saveProject`, `loadProject`, `exportMidiFile`, `renderWavFile`, `exportMp3File`, `exportAacFile`, `importMpcProject`, `exportStems`, `exportSamples` |
| `RecourseBridge` | `recoursePool` | `recourseRequest` (this one is a ~5-line HTTP helper unrelated to everything else — extract it first as a warm-up, lowest risk) |
| `MainComponent` (survives, much smaller) | `webView`, `appProperties`, owns one instance of each controller above | `paint`, `resized`, `buildWebOptions`, `getWebResource`, `recourseRequest`-dispatch, `buildState`/`buildCatalog`/`buildTracks` (thin aggregators that call into the controllers), `pushState`/`pushTracks`/`pushLlmStatus`/`notify`, `timerCallback` |

**Sequencing, safest-first:**
1. `RecourseBridge` (trivial, no shared state, proves the pattern). DONE
   2026-09-20: `Source/app/RecourseBridge.{h,cpp}` owns the former
   `recoursePool` and `recourseRequest`; the bridge entry forwards to it.
   MSVC Debug build + `ctest` 4/4 green, no behaviour change.
2. `LlmController` (already nearly self-contained — its own member cluster,
   minimal cross-talk with the rest of the class). DONE 2026-09-20:
   `Source/app/LlmController.{h,cpp}` owns server/client/lock/error/busy/
   pool plus the pure prompt/schema/sanitise/describe helpers; the five
   MainComponent touchpoints (notify, buildState, pushLlmStatus,
   applySettingsPatch, regenerate) arrive via a Callbacks struct, shutdown
   order preserved via `shutdown()` from the destructor body, and the async
   SafePointer guard now watches the owner as a plain Component. MSVC Debug
   build + `ctest` 4/4 green, no behaviour change.
3. `SynthPatchController`, then `PluginChainController` (these two touch
   `audio`/track state that `DrumMachineController` and `CompositionController`
   also need — extract them before the bigger ones so the shared-access
   pattern, e.g. a `Track&` accessor, is settled early). `SynthPatchController`
   DONE 2026-09-20: `Source/app/SynthPatchController.{h,cpp}` owns
   patchLibrary/patchRootPath/auditionGeneration plus its own file chooser,
   holds an `AudioEngine*` for track access, and takes over the four patch
   methods plus the library/rescan/load/audition bridge entries (which now
   forward to it). One self-inflicted breakage on the way: removing the
   `PatchLibrary.h` include also dropped the adjacent `Progression.h` line,
   breaking `cs::Progression`/`std::vector` — caught by the MSVC build,
   fixed by restoring the include. MSVC Debug build + `ctest` 4/4 green,
   no behaviour change (async dialog/timer hops guarded on owner liveness,
   strictly safer than the unguarded originals).
   `PluginChainController` DONE 2026-09-20: `Source/app/PluginChainController.{h,cpp}`
   takes the instrument/insert/master/submix chain, routing, slot windows,
   `slotWindowKey`/`closeTrackWindows`, `buildChainState`, the plugin-scan
   progress stream and its own VST3 chooser, plus `PluginWindowManager`
   (closed via `shutdown()` from the destructor body). It follows the same
   settled `AudioEngine*` access pattern as SynthPatchController rather than
   moving the `audio` member itself -- that move would rewrite ~100 call
   sites across the not-yet-extracted drum/export/generate/hardware/file
   subsystems and is deferred until their controllers exist. MSVC Debug
   build + `ctest` green, no behaviour change.
4. `CompositionController` and `ProgressionLibraryController` together — the
   chord-progression upgrade work in Phase 2 lands inside
   `CompositionController`, so getting it isolated is a prerequisite, not
   just cleanup. Split into two steps (4a/4b) so each lands as its own
   compiler-verified change. `ProgressionLibraryController` DONE 2026-09-20:
   `Source/app/ProgressionLibraryController.{h,cpp}` owns the sample library,
   imported progressions, current-progression index and the pad-perform
   settings cluster, plus its own chooser; it followed the settled
   `AudioEngine*` pattern (drum sample loading) and exposes read accessors
   for the not-yet-extracted hardware pad handler. MSVC Debug build +
   `ctest` 5/5 green, no behaviour change. `CompositionController` DONE
   2026-09-20 (4b): `Source/app/CompositionController.{h,cpp}` owns the
   generator cluster (`chordEngine`, settings, composition, critique,
   sequence, arrangement, groove) and takes over `regenerate`,
   `rebuildSequence`, `applySettingsPatch`, `randomize`, `buildComposition`,
   `buildSequenceSummary`, `buildCritique`, `buildRoleControls`,
   `applyRoleParam` and `syncArrangementToMixer`; the remaining TUs reach the
   state through accessors (`comp.settings()` etc.). `previewChord`,
   `exportSketch` and `playPad` deliberately stayed on MainComponent -- they
   are playback/export routines bound to the WebView, the file chooser and
   the live-chord transport, not composition state. Two compile errors caught
   during the rename: a missed `sequence` read in `Files.cpp`, and
   `cs::buildSequence` needing the `music/Melody.h` include. MSVC Debug build
   + `ctest` 5/5 green, no behaviour change. `MainComponent::` method
   definitions are down from 127 to 74.
5. `DrumMachineController` (biggest single block — do it once the pattern is
   proven on smaller extractions). DONE 2026-09-20:
   `Source/app/DrumMachineController.{h,cpp}` owns the whole drum surface --
   program/pad/channel settings, the step sequencer, `.xpm` + `.mid` import and
   export, kit save/load, and `resolveKitSamples` -- operating on the
   `AudioEngine` supplied at construction and reading the sample library
   through `ProgressionLibraryController`'s `SampleLibrary*`. `pushDrums`,
   `buildDrums` and `buildDrumPeaks` became `push`/`state`/`peaks`; the
   `drumsChanged`/`drumStep` events, the state push and the pad-trigger
   bookkeeping (`selectedDrumPad`/`lastPadVelocity`, owned by the
   not-yet-extracted hardware code) come back through Callbacks, and the
   tempo reads go through a `tempo` callback into `CompositionController`.
   `MainComponent_Drums.cpp` was deleted (nothing left in it); the drum
   methods moved out of `Files.cpp`/`Library.cpp` too. One missed
   `pushDrums()` in `importMpcProject` was caught by the compiler. MSVC Debug
   build + `ctest` 5/5 green, no behaviour change. `MainComponent::` method
   definitions are down from 127 to 43.
6. `HardwareInputController`, `ProjectIoController` last (lowest coupling to
   Phase 2/3 work, no urgency). Both DONE 2026-09-20.
   `HardwareInputController` (`Source/app/HardwareInputController.{h,cpp}`)
   owns the MidiMapper, the performance state (track/banks/pad mode/note
   repeat/full level/16 levels/held pads/erase) and every `*Drum*`/pad/
   fader/knob/switch/transport handler plus the MIDI map; it installs its own
   mapper callbacks and reaches the generators through controller pointers.
   `ProjectIoController` (`Source/app/ProjectIoController.{h,cpp}`) owns the
   `.cstudio` project save/load, the MIDI/WAV/MP3/AAC exports, the stem-set and
   sample-kit exports, MPC project import, *and* the export worker pool +
   busy flag behind `runExportJob`; `MainComponent` keeps only
   `previewChord`/`exportSketch` (and their chooser). Three TUs were fully
   absorbed and deleted (`MainComponent_Drums/Hardware/Files/Library`), and the
   `MainComponent_TU` set is now Bridge/Generate/Plugins/Export/State.
   MSVC Debug build + `ctest` 5/5 green, no behaviour change.
   `MainComponent::` method definitions have gone 127 -> 17; the 4,852-line
   file is now a 249-line constructor/destructor plus `MainComponent_Bridge`,
   `_Generate`, `_Plugins`, `_Export`, `_State` (40-650 lines each).

**Rule for every step:** extract one controller, get the app building, smoke
test that subsystem by hand (or via `ChordDrumTests`/`ChordTheoryTests` where
applicable), commit. Never batch two controller extractions into one commit —
if something breaks, you want `git bisect` to point at one class.

The `recourseRequest`/JSON-RPC dispatch table itself (`recourseRequest`'s
caller — the native-function registration in `buildWebOptions`) should become
a small routing table (`std::map<juce::String, std::function<...>>` or
similar) so adding a new bridge call doesn't mean adding another branch to a
monolithic dispatcher. Worth doing at the same time as step 1. DONE
2026-09-20 (after the controller work rather than with step 1; see the status
note above).

### 1b. webui hygiene

- Add ESLint + `@typescript-eslint` (currently nothing lints 11.4k lines of
  TS/React). Wire `npm run lint` into whatever CI gets added.
- Add Vitest for the pure logic (start with `src/lib/bridge.ts` and
  `src/lib/mock.ts` — the mock/type-drift bug this audit found is exactly what
  a snapshot test on `mockState` against the `AppState` type would have
  caught in CI instead of at build time).
- `src/data/tokenToChord.ts` is 4,148 lines — confirm whether it's
  hand-maintained or generated from `data/scales.csv` / a script. If
  hand-maintained, it's a correctness risk; if generated, document the
  generation step (README or a comment banner) so nobody hand-edits it.

**Status (verified 2026-09-18):** ESLint and Vitest are declared in
`webui/package.json`; `npm install` restored them, and `npm run lint`
(0 errors, 5 warnings) and `npm test` (8 tests) now pass. A webui CI workflow
was added at `.github/workflows/ci.yml`; a C++ CI job still needs a JUCE-free
object target. `tokenToChord.ts` is still unreviewed.

### 1c. Exception safety around I/O boundaries

Status 2026-09-20: DONE for the three listed boundaries.
1. `LlamaClient::interpret` — already guarded: both `juce::JSON::parse` calls
   (server response and model JSON) are wrapped, degrading to a
   `result.error`.
2. `PluginHost::instantiateAsync` — the launch and the `done` continuation are
   now wrapped, so a throwing continuation can't unwind into JUCE's message
   loop. Note the limit: JUCE's own `createPluginInstance` runs inside a posted
   message, so a throw raised *inside* a third-party plugin's constructor there
   still can't be caught from here without replacing the async API; the
   AudioEngine state-restore path (the untrusted-blob hand-off to plugin code)
   is guarded separately in `AudioEngine.cpp`.
3. Project load/save and `.xpm`/`.progression` parsing — `loadProject`,
   `saveProject`, `importMpcProject` (ProjectIoController) and `importProgram`,
   `loadKitFile` (DrumMachineController) and `importProgression`
   (ProgressionLibraryController) all wrap the parse/load in `catch`, surfacing
   a failure message instead of propagating.

### 1d. Since this is going open source

- DONE 2026-09-20: the repo root had an MIT `LICENSE` (belonging to a different
  project, "Axiom"); replaced with the verbatim GPL-3.0-or-later text. README,
  CONTRIBUTING and ROADMAP now all name GPL-3.0-or-later explicitly.
- DONE 2026-09-20: `README.md` covers what ChordStudio is, the JUCE + WebView2 +
  React architecture, build instructions (`JUCE_DIR`, npm build, `cmake`),
  testing, and a pointer to `ROADMAP-1.0.md`.
- DONE 2026-09-20: `.github/workflows/ci.yml` runs the webui typecheck + lint +
  vitest + coverage, the pure-C++ core under TSan/ASan/UBSan, and a Windows
  JUCE build with `ctest` + `pluginval`.

---

## Phase 2 — Chord progression system upgrade

The theory core is genuinely strong already — this isn't a rewrite. Verified
directly (read `Harmony.cpp`, `ChordEngine.cpp`, `Reharm.cpp`, `Voicing.cpp` in
full, ran `TheoryTests`): real functional-harmony modeling (five harmonic
functions, secondary dominants, tritone subs, modal interchange, scale-aware
node derivation for arbitrary scales, not just major/minor), 13 style
profiles with weighted blending, 8 song-form archetypes, voice-leading-aware
voicing selection, and 12 reharmonization strategies including negative
harmony and ii-V expansion. It produces stylistically distinct, musically
coherent output today.

### 2a. Expansion reharmonizations were discarded — DONE

`ChordEngine::generate` built `bars`/`beats` 1:1 with the chord sequence and
threw away any reharmonization whose length changed. Measured (not reasoned)
effect on the shipped product:

- `ChromaticApproach` — always expanded, so always discarded.
- `IiVExpansion` — always changed length, so always discarded.
- `DiatonicPassing` — expanded only when it actually inserted, so it was
  discarded in exactly the cases where it did something, and survived only
  when it was a no-op.
- `DiminishedPassing` — never inserted anything under any input, for a second
  and unrelated reason: it looked up a `dim7` quality, and the functional node
  set contains no `dim7` at all (`vii` appears only as `dim` and `m7b5`), so
  the lookup could not succeed.
- `SecondaryDominant` — **fine.** It consumes two slots and emits two, so it
  was always length-preserving. An earlier revision of this document listed it
  among the broken ones; that was wrong, and measuring is what caught it.

Fixed: `reharmonizeMapped()` returns each chord tagged with the input slot it
occupies and whether the strategy inserted it, and `applyReharm()` subdivides
each origin slot's beats accordingly. Where a slot is too coarse to hold its
group at distinct integer beats, inserted chords are dropped from the back
until it fits — every origin keeps exactly one primary chord, so a tight grid
degrades the reharmonization instead of discarding it. `DiminishedPassing`
now builds its passing dim7 inline, as `ChromaticApproach` already did.

Tests cover the slot-mapping invariants, both conditional strategies on inputs
that meet their conditions, and an end-to-end assertion that the engine's
output actually grows — the previous suite tested `reharmonize()` in isolation,
which is precisely why it never caught that `generate()` dropped the result.

### 2b. Per-section reharmonization — DONE

Right now a reharm strategy applies uniformly to an entire section's chord
sequence in one pass. Real arrangements often reharmonize only the last
phrase (e.g., tritone sub just on the turnaround) or escalate reharm
intensity toward a bridge. Once 2a's bar-remap machinery exists, extend
`EngineSettings` to allow a reharm strategy (or none) per `SectionRole`,
falling back to the current single global setting for compatibility.

### 2c. Voice-leading cost: exact matching — DONE

`Voicing::voiceLeadingCost` (`Voicing.cpp`) pairs each note in the previous
voicing with the nearest *unclaimed* note in the next voicing, greedily, in
input order. That's not globally optimal (a classic assignment problem) and
it silently pads mismatched voice counts by duplicating `.back()`, which
skews the cost for voicings like `Rootless` that legitimately have fewer
notes than `Close`. Replace with a proper minimum-cost bipartite matching
(Hungarian algorithm, or given the voice counts here are always ≤ 6-7, even
a brute-force permutation search is fast enough) and handle unequal voice
counts explicitly (cost = 0 for an added/dropped voice, not "clone the last
note").

### 2d. Pad-performance chord-type/octave — DONE

`padPerformChordType`/`padPerformOctave` are fully wired on the C++ side
(`MainComponent.h` members, `setPadPerformChordType`/`setPadPerformOctave`
implemented in `MainComponent.cpp:3211-3222`) but have zero presence in
`webui/src/lib/bridge.ts` and no UI control — this audit found the type
declaration and the mock-state gap it caused, but the feature itself was
already backend-complete. This is a webui-only task: add
`setPadPerformChordType`/`setPadPerformOctave` calls to `bridge.ts` (mirroring
the existing `setPadPerformMode` pattern) and a control in `DrumsPanel.tsx`
next to the existing pad-perform toggle.

### 2e. Generation lookahead — DONE

`chooseNext` (`ChordEngine.cpp`) is a first-order Markov walk: it only looks
at the current chord's harmonic function to weight the next one. It has no
phrase-level planning — no explicit avoidance of "same root three times in
five chords" beyond what falls out of the transition weights, no melodic
pedal-point support, no planned arrival points independent of the
end-of-section cadence enforcement. A 2-3 step lookahead (score short
candidate continuations, not just the immediate transition) would make
longer sections feel more composed and less like a random walk that happens
to end well. Lower priority than 2a-2d; worth prototyping after those land
and get feedback on actual generated output.

### 2f. Style/writer authoring — DONE

`StyleProfile`/`WriterProfile` are hardcoded C++ tables (`styleProfiles()` in
`Harmony.cpp`, `writerProfiles()` in `SongForm.cpp`). Given this is now open
source, letting users define new styles/writers via a data file (JSON, next
to the existing `data/scales.csv` CSV-loading precedent in `Scale.cpp`)
without a rebuild would be a natural community-contribution surface. Lower
priority — flag for after 2a-2d are stable and real usage shows which knobs
people actually want to tweak.

### Phase 2 status

All six items landed, verified by building and running the pure-C++ theory core
with g++ (no JUCE needed). Test suite went 193 -> 342 checks, 0 failures.

Measured results worth keeping:

- 2c: the new voice-leading DP matched an exhaustive optimum on all 4,000
  random voicing pairs tested, and beat the old greedy in 3,938 of them.
- 2e: the targeted repetition case (same root, different chord) fell 241 -> 39
  across 240 compositions, while deliberately held chords stayed at 960 —
  the heuristics discriminate rather than just suppressing repetition.

Not verified here, and still needs a Windows build: the `MainComponent.cpp`
change wiring `styles.csv`/`writers.csv` into startup (2f). It mirrors the
existing `scales.csv` loader exactly, but nothing in this environment can
compile JUCE.

---

## Phase 3 — VST3 plugin suite (mixing)

Scope: **mixing/effect plugins**, not instruments — ChordStudio already hosts
third-party instruments and effects via `PluginHost`/`PluginSlot`
(in-process, VST3 only); this phase is ChordStudio *producing* its own VST3
effect plugins other DAWs can load, standalone from the ChordStudio app.

### 3a. Project structure

Nothing in the current `CMakeLists.txt` builds a `juce_add_plugin` target —
every existing target is a GUI/console app. Add a sibling directory, e.g.
`plugins/`, with its own CMake wiring:
```
plugins/
  CMakeLists.txt          # add_subdirectory for each plugin below
  LoudnessMeter/
    CMakeLists.txt        # juce_add_plugin(... FORMATS VST3 ...)
    Source/PluginProcessor.{h,cpp}
    Source/PluginEditor.{h,cpp}
```
included from the root `CMakeLists.txt` via `add_subdirectory(plugins)`,
gated behind an option (`CHORDSTUDIO_BUILD_PLUGINS`, default ON) so the main
app build isn't forced to also build the plugin suite. Each plugin is its own
`juce_add_plugin` target — don't build them as one multi-plugin binary.

### 3b. First plugin: ship what already exists and is tested

`Source/audio/Loudness.cpp` implements ITU-R BS.1770 LUFS loudness metering
and is already exercised (used for the `-20 dBFS -> -20.037 LUFS` check this
audit's test run printed). A **Loudness/LUFS meter VST3** is the lowest-risk
first plugin: the DSP is already written and validated, so the plugin work
is scoping a `juce::AudioProcessor` wrapper and a metering UI around code
that isn't new. This is the recommended first target — it proves the whole
plugins/ pipeline (CMake, packaging, DAW-loading, validation) against DSP
that's already correct, before building anything new.

### 3c. Beyond the meter — needs your input

The codebase doesn't currently have mixing DSP beyond loudness metering and
the `signalsmith-stretch` time-stretch library (used for sampler
pitch/time manipulation, not mixing). A "mixing suite" beyond the meter means
new DSP: candidates would be an EQ, a compressor/limiter, and a
saturation/tape-style plugin, each a separate VST3 target under `plugins/`.
**Which of these, and in what order, is a product decision this plan
shouldn't guess at** — flag for a follow-up conversation once Phase 1/2a-2d
are underway: what's the actual use case (mixing ChordStudio's own output
before export, or general-purpose plugins for any DAW?), and does the JUCE
`juce_dsp` module's existing building blocks (already a dependency —
`juce::juce_dsp` is linked into `ChordStudio` today) cover enough of the DSP
to keep this from being a from-scratch signal-processing project.

### 3d. Packaging/testing

- Each plugin target should get a `pluginval` pass (the industry-standard
  JUCE plugin validator) in CI once CI exists (Phase 1d) — this is the
  MPC/FL-Studio-level bar: a plugin that fails basic host-compatibility
  validation isn't shippable regardless of DSP quality.
- Installer/signing is out of scope for this plan until there's at least one
  working, validated plugin to package.

---

## Open questions to resolve before/during Phase 3

1. Confirm the mixing-plugin list beyond the LUFS meter (EQ/compressor/
   limiter/saturation/other) and priority order.
2. Confirm whether Phase 3 plugins should share any code with the main
   `chord_theory`/`ChordStudio` targets (e.g., could a future plugin expose
   the chord engine as a MIDI effect?) or stay fully independent — affects
   whether `plugins/` links against `chord_theory` or is fully standalone.
