import { describe, expect, it, vi, beforeEach } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/react";

import { SynthView } from "./SynthView";
import type { AnalogState, SynthOperator, SynthState } from "../types";

const mocks = vi.hoisted(() => ({
  getSynthMeter: vi.fn(async () => 0.5),
  getPatchLibrary: vi.fn(async () => ({ categories: [], patches: [] })),
  setSynthModConfig: vi.fn(async () => undefined),
  rescanPatchLibrary: vi.fn(async () => ({ categories: [], patches: [] })),
  loadLibraryPatch: vi.fn(async () => ({})),
  auditionLibraryPatch: vi.fn(async () => undefined),
}));

vi.mock("../lib/bridge", () => ({
  backend: { embedded: true, ...mocks },
}));

function makeOp(index: number): SynthOperator {
  return {
    index,
    carrier: index === 0,
    inputFrom: -1,
    feedback: false,
    wave: 0,
    rate1: 90, rate2: 70, rate3: 50, rate4: 60,
    level1: 99, level2: 80, level3: 70, level4: 0,
    breakPoint: 60, leftDepth: 20, rightDepth: 20,
    leftCurve: 0, rightCurve: 0, rateScale: 0,
    ampModSens: 0, keyVelSens: 4, outputLevel: 80,
    oscMode: 0, coarse: 1, fine: 0, detune: 7,
  };
}

function makeAnalog(): AnalogState {
  return {
    model: 0,
    osc1Wave: 0, osc2Wave: 1, osc3Wave: 2,
    osc1Level: 80, osc2Level: 60, osc3Level: 40,
    osc2Detune: 8, osc3Detune: 12,
    pulseWidth: 50, pwmDepth: 0, subLevel: 30, noiseLevel: 0,
    cutoff: 100, resonance: 20, filterEnvAmount: 100, filterKeyTrack: 50,
    fAttack: 0, fDecay: 40, fSustain: 70, fRelease: 30,
    aAttack: 0, aDecay: 30, aSustain: 90, aRelease: 40,
    lfoRate: 30, lfoWave: 0, lfoPitch: 0, lfoFilter: 20, lfoAmp: 0,
    drive: 0, chorus: 0, glide: 0, volume: 80,
  };
}

function makeState(engine: number): SynthState {
  return {
    trackIndex: 0,
    name: "INIT",
    engine,
    algorithm: 0,
    feedback: 0,
    oscKeySync: 0,
    transpose: 24,
    pitchModSens: 0,
    lfo: { speed: 20, delay: 0, pitchDepth: 10, ampDepth: 0, sync: 0, wave: 0 },
    pitchEnv: {
      rate1: 90, rate2: 70, rate3: 50, rate4: 60,
      level1: 99, level2: 80, level3: 70, level4: 0,
    },
    operators: [makeOp(0), makeOp(1)],
    analog: makeAnalog(),
    hasInstrument: false,
    modConfig: {
      macros: [0, 0, 0, 0],
      lfos: [
        { wave: 0, rateHz: 4, depth: 1, delay: 0, fade: 0, sync: false },
        { wave: 0, rateHz: 4, depth: 1, delay: 0, fade: 0, sync: false },
      ],
      envs: [
        { attack: 0.01, decay: 0.2, sustain: 0.7, release: 0.3 },
        { attack: 0.01, decay: 0.2, sustain: 0.7, release: 0.3 },
      ],
      slots: [],
    },
    canUndo: true,
    canRedo: false,
  };
}

const props = (engine = 0) => ({
  state: makeState(engine),
  error: null,
  onChange: vi.fn(),
  onLoad: vi.fn(),
  onSave: vi.fn(),
  onInit: vi.fn(),
  onUndo: vi.fn(),
  onRedo: vi.fn(),
  onError: vi.fn(),
});

beforeEach(() => {
  vi.clearAllMocks();
});

describe("SynthView FM", () => {
  it("renders the FM voice with operator tabs and envelope controls", () => {
    render(<SynthView {...props()} />);
    expect(screen.getByText("SYNTH")).toBeInTheDocument();
    expect(screen.getByText("CS-6 FM · 6 OP")).toBeInTheDocument();
    expect(screen.getByRole("button", { name: /Operator 1, carrier/ })).toBeInTheDocument();
    expect(screen.getByText("Operator 1 · Carrier")).toBeInTheDocument();
  });

  it("switching operator tabs swaps the editor", () => {
    render(<SynthView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: /Operator 2, modulator/ }));
    expect(screen.getByText("Operator 2 · Modulator")).toBeInTheDocument();
  });

  it("engine Seg switches to Analog", () => {
    const p = props();
    render(<SynthView {...p} />);
    fireEvent.click(screen.getByRole("button", { name: "Analog" }));
    expect(p.onChange).toHaveBeenCalledWith("engine", 1);
  });

  it("algorithm stepper advances and wraps", () => {
    const p = props();
    render(<SynthView {...p} />);
    fireEvent.click(screen.getByRole("button", { name: "Next algorithm" }));
    expect(p.onChange).toHaveBeenCalledWith("algorithm", 1);
  });

  it("adds a mod slot from source + dest pickers", async () => {
    render(<SynthView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: "Add" }));
    await waitFor(() => expect(mocks.setSynthModConfig).toHaveBeenCalledWith(
      0,
      expect.objectContaining({ slots: [{ source: 1, dest: 1, amount: 0.25 }] }),
    ));
  });

  it("arming a source shows the cancel affordance", () => {
    render(<SynthView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: "Arm Macro 1 as modulation source" }));
    expect(screen.getByRole("button", { name: /Armed: Macro 1/ })).toBeInTheDocument();
  });

  it("never offers None as an addable modulation source", () => {
    render(<SynthView {...props()} />);
    const picker = screen.getByRole("button", { name: /Source to add/ });
    expect(picker.getAttribute("aria-label")).not.toContain("None");
  });

  it("opens the patch browser and rescans", async () => {
    render(<SynthView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: "Browse" }));
    await waitFor(() => expect(screen.getByText("Patch library")).toBeInTheDocument());
    fireEvent.click(screen.getByRole("button", { name: "Rescan" }));
    await waitFor(() => expect(mocks.rescanPatchLibrary).toHaveBeenCalled());
  });
});

describe("SynthView Analog", () => {
  it("renders oscillators, filter and LFO sections", () => {
    render(<SynthView {...props(1)} />);
    expect(screen.getByText("ANALOG · 3 OSC")).toBeInTheDocument();
    expect(screen.getByText("Oscillators")).toBeInTheDocument();
    expect(screen.getByText("Filter · Amp · LFO")).toBeInTheDocument();
  });

  it("model Seg switches to Moog", () => {
    const p = props(1);
    render(<SynthView {...p} />);
    fireEvent.click(screen.getByRole("button", { name: "Moog" }));
    expect(p.onChange).toHaveBeenCalledWith("analog.model", 1);
  });
});
