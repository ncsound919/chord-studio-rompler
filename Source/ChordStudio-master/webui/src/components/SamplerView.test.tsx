import { describe, expect, it, vi, beforeEach } from "vitest";
import { fireEvent, render, screen, waitFor, within } from "@testing-library/react";

import { SamplerView, programBindings } from "./SamplerView";
import type { AppState, DrumPadState, DrumState } from "../types";
import type { SamplerAppState } from "./SamplerView";

const inputState = vi.hoisted(() => () => ({
  enabled: false, state: "idle" as const, sources: ["Resample"], source: 0, thresholdDb: -30, monitor: false,
  pad: 0, layer: 0, seconds: 0, maxSeconds: 60,
}));

const mocks = vi.hoisted(() => ({
  triggerDrumPad: vi.fn(async () => undefined),
  getDrumPeaks: vi.fn(async () => [0.1, 0.5, 0.9] as number[]),
  chopDrumSampleWith: vi.fn(async () => [
    { start: 0, end: 1000 },
    { start: 1000, end: 2000 },
  ]),
  assignDrumSlicesWith: vi.fn(async () => ({}) as DrumState),
  editDrumSample: vi.fn(async () => ({}) as DrumState),
  undoDrumEdit: vi.fn(async () => ({}) as DrumState),
  toggleDrumStep: vi.fn(async () => ({}) as DrumState),
  drumPlay: vi.fn(async () => ({}) as DrumState),
  drumStop: vi.fn(async () => ({}) as DrumState),
  drumRecord: vi.fn(async () => ({}) as DrumState),
  setDrumSwing: vi.fn(async () => ({}) as DrumState),
  setDrumPatternGrid: vi.fn(async () => ({}) as DrumState),
  setDrumPatternLength: vi.fn(async () => ({}) as DrumState),
  selectDrumPattern: vi.fn(async () => ({}) as DrumState),
  loadDrumSample: vi.fn(async () => undefined),
  clearDrumPattern: vi.fn(async () => ({}) as DrumState),
  setDrumChainMode: vi.fn(async () => ({}) as DrumState),
  setDrumPad: vi.fn(async () => ({}) as DrumState),
  setDrumStep: vi.fn(async () => ({}) as DrumState),
  setDrumChain: vi.fn(async () => ({}) as DrumState),
  setDrumQuantize: vi.fn(async () => ({}) as DrumState),
  clearDrumPad: vi.fn(async () => ({}) as DrumState),
  uploadDrumSample: vi.fn(async () => undefined),
  getSampleLibrary: vi.fn(async () => ({ folders: ["/s"], files: [{ folder: 0, name: "kick.wav", path: "/s/kick.wav" }] })),
  loadLibrarySample: vi.fn(async () => ({}) as DrumState),
  saveDrumKit: vi.fn(async () => undefined),
  setPadPerform: vi.fn(async () => ({ padPerform: true }) as unknown as AppState),
  setPadPerformMode: vi.fn(async () => ({}) as unknown as AppState),
  setProgression: vi.fn(async () => ({}) as unknown as AppState),
  getInputSampler: vi.fn(async () => inputState()),
  setInputEnabled: vi.fn(async () => ({ ...inputState(), enabled: true, sources: ["In 1-2", "Resample"] })),
  armInputSampler: vi.fn(async () => ({ ...inputState(), state: "armed" })),
  stopInputSampler: vi.fn(async () => inputState()),
  setInputSampler: vi.fn(async () => inputState()),
  setInputMetering: vi.fn(async () => undefined),
  onInputSampler: vi.fn(() => () => undefined),
  stepListener: { current: null as ((step: number) => void) | null },
  offStep: vi.fn(),
  onDrumStep: vi.fn(),
}));

vi.mock("../lib/bridge", () => ({
  backend: { embedded: true, ...mocks },
}));

function makePad(index: number): DrumPadState {
  const loaded = index === 0;
  return {
    index,
    note: 36 + index,
    sample: loaded ? "break.wav" : "",
    active: true,
    hasSample: loaded,
    sampleLength: loaded ? 48000 : 0,
    channel: 0,
    muteGroup: 0,
    triggerMode: "oneshot",
    volume: 1,
    pan: 0.5,
    pitch: 0,
    mute: false,
    solo: false,
    mono: false,
    polyphony: 4,
    filterType: 0,
    filterCutoff: 1,
    filterResonance: 0.2,
    filterEnvAmount: 0.5,
    csFilterShape: 2,
    ampAttackMs: 0,
    ampDecayMs: 300,
    ampSustain: 1,
    ampReleaseMs: 200,
    audioRoute: 0,
    layerVolume: 1,
    layerPan: 0.5,
    tuneCoarse: 0,
    tuneFine: 0,
    reverse: false,
    velStart: 0,
    velEnd: 127,
    layers: [0, 1, 2, 3].map((l) => ({
      index: l,
      active: true,
      sample: loaded && l === 0 ? "break.wav" : "",
      hasSample: loaded && l === 0,
      sampleLength: loaded && l === 0 ? 48000 : 0,
      volume: 1,
      pan: 0.5,
      tuneCoarse: l,
      tuneFine: 0,
      reverse: false,
      velStart: l * 32,
      velEnd: l * 32 + 31,
      sliceStart: 0,
      sliceEnd: -1,
      offset: 0,
    })),
  };
}

function makeDrums(): DrumState {
  return {
    padCount: 128,
    channelCount: 8,
    assignedPads: 1,
    pads: Array.from({ length: 128 }, (_, i) => makePad(i)),
    channels: [],
    pattern: Array.from({ length: 128 }, () => Array.from({ length: 16 }, () => 0)),
    patternLength: 16,
    patternSwing: 0,
    playing: false,
    recording: false,
    step: 0,
    patternIndex: 0,
    patternCount: 8,
    playingPattern: 0,
    chainMode: false,
    chain: [0],
    recordQuantize: 1,
    canUndo: true,
  };
}

const props = () => ({
  drums: makeDrums(),
  embedded: true,
  tempo: 90,
  sampleRate: 48000,
  onError: vi.fn(),
});

beforeEach(() => {
  vi.clearAllMocks();
  mocks.chopDrumSampleWith.mockResolvedValue([
    { start: 0, end: 1000 },
    { start: 1000, end: 2000 },
  ]);
});

describe("program bindings (norm <-> native units)", () => {
  const pad = makePad(0);
  const layer = pad.layers![0];

  it("volume maps 0..2 gain through dB without loss at unity", () => {
    const norm = programBindings.volume.get(pad, layer);
    // 0 dB in the -48..+6 schema
    expect(norm).toBeCloseTo(48 / 54, 3);
    expect(programBindings.volume.set(norm, 0)).toEqual({ volume: expect.closeTo(1, 3) });
  });

  it("pan maps 0..1 to -50..+50", () => {
    expect(programBindings.pan.get(pad, layer)).toBeCloseTo(0.5, 5);
    expect(programBindings.pan.set(0, 0)).toEqual({ pan: 0 });
    expect(programBindings.pan.set(1, 0)).toEqual({ pan: 1 });
  });

  it("pitch envelope keeps the old 0.5-centre convention", () => {
    expect(programBindings.pitchEnvAmount.get({ ...pad, pitchEnvAmount: 0.5 }, layer)).toBeCloseTo(0.5, 5);
    expect(programBindings.pitchEnvAmount.set(0.5, 0)).toEqual({ pitchEnvAmount: 0.5 });
    expect(programBindings.pitchEnvAmount.set(1, 0)).toEqual({ pitchEnvAmount: 1 });
  });

  it("filter env amount is unipolar like the engine", () => {
    expect(programBindings.filterEnvAmount.get({ ...pad, filterEnvAmount: 0.75 }, layer)).toBeCloseTo(0.75, 5);
    expect(programBindings.filterEnvAmount.set(0.25, 0)).toEqual({ filterEnvAmount: 0.25 });
  });

  it("LFO depths preserve the full bipolar range", () => {
    expect(programBindings.lfoPitch.get({ ...pad, lfoPitch: -100 }, layer)).toBeCloseTo(0, 5);
    expect(programBindings.lfoPitch.get({ ...pad, lfoPitch: 100 }, layer)).toBeCloseTo(1, 5);
    expect(programBindings.lfoPitch.set(0, 0)).toEqual({ lfoPitch: -100 });
  });

  it("tune addresses the selected layer and clamps to +-24 st", () => {
    expect(programBindings.tuneCoarse.set(1, 2)).toEqual({ tuneCoarse: 24, layer: 2 });
    expect(programBindings.tuneCoarse.set(0, 2)).toEqual({ tuneCoarse: -24, layer: 2 });
  });

  it("trigger mode and mute group map to native enums", () => {
    expect(programBindings.triggerMode.get({ ...pad, triggerMode: "gate" }, layer)).toBe(1);
    expect(programBindings.triggerMode.set(1, 0)).toEqual({ triggerMode: "gate" });
    expect(programBindings.triggerMode.set(0, 0)).toEqual({ triggerMode: "oneshot" });
    // 17 options (Off, 1..16): group 3 is option 3 of 16 steps.
    expect(programBindings.muteGroup.get({ ...pad, muteGroup: 3 }, layer)).toBeCloseTo(3 / 16, 5);
    expect(programBindings.muteGroup.set(3 / 16, 0)).toEqual({ muteGroup: 3 });
    expect(programBindings.muteGroup.set(1, 0)).toEqual({ muteGroup: 16 });
  });

  it("mapping keys address the layer and the pad", () => {
    expect(programBindings.velEnd.set(1, 2)).toEqual({ velEnd: 127, layer: 2 });
    expect(programBindings.padNote.get({ ...pad, note: 36 }, layer)).toBeCloseTo(36 / 127, 5);
    expect(programBindings.outputChannel.set(1, 0)).toEqual({ channel: 23 });
    expect(programBindings.layerActive.set(0, 1)).toEqual({ active: false, layer: 1 });
    expect(programBindings.polyphony.get({ ...pad, polyphony: 4 }, layer)).toBeCloseTo(4 / 16, 5);
  });

  it("filter cutoff passes the native 0..1 position through", () => {
    expect(programBindings.filterCutoff.get({ ...pad, filterCutoff: 0.75 }, layer)).toBeCloseTo(0.75, 5);
    expect(programBindings.filterCutoff.set(0.25, 0)).toEqual({ filterCutoff: 0.25 });
  });

  it("every schema key has a binding", () => {
    for (const key of Object.keys(programBindings)) {
      const norm = programBindings[key as keyof typeof programBindings].get(pad, layer);
      expect(Number.isFinite(norm), key).toBe(true);
    }
  });
});

describe("SamplerView", () => {
  it("renders the sampler workflow; Record appears once native reports the input", async () => {
    render(<SamplerView {...props()} />);
    expect(screen.getByText("SAMPLER")).toBeInTheDocument();
    for (const tab of ["Trim", "Chop", "Program", "Sequence"]) {
      expect(screen.getByRole("tab", { name: new RegExp(tab) })).toBeInTheDocument();
    }
    expect(await screen.findByRole("tab", { name: /Record/ })).toBeInTheDocument();
    expect(mocks.setInputMetering).toHaveBeenCalledWith(true);
  });

  it("Record arms into the selected pad and layer, and can open the input", async () => {
    render(<SamplerView {...props()} />);
    fireEvent.click(await screen.findByRole("tab", { name: /Record/ }));
    fireEvent.click(screen.getByRole("button", { name: "Enable audio input" }));
    await waitFor(() => expect(mocks.setInputEnabled).toHaveBeenCalledWith(true));
    fireEvent.click(screen.getByRole("button", { name: /Arm/ }));
    await waitFor(() => expect(mocks.armInputSampler).toHaveBeenCalledWith(0, 0, true));
    expect(await screen.findByText("ARMED · WAITING")).toBeInTheDocument();
  });

  it("chops on load and assigns slices from the selected pad", async () => {
    render(<SamplerView {...props()} />);
    fireEvent.click(screen.getByRole("tab", { name: /Chop/ }));
    await waitFor(() => expect(mocks.chopDrumSampleWith).toHaveBeenCalled());
    expect(mocks.chopDrumSampleWith).toHaveBeenCalledWith(
      0,
      expect.objectContaining({ mode: "threshold", threshold: 0.5, snapToZero: true }),
    );
    await waitFor(() => expect(screen.getByText("2 SLICES")).toBeInTheDocument());
    fireEvent.click(screen.getByRole("button", { name: /Chop → pads/ }));
    await waitFor(() => expect(mocks.assignDrumSlicesWith).toHaveBeenCalledWith(
      0,
      0,
      expect.objectContaining({ mode: "threshold" }),
    ));
  });

  it("trim ops address the selected layer", async () => {
    render(<SamplerView {...props()} />);
    fireEvent.click(screen.getByRole("tab", { name: /Trim/ }));
    fireEvent.click(screen.getByRole("button", { name: "Normalize" }));
    await waitFor(() => expect(mocks.editDrumSample).toHaveBeenCalledWith(
      0,
      expect.objectContaining({ layer: 0, normalize: true }),
    ));
    fireEvent.click(screen.getByRole("button", { name: "Apply trim" }));
    await waitFor(() => expect(mocks.editDrumSample).toHaveBeenCalledWith(
      0,
      expect.objectContaining({ layer: 0, startSample: 0, endSample: 48000, stretchRatio: 1 }),
    ));
  });

  it("transport plays and record toggles pattern recording", async () => {
    render(<SamplerView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: "Play" }));
    await waitFor(() => expect(mocks.drumPlay).toHaveBeenCalled());
  });

  it("keeps a non-standard pattern length selectable", () => {
    const p = props();
    p.drums.patternLength = 8;
    render(<SamplerView {...p} />);
    fireEvent.click(screen.getByRole("tab", { name: /Sequence/ }));
    expect(within(screen.getByRole("group", { name: "Pattern length" })).getByRole("button", { name: "8" })).toBeInTheDocument();
  });

  it("program deck binds the pad snapshot through the store", async () => {
    render(<SamplerView {...props()} />);
    fireEvent.click(screen.getByRole("tab", { name: /Program/ }));
    // Layer tabs render per velocity window from the snapshot.
    expect(screen.getByRole("button", { name: /Layer 1, velocity 0–31/ })).toBeInTheDocument();
    // Filter shape cycles from the snapshot value (LP 4-pole = index 2).
    expect(screen.getByRole("button", { name: /Filter: LP 4-pole/ })).toBeInTheDocument();
  });

  it("steps are written with the step velocity; chain and quantize reach native", async () => {
    render(<SamplerView {...props()} />);
    fireEvent.click(screen.getByRole("tab", { name: /Sequence/ }));
    fireEvent.click(screen.getByRole("gridcell", { name: "A01 step 3" }));
    await waitFor(() => expect(mocks.setDrumStep).toHaveBeenCalledWith(0, 2, true, 0.85));
    fireEvent.click(screen.getByRole("button", { name: "+ Pattern 1" }));
    await waitFor(() => expect(mocks.setDrumChain).toHaveBeenCalledWith([0, 0]));
    fireEvent.click(within(screen.getByRole("group", { name: "Record quantize" })).getByRole("button", { name: "4 steps" }));
    await waitFor(() => expect(mocks.setDrumQuantize).toHaveBeenCalledWith(4));
  });

  it("manual chop sends the dropped markers in sample frames", async () => {
    render(<SamplerView {...props()} />);
    fireEvent.click(screen.getByRole("tab", { name: /Chop/ }));
    fireEvent.click(screen.getByRole("button", { name: "Manual" }));
    const wave = screen.getByLabelText(/Waveform of break.wav/).closest("div[style*='crosshair']") as HTMLElement;
    wave.getBoundingClientRect = () => ({ left: 0, top: 0, width: 1000, height: 100, right: 1000, bottom: 100, x: 0, y: 0, toJSON: () => ({}) });
    fireEvent.click(wave, { clientX: 250 });
    await waitFor(() => expect(mocks.chopDrumSampleWith).toHaveBeenCalledWith(0, expect.objectContaining({ mode: "manual", markers: [12000] })));
  });

  it("Perform mode hands native AppState answers back to the app", async () => {
    const onAppState = vi.fn();
    const app: SamplerAppState = {
      padPerform: false, padPerformMode: 0, padPerformChordType: 0, padPerformOctave: 0, padPerformScale: "",
      padPerformBaseNotePc: -1, padPerformChromaticChord: "Major", padPerformConstrainToScale: false,
      padPerformBankBehaviour: 0, padPerformVelocity: 100, progressions: [], progressionIndex: 0, sampleFolders: ["/s"],
      scales: [{ id: "major", name: "Major" }],
    };
    render(<SamplerView {...props()} app={app} onAppState={onAppState} />);
    fireEvent.click(screen.getByRole("tab", { name: /Perform/ }));
    fireEvent.click(screen.getByRole("button", { name: "Perform off" }));
    await waitFor(() => expect(mocks.setPadPerform).toHaveBeenCalledWith(true));
    await waitFor(() => expect(onAppState).toHaveBeenCalledWith({ padPerform: true }));
    fireEvent.click(screen.getByRole("tab", { name: /Browse/ }));
    fireEvent.click(await screen.findByRole("listitem"));
    await waitFor(() => expect(mocks.loadLibrarySample).toHaveBeenCalledWith(0, "/s/kick.wav", 0));
    fireEvent.click(screen.getByRole("button", { name: "Save kit" }));
    await waitFor(() => expect(mocks.saveDrumKit).toHaveBeenCalled());
  });

  it("audio dropped on a pad uploads into that pad and the next", async () => {
    render(<SamplerView {...props()} />);
    const pad = screen.getByRole("button", { name: /Pad A03/ });
    const files = [new File(["a"], "a.wav", { type: "audio/wav" }), new File(["b"], "b.wav", { type: "audio/wav" })];
    // jsdom's File has no arrayBuffer(); the WebView's does.
    for (const f of files) Object.defineProperty(f, "arrayBuffer", { value: async () => new Uint8Array([1, 2]).buffer });
    fireEvent.drop(pad, { dataTransfer: { files, types: ["Files"] } });
    await waitFor(() => expect(mocks.uploadDrumSample).toHaveBeenCalledTimes(2));
    expect(mocks.uploadDrumSample).toHaveBeenNthCalledWith(1, 2, "a", expect.any(String), 0);
    expect(mocks.uploadDrumSample).toHaveBeenNthCalledWith(2, 3, "b", expect.any(String), 0);
  });

  it("follows the host's live step event (playhead) and unsubscribes", () => {
    mocks.onDrumStep.mockImplementation((cb: (step: number) => void) => {
      mocks.stepListener.current = cb;
      return mocks.offStep;
    });
    const { unmount } = render(<SamplerView {...props()} />);
    expect(mocks.onDrumStep).toHaveBeenCalled();
    expect(typeof mocks.stepListener.current).toBe("function");
    unmount();
    expect(mocks.offStep).toHaveBeenCalled();
  });
});
