import { beforeEach, describe, expect, it, vi } from "vitest";

/**
 * The bridge is the seam between the React UI and the C++ backend: every entry
 * here has to name a native function that actually exists in the host's routing
 * table, and pass its arguments positionally in the order the host expects.
 *
 * `tsc` cannot check either half of that contract. The `padPerform*` type
 * declaration shipped once without a matching bridge entry (Phase 2d), and a
 * renamed argument would compile cleanly and fail only at runtime. These tests
 * pin the call name and the argument list so drift fails here instead.
 */

const { invoke, listeners, unsubscribe } = vi.hoisted(() => ({
  invoke: vi.fn(),
  listeners: new Map<string, (data: unknown) => void>(),
  unsubscribe: vi.fn(),
}));

vi.mock("./juce", () => ({
  isEmbedded: () => true,
  getNativeFunction:
    (name: string) =>
    (...args: unknown[]) => {
      invoke(name, ...args);
      return Promise.resolve({ ok: true });
    },
  addBackendEventListener: (eventId: string, cb: (data: unknown) => void) => {
    listeners.set(eventId, cb);
    return unsubscribe;
  },
}));

import { backend } from "./bridge";

describe("backend.embedded", () => {
  it("reports whether the app is running inside the WebView", () => {
    expect(backend.embedded).toBe(true);
  });
});

describe("native call names and argument order", () => {
  beforeEach(() => {
    invoke.mockClear();
  });

  it("passes no arguments for the simple state calls", async () => {
    await backend.getState();
    expect(invoke).toHaveBeenCalledWith("getState");
  });

  it("forwards generator settings as a single object", async () => {
    const settings = { keyPc: 2, tempo: 140 };
    await backend.generate(settings);
    expect(invoke).toHaveBeenCalledWith("generate", settings);
  });

  it("passes track, id and value positionally for role params", async () => {
    await backend.setRoleParam(3, "gain", 0.75);
    expect(invoke).toHaveBeenCalledWith("setRoleParam", 3, "gain", 0.75);
  });

  it("covers the pad-perform controls that once had no bridge entry", async () => {
    await backend.setPadPerform(true);
    await backend.setPadPerformMode(1);
    await backend.setPadPerformChordType(2);
    await backend.setPadPerformOctave(-1);

    expect(invoke).toHaveBeenNthCalledWith(1, "setPadPerform", true);
    expect(invoke).toHaveBeenNthCalledWith(2, "setPadPerformMode", 1);
    expect(invoke).toHaveBeenNthCalledWith(3, "setPadPerformChordType", 2);
    expect(invoke).toHaveBeenNthCalledWith(4, "setPadPerformOctave", -1);
  });

  it("applies the documented defaults for drum velocity arguments", async () => {
    await backend.triggerDrumPad(7);
    await backend.setDrumStep(1, 2, true);

    expect(invoke).toHaveBeenNthCalledWith(1, "triggerDrumPad", 7, 1);
    expect(invoke).toHaveBeenNthCalledWith(2, "setDrumStep", 1, 2, true, 0.85);
  });

  it("passes the MPC pattern, chop and recovery arguments in host order", async () => {
    const options = { mode: "regions" as const, regions: 8 };
    await backend.setDrumPatternGrid(3);
    await backend.setDrumSwingDivision(8);
    await backend.setDrumStepNudge(2, 5, -40);
    await backend.chopDrumSampleWith(4, options);
    await backend.assignDrumSlicesWith(4, 16, options);
    await backend.setSixteenLevelsMode(2);
    await backend.restoreAutosave();
    await backend.dismissRecovery();
    await backend.setTrackMix(3, { mute: true });
    await backend.setMasterLevel(0.7);

    expect(invoke.mock.calls).toEqual([
      ["setDrumPatternGrid", 3],
      ["setDrumSwingDivision", 8],
      ["setDrumStepNudge", 2, 5, -40],
      ["chopDrumSampleWith", 4, options],
      ["assignDrumSlicesWith", 4, 16, options],
      ["setSixteenLevelsMode", 2],
      ["restoreAutosave"],
      ["dismissRecovery"],
      ["setTrackMix", 3, { mute: true }],
      ["setMasterLevel", 0.7],
    ]);
  });

  it("passes a duck patch to setTrackMix untouched", async () => {
    const duck = { keyDrumChannel: -1, keyTrack: 2, depthDb: 3, thresholdDb: -24, attackMs: 4, releaseMs: 120 };
    await backend.setTrackMix(0, { duck });

    expect(invoke).toHaveBeenLastCalledWith("setTrackMix", 0, { duck });
  });

  it("passes the automix calls in host order", async () => {
    const bindings = [{ trackId: "t0", hostTrackIndex: 0, hostName: "Bass" }];
    await backend.automixCaptureStems(30);
    await backend.automixCancelCapture();
    await backend.automixApplySession("{}", bindings);
    await backend.automixMeasure();
    await backend.automixRevert();

    expect(invoke.mock.calls).toEqual([
      ["automixCaptureStems", 30],
      ["automixCancelCapture"],
      ["automixApplySession", "{}", bindings],
      ["automixMeasure"],
      ["automixRevert"],
    ]);
  });

  it("sends synth edits as track, path, value", async () => {
    await backend.setSynthParam(2, "operators.0.level", 0.4);
    expect(invoke).toHaveBeenCalledWith("setSynthParam", 2, "operators.0.level", 0.4);
  });

  it("passes chain scope/track/index in that order", async () => {
    await backend.setSlotBypass("insert", 1, 2, true);
    expect(invoke).toHaveBeenCalledWith("setSlotBypass", "insert", 1, 2, true);
  });

  it("forwards an array argument for sketches", async () => {
    await backend.exportSketch(["Cmaj7", "Am7"], 120, 4);
    expect(invoke).toHaveBeenCalledWith("exportSketch", ["Cmaj7", "Am7"], 120, 4);
  });

  it("maps every request method to a native function of the same name", async () => {
    // The routing table on the host side is keyed by these names. A renamed
    // method or a copy-paste that keeps the old call string would compile and
    // fail only at runtime; this walks every method and pins the pairing.
    const methods = Object.entries(backend).filter(
      ([name, value]) => typeof value === "function" && !name.startsWith("on"),
    );

    expect(methods.length).toBeGreaterThan(50);

    for (const [name, value] of methods) {
      invoke.mockClear();
      await (value as (...args: unknown[]) => unknown)();
      expect(invoke, `method ${name} should invoke a native function`).toHaveBeenCalled();
      expect(invoke.mock.calls[0][0], `method ${name}`).toBe(name);
    }
  });
});

describe("backend event subscriptions", () => {
  beforeEach(() => {
    listeners.clear();
    unsubscribe.mockClear();
  });

  it("subscribes to the host event names the app listens for", () => {
    backend.onPadHit(() => {});
    backend.onStateChanged(() => {});
    backend.onSynthChanged(() => {});
    backend.onExportBusy(() => {});
    backend.onPluginScanProgress(() => {});
    backend.onChainChanged(() => {});

    expect([...listeners.keys()]).toEqual([
      "padHit",
      "stateChanged",
      "synthChanged",
      "exportBusy",
      "pluginScanProgress",
      "chainChanged",
    ]);
  });

  it("forwards payloads to the subscriber", () => {
    const seen: unknown[] = [];
    backend.onDrumStep((step) => seen.push(step));

    listeners.get("drumStep")?.(42);
    expect(seen).toEqual([42]);
  });

  it("forwards every event payload unchanged to its subscriber", () => {
    const subscriptions: [string, (cb: (data: unknown) => void) => unknown][] = [
      ["padHit", (cb) => backend.onPadHit(cb)],
      ["midiMapChanged", (cb) => backend.onMidiMapChanged(cb)],
      ["stateChanged", (cb) => backend.onStateChanged(cb)],
      ["tracksChanged", (cb) => backend.onTracksChanged(cb)],
      ["llmStatusChanged", (cb) => backend.onLlmStatusChanged(cb)],
      ["drumsChanged", (cb) => backend.onDrumsChanged(cb)],
      ["inputSampler", (cb) => backend.onInputSampler(cb)],
      ["notify", (cb) => backend.onNotify(cb)],
      ["pluginScanProgress", (cb) => backend.onPluginScanProgress(cb)],
      ["automixStem", (cb) => backend.onAutomixStem(cb)],
      ["automixProgress", (cb) => backend.onAutomixProgress(cb)],
      ["automixCaptured", (cb) => backend.onAutomixCaptured(cb)],
      ["automixResult", (cb) => backend.onAutomixResult(cb)],
      ["automixMeasured", (cb) => backend.onAutomixMeasured(cb)],
      ["chainChanged", (cb) => backend.onChainChanged(cb)],
      ["synthChanged", (cb) => backend.onSynthChanged(cb)],
    ];

    // One fully-populated element per nested array so every shape guard inside
    // bridge.ts actually runs; empty arrays would let a broken guard pass CI.
    const slot = { name: "", bypass: false, identifier: "", latency: 0 };
    const drumPad = {
      index: 0, note: 36, sampleLength: 0, channel: 0, muteGroup: 0, volume: 1, pan: 0,
      pitch: 0, polyphony: 1, filterType: 0, filterCutoff: 0, filterResonance: 0,
      filterEnvAmount: 0, csFilterShape: 0, ampAttackMs: 0, ampDecayMs: 0, ampSustain: 1,
      ampReleaseMs: 0, audioRoute: 0, layerVolume: 1, layerPan: 0, tuneCoarse: 0,
      tuneFine: 0, velStart: 0, velEnd: 127, sample: "", triggerMode: "oneshot",
      active: true, hasSample: false, mute: false, solo: false, mono: false, reverse: false,
      layers: [{
        index: 0, sampleLength: 0, volume: 1, pan: 0, tuneCoarse: 0, tuneFine: 0,
        velStart: 0, velEnd: 127, sliceStart: 0, sliceEnd: 0, offset: 0, sample: "",
        active: true, hasSample: false, reverse: false,
      }],
    };
    const drums = {
      padCount: 2, channelCount: 1, assignedPads: 2,
      // A second pad on "gate" so both sides of isDrumPad's triggerMode check run.
      pads: [drumPad, { ...drumPad, index: 1, triggerMode: "gate" }],
      channels: [{ index: 0, volume: 1, pan: 0, mute: false, solo: false }],
      pattern: [[0, 1]], patternLength: 2, patternSwing: 0, playing: false,
      recording: false, step: 0, patternIndex: 0, patternCount: 1, playingPattern: 0,
      chainMode: false, chain: [0], recordQuantize: 0, canUndo: false,
    };
    const option = { id: "o", name: "Option" };
    // One option carrying the optional effect/loop strings so both sides of
    // isOptionItem's `=== undefined ||` branches execute.
    const optionFx = { id: "fx", name: "FX", effect: "reverb", loop: "4" };
    const chord = {
      bar: 1, beat: 0, bassMidi: 36, sectionIndex: 0, roman: "I", symbol: "C",
      sectionName: "Intro", role: "bass", roleLabel: "Bass", voicing: [0, 4, 7],
    };
    const section = {
      lengthBars: 4, beatsPerBar: 4, chordsPerBar: 1, keyShift: 0, id: "s0",
      name: "Intro", role: "intro", roleLabel: "Intro", chords: [chord],
    };
    const track = {
      index: 0, gain: 1, pan: 0, label: "Bass", role: "bass", roleName: "Bass",
      blurb: "", plugin: "", enabled: true, loaded: true, mute: false, solo: false,
      instrument: slot, inserts: [slot],
      duck: { keyDrumChannel: 0, keyTrack: 0, depthDb: 0, thresholdDb: 0, attackMs: 0, releaseMs: 0 },
    };
    const state = {
      options: {
        keys: ["C"], scales: [optionFx], styles: [option], writers: [option],
        archetypes: [option], keysPersonas: [option], bassPersonas: [option],
        guitarPersonas: [option], excludeOptions: [option], voicingStyles: [option],
        complexities: [{ value: 0, label: "Simple" }], reharm: [{ value: 0, label: "None" }],
        roles: [{
          index: 0, roleId: "bass", roleName: "Bass", blurb: "",
          controls: [{ value: 0, id: "gain", label: "Gain", type: "range" }],
        }],
        numTracks: 1,
      },
      settings: {
        keyPc: 0, scale: "", styleId: "", writerId: "", archetypeId: "", keysPersonaId: "",
        bassPersonaId: "", guitarPersonaId: "", excludePatterns: ["x"], styleWeights: { a: 1 },
        writerWeights: {}, voicingWeights: {},
        groove: { density: 0, sustain: 0, strum: 0, swing: 0, humanize: 0 },
        complexity: 0, reharm: 0, sections: 0, barsPerSection: 0, tempo: 0,
      },
      composition: {
        sections: [section], flat: [chord],
        summary: { sectionCount: 1, chordCount: 1, tempo: 0, keyName: "", scaleName: "" },
      },
      sequence: { name: "", tempo: 0, beatsPerBar: 0, totalBars: 0, eventCount: 0, trackNames: ["T"] },
      critique: {
        score: 0, summary: "", scoreDelta: 0, contradictions: 0,
        findings: [{
          sectionIndex: 0, bar: 0, id: "f", severity: "info", adjustedSeverity: "info",
          category: "x", message: "", suggestion: "", fixType: "", styleNote: "",
          styleExcused: false,
        }],
      },
      tracks: [track], selectedTrack: 0, knobBank: 0,
      llm: { configured: false, busy: false, running: false, model: "", port: 0, error: "" },
      drums, exporting: false, padMode: 0, noteRepeat: false, fullLevel: false,
      transport: {
        playing: false, looping: false, songEnded: false, recording: false, ppq: 0, bpm: 92, barCount: 0,
        timeSigNumerator: 4, timeSigDenominator: 4, loopStartBeats: 0, loopEndBeats: -1,
        metronome: false, metronomeRate: 4, metronomeGain: 0.5, countInBars: 0, countInRunning: false,
        punch: false, punchIn: 0, punchOut: 0,
      },
      sixteenLevel: false, noteRepeatDivision: 0, selectedDrumPad: 0, padPerform: false,
      padPerformMode: 0, padPerformChordType: 0, padPerformOctave: 0, padPerformScale: "",
      padPerformBaseNotePc: 0, padPerformChromaticChord: "", padPerformConstrainToScale: false,
      padPerformBankBehaviour: 0, padPerformVelocity: 0, padPerformProgressionName: "",
      progressionIndex: 0,
      progressions: [{
        name: "Pop", rootNote: "C", scale: "major", preset: false,
        chords: [{ name: "C", notes: [0, 4, 7] }],
      }],
      sampleFolders: ["S"],
    };
    const payloads: Record<string, unknown> = {
      padHit: 3,
      notify: { success: true, message: "saved" },
      midiMapChanged: {
        channel: 0, velocityCurve: 0, learning: false, pads: [60], faders: [], knobs: [],
        switches: [], transport: [], functions: [], functionNotes: [],
        devices: [{ name: "nanoKONTROL", identifier: "abc", enabled: true }],
        monitor: { lastDevice: "abc", count: 1, recent: [{ t: 0, device: "abc", text: "note", mapped: false }] },
        outputs: [{ name: "Out", identifier: "out", enabled: true }], ledFeedback: false, output: "",
      },
      stateChanged: state,
      tracksChanged: state,
      llmStatusChanged: state.llm,
      drumsChanged: drums,
      inputSampler: {
        enabled: false, state: "idle", sources: ["mic"], source: 0, thresholdDb: 0, monitor: false,
        pad: 0, layer: 0, seconds: 0, maxSeconds: 0, levels: [0, 0],
      },
      automixProgress: { index: 0, count: 0, name: "" },
      automixStem: {
        index: 0, count: 0, hostTrack: 0, isDrums: false, drumChannel: 0, name: "",
        roleHint: "", gain: 0, sampleRate: 0, frames: 0, pcm16: "",
      },
      automixCaptured: {
        ok: true, message: "", count: 0, bpm: 0, hostSampleRate: 0, masterGain: 0,
        seconds: 0, songSeconds: 0, windows: 0,
      },
      automixResult: { ok: true, applied: ["ok"], failed: [], warnings: [], revertible: true },
      automixMeasured: { ok: true, lufs: 0, message: "" },
      pluginScanProgress: {
        progress: 0, current: "", finished: false,
        catalog: {
          count: 1, scanning: false,
          plugins: [{ id: "p", name: "P", vendor: "V", category: "fx", format: "VST3", file: "p.vst3", isInstrument: false }],
        },
      },
      chainChanged: {
        tracks: [{ index: 0, sourceChannel: 0, sourceBus: 0, outputBus: 0, instrument: slot, inserts: [slot] }],
        master: [slot],
        submixes: [{ index: 0, gain: 1, pan: 0, inserts: [slot] }],
        masterLatency: 0,
      },
      synthChanged: {
        trackIndex: 0, name: "", engine: 0, algorithm: 0, feedback: 0, oscKeySync: 0,
        transpose: 0, pitchModSens: 0,
        lfo: { speed: 0, delay: 0, pitchDepth: 0, ampDepth: 0, sync: 0, wave: 0 },
        pitchEnv: { rate1: 0, rate2: 0, rate3: 0, rate4: 0, level1: 0, level2: 0, level3: 0, level4: 0 },
        operators: [{
          index: 0, inputFrom: 0, wave: 0, rate1: 0, rate2: 0, rate3: 0, rate4: 0,
          level1: 0, level2: 0, level3: 0, level4: 0, breakPoint: 0, leftDepth: 0,
          rightDepth: 0, leftCurve: 0, rightCurve: 0, rateScale: 0, ampModSens: 0,
          keyVelSens: 0, outputLevel: 0, oscMode: 0, coarse: 0, fine: 0, detune: 0,
          carrier: true, feedback: false,
        }],
        analog: {
          model: 0, osc1Wave: 0, osc2Wave: 0, osc3Wave: 0, osc1Level: 0, osc2Level: 0,
          osc3Level: 0, osc2Detune: 0, osc3Detune: 0, pulseWidth: 0, pwmDepth: 0,
          subLevel: 0, noiseLevel: 0, cutoff: 0, resonance: 0, filterEnvAmount: 0,
          filterKeyTrack: 0, fAttack: 0, fDecay: 0, fSustain: 0, fRelease: 0,
          aAttack: 0, aDecay: 0, aSustain: 0, aRelease: 0, lfoRate: 0, lfoWave: 0,
          lfoPitch: 0, lfoFilter: 0, lfoAmp: 0, drive: 0, chorus: 0, glide: 0, volume: 0,
        },
        hasInstrument: false,
        modConfig: {
          macros: [0],
          lfos: [{ wave: 0, rateHz: 1, depth: 0, delay: 0, fade: 0, sync: false }],
          envs: [{ attack: 0, decay: 0, sustain: 1, release: 0 }],
          slots: [{ source: 0, dest: 0, amount: 0 }],
        },
        canUndo: false, canRedo: false,
      },
    };

    for (const [eventId, subscribe] of subscriptions) {
      const seen: unknown[] = [];
      subscribe((data) => seen.push(data));
      const payload = payloads[eventId] ?? { current: "", progress: 0, finished: false };
      listeners.get(eventId)?.(payload);
      expect(seen, eventId).toEqual([payload]);
    }
  });

  it("drops malformed payloads instead of handing them to the subscriber", () => {
    const warn = vi.spyOn(console, "warn").mockImplementation(() => undefined);
    const bad: [string, (cb: (data: unknown) => void) => unknown, unknown[]][] = [
      ["padHit", (cb) => backend.onPadHit(cb), ["3", null, NaN, {}]],
      ["drumStep", (cb) => backend.onDrumStep(cb), [undefined, "1", Infinity]],
      ["notify", (cb) => backend.onNotify(cb), [{ message: "x" }, { success: true }, "oops", null]],
      ["stateChanged", (cb) => backend.onStateChanged(cb), [null, 7, "x", [1, 2], {}, { settings: {} }]],
      ["drumsChanged", (cb) => backend.onDrumsChanged(cb), [null, {}, { pads: [] }]],
      ["chainChanged", (cb) => backend.onChainChanged(cb), [null, {}, { tracks: [], master: [], submixes: [] }]],
      ["inputSampler", (cb) => backend.onInputSampler(cb), [null, undefined, {}, { state: "idle" }]],
      ["automixProgress", (cb) => backend.onAutomixProgress(cb), [{}]],
    ];

    for (const [eventId, subscribe, payloads] of bad) {
      const seen: unknown[] = [];
      subscribe((data) => seen.push(data));
      for (const payload of payloads) listeners.get(eventId)?.(payload);
      expect(seen, eventId).toEqual([]);
    }

    expect(warn).toHaveBeenCalled();
    warn.mockRestore();
  });

  it("coerces the exportBusy flag to a boolean", () => {
    const seen: boolean[] = [];
    backend.onExportBusy((busy) => seen.push(busy));

    const emit = listeners.get("exportBusy");
    emit?.("truthy-string");
    emit?.(false);

    expect(seen).toEqual([false, false]);
  });

  it("returns the unsubscribe function from the juce binding", () => {
    const off = backend.onStateChanged(() => {});
    expect(off).toBe(unsubscribe);
  });
});
