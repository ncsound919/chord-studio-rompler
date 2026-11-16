# Changelog

All notable changes to ChordStudio are documented here.
Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Versioning: [Semantic Versioning](https://semver.org/spec/v2.0.0.html); the
version lives in `CMakeLists.txt` and `webui/package.json` (kept in sync by the
`meta` CI job).

## Plugin suite integration + release gate (2026-10-12)
- **New integration gate `chord_host_plugins`** (`Source/tools/HostPluginTests.cpp`): loads the built plugin suite through the real hosting stack (PluginHost / AudioEngine) — instantiate, `processBlock`, state round-trip, then renders the arrangement through each effect as a master insert and checks audio flows. Set `CHORDSTUDIO_PLUGIN_DIR` to a folder of built VST3 bundles; `CHORDSTUDIO_REQUIRE_PLUGINS=1` makes a missing fixture fail rather than skip.
- **Plugin suite**: Aero Amp, Mixology and Supa Level now build from source into VST3s alongside Rompler (previously non-buildable or absent). `scripts/build-plugin-suite.ps1` builds and stages all four into `plugins/audit/vst3`.
- **Mixology** speaks ChordStudio's real mixing contract: it emits a `chordstudio.overlay-session/v1` document (applied via `automixApplySession`) naming the real Overlay FX plugins and parameter ids, instead of invented JSON-RPC.
- Supa Level reports its 1792-sample latency to the host; verified end to end by the gate.

## Removed
- Chord FX (`plugins/chord-fx`) removed: it never contained a plugin, only filter headers and DSP tests. Its CI steps are gone too. The shipped plugins are Rompler and the six Overlay FX.

## Recording / sequencing sweep (2026-10-07)
- Stop while recording now keeps the take (it was dropped and leaked into the next one); song-end while recording does too.
- Notes still held when recording stops are closed at the playhead, not lost; notes held across a loop wrap end at the loop end.
- MIDI takes are dated against output latency (they landed late by that amount) and inside the loop.
- Recorded takes are undoable and mark the project dirty (autosave).
- Transport note queue per track 256 -> 2048, and a note-on is never queued without room for its note-off (no stuck notes on dense/long parts).
- Held-note table is now lock-protected (MIDI thread vs message thread).

## [0.4.0] - not yet released

Everything below this line accumulated since the 0.3.0 section and has never
shipped: **no `v0.3.0` tag was ever pushed** (`git tag` is empty), so the
0.3.0 entry below describes work that was never released either. The version has
been moved to 0.4.0 so that tagging `v0.4.0` cannot label all of this as
already-released 0.3.0.

### Added
- Overlay FX (Channel Strip, Modulator, Lo-Fi, Master, Reverb, Delay) is now part of this repository under `plugins/overlay-fx`, built and pluginval-checked in CI and the release workflow, and installed by the installer's VST3 task together with the Rompler. `scripts/verify-plugins.ps1` builds all seven plugins and rejects stale binaries.
- Sampler: layer loop controls in the Program deck's Mapping page (Loop on/off, Forward/Ping-pong, loop start/end, crossfade). `setDrumPad` now accepts `sampleStart`/`sampleEnd`/`loop*` and reports them; `sliceStart`/`sliceEnd` now set the playable region (they were stored but never reached playback).
- Loading a file over a pad longer than the 10-minute sample cap now says so instead of silently loading only the start.
- CS-6 synth voice controls, on both engines: unison (1–4 voices per key, up to ±50 cents detune), stereo spread (spreads the stack, or pans by key with one voice), and a patch trim (`volume`, 80 = 0 dB, 0.4 dB/step). CS-6 also gets glide (from the nearest recently struck key). The fields are appended to the `.cspatch`/project patch text; older patches load with the defaults and render exactly as before. New "Voice · Unison · Output" panel in the Synth tab.
- Factory CS-6 bank loudness trims, measured (loudest 30 ms RMS of C4 at velocity 0.8 brought to about -22 dBFS): 21 of 26 patches now sit within 2 dB, down from a 26 dB spread. ACID BASS, CLAV, MARIMBA, KOTO and SPACE hit the +7.6 dB cap and stay quiet; their envelopes need sound-design work by ear.
- CS-6 tests: per-carrier tuning across all 16 algorithms (worst 0.0001 cents), saw aliasing at A7 (-47.7 dB), volume, unison, spread, glide, voice-block round trip and legacy load, and a factory-loudness guard (theory suite 610 → 627 checks).
- Rompler tests measure pitch error in cents (stretch: +0.17 cents at +0 st, +8.6 cents at +12 st).
- The native-function route vocabulary is now **generated** from the C++
  routing table (`webui/scripts/gen-native-routes.mjs` →
  `webui/src/lib/nativeRoutes.generated.ts`). `bridge.ts`'s `call(name)` is typed
  against the generated union, so a call to a route the host does not register
  is a compile error; CI runs `npm run check:routes` to fail on drift. Adding a
  route is now one row in the C++ table plus its typed wrapper.
- `AudioEngine::onProjectLoadIssues`: a project that references a plugin which
  is not installed (or whose instance fails to construct) still loads, but the
  missing slots are now reported to the user instead of being silently dropped —
  so saving after a partial load cannot quietly lose a plugin. A load
  generation guard also drops an in-flight plugin restore when a second project
  is opened before the first finished loading.
- `PluginSlot` stamps its saved state with a host-side envelope version and
  refuses an envelope from a newer build instead of feeding an unknown blob to
  an older plugin.
- `ErrorBoundary` in the shared Console UI: a render error in a plugin panel's
  display or controls, or in a web UI workspace, now shows a recoverable message
  instead of blanking the whole window. Plugin panels isolate the display from
  the controls, so a crashing visualizer leaves the knobs usable.
- Chord FX DSP tests now run in the core CI job (plain, TSan, ASan/UBSan).
- MPC-parity sequencing: 960-PPQ sample-exact step scheduling; Time Correct grids
  (1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T); MPC swing (50-75 % on a 1/8 or 1/16
  grid); per-step Shift Timing (nudge); patterns up to 128 steps; chains switch
  on the exact sample; fractional tempo everywhere.
- Note repeat on the audio clock (locked to the bar and swing), including 1/32T;
  16 Levels on velocity, tune, filter, layer, attack or decay.
- Every MPC pad parameter is now rendered: pitch envelope, velocity modulation,
  LFO, per-hit randomization, start offset, key tracking, simult and mute
  targets, mono glide, sends to submix 1/2. The drums panel exposes them.
- Chop modes: Threshold (onset detection), Regions, BPM and Manual.
- Project format v2: `.cstudio` stores the song (settings, chords, arrangement,
  groove) and the drum kit. Unsaved-changes prompt on quit, autosave every
  minute, and crash recovery (Restore / Discard).
- Drums stem in stem export.
- Test suites: `MpcParityTests` (drums), `MusicalAcceptanceTests` (theory) and
  `ProjectAcceptanceTests` (export alignment, stems, atomic write, song
  round-trip).
- Out-of-process VST3 plugin hosting UI, the internal CS-6 FM synth, a drum
  machine, and MIDI/WAV/MP3/AAC/stem/sample-kit exports.
- Local-LLM prompt-to-settings integration (optional; bring your own model).
- Chord-progression engine: functional harmony, 13 style profiles, 8 song-form
  archetypes, voice-leading-aware voicing, 12 reharmonization strategies.
- `ChordProjectTests` suite (project round-trip / reject-forward, `.progression`
  parsing) and a bounded offline-render soak.
- Windows installer (Inno Setup) built by the `Release` workflow, plus a
  heartbeat-monitored out-of-process scanner.
- MPC-style arpeggiator core (`Source/music/ArpPattern`, `ArpEngine`): the
  classic Up/Down/Incl/Excl/Rand/Order/Chord types, 1-4 octave span, variation,
  pattern length, 1/4-1/16T divisions, gate, swing, accent/normal probabilities
  and Reset/Add sustain-latch. Wired into the generated Synth/Lead arp modes;
  the recorded MIDI-clip pattern bank is phase 2.
- Pad Perform parity with MPC: the six type modes (Chromatic, Notes, Chords,
  Chromatic Chords, Progressions, Custom), base note / scale / start octave /
  bank behaviour / velocity / chromatic-chord quality, and MPC-style
  `Pad Perform Settings.xml` persistence (`Source/music/PadPerform*`).
- Durable `ChordStudioScanResult.xml` recording each scan's state and plugins,
  with explicit `Ok` / `Crashed` / `Timeout` / `Fail` states; `ChordScannerTests`
  covers the coordinator/worker IPC and the result file.
- Scale resolution for `.progression` imports (`resolveScaleId`,
  `noteNameToPitchClass`).
- Convert To Progression: import a Standard MIDI File and auto-detect its key and
  chords (`Source/chords/ChordDetector`, `Source/music/MidiChordImport`, the
  **Detect MIDI** button in the Pad Perform panel). Covered by pure detector
  tests and a real `juce::MidiFile` round-trip test.
- MPC-parity drum program model: **128 pads** (8 banks x 16) instead of 64, a
  per-pad filter (LP2/LP4/BP/HP/band-reject state-variable renderer), a 4-segment
  amp ADSR (attack/decay/sustain/release), `V>START` velocity-to-sample-start,
  and MPC-faithful `.xpm` read/write (slice-region fallback, filter/envelope/warp/
  randomization passthrough, `<Instrument number>` attributes, per-pad
  `AudioRoute`). `.csk` kits are now version 2 with the new fields; v1 kits load
  unchanged.
- **Chop to pads** (MPC Chop Mode): amplitude-threshold slicing
  (`Source/audio/SampleChopper.*`) detects transients, snaps slice starts to zero
  crossings, and assigns each slice to a pad non-destructively (pads reference
  slice regions of the shared sample). Wired as **Detect / Assign to pads** in
  the Drums panel. The filter, amp envelope and chop controls are surfaced in
  the pad editor.

### Changed
- Drum sequencer fixes: live-recorded hits are placed where they were heard (output latency and the MIDI→UI hop compensated; hardware hits are timestamped on the MIDI thread) instead of up to a buffer-plus-latency late; a hit quantized forward no longer plays twice on the same pass; Record quantize gains Off (Time Correct off, timing kept as step nudge); each record pass is one undo step (undo used to also roll back the edit before the take); recording goes into the playing pattern in chain mode; recorded hits refresh the step grid. Hits in a block are handled in time order, so a later-queued hit due earlier can no longer choke one due later. Picking a pattern while playing waits for the end of the current one; leaving chain mode plays the selected pattern again. MIDI import keeps hits past bar 1 (all but the first 16 steps were dropped) and keeps off-grid timing as nudge. The step grid's beat shading follows the Time Correct grid. Drum suite 345 → 354 checks.
- Drum sequencer additions: 16 Levels / per-step locks (tune, filter cutoff, layer, attack, decay) are now recorded with the hit and replayed by the sequencer, and saved in `.csk`; Gate-mode pads release at a per-step gate length (new step editor: right-click or shift-click a step for Shift timing and Gate length); note repeat hits are recorded while recording and the UI note-repeat key holds/releases through `holdDrumRepeat`/`releaseDrumRepeat`; pad release is sent to the engine. Pattern length is whole bars (non-bar lengths drifted against the beat), and changing the step grid re-maps hits to the nearest step of the new grid, keeping timing as nudge and the bar count. Channel-10 MIDI notes now trigger the pad whose Pad note matches (previously only the hardware 36+i map); MIDI-thread hits are placed by arrival time inside the block instead of the block start. Hardware pads can reach pads 65-128 (`setHardwarePadPage`, follows the UI bank); holding Erase + a pad while playing erases the steps as they pass, stopped it clears the row. Swing grid division, per-step nudge and Record quantize (saved in `.csk`) are exposed in the UI. Drum suite 354 -> 366 checks; not yet built or run on Windows, not tested by ear.
- Drum sequencer: per-step Chance (probability 0-100%) and Ratchet (1-8 hits across the step; each gets its own gate on Gate pads), set in the step editor (right-click a step) and saved in `.csk`. Chance is rolled once per pattern pass from a hash of pass/pattern/pad/step, so a bounce renders the same every time. A hit recorded over a step resets both. Drum MIDI export now writes ratchet hits, per-step note length and skips muted rows (chance-based steps export as if they fired). Aftertouch on the drum channel (10) sets the velocity of a held note repeat: polyphonic aftertouch per pad, channel pressure for all held pads (a mapped hardware controller's aftertouch is not wired). Drum suite 366 -> 387 checks; UI tests (vitest) not run.
- Timeline foundation (phase 1): `Source/music/Timeline.{h,cpp}` holds user-owned MIDI clips on any of the 16 mixer channels (plus drum-clip data, not yet played) on the transport's beat clock, compiled into the sequence the transport, bounce and exports already use. Live-recorded takes now become clips instead of events in the generated sequence, so they survive a regenerate and are saved with the project (optional `<timeline>` element, no format bump). Fixed arrangement recording clamping every channel above 2 onto track 2. No UI, no drum/audio clips, no automation yet. Theory suite 630 -> 649; the app build and Journey tests were not run.
- Timeline tab (phase 2): 16 lanes on the transport's beat clock with a ruler (click to locate), playhead, zoom and snap; clips can be created (double-click a lane), moved, resized, muted, re-channelled, deleted and edited in a piano roll, with undo/redo; the chord engine's own notes show read-only underneath. New routes `getTimeline`, `add/move/resize/deleteTimelineClip`, `setTimelineClipChannel/Muted`, `add/removeTimelineNote`, `undo/redoTimeline`. Every edit republishes the song to the audio engine, so changes are heard during playback (previously the song was only sent at play/record). The vitest suites for the new view were written but not run (no usable node_modules in the build VM); tsc and eslint pass.
- Timeline phase 2 leftovers: drag on the ruler's loop strip sets the loop range (click clears it); lane name button arms that channel for recording; piano roll notes can be moved, resized and given a velocity; clips can be duplicated and split at the playhead; regenerating the chord part while playing now republishes the song. New routes `updateTimelineNote`, `duplicate/splitTimelineClip`, `addTimelineDrumClip`, `setTimelineDrumPattern`.
- Timeline phase 3 (drums): drum-pattern clips on a Drums lane now drive the DrumEngine (pattern switches at clip edges, phase follows song position, loop wrap) in live playback and in offline bounce; the drum pattern otherwise free-runs as before when no drum clip exists. Fixed notes being dropped at each loop start when the loop wrapped inside one audio buffer. Theory suite 649 -> 661, drum suite 391. The app build, Journey tests and vitest were not run; timeline-driven drums are tested at the DrumEngine level, not through the real AudioEngine.
- Timeline phase 4 (audio clips): an audio file can be placed on any channel lane ("Add audio" puts it on the armed channel at the playhead). It plays at the file's own speed, resampled band-limited to the device rate, and is mixed into that channel ahead of its inserts, so it gets the channel's plugins, fader, sends and stems; live playback, loop wrap and offline bounce use the same renderer. Clips move, resize, trim from the left (the file offset follows), split, duplicate, mute, change channel, and have gain and fade in/out; lanes draw the waveform. Clips store the file's absolute path in the project (`A` lines in `<timeline>`); a missing file loads as a silent clip with a warning, and network (UNC) paths are never opened. New `Source/audio/AudioClipPlayer.{h,cpp}`; routes `addTimelineAudioClip`, `setTimelineAudioClip`, `trimTimelineAudioStart`, `getTimelineAudioPeaks`. Not done: no warp/time-stretch (a tempo change moves the clip but the audio keeps its speed), no audio recording onto the timeline, no drag-and-drop of files onto lanes, files are referenced not copied into the project, whole files are decoded into RAM (10-minute cap), and stopping the transport cuts clip audio without a fade. Theory suite 661 -> 673, drum suite 391 -> 399. App build, Journey tests and vitest not run.
- Timeline audio, round 2: clips stream from disk (`Source/audio/ClipStreamer.{h,cpp}`: 32k-frame chunks in a fixed ~85 MB pool, loaded ~4 s ahead of the playhead and at the loop start on a background thread, freed against the render clock; no length cap, nothing decoded on the message thread; an unloaded chunk plays silence and is counted). Warp per clip: Off / Repitch (follows tempo, pitch moves) / Stretch (follows tempo, pitch kept; new clips default to Stretch at the tempo they were added at). Stretch plays a Signalsmith render cached on disk (`Source/audio/StretchCache.{h,cpp}`, keyed by file content, 8 GB LRU); until it lands the clip repitches, and an export renders it synchronously. Audio recording onto the timeline: "Rec audio" + input select arms it, transport Rec writes a 32-bit float WAV via a threaded writer into the project's Recordings folder; the take becomes clips on the armed channel (one per loop pass, earlier passes muted), shifted by the device's reported in+out latency. Files dropped on a lane are copied into the project's Audio folder (chunked upload) and placed at the drop point. Saving a project copies every outside audio file into `<project>_[ProjectData]/Audio` and stores paths relative to the project; loading resolves them inside the project folder only. Clip audio now fades (~5 ms) on stop, start and locate, and ~1.3 ms either side of a loop wrap. Theory 673 -> 681, drum 399 -> 407. Not verified: app build, Windows WebView file drop, real device recording/latency, CPU/disk under many clips.
- Sampler fixes: a loop with loopStart after the sample start now plays its head once before looping (it jumped straight into the loop and skipped the attack, which broke MPC programs with sustain loops). Loading, uploading or recording into a pad resets its region, slice, loop points and offset (a new kick on a chopped pad used to play only the old slice's range of the new file); Trim/Stretch/Reverse remap them with the audio. An edited sample no longer claims its source file, so a kit save writes the edit instead of pointing at the unedited WAV (edits were lost on reload), and a WAV another pad still reads is never overwritten. Chopped slices sharing one sample are saved as one WAV and reload as one decode (they were written and loaded once per pad). Manual chop with >128 markers keeps the start of the sample; a leading sliver merges forward. Kit samples and takes that peak above 0 dBFS are written as 32-bit float WAV instead of clipping. Drum tests use a per-run temp folder (overlapping runs failed spuriously). Drum suite 336 → 345 checks.
- CS-6 synth CPU: muted operators skip their oscillator, and the 2x decimation FIR now runs once per output channel on the voice sum instead of once per voice. 32 voices of E.PIANO went from 105% to 45% of realtime on the (slow) Linux test VM; not yet measured on Windows.
- CS-6 synth output is now true stereo when a patch uses spread (it was mono copied to both channels for the FM engine); with spread 0 both channels stay identical. A patch published just before a note-on now applies to that note instead of from the next block.
- The plugin scan no longer rebuilds and re-serialises the whole plugin
  catalogue on every progress event (one per scanned file). The catalogue now
  rides only on the final event; the UI keeps its previous list and polls on a
  2 s timer, so it still fills in live.
- `AudioEngine::renderGraph` (a single ~350-line function) is split into named
  phases — `renderGraphSources`, `renderGraphDrums`,
  `renderGraphChannelInserts`, `renderGraphDuckAndRoute`,
  `renderGraphSubmixes` — over one shared `GraphLatency` snapshot. Latency math
  is no longer duplicated between the render and `masterLatencySamples()`.
  Behaviour is unchanged (the determinism/soak and journey suites cover it).
- The out-of-process scanner's coordinator→worker request is XML rather than
  newline-separated text, so a plugin path containing a newline (or a tab)
  survives the round-trip instead of splitting into bogus entries.
- `MainComponent` (4,852 lines) split into nine responsibility-based
  controllers under `Source/app/`; the WebView bridge is a routing table.
- Project format is versioned and reject-forwards newer files; `.xpm`/`.csk`
  parsing is size-capped and clamped.
- Out-of-process scanning uses `juce::ChildProcessCoordinator`/`Worker`
  (message IPC + heartbeat) instead of a stdout protocol and bespoke watchdog;
  the scanner declares per-monitor DPI awareness.
- `.progression` import accepts MPC's misspelled `progession` key (three of
  MPC's factory files use it) and exposes the derived scale id, root pitch class
  and chord role.

### Fixed
- `PluginHost`'s plugin catalogue (`KnownPluginList`) is now guarded by a lock:
  the plugin scan mutates it on a worker thread while the message thread reads
  it (`catalogToVar`, `findByID`), which was a data race.
- Track gain and pan are ramped across the block instead of stepped at the block
  boundary, so automating a fader or muting no longer clicks. The first block
  after `prepare()` is applied exactly, so a static mix is byte-identical.
- `PluginSlot::processEffect`/`processInstrument` no longer grow their scratch
  buffer on the audio thread if a bus layout or block size changes without a
  `prepare()`: the slot bypasses for that block instead of allocating under a
  hard deadline. `Track::renderSourceBuses` asserts the same prepared-capacity
  contract.
- Native calls pending on a replaced WebView backend are rejected immediately
  and the completion listener rebinds, instead of hanging until the timeout.
- Host events with a malformed payload are dropped and logged at the bridge
  rather than reaching UI components that would throw on them.
- Master panel readouts update from a 10 Hz interval, not a per-frame loop.
- Sampler digit shortcuts no longer fire while typing in a contentEditable field.
- A missing plugin-scanner executable now reports the loss of crash isolation to
  the user instead of only the debug log.
- Exports now play the drums from bar 1 at the song tempo, stop them at the
  song end, and align them with plugin-delayed tracks; the export file is
  written atomically and a failed render leaves the previous file untouched.
- Drum sampler: band-limited (windowed-sinc, mip-mapped) resampling instead of
  linear interpolation; constant-power pan for mono pads; choke fades instead of
  clicks; time-stretch output is sample-aligned.
- Harmony: the bass plays the chord root (or slash bass) on the downbeat;
  secondary dominants and tritone subs always resolve; section endings vary
  (cadence, half cadence, turnaround); flat-degree roman numerals; voicings use
  inversions; chord symbols parse the full model vocabulary.
- FM synth: no click on retrigger or voice steal; a 96-tap decimator.
- Hardware MIDI map edits are lock-protected against the MIDI thread; pads hit
  from hardware reach the drum engine without waiting for the message thread.
- The Recourse bridge validates methods and paths; the dev-server URL is honoured
  only in debug builds and only for localhost.
- Range-slider focus ring; keyboard chord audition; unhandled bridge-promise
  rejections; a hung plugin no longer stalls a scan.
- Drum pads preserve MPC's four velocity layers. `.xpm` import previously read
  only the first `<Layer>` and silently discarded layers 2–4. Each layer now
  holds its own decoded sample, plays the layer whose `VelStart..VelEnd` window
  matches the hit (`drumLayerForVelocity`), round-trips its sample path through
  `.xpm` and `.csk`, and is editable per layer in the Drums tab (active, level,
  pan, fine tune, velocity window, sample load, sample edit).
- The out-of-process scanner no longer raises a Windows Error Reporting
  "stopped working" dialog when a plugin crashes it (an expected, isolated
  crash). The scanner process suppresses the WER and abort UI, so the host can
  detect the dropped connection and blacklist the file silently.
- `ChordDrumTests` no longer risks a stack overflow: the ~290 KB `DrumEngine` is
  built on the heap instead of the 1 MB test-thread stack (the crash WER recorded
  as `c00000fd`).

## [0.3.0] - 2026-09-20 (never tagged or released)

First tagged snapshot of the above. See `ROADMAP.md` (audit-era phases 0-2) and
`ROADMAP-1.0.md` (the plan to a finished 1.0).
