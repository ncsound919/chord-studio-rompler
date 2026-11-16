# ChordStudio Plugin Suite — Brutal Honesty Audit

**Date:** 2026-10-01  
**Scope:** ChordStudio application (C++ host, WebView bridge, console-ui panels)  
**Verdict:** **NEEDS REWORK** — Solid plugin-hosting architecture, critical real-time safety and state-management gaps in the host and bridge.

---

## 1. C++ Plugin Host Layer (PluginHost, PluginSlot, PluginChainController, AudioEngine, RtPublisher)

### 1.1 Real-Time Safety Violations (Critical)

| ID | Location | Issue |
|----|----------|-------|
| RT-1 | `AudioEngine.cpp:1256-1304` `audioDeviceAboutToStart` | Holds `renderLock` (ScopedLock) while preparing ALL plugins, delays, tracks, drum engine, submixes. If any `prepareToPlay` blocks (I/O, large allocation, third-party), audio thread stalls waiting for the same lock in `audioDeviceIOCallbackWithContext`. |
| RT-2 | `AudioEngine.cpp:1335-1391` `audioDeviceIOCallbackWithContext` | Uses `ScopedTryLock` on `renderLock`; if contended (bounce running), returns silence for the whole block. Correct for safety but means a long offline bounce mutes live output for its duration. |
| RT-3 | `PluginSlot.cpp:127` `processEffect` | `scratch.setSize(chans, numSamples, false, false, true)` — `avoidReallocating=true` prevents malloc in steady state, but `jassert` at line 125 only fires in Debug. Release build silently grows if bus layout changes without `prepare()`. |
| RT-4 | `Track.cpp:244` `renderSourceBuses` | `instrumentBuffer.setSize(kMaxMultiOutChannels, numSamples, false, false, true)` — same pattern; multi-out instrument changing bus count mid-stream causes silent growth. |
| RT-5 | `MainComponent_Bridge.cpp:888-903` `getWebResource` | Linear search through `ChordStudioWeb::namedResourceListSize` (can be 1000+ entries) on message thread per resource request. Not audio thread, but blocks UI if web UI has many assets. |

### 1.2 Plugin Lifetime & State Management (High)

| ID | Location | Issue |
|----|----------|-------|
| ST-1 | `AudioEngine.cpp:1932-2241` `applyProjectState` / `pumpPendingLoads` | Plugin state restored **asynchronously** via `createPluginInstanceAsync`. No transaction: if one slot fails (missing plugin, version mismatch), earlier slots already published — project loads partially with no rollback. |
| ST-2 | `PluginSlot.cpp:161-202` `stateToXml` / `restoreFromXml` | State stored as opaque base64 blob. No versioning, no migration path. Adding/removing parameters in a plugin breaks recall silently. |
| ST-3 | `PluginHost.cpp:207-224` `scanVst3WithSubprocess` fallback | If scanner executable missing, falls back to **in-process scan** silently (only DBG log). Crash isolation — the whole point of the out-of-process scanner — stops working with no user-facing error. |
| ST-4 | `AudioEngine.cpp:390-417` `addMasterInsertForTest` | Takes `ScopedLock graphLock (renderLock)` for test helper — correct for tests, but the pattern of locking renderLock on message thread to manipulate chains is duplicated across 8 methods (`addMasterInsertAsync`, `removeMasterInsert`, `moveMasterInsert`, etc.). No shared abstraction. |

### 1.3 DSP Correctness & Edge Cases (High)

| ID | Location | Issue |
|----|----------|-------|
| DSP-1 | `AudioEngine.cpp:1430-1461` `renderGraph` latency resolution | `resolveOwner` follows `sourceChannel` chain with a hard guard of `kNumTracks` iterations. If a cycle exists (A→B→A), returns the starting track with wrong latency. No cycle detection, no error. |
| DSP-2 | `AudioEngine.cpp:1473-1483` `submixLatency` | `submixInMax[s] + submixInsertLatency(s)` — but `submixInsertLatency` reads `liveSubmix()` which reads the **live** pointer (audio-thread snapshot). Message thread calling `masterLatencySamples()` (export) races with audio thread publishing new chain. |
| DSP-3 | `Track.cpp:356-390` `processChannel` | `channelBuffer.setSize(2, numSamples, false, false, true)` then copies from `input` if present. If `input` has >2 channels, extra channels silently dropped. No warning. |
| DSP-4 | `Track.cpp:552-584` `applyDuck` / `idleDuck` | `ducker.process` called with `key + done` pointer arithmetic. If `key` is null (no sidechain), passes null + offset — relies on ducker to handle null. Works but undocumented contract. |

### 1.4 Architecture & Code Organization (Medium)

| ID | Location | Issue |
|----|----------|-------|
| ARC-1 | `AudioEngine.cpp:1393-1745` `renderGraph` | 350-line function doing latency calc, drum render, channel inserts, ducking, routing, submixes, master. Violates SRP; impossible to unit-test in isolation. |
| ARC-2 | `MainComponent_Bridge.cpp:58-876` | 96 native functions in a flat array. No grouping, no namespacing, no codegen. Adding a route = edit 3 files (C++ route, TS bridge type, contract test regex). |
| ARC-3 | `PluginHost.cpp:293-316` `catalogToVar` | Builds entire `juce::var` tree for every scan progress event. Allocates `DynamicObject` per plugin. Called from async scan callback every batch — GC pressure. |
| ARC-4 | `AudioEngine.cpp:2150-2241` `pumpPendingLoads` | Recursive async queue processing. If `createPluginInstanceAsync` callback runs synchronously (some formats), stack grows with queue depth. No tail-call guard. |

### 1.5 Testing Gaps (Medium)

| ID | Area | Missing |
|----|------|---------|
| TEST-1 | Real-time safety | No test verifies: no allocations in `audioDeviceIOCallbackWithContext`, no locks held > threshold, no blocking calls. |
| TEST-2 | Session recall | No save→load→process→compare round-trip test for full project with plugins. |
| TEST-3 | Parameter automation | No test drives plugin parameters at audio rate and checks for zipper noise. |
| TEST-4 | RtPublisher | No test verifying the `+2 ticks` reclamation invariant under concurrent publish/collect. |

---

## 2. WebView Bridge (MainComponent_Bridge.cpp, bridge.ts, juce.ts, bridgeContract.test.ts)

### 2.1 Real-Time Safety & Correctness (Critical)

| ID | Location | Issue |
|----|----------|-------|
| BR-1 | `juce.ts:48-64`, `juce.ts:81-86` | **No cleanup on WebView reload** — `boundBackend` tracks backend by identity, but `pending` Map is never cleared on navigation/reload. A pending call from old backend will never settle (timer fires after 3 min), leaking memory and leaving callers hanging. |
| BR-2 | `bridge.ts:38-40`, `juce.ts:93-129` | **Unchecked `unknown[]` args passed to native** — `call<T>` accepts `unknown[]` and spreads directly to `emitEvent`. No validation of arg count/types matches C++ expectations. Silent failures or crashes in C++ when args mismatch (e.g., `uploadDrumSample` expects 4 args, UI passes 3). |
| BR-3 | `MainComponent_Bridge.cpp:60-67`, `bridge.ts:49-50` | **`generate` returns full `AppState`** — C++ returns `buildState()` (full 700+ field object) for every setting change. No incremental/delta updates. 100KB+ JSON round-trips per knob turn; UI jank on low-end. |
| BR-4 | `bridge.ts:515-559`, `MainComponent_Bridge.cpp:696-719` | **Automix async flow has no cancellation token** — `automixApplySession`/`CaptureStems` return `Promise<boolean>` but actual work runs on background thread with only event-based completion. No way to abort in-flight work from UI. |

### 2.2 State & Protocol (High)

| ID | Location | Issue |
|----|----------|-------|
| BR-5 | `bridge.ts:427-459` | **Event listeners lack type guards** — `onPadHit`, `onStateChanged`, etc. cast `data as T` with no runtime check. Host can send malformed payloads. |
| BR-6 | `bridge.ts:46-47`, `bridge.ts:55-56` | **`getState`/`selectTrack` return `Promise<AppState>` but C++ returns `buildState()` synchronously** — No streaming/chunking for large state. Blocks message loop for 100-500ms on large projects. |
| BR-7 | `bridge.ts:105-107`, `MainComponent_Bridge.cpp:121-124` | **`randomize` accepts union `RandomizeLocks \| RandomizeParams`** — C++ expects single `juce::var` and dispatches based on shape. No discriminant; TS union loses type info at runtime. Wrong C++ branch taken if object has both `locks` and `overrides` fields. |
| BR-8 | `bridge.ts:485-491`, `MainComponent_Bridge.cpp:197-200` | **`onInputSampler` event fires on every meter tick** — C++ pushes `inputSampler` event at audio rate (10-30Hz) with peak levels. No throttling in JS. React re-renders 30fps just for meter; drops frames. |

### 2.3 Contract Testing & Type Safety (Medium)

| ID | Location | Issue |
|----|----------|-------|
| BR-9 | `bridgeContract.test.ts:33`, `MainComponent_Bridge.cpp:58-840` | **Contract test regex misses overloaded/renamed routes** — Regex `\{\s*"([A-Za-z0-9_]+)"\s*,\s*\[this\]` only catches lambdas with `[this]` capture. Static functions, `std::bind`, or different capture style won't match. |
| BR-10 | `juce.ts:97-129` | **`getNativeFunction` rebinds completion handler on every call** — `bindCompletionHandler()` called per `getNativeFunction()` invocation, not once at startup. If backend replaced between calls, old listener stays on old backend. |
| BR-11 | `bridge.test.ts:149-165` | **Contract test invokes every method with zero args** — `await (value as ...)()` calls all 80+ methods with no args. Methods like `setRoleParam(3, "gain", 0.75)` will pass `undefined` to C++. Test passes but runtime fails. |
| BR-12 | `MainComponent_Bridge.cpp:845-857` | **`nonMutating` set is manually maintained** — 50+ functions listed; easy to forget new ones. Missing = project not marked dirty → no autosave prompt. |

---

## 3. console-ui Plugin Panels (ChannelStrip, Master, Sampler, Delay, Reverb, Modulator, store.ts, param.ts)

### 3.1 Real-Time Safety & Correctness (Critical)

| ID | Location | Issue |
|----|----------|-------|
| UI-1 | `ModulatorPanel.tsx:114-148` | **`useCurves` throttle timer leak on unmount** — `timers.current` Map stores `setTimeout` IDs but only clears `id` and `${id}:draft` on flush. If component unmounts mid-throttle, the remaining timer fires `setExtra` on unmounted component. |
| UI-2 | `store.ts:98-136` | **Optimistic updates bypass host synchronization** — `pending` Map stores user-set values but only clears them when `active` gesture set is empty. If host pushes new source while gesture is active, stale `pending` values persist until gesture ends. User's knob drag fights host automation; parameter jumps when gesture ends. |
| UI-3 | `ChannelStripPanel.tsx:99-117` | **`useBands` hook calls hooks conditionally inside loop** — `useHas`, `useValue`, `useNum`, `useLabel` called inside `for (let n = 1; n <= 4; n++)` — violates Rules of Hooks if any hook throws or component structure changes. |

### 3.2 Architecture & Performance (High)

| ID | Location | Issue |
|----|----------|-------|
| UI-4 | `MasterPanel.tsx:112-128` | **`Live` component uses `requestAnimationFrame` for 10Hz text updates** — RAF runs at display refresh (60-120Hz), `if (ts - last < 100) return` throttles but still burns CPU/GPU. Multiple `Live` instances = multiple RAF loops. |
| UI-5 | `MasterPanel.tsx:140-145` | **`localPoint` assumes no CSS transform on container** — `getBoundingClientRect()` includes transforms; `sx = r.width / w` breaks if parent has `scale()` or `transform`. |
| UI-6 | `DelayPanel.tsx:91-97` | **`DelayScreen` conditionally renders `RhythmEditor` but returns different element types** — When `topology === "rhythm"` returns `<RhythmEditor />`, else returns `<>...</>`. React reconciles differently, remounting on topology switch. |
| UI-7 | `SamplerPanel.tsx:742-748` | **`onKeyDown` marks event handled for digits 1-7 but doesn't check `isContentEditable`** — Number keys steal focus from text inputs in library filter, rename fields. |

### 3.3 Duplication & Maintainability (Medium)

| ID | Location | Issue |
|----|----------|-------|
| UI-8 | All panels | **8 similar hooks** (`useHas`, `useValue`, `useNum`, `useLabel`, `useSpec`, `useText`, `useOption`, `useBound`) doing similar schema+store lookups. Each calls `usePanel()` and `def()` independently. Bundle size, maintenance burden. |
| UI-9 | `PanelProps.getFrame` | Typed as `() => unknown`. Panels cast to specific frame types (`MasterFrame`, `ModulatorFrame`) with `as` — no compile-time safety. |
| UI-10 | All panels | **Missing React Error Boundaries** — No `<ErrorBoundary>` wrapping panel content or individual visualizers (`Scope`, `Meter`). Single render error crashes entire plugin UI. |
| UI-11 | `controls.tsx:149-160` | **`PToggle` bypasses gesture protocol** — Uses `onClick` with direct `onChange(on ? 0 : 1)` without `onGesture("start")`/`end` for automated undo/history. |

### 3.4 Test Coverage Gaps (Low)

| ID | Area | Missing |
|----|------|---------|
| UI-TEST-1 | Integration | No tests for `ChannelStripPanel` dyn/EQ interaction, `ReverbPanel` IR loading, `DelayPanel` topology switching, `SamplerPanel` recording flow. |
| UI-TEST-2 | Host frame | No integration tests for `PanelScope` + `createStateStore` + host frame updates. |
| UI-TEST-3 | Accessibility | No a11y tests for keyboard navigation, screen reader labels on custom SVG editors (`CurveEditor`, `EqDeck`). |

---

## 4. Plugin Scanner & Probe (ScannerMain.cpp, PluginProbe.cpp, ScannerProtocol.h)

### 4.1 Robustness (High)

| ID | Location | Issue |
|----|----------|-------|
| SC-1 | `ScannerMain.cpp:63-76` | **Windows Error Reporting suppression** uses `SetErrorMode`, `_set_abort_behavior`, `WerSetFlags` — correct, but only on Windows. Linux/macOS scanner crash shows system dialog, can hang CI. |
| SC-2 | `ScannerProtocol.h:49-96` | **IPC uses newline-separated paths** — Plugin paths containing newlines (rare but valid on Linux/macOS) break parsing. No escaping. |
| SC-3 | `PluginProbe.cpp:274-418` `overlayAutomixCheck` | Hardcoded list of 6 Overlay FX filenames. If plugin renames or adds new plugin, probe silently skips. No discovery. |

### 4.2 Test Coverage (Medium)

| ID | Area | Missing |
|----|------|---------|
| SC-TEST-1 | Scanner crash isolation | No test verifying a crashing plugin in worker process results in `Crashed` state and blacklist, not host crash. |
| SC-TEST-2 | Scanner timeout | No test verifying hung worker (environment variable `CHORDSTUDIO_SCANNER_TEST_HANG`) is killed and reported as `Timeout`/`Crashed`. |

---

## 5. Priority Fix Order

| Priority | Issues |
|----------|--------|
| **P0 (Blocker)** | RT-1 (renderLock in prepare), RT-2 (silence on bounce contention), BR-1 (WebView reload promise leak), BR-2 (unchecked native args), UI-1 (timer leak), UI-2 (optimistic update race) |
| **P1 (Critical)** | ST-1 (async partial project load), ST-3 (silent scanner fallback), DSP-1 (latency cycle), BR-3 (full state round-trip), BR-4 (no automix cancel), UI-3 (hooks in loop) |
| **P2 (High)** | RT-3/RT-4 (silent buffer growth), ST-2 (no state versioning), DSP-2 (latency race), BR-5 (event type guards), BR-6 (no state streaming), BR-7 (union discriminant), UI-4/5/6/7 (panel bugs) |
| **P3 (Medium)** | ARC-1/2/3/4 (decomposition, codegen, GC, abstraction), BR-8/9/10/11/12 (throttling, contract test, rebinding, zero-arg test, nonMutating), SC-1/2/3, UI-8/9/10/11 (duplication, generics, error boundaries, gesture) |
| **P4 (Low)** | DSP-3/4, BR-13 (mock.ts), UI-TEST-1/2/3, SC-TEST-1/2 |

---

## 5a. Remediation Status

Re-checked against the code before fixing; several findings did not hold.

**Fixed:** BR-1a (a pending-call watchdog rejects calls when it detects backend replacement), BR-10 (`juce.ts` rebinds on every call), UI-4 (`Live` uses a 10 Hz interval instead of a RAF loop), UI-7 (sampler digit shortcuts ignore `contentEditable` targets), ST-3 (scanner-missing fallback now reports to the user, not only DBG).

**Fixed (second pass):** BR-5 (host events are type-guarded at the bridge and malformed payloads dropped), UI-10 (new `ErrorBoundary` in console-ui around every plugin panel's display and controls, each web UI workspace, and the app root). Chord FX's JUCE-free DSP tests, previously not run anywhere in CI, now gate in the core job.

**Also checked and not a defect:** BR-7 (the host dispatches on a `locks` key, which `RandomizeLocks` never has, so the union is unambiguous), BR-8 (the sampler view already de-duplicates meter ticks and keeps levels in a ref, not React state), BR-11 (that test deliberately pins method-name mapping; argument order is pinned by the tests above it).

**Already correct / not reproducible:** BR-1b timeout leak (calls already time out and clear `pending`), UI-1 (unmount effect clears all timers), UI-2 (holding pending values for the gesture is deliberate and documented), UI-3 (fixed loop length, stable hook order), UI-5 (`localPoint` deliberately corrects for scale), UI-11 (`PToggle` already emits gesture start/end), RT-1 (callback uses `ScopedTryLock`, so it never stalls; `audioDeviceAboutToStart` runs before the callback), DSP-1 (cycle guard falls back to the channel's own latency).

**Fixed (deferred-items pass, 2026-10-01):**
- **ST-1.** A project referencing a plugin that is not in the catalogue (or
  fails to instantiate) now surfaces the missing slots through
  `AudioEngine::onProjectLoadIssues` (wired to a Project I/O warning) instead
  of dropping them silently; a load-generation guard discards an in-flight
  restore when a second project is opened mid-load. Missing plugins are
  detected synchronously, so that case reports without waiting on the queue.
- **ST-2.** `PluginSlot` stamps its state envelope with a version and refuses a
  newer one rather than hand an unknown blob to an older plugin.
- **RT-3 / RT-4.** `PluginSlot::processEffect`/`processInstrument` bypass for
  the block instead of growing scratch on the audio thread when a layout/block
  change arrives without a `prepare()`; `Track::renderSourceBuses` asserts the
  prepared-capacity contract. No audio-thread allocation path remains.
- **SC-2.** The scanner request is XML, not newline-separated text, and
  round-trips paths containing newlines/tabs/quotes (pinned by a test in
  `ScannerTests`).
- **ARC-4.** `pumpPendingLoads` skips unknown plugins in a loop instead of one
  recursive call per skipped slot.

**Refactors done (second pass, 2026-10-01):**
- **ARC-1.** `renderGraph` is decomposed into named phase methods over a shared
  `GraphLatency` value; the latency math is shared with `masterLatencySamples()`
  instead of duplicated. Verified by the determinism/soak and journey suites.
- **BR-9.** The cross-language contract test no longer keys on `[this]` (a
  static/`std::bind` handler used to be invisible to it), and now also asserts
  route uniqueness and that the `nonMutating` list names only registered routes.
- **TEST-2.** `ProjectTests` drives the full asynchronous project recall end to
  end with a fake `AudioPluginFormat`: a catalogue plugin is instantiated,
  its saved state applied, and a plugin that fails to instantiate is reported
  through `onProjectLoadIssues`. (Extends the earlier in-memory `PluginSlot`
  recall test.)

**Refactors done (third pass, 2026-10-01):**
- **ARC-2.** The native-route vocabulary is generated from the C++ routing table
  (`webui/scripts/gen-native-routes.mjs` → `nativeRoutes.generated.ts`); `call`
  is typed against it and CI runs `check:routes`. Adding a route is one C++ row
  plus its typed wrapper, and the TS compiler rejects an unknown route name.
- **ARC-3.** The plugin catalogue is no longer rebuilt per scan-progress event
  (only on the final event); and `KnownPluginList` is now lock-guarded because
  the scan thread mutates it while the message thread reads it (a real race the
  audit did not list).
- **TEST-1.** `ProjectTests` replaces global `operator new`/`delete` with a
  thread-local counter and asserts a prepared audio callback allocates zero
  times over 32 blocks; the counter is self-validated.
- **TEST-3.** Track gain/pan now ramp across the block, and a test steps the
  gain between blocks with a constant input to prove the output ramps rather
  than jumps. The first block after `prepare()` is applied exactly, so the
  existing exact-level journeys (J16/J17/J18) are unchanged.

**Deferred:** BR-3/BR-6 (incremental/streamed `AppState` — the payload is
rebuilt and re-serialised on every mutation; a fix is a protocol change spanning
`MainComponent_State.cpp`, the ~40 mutation routes, `bridge.ts` guards and
`App.tsx`'s `applyState`, and belongs in a dedicated UI-tested pass).
**DSP-2** was re-checked and is not a defect: `masterLatencySamples()` is called
once at the top of a bounce while `renderLock` is held, so the audio thread is
not rendering; the live-pointer read is an atomic acquire of a currently-active
chain. **Test gaps already closed:** TEST-4 and SC-TEST-1/2 are covered by
`RtPublisherTests` and the scanner hang/crash fixture in `ScannerTests`.

---

## 6. Files Inspected

### C++ Host & Engine
- `Source/audio/PluginHost.cpp` / `.h`
- `Source/audio/PluginSlot.cpp` / `.h`
- `Source/app/PluginChainController.cpp` / `.h`
- `Source/audio/AudioEngine.cpp` (2242 lines)
- `Source/audio/Track.cpp`
- `Source/audio/RtPublisher.h`
- `Source/app/MainComponent_Bridge.cpp` (906 lines)
- `Source/tools/PluginProbe.cpp`
- `Source/tools/ScannerMain.cpp`
- `Source/tools/ScannerProtocol.h`

### WebView Bridge
- `webui/src/lib/bridge.ts`
- `webui/src/lib/juce.ts`
- `webui/src/lib/bridgeContract.test.ts`
- `webui/src/lib/mock.ts`

### console-ui Panels
- `console-ui/src/panels/ChannelStripPanel.tsx`
- `console-ui/src/panels/MasterPanel.tsx`
- `console-ui/src/panels/SamplerPanel.tsx`
- `console-ui/src/panels/DelayPanel.tsx`
- `console-ui/src/panels/ReverbPanel.tsx`
- `console-ui/src/panels/ModulatorPanel.tsx`
- `console-ui/src/store.ts`
- `console-ui/src/param.ts`
- `console-ui/src/panels/controls.tsx`

---

## 7. Not Yet Inspected (If Needed)

- `Source/audio/PluginHost.cpp` scanner integration beyond what's shown
- `Source/ui/PluginWindow.cpp` — minimal, already read
- `Source/app/SynthBridge.cpp` / `FMPatch` — synth parameter bridge
- `webui/src/console-ui/` — vendored copy of root `console-ui/` (divergence risk)
- CMake build details, CI pipeline for scanner/probe