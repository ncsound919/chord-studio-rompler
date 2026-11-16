import { fireEvent, within, render, screen } from "@testing-library/react";
import { createMemoryStore } from "../store";
import { panels, previewBinding } from "../panels";
import { Pads, type PadInfo } from "../panels/Pads";

beforeAll(() => {
  // Canvas visualisers call getContext each frame; jsdom has none.
  HTMLCanvasElement.prototype.getContext = (() => null) as never;
  if (!("PointerEvent" in window)) {
    class PE extends MouseEvent { pointerId: number; constructor(type: string, init: PointerEventInit = {}) { super(type, init); this.pointerId = init.pointerId ?? 1; } }
    (window as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
    (globalThis as unknown as { PointerEvent: typeof PE }).PointerEvent = PE;
  }
});

describe("schema-bound panels", () => {
  it.each(Object.keys(panels))("%s renders every control when fully mapped", (id) => {
    const e = panels[id];
    const b = previewBinding(e.schema);
    const store = createMemoryStore(b.values, e.actions);
    render(<e.Panel store={store} map={b.map} presetName="TEST" {...e.props} />);
    expect(screen.getAllByRole("slider").length).toBeGreaterThan(5);
  });

  it.each(Object.keys(panels))("%s renders with nothing mapped (no crash, no controls)", (id) => {
    const e = panels[id];
    const store = createMemoryStore({}, []);
    const { container } = render(<e.Panel store={store} map={{}} presetName="TEST" {...e.props} />);
    expect(container.querySelectorAll('[role="slider"]').length).toBe(0);
  });

  it("host specs replace the panel's guessed ranges and options", () => {
    const e = panels.reverb;
    const store = createMemoryStore({ q: 1, pre: 0.5 });
    render(<e.Panel store={store} map={{ quality: "q", predelay: "pre" }} presetName="T"
      specs={{ quality: { spec: { options: ["Zero Latency", "Balanced", "Low CPU"] } }, predelay: { spec: { unit: "ms", min: 0, max: 500, skew: 0.5 } } }} />);
    // norm 1 on a 3-option host list is the last option, not the panel's own label
    expect(screen.getAllByText(/LOW CPU/i).length).toBeGreaterThan(0);
    // 0 + 500 * 0.5^(1/0.5) = 125 ms
    expect(screen.getByRole("slider", { name: "Pre-Delay" }).getAttribute("aria-valuetext")).toBe("125 ms");
  });

  it("an enable key gives the group an On/Off key and a bypassed state", () => {
    const e = panels.master;
    const store = createMemoryStore({ f: 0.5, on: 0 });
    render(<e.Panel store={store} map={{ eq1Freq: "f", eqOn: "on" }} presetName="T" />);
    expect(screen.getByRole("region", { name: "EQ, bypassed" })).toBeTruthy();
    fireEvent.click(screen.getByRole("button", { name: "Off" }));
    expect(store.get("on")).toBe(1);
    expect(screen.getByRole("region", { name: "EQ" })).toBeTruthy();
  });

  it("unmapped keys are hidden and mapped ones write through with a gesture", () => {
    const e = panels.delay;
    const store = createMemoryStore({ fb: 0.4, mixId: 0.3 });
    render(<e.Panel store={store} map={{ feedback: "fb", mix: "mixId", swing: "notInStore" }} presetName="T" />);
    expect(screen.queryByRole("slider", { name: "Swing" })).toBeNull();
    expect(screen.queryByRole("slider", { name: "Drive" })).toBeNull();
    fireEvent.keyDown(screen.getByRole("slider", { name: "Feedback" }), { key: "End" });
    expect(store.get("fb")).toBe(1);
    expect(store.log).toEqual(["start:fb", "end:fb"]);
  });

  it("enum keys write the normalised option value", () => {
    const e = panels.delay;
    const b = previewBinding(e.schema);
    const store = createMemoryStore(b.values);
    render(<e.Panel store={store} map={b.map} presetName="T" />);
    fireEvent.click(screen.getByRole("button", { name: "Ghost" }));
    expect(store.get("mode")).toBe(1);
    expect(store.log).toEqual(["start:mode", "end:mode"]);
  });

  it("actions only appear when the host supports them", () => {
    const e = panels.delay;
    const b = previewBinding(e.schema);
    const { rerender } = render(<e.Panel store={createMemoryStore(b.values, [])} map={b.map} presetName="T" />);
    expect(screen.queryByRole("button", { name: "Tap" })).toBeNull();
    rerender(<e.Panel store={createMemoryStore(b.values, ["tap"])} map={b.map} presetName="T" />);
    expect(screen.getByRole("button", { name: "Tap" })).toBeTruthy();
  });
});

describe("Pads", () => {
  const pads: PadInfo[] = Array.from({ length: 128 }, (_, i) => ({ index: i, name: `S${i}`, hasSample: i < 20 }));
  const rect = { left: 0, top: 0, width: 84, height: 70, right: 84, bottom: 70, x: 0, y: 0, toJSON() {} };
  it("centre hits are hardest; Full Level forces 127", () => {
    const hits: [number, number][] = [];
    const { rerender } = render(<Pads pads={pads} bank={0} selected={0} onSelect={() => {}} onTrigger={(p, v) => hits.push([p, v])} />);
    const pad = screen.getByRole("button", { name: "Pad A05, S4" });
    pad.getBoundingClientRect = () => rect;
    fireEvent.pointerDown(pad, { button: 0, clientX: 42, clientY: 35 });
    fireEvent.pointerDown(pad, { button: 0, clientX: 2, clientY: 2 });
    expect(hits[0]).toEqual([4, 1]);
    expect(hits[1][1]).toBeLessThan(0.5);
    rerender(<Pads pads={pads} bank={0} selected={0} onSelect={() => {}} onTrigger={(p, v) => hits.push([p, v])} fullLevel />);
    fireEvent.pointerDown(pad, { button: 0, clientX: 2, clientY: 2 });
    expect(hits[2]).toEqual([4, 1]);
  });
  it("16 Levels plays the selected pad at 16 velocities", () => {
    const hits: [number, number][] = [];
    render(<Pads pads={pads} bank={0} selected={7} onSelect={() => {}} onTrigger={(p, v) => hits.push([p, v])} sixteenLevels />);
    fireEvent.keyDown(screen.getByRole("button", { name: /Pad A16, velocity 127/ }), { key: "Enter" });
    fireEvent.keyDown(screen.getByRole("button", { name: /Pad A01, velocity 8/ }), { key: " " });
    expect(hits).toEqual([[7, 1], [7, 1 / 16]]);
  });
  it("lays out like the hardware: pad 1 bottom-left", () => {
    render(<Pads pads={pads} bank={1} selected={16} onSelect={() => {}} onTrigger={() => {}} />);
    const names = screen.getAllByRole("button").map((b) => b.getAttribute("aria-label")!.slice(4, 7));
    expect(names.slice(0, 4)).toEqual(["B13", "B14", "B15", "B16"]);
    expect(names.slice(12)).toEqual(["B01", "B02", "B03", "B04"]);
  });
});

import { SamplerPanel, type SamplerHost, type SamplerState } from "../panels/SamplerPanel";
import { PluginFrame } from "../panels/PluginFrame";

function samplerState(over: Partial<SamplerState> = {}): SamplerState {
  return {
    bpm: 92, pads: Array.from({ length: 128 }, (_, i) => ({ index: i, name: i === 0 ? "Kick" : "", hasSample: i === 0 })),
    bank: 0, selected: 0, sample: { name: "loop.wav" },
    slices: [{ start: 0, end: 0.5 }, { start: 0.5, end: 1 }],
    chop: { mode: "threshold", threshold: 0.5, regions: 16, bpm: 90, sliceBeats: 1, minLengthMs: 50, snapToZero: true },
    trim: { start: 0, end: 1, fadeInMs: 0, fadeOutMs: 0, gainDb: 0, stretchRatio: 1 },
    layer: 0, layers: [{ hasSample: true, name: "loop", velStart: 0, velEnd: 127 }],
    pattern: [], patternLength: 16, patternIndex: 0, patternCount: 8, step: 0,
    playing: false, recording: false, swing: 0, grid: 4, chainMode: false, ...over,
  };
}
const noop = () => {};
function samplerHost(over: Partial<SamplerHost> = {}): SamplerHost {
  return {
    trigger: noop, selectPad: noop, selectBank: noop, setChop: noop, assignSlices: noop, setTrim: noop, applyTrim: noop,
    trimOp: noop, undo: noop, selectLayer: noop, toggleStep: noop, transport: noop, setSwing: noop, setGrid: noop,
    setPatternLength: noop, selectPattern: noop, loadSample: noop, clearPattern: noop, setChainMode: noop, auditionSlice: vi.fn(), ...over,
  } as SamplerHost;
}
const program = { store: createMemoryStore({}), map: {} };

describe("sampler honesty", () => {
  it("offers Manual chop only when the host can place markers", () => {
    const { unmount } = render(<SamplerPanel state={samplerState()} host={samplerHost()} program={program} initialMode="chop" />);
    expect(screen.queryByRole("button", { name: "Manual" })).toBeNull();
    unmount();
    render(<SamplerPanel state={samplerState()} host={samplerHost({ placeMarker: vi.fn() })} program={program} initialMode="chop" />);
    expect(screen.getByRole("button", { name: "Manual" })).toBeTruthy();
  });

  it("slice keys are disabled until the slices are on pads", () => {
    const host = samplerHost();
    render(<SamplerPanel state={samplerState({ slicesOnPads: false })} host={host} program={program} initialMode="chop" />);
    const key = screen.getByRole("button", { name: /Slice 1 \(put the slices on pads/ });
    expect((key as HTMLButtonElement).disabled).toBe(true);
  });

  it("shows no duration/rate it doesn't know, and no fake kit name", () => {
    render(<SamplerPanel state={samplerState({ sample: { name: "loop.wav" } })} host={samplerHost()} program={program} initialMode="trim" />);
    expect(screen.queryByText(/ s ·/)).toBeNull();
    expect(screen.queryByRole("button", { name: "Previous preset" })).toBeNull();
  });

  it("digits 1-5 pick the workflow mode and mark the event handled", () => {
    render(<SamplerPanel state={samplerState()} host={samplerHost()} program={program} initialMode="trim" />);
    const tab = screen.getByRole("tab", { name: /Chop/ });
    const notPrevented = fireEvent.keyDown(tab, { key: "3" });
    expect(notPrevented).toBe(false);
    expect(screen.getByRole("tab", { name: /Chop/ }).getAttribute("aria-selected")).toBe("true");
  });

  it("mute groups stop at 16 like the engine", () => {
    render(<SamplerPanel state={samplerState()} host={samplerHost()} program={{ store: createMemoryStore({ mg: 1 }), map: { muteGroup: "mg" } }} initialMode="program" />);
    expect(screen.getByRole("slider", { name: "Mute group" }).getAttribute("aria-valuetext")).toBe("16");
  });

  it("Browse and Perform modes exist only when the host supports them", () => {
    const { unmount } = render(<SamplerPanel state={samplerState()} host={samplerHost()} program={program} initialMode="trim" />);
    expect(screen.queryByRole("tab", { name: /Browse/ })).toBeNull();
    expect(screen.queryByRole("tab", { name: /Perform/ })).toBeNull();
    unmount();
    const perform = {
      settings: { on: false, mode: 4, chordType: 0, octave: 0, scale: "", basePc: -1, chromaticChord: "Major", constrain: false, bankBehaviour: 0, velocity: 100 },
      scales: [], chromaticChords: ["Major"], progressions: [{ name: "P1", chords: ["C", "F"] }, { name: "P2", chords: [] }], progressionIndex: 0,
      set: vi.fn(), save: vi.fn(), selectProgression: vi.fn(),
    };
    render(<SamplerPanel state={samplerState()} host={samplerHost({ perform, fileActions: [{ title: "Kit", actions: [{ label: "Save kit", run: vi.fn() }] }] })} program={program} initialMode="perform" />);
    expect(screen.getByRole("tab", { name: /Browse/ })).toBeTruthy();
    fireEvent.click(screen.getByRole("button", { name: "Next progression" }));
    expect(perform.selectProgression).toHaveBeenCalledWith(1);
    // Progression I/O keys only appear when the host wires them.
    expect(screen.queryByRole("button", { name: "Import" })).toBeNull();
    fireEvent.click(screen.getByRole("button", { name: "Perform off" }));
    expect(perform.set).toHaveBeenCalledWith({ on: true });
  });

  it("library click loads onto the selected pad; chain and quantize reach the host", () => {
    const library = { folders: ["/s"], files: [{ name: "kick.wav", path: "/s/kick.wav", folder: 0 }], load: vi.fn(), addFolder: vi.fn(), removeFolder: vi.fn(), refresh: vi.fn() };
    const { unmount } = render(<SamplerPanel state={samplerState()} host={samplerHost({ library })} program={program} initialMode="browse" />);
    fireEvent.click(screen.getByRole("listitem"));
    expect(library.load).toHaveBeenCalledWith("/s/kick.wav");
    unmount();
    const setChain = vi.fn(), setRecordQuantize = vi.fn();
    render(<SamplerPanel state={samplerState({ chain: [1], patternIndex: 2 })} host={samplerHost({ setChain, setRecordQuantize })} program={program} initialMode="sequence" />);
    fireEvent.click(screen.getByRole("button", { name: "+ Pattern 3" }));
    expect(setChain).toHaveBeenCalledWith([1, 2]);
    fireEvent.click(within(screen.getByRole("group", { name: "Record quantize" })).getByRole("button", { name: "2 steps" }));
    expect(setRecordQuantize).toHaveBeenCalledWith(2);
  });

  it("time signature, row mute and song repeats reach the host", () => {
    const setBeatsPerBar = vi.fn(), setRowMute = vi.fn(), setChainRepeats = vi.fn(), setChain = vi.fn();
    render(<SamplerPanel
      state={samplerState({ chain: [0, 1], chainRepeats: [1, 1], rowMutes: [0], selected: 0 })}
      host={samplerHost({ setBeatsPerBar, setRowMute, setChainRepeats, setChain })}
      program={program} initialMode="sequence" />);
    fireEvent.click(within(screen.getByRole("group", { name: "Time signature" })).getByRole("button", { name: "3/4" }));
    expect(setBeatsPerBar).toHaveBeenCalledWith(3);
    fireEvent.click(screen.getByRole("button", { name: "Mute A01" }));
    expect(setRowMute).toHaveBeenCalledWith(0, false);
    fireEvent.click(screen.getByRole("button", { name: "Last ×1" }));
    expect(setChainRepeats).toHaveBeenCalledWith([1, 2]);
  });

  it("Undo disables when the engine has nothing to undo", () => {
    render(<SamplerPanel state={samplerState({ canUndo: false })} host={samplerHost()} program={program} initialMode="trim" />);
    expect((screen.getByRole("button", { name: "Undo" }) as HTMLButtonElement).disabled).toBe(true);
  });

  it("mapping page warns when a lower layer wins an overlapping velocity range", () => {
    const layers = [{ hasSample: true, name: "a", velStart: 0, velEnd: 100 }, { hasSample: true, name: "b", velStart: 90, velEnd: 127 }];
    render(<SamplerPanel state={samplerState({ layers, layer: 1 })} host={samplerHost()} program={{ store: createMemoryStore({ vs: 0 }), map: { velStart: "vs" } }} initialMode="program" initialProgramPage="map" />);
    expect(screen.getByText(/Overlaps L1 \(0–100\)/)).toBeTruthy();
  });

  it("preset arrows render only when stepping is wired", () => {
    const { unmount } = render(<PluginFrame name="X" tag="T" subtitle="S" presetName="Kit" screen={null}>{null}</PluginFrame>);
    expect(screen.queryByRole("button", { name: "Next preset" })).toBeNull();
    unmount();
    render(<PluginFrame name="X" tag="T" subtitle="S" presetName="Kit" onPresetStep={noop} screen={null}>{null}</PluginFrame>);
    expect(screen.getByRole("button", { name: "Next preset" })).toBeTruthy();
  });
});
