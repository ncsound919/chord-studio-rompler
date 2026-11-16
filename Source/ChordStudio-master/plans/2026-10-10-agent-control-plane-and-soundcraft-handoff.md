# ChordStudio — Agent Control Plane, SoundCraft Hand-off, and Audio Feature Program

**Objective.** Four things, in priority order:
1. **Deterministic agent automation** — breakpoint automation an agent can write and reproduce bit-for-bit.
2. **Audio-to-MIDI** — hum/sing/play a line, get MIDI, feed the chord engine.
3. **Crossfades** — fade shapes and a real crossfade operation between clips.
4. **Strip silence** — clean up recorded takes offline.

Plus, from the earlier phase: an external control surface (MCP + JSON channel) and a two-way
SoundCraft hand-off.

**Repo:** `C:\Users\User\Downloads\BUSINESS\CREATIVE\ChordStudio`, git `master` @ `aa7dcac`,
~58k LOC C++17/JUCE 8 + ~26k LOC TS/React, Windows-only.

---

## REVISION 2 — 2026-10-10

r1 corrected four premises after adversarial review. r2 adds the four features above and corrects
**three more claims that were wrong**, two of them mine from the original gap analysis:

| # | Claimed | Measured reality | Effect |
|---|---|---|---|
| R8 | "The headless controllers question is open; S2a will answer it." **Answered: verdict A.** | Controllers construct and export headlessly with `owner=nullptr`, no device, no WebView. Committed `95f2373`. | S2b builds the dispatcher over the controllers; the `--headless` MainComponent flag is not needed. S3 must inherit `/STACK:16777216`. |
| R5 | "ChordStudio lacks clip fades." **Wrong.** | Fades are built end-to-end: setter `Timeline.cpp:342-351` with clamping, persistence `:872-873` + validated load `:984-989`, split-aware redistribution `:616-620`, engine wiring `AudioEngine.cpp:1634`, route `setTimelineAudioClip` (`bridge.ts:647`), UI numeric inputs `TimelineView.tsx:525-530`, tests `TheoryTests.cpp:3709-3729`. | Scope collapses to *fade shapes* + *crossfade op* + *drag handles*. Only the shape path is DSP-real work. |
| R6 | "No automation." **Right, but understated.** | `Track.h:175-189` has only static `gain/pan/mute/solo`. `OverlaySession` is a *static* snapshot — `setTrackGainPan` is a one-shot with no time-varying data anywhere in the repo. Zero automation storage. | Automation is a new model, not an extension. Sized as its own workstream with a spike. |
| R7 | "Crossfades absent." **Partly wrong.** | Overlapping clips already render additively (`AudioClipPlayer.h:51-53`). Fade *authoring* exists. What is absent: shapes (linear only, `AudioClipPlayer.cpp:99-103`), a crossfade operation, and drag handles. | Confirms R5. |

Also recorded: `InputSampler.h:29` already holds the ring buffer retrospective record needs, so that
user, and **retrospective record is exactly reproducible as an extension of it** — deferred to r3, not built now. I'll
let you opt into it separately.

---

## Measured ground truth (r2)

All verified in this session, not inferred.

| Fact | Where |
|---|---|
| Route table: 188 rows, `:77-1408`; generated TS holds 179; **9 drifted** | set-difference script |
| `node webui\scripts\gen-native-routes.mjs --check` **exits 1 on a clean tree**; `ci.yml:118` gates on it | executed |
| Fade setter + clamp + persistence + validated load + split redistribution | `Timeline.cpp:342-351, 616-620, 872-873, 984-989` |
| Fades applied **linearly** only | `AudioClipPlayer.cpp:99-103` |
| Overlapping clips already mix additively | `AudioClipPlayer.h:51-53` |
| Clip drag modes are only `move \| resize \| trim` | `TimelineView.tsx:57-58, 192-219` |
| Onset detector exists and is real (pre-emphasis, log-energy rise, min-gap) | `SampleChopper.cpp:104-229` |
| Pitch detection exists only as a test harness helper (40–2000 Hz, parabolic refinement) | `JourneyHarness.h:242-267` |
| MIDI writer exists, hand-rolled SMF, PPQ 480, GM drum channel 10 | `Source/music/MidiWriter.cpp` |
| Chord detector is **MIDI-note → chord symbol**, not audio → chord | `ChordDetector.h:28-38`, `MidiChordImport.cpp:148` |
| `Track` carries only static gain/pan/mute/solo + duck* + chain | `Track.h:175-189, 214-241` |
| Offline bounce renders the **same** graph as live playback; comment says so | `AudioEngine.cpp:1130-1131`, `renderInternal` `:960-1313` |
| `RtPublisher`: audio thread borrows a raw pointer for one block, no refcount; retire on message thread, 2-block grace | `Source/audio/RtPublisher.h:103-121` |
| `Track` already publishes an immutable chain snapshot by the same pattern | `Track.h:223-237` (`currentChain`, `blockChain`) |
| SoundCraft 0.4.0 verified on win32 x64: `run --cmd … --bounce` → 48 kHz/24-bit WAV, `lufs -19.65`; MCP handshake ok; 464 commands | executed |

**Not verified:** whether the SoundCraft MSI puts `soundcraft-cli.exe` on PATH (only the portable zip
was measured); SoundCraft's LUFS vs ChordStudio's BS.1770-4 on identical material.

---

## Workstreams

```
S0 (red CI)
 │
 ├─ A: control plane ── S1 ── S2a ── S2b ── S2c ── S3 ── S4 ── S6 ── S7
 │                              └────── S5 ──┘
 └─ C: features ──────── S12 ──┬─ S13 (fade shapes)
                              ├─ S14 (crossfade op)        ── S15 (drag handles)
                              ├─ S16 (audio→MIDI)  ── S17 (wire into chord engine)
                              ├─ S18 (strip silence)
                              └─ S19 (automation spike) ── S20 (automation model) ── S21 (agent writer) ── S22 (automation UI)

 B: SoundCraft hand-off ── S8 ── S9 ── S10 ── S11        (needs S1 + S2b)
```

**C is the new workstream and the operator's priority.** A (control plane) is a prerequisite for
S21 (deterministic agent automation) but not for S13–S18.

---

# A. Control plane (prerequisite, carried from r1)

### S0 — Get CI off red
`check:routes` fails on `master` because 9 routes were added and the TS was never regenerated.
Every later step inherits an unattributable red. Fix: `cd webui; npm run gen:routes` and commit the
pair. **Requires operator approval — it edits `nativeRoutes.generated.ts`.**
Exit: `check:routes` exits 0 on the committed tree.

### S1 — Vendor SoundCraft, pinned
Tag `v0.4.0` @ `522e59f8f51734f59cebedcbf6641a8e77591c5f` into `artcraft-suite/vendor/soundcraft`.
`artcraft-suite/vendor/` has three bare checkouts and **no** manifest, so establish the convention.
Keep the Windows x64 portable zip — **`soundcraft-cli.exe` is not a standalone Windows release
asset**; it ships inside the zip (verified) and must be bundled or resolved locally. SHA-256
`7d53e7f2…bda82b2`, already measured.

### S2a — Spike: can the controllers be driven headless? — **DONE, verdict A**
**Committed `95f2373`, 2026-10-10.** Decisive question answered empirically: **the controllers
are constructible headless, with no WebView, no audio device, and a `nullptr` owner.** Verdict A
applies — S2b builds a fresh dispatcher over the raw controllers, and the `--headless` MainComponent
flag of verdict B is not needed.

Measured, no device opened, no UI:

| Check | Result |
|---|---|
| `engine.prepareOffline(48000, 512)` | PASS |
| `engine.renderSequenceToWav` | PASS — peak 0.052, 432000 frames |
| `renderSequenceToWavMeasured` | PASS — LUFS −32.7798, finite |
| `ProjectIoController(nullptr, engine, …)` | PASS |
| `io.exportMidiTo` | PASS — 246 bytes |
| `io.renderWavTo` | PASS — 2,592,104 bytes |
| `io.planStems` | PASS — "No audible tracks to export." (minimal sequence; sensible message, not a crash) |

Why verdict A was not a foregone conclusion, and why the spike was worth building: `routes[]`
lambdas capture `this` (`MainComponent*`), and constructing `MainComponent` unconditionally builds
the `WebBrowserComponent` and calls `audio.start()` → `initialiseWithDefaultDevices(0,2)`
(`AudioEngine.cpp:87`). Reusing them in a console binary was never viable. The controllers
underneath take only `cs::AudioEngine*`, a nullable `juce::Component*`, and a callbacks struct — so
a dispatcher over them is.

The spike lives at `Source/tools/HeadlessSpike.cpp` with target `ChordHeadlessSpike`, deliberately
**not** registered with CTest and not shipped. Keep it until S2b/S3 land — it is the working headless
harness S3 needs.

**Traps hit while getting here, both worth remembering:**

1. `cs::RenderOptions` / `cs::RenderResult` are **nested in `AudioEngine`**, not at `cs` scope
   (`AudioEngine.h:48`, `:76`).
2. The first build died with **`STATUS_STACK_OVERFLOW` (0xC00000FD) before printing a single line.**
   The cause is documented at `CMakeLists.txt:419-422`: a whole `cs::AudioEngine` on the frame
   (tracks, submixes, graph buffers) overflows MSVC's 1 MB default, and MSVC reserves the full frame
   on function *entry*, so it dies before the first statement. The fix is
   `target_link_options(... /STACK:16777216)`, which `ChordStudioProbe` already uses. **S3 must
   inherit this** — a copy of the spike's source set without the stack option crashes identically.


### S2b — Headless command dispatcher — **partially built, architecture proven** (`f3ab710`)

**The reason this is a separate vocabulary is now measured, not inferred.** Classifying all 188
routes found that **155 of them are a bare zero-arg delegation to a controller method**, and those
methods are the *chooser* versions:

| Route | Body | Effect |
|---|---|---|
| `importMpcProject` | `projectIo.importMpcProject();` | opens a FileChooser |
| `importProgressionFromMidi` | `progressionLib.importProgressionFromMidi();` | opens a FileChooser |
| `importDrumMidi` | `drums.importMidi();` | opens a FileChooser |
| `importDrumProgram` | `drums.importProgram();` | opens a FileChooser |
| `loadProject` / `saveProject` | `projectIo.loadProject()` / `.saveProject()` | opens a FileChooser |
| `addSampleFolder` | `progressionLib.addSampleFolder();` | opens a FileChooser |
| `addTimelineAudioClip` | `chooser = …` | opens a FileChooser |

An earlier keyword pass classified 166 of 188 as "pure". **That was wrong**, and dangerously so: an
agent surface built on it would have opened invisible file dialogs from a headless server. The
lesson is logged as `2026-10-11-chordstudio-routes-table-delegates-to-choosers`.

**Only five chooser-free file variants exist**, all in `ProjectIoController`:
`writeProjectTo`, `exportMidiTo`, `renderWavTo`, `planStems`, `renderStems`
(`ProjectIoController.h:63-64`, `:178-181`, with the header itself stating at `:166-169` that
*"the chooser versions call these; tests and journeys drive them directly"*).

**Built and measured** (`Source/app/HeadlessDispatcher.h`, `Source/app/HeadlessBridge.{h,cpp}`):

```
commands registered:            5
unknown command -> {ok:false}   PASS  "unknown command: no.such_command"
missing param   -> {ok:false}   PASS  "parameters must be an object with a 'path' field"
io.export_midi                  PASS  246 bytes
io.render_wav                   PASS  288104 bytes
session.prepare                 PASS
{ok, result|error} shape         PASS
```

Load-bearing design decisions:
- Every controller call goes through `runOnMessageThreadAndWait` — `cs::PluginHost` is guarded by a
  `CriticalSection` and is not thread-safe (`PluginHost.h:24-32`). The wait is a `WaitableEvent`,
  not a spin.
- Result cells are heap-allocated and captured by value: if the wait times out, the posted lambda may
  still be running and a reference into a caller's stack frame would dangle.
- Handlers are pure functions of their arguments and session state — no wall-clock, no randomness.
  This is the precondition for deterministic agent automation (S20).
- An `appOnly` command is **refused outright** by a headless server, never silently swallowed.

**Remaining for S2b:** the classification table as a committed artifact, the remaining commands
(project save/load over `writeProjectTo`/`readProjectTo`, transport, synth, drums), and S2c's drift
check. Breadth, not feasibility, is what is left.


### S3 / S4 / S6 / S7 — `ChordStudioMCP`, full tool surface, control channel, docs
MCP over stdio (protocol `2025-03-26`), no device owner. Reuse the raw `juce::ChildProcess` style of
`Source/llm/LlamaServer.h:65` for spawning — **not** `ChildProcessCoordinator`, which is
`ChildProcessWorker` IPC over a memory-mapped protocol and cannot carry stdio. Mark device-dependent
tools `APP_ONLY`. Note `moreThanOneInstanceAllowed()` returns `true` (`Main.cpp:12`) — two
`--control` instances will both grab the device.
`docs/readiness-checklist.md:332` is under **"Deliberately out of scope for 1.0"** (`:325`) — add a
new entry; do not tick that one.

---

# C. The four features (operator priority)

## C1 — Crossfades (S12 → S15)

**Correction first:** fades already exist. Do not rebuild them.

**S12 — Fade shapes (small, self-contained).**
Today `AudioClipPlayer.cpp:99-103` applies a linear ramp: `g *= inClip / fadeIn`. Add the shape
enumeration SoundCraft has (equal-power, equal-gain, linear, S-curve) and route it through the
existing `fadeInBeats`/`fadeOutBeats` fields. Equal-power matters most: linear fades dip ~3 dB in the
middle, which is audible when crossfading dense material; equal-power keeps constant power.
- Add `fadeShape` (or two) to `Timeline.h:67-68` / `Sequence.h:40-41` / the `AudioClipVoice`
  (`AudioClipPlayer.h:26-27`), persist in `Timeline.cpp:872-873`, validate on load at `:984-989`,
  redistribute on split at `:616-620`.
- Extend `setAudioClipParams` (`Timeline.h:161`) — **or** add a new route. Adding a parameter to an
  existing route changes the `bridge.ts:647` TS signature and breaks the route-drift gate, so
  **prefer a new route** `setTimelineAudioClipShape` and keep the old call sites untouched.
- Tests: one shape per case in `TheoryTests.cpp` beside the existing fade tests (`:3709-3729`).

**S13 — Crossfade operation.**
Nothing today creates a crossfade; `Timeline.cpp:616-620` splits without one, and the only crossfade
code in the repo is *sampler loop* crossfading (`Sampler.cpp:626-643`) — different feature, do not
confuse them. Overlap already renders additively (`AudioClipPlayer.h:51-53`), so the primitive is
there: author it as **two overlapping clips with complementary fades**, created by one command.
`crossfadeClips(leftId, rightId, lengthBeats, shape)` — move/resize the pair so they overlap by
`lengthBeats`, give the left a fade-out and the right a fade-in of that length. That reuses the
existing model instead of adding a crossfade region type.
- Guard rails: refuse when the clips are on different channels, when the overlap would exceed either
  clip's length, or when `lengthBeats <= 0`.

**S14 — Drag handles in the UI.**
`TimelineView.tsx` already has `DragMode = "move" | "resize" | "trim"` (`:57-58`). Add `"fadeIn" |
"fadeOut"` and draw corner handles. `endDrag` already commits through a `commit(...)` path
(`:214-219`) — extend it rather than writing a second one.

## C2 — Audio-to-MIDI (S15 → S16)

**The reuse point is the strongest part of this feature.** ChordStudio already has a real onset
detector at `SampleChopper.cpp:104-229` (pre-emphasis, log-energy rise over two frames, min-gap,
snap-to-zero-crossing at `:221`). Use it for segmentation. For pitch, seed from the existing
test-only autocorrelation (`JourneyHarness.h:242-267`, 40–2000 Hz with parabolic refinement) but
**promote it into production code** — it currently lives in a harness and is exercised only by
`JourneyTests2.cpp:206-218`.

**S15 — `PitchTracker` offline.**
- New `Source/audio/PitchTracker.{h,cpp}`. Monophonic (state the limitation loudly: polyphonic →
MIDI is a much harder problem and out of scope).
- Per frame: YIN or normalised autocorrelation + parabolic interpolation, plus an RMS-derived
  velocity. Reuse the `detectOnsets` frame grid (`kHop = 128`, `SampleChopper.cpp:10`) so the two
  agree.
- Note segmentation → onset/offset pairs. Output = MIDI note list, not events.
- Runs **offline on a background thread**. Never on the audio thread.

**S16 — Wire it in and feed the chord engine.**
- Write via the existing `MidiWriter.cpp` (SMF, PPQ 480), or straight onto a MIDI timeline clip.
- Then route the result through the existing chord engine so the app can name what was played —
  this is the feature that plays to ChordStudio's identity, and it is the reason to prefer this over
  a generic audio-to-MIDI tool.
- The honest gap to state in the docs: ChordStudio's chord detector is **MIDI-note → chord-symbol**
  (`ChordDetector.h:28-38`), not audio → chord. This feature runs *through* it; it does not replace it.
- Tests: synthetic sine/sawtooth fixtures with known pitches, octave errors, and silence. A bad
  fixture here would produce a convincing false positive — see the known footgun in
  `Coding lessons/`.

## C3 — Strip silence (S17)

Offline operation on an audio clip or sample. Parameters: threshold dB, minimum silence length,
keep-pad. Implementation: decode via `SamplePool`, scan RMS in blocks, then **reuse the clip-cutting
path** (`Timeline.cpp:616-620` already splits with fade redistribution) rather than writing a second
splitter. Offer both "trim to first/last sound" and "split into separate clips at silence".
Runs offline on a background thread; must not hold `renderLock` for the whole scan — see the S2b.5
hazard, which applies to every long offline op in this list.

## C4 — Deterministic agent automation (S18 → S21) — biggest item

**Why "deterministic" is the hard part and the point.** Live automation capture (Pro Tools'
Write/Touch/Latch) records what a human's hands did at a real moment — inherently unreproducible.
SoundCraft has both that and deterministic commands (`automation.set_point`,
`automation.write_range`). ChordStudio currently has **neither**, and the deterministic path is the
valuable one here: an agent must be able to write a mix and get the same bounce every time.

**S18 — Spike the model, do not just "add a lane".**
`Track.h:175-189` stores gain/pan as atomics with no time dimension. Automation needs breakpoints
keyed to **beats**, per parameter, with an interpolation rule. Decide:
- storage in the `Timeline` document (so it persists, undoes and saves like everything else) vs a
  side table on `Track`;
- the handoff to the audio thread. **Reuse the existing pattern**: `Track` already publishes an
  immutable chain snapshot at `Track.h:223-237`. Automation should follow `RtPublisher` + the 2-block
  grace rule (`RtPublisher.h:103-121`) exactly. This is where an implementation goes wrong silently.
- **Offline and live must share the evaluator.** ChordStudio already does this for the graph
  (`renderInternal` renders the same `renderGraph`, `AudioEngine.cpp:1130-1131`). Automation must too,
  or agent-written automation bounces differently from what it plays back — the one bug that would
  make "deterministic" a lie.

**S19 — The model + evaluator.**
Breakpoint list per parameter (volume, pan, mute, send level, plugin param), keyed to beats;
interpolation linear / step / curve; snap to the existing grid. Pure evaluation, no allocation on the
audio thread, no mutation of published state. Undo through the existing `editTimeline` /
`timelineSnapshot` / `timelineDiscardSnapshot` (`MainComponent_Bridge.cpp:64-73`) — do not build a
second undo.

**S20 — The deterministic agent writer.**
Commands in SoundCraft's shape: `automation.set_point`, `automation.clear`, `automation.write_range`.
Determinism contract, all of which must be tested:
- evaluation order is fixed and independent of wall-clock and thread interleaving;
- identical input → bit-identical output across runs and across offline/live;
- no randomness, no `now()`, no timing-dependent smoothing.
This is where S0/A pay off: with no control plane there is no agent to be deterministic for.

**S21 — Automation UI.**
Breakpoint editor on the timeline. Non-trivial — treat as its own PR, and note that the existing UI
kit is React-in-WebView2 with a generated route vocabulary, so it must go through
`webui/scripts/gen-native-routes.mjs` like every other route.

---

# B. SoundCraft hand-off (needs S1 + S2b)

**S8 — Export a `.scraft`.** `.scraft` is JSON with media under `Audio Files/`. Reuse stem export
(`ProjectIoController::exportStems`/`renderStems`), `MidiWriter.cpp` for the arrangement, plus
tempo/meter/markers. SoundCraft mixes at a fixed 512-sample block and resamples on mismatch (G-01) —
export at the device rate and record it so the resample is never silent.

**S9–S11 — Drive, pull back, test.** Spawn `soundcraft-cli.exe mcp` and speak the measured 0.4.0
tools (`import_audio`, `bounce_mix`). **Timeout and cancellation are mandatory** — copy the ffmpeg
discipline at `AudioEngine.cpp:1339` / `:1360-1404` rather than inventing a second policy. Import the
result via the existing chunked take-upload (`MainComponent_Bridge.cpp:629-720`); do not add a fourth
audio-ingress path. Report ChordStudio's LUFS against SoundCraft's rather than assuming they agree.

---

## Anti-patterns

1. **Rebuilding fades.** They exist and are tested (`TheoryTests.cpp:3709-3729`). Extend, never rewrite.
2. **A second audio-ingress or undo path.** Four ingress paths and two undo systems are how this file gets unusable.
3. **Touching a controller from a non-message thread.** `PluginHost` is not thread-safe.
4. **A second audio device owner.** No console target calls `AudioEngine::start()`.
5. **Automation that renders differently offline vs live.** Breaks "deterministic" and is the hardest bug to spot.
6. **Linear-only fades.** ~3 dB dip mid-fade; equal-power is the default for a reason.
7. **Quoting JSON through PowerShell 5.1.** PS strips inner `"` and the CLI reports a bogus parse error. Use `System.Diagnostics.ProcessStartInfo`.
8. **Pitch detection on the audio thread.**
9. **Assuming `soundcraft-cli` is on PATH.** It is not a Windows release asset.
10. **Menu parity as a quality metric.** SoundCraft: 94% of menu leaves, ~40% ready, ~12% on hardware.

## Candidate commands for inclusion (ranked)

Six commands are live (`session.prepare`, `session.sequence_summary`, `gen.regenerate`,
`io.export_midi`, `io.render_wav`, `io.export_stems`) — all measured, all real content,
drift gate green at 6 commands / 188 routes. What follows is what to add next and why,
classified by what actually blocks each one rather than by how much it looks like it wants.

**The gating question is not "is it in the routes table"** — 188 are. It is whether the
route's underlying controller method is chooser-free *and* device-free. Three gates exist:

| Gate | Meaning | Cost |
|---|---|---|
| **none** | route calls a parameterised, chooser-free controller method | add a row + case; no controller change |
| **chooser** | route calls a `FileChooser` variant; a path-taking sibling must be written | one controller method, mirroring `writeProjectTo`/`exportMidiTo`/`renderWavTo` |
| **S6** | route touches a device, transport or MIDI port | blocked until the `--control` loopback channel lands |

### Tier 1 — no gate (land next)

| Command | Route evidence | Why |
|---|---|---|
| `project.save_to` | `saveProject()` is the chooser (`projectIo.saveProject()`), but **`writeProjectTo` already exists chooser-free** at `ProjectIoController.h:63` | an agent that cannot save has to hold the whole session in memory; the sibling already exists, so this is the exact pattern that produced the first 5 commands |
| `project.load_from` | same, `readProjectTo` at `:64` | closes the loop; without it every session starts at "Untitled" |
| `gen.randomize` | `comp.randomize(a[0])` — direct delegation, **and it is the path that honours `seed`** (`CompositionController.cpp:450-454`) | the only composition entry point that is seedable today; `gen.regenerate` has to route through it to be deterministic |
| `mix.track_set` / `mix.master` / `mix.role` | `comp.setTrackMix(int, var)`, `comp.setMasterLevel(double)`, `comp.applyRoleParam(int, string, var)` — all pure delegation, no chooser | mixing is the highest-frequency operation in an agent loop and currently unreachable |
| `timeline.clip_set` | `timeline().setAudioClipParams(id, gainDb, fadeInBeats, fadeOutBeats)` — `Timeline.h:162` | **this is the fade surface.** Fades already exist per clip; they are simply not exposed |
| `timeline.undo` / `timeline.redo` | `comp.timelineUndo()` — no args needed | an agent that cannot undo cannot explore; every other command becomes one-way |
| `drums.step_set` | `drums.setStep(row, col, on, velocity)` — direct | deterministic step programming, the other half of "agent edits the pattern" |

### Tier 2 — needs a controller sibling (chooser gate)

| Command | Blocked by | Notes |
|---|---|---|
| `export.mp3` / `export.aac` | `exportMp3File()` / `exportAacFile()` are chooser-bound; **no `exportMp3To` exists** | unlike MIDI/WAV, MP3 and AAC were never given path variants — this is the gap, not the dispatcher |
| `project.open_recent` | `loadProject()` chooser | lower value than `load_from` |

### Tier 3 — needs S6 (device gate)

`transport.play/stop/locate/record`, `timeline.arm_audio`, `input.arm_sampler`,
`midi.input_enable` — 9 routes, all `appOnly`. Correctly refused today
(`appAvailable` compiled `false`), so the failure is honest rather than silent. These
are the highest *raw* value and cannot be honestly tested until a live engine answers.

### Deliberately excluded

- **`interpretPrompt` / `recourseRequest`** — LLM-in-the-loop; an agent calling back into
  an agent is a loop with no bottom, and `getLlmStatus` shows it is optional anyway.
- **`showSlotUI` / `showPluginUI` / `showAudioSettings`** — their whole job is opening a
  window. A headless caller gets nothing back.
- **`scanPlugins` / `loadVst3`** — enumerate or load VST3s from an agent. Loading a
  third-party binary on an unattended path is an attack surface, not a feature.

### What "crossfade" actually costs

Measured: `AudioClip` carries `fadeInBeats` / `fadeOutBeats` / `gainDb`
(`Timeline.h`, AudioClip struct) but **no fade-shape field and no crossfade field**.
So:

- Per-clip fades: **already implemented, just unexposed** → `timeline.clip_set`, Tier 1.
- A real crossfade (shared boundary): needs **one new `Timeline` op** that takes an
  overlap length and sets both neighbours' fade-out/fade-in, plus one dispatcher row.
  Two existing calls cannot express it — adjacent clips do not overlap, so there is no
  shared region to fade across. This is a small, well-scoped addition, not a redesign.

## Open questions

1. ~~S2a's verdict — headless controllers or a `--headless` flag~~ **Resolved: verdict A.** Controllers
   construct headlessly. Next blocker is S2b.
2. **S2b/S3 must inherit `/STACK:16777216`** — any copy of the spike's source set without it dies
   with `STATUS_STACK_OVERFLOW` before its first statement (see S2a).
3. Do the SoundCraft MSI and the ChordStudio installer both put `soundcraft-cli.exe` somewhere findable?
4. Does SoundCraft's LUFS match ChordStudio's BS.1770-4 on identical material? Unmeasured until S8.
5. Retrospective record was cut from this revision. It is a small extension of the existing
   `InputSampler.h:29` ring buffer and high daily value — say the word and it becomes S22.
6. Does `Track`'s existing chain-snapshot pattern (`:223-237`) extend to automation without breaking
   the 2-block grace rule? S18 decides; do not assume.
7. Is `check:routes` the only red gate on `master`, or are there others? Only the `webui` job's
   route check was measured. Run a full local gate before assuming the rest are green.

## Revision history

| Date | Change |
|---|---|
| 2026-10-11 | r5 — **Six commands measured against real content; determinism made to hold.** The earlier exports were of an *empty* session (246-byte MIDI); adding `gen.regenerate` surfaced two bugs: `applySettingsPatch` reads keys flat, so wrapped `overrides` was ignored, and `genSettings.seed` is hard-coded to 0 (`CompositionController.cpp:352`) while only `randomize` honours a seed (`:450-454`) — so a reproducible call was impossible from outside. Both fixed and measured: seed 4242 twice now yields a byte-identical 17681-byte MIDI. Blueprint (S0) committed at `829fb13`, fix at `d9d5b28`. Added the ranked candidate list above. |
| 2026-10-11 | r4 — **S2b partially built.** Architecture proven end to end with the dispatcher + bridge (`f3ab710`); 5 commands measured. Corrected the "166 pure routes" claim to the measured 155 chooser delegations, and enumerated the 5 chooser-free file variants. Remaining S2b work is breadth plus the drift check. |
| 2026-10-10 | r3 — **S0, S1 and S2a executed.** S0: `check:routes` restored green (`285cb40`), 9 drifted routes regenerated, provenance traced to `18c6044` via `git log -S`. S1: SoundCraft vendored and pinned at `522e59f8` (v0.4.0), clone pristine, `bin/soundcraft-cli.exe` added, both manifests updated and **all 13 SHA-256 rows verified against disk**. S2a: **verdict A**, committed `95f2373`. |
| 2026-10-10 | r2 — added the four features operator-requested (fade shapes, crossfade op, audio-to-MIDI, strip silence, deterministic agent automation); corrected R5/R6/R7 (fades were already built; automation storage is zero; overlap already renders additively); retrospective record deferred. |
| 2026-10-10 | r1 — adversarial review corrected 4 premises; added S0 and S2a. |
| 2026-10-10 | r0 — initial draft. |
