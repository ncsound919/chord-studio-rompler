import { describe, expect, it, vi } from "vitest";
import { render, screen } from "@testing-library/react";
import type { ParamDef, PluginState } from "../types";
import { toNorm, toValue } from "../console-ui/param";
import { createNativeStore, hostNorm, hostValue, panelActionsFor, panelFrame, panelSpectrum, specOf, specsFor, type NativeSource } from "./nativePanel";
import { fireEvent } from "@testing-library/react";
import { NativePanelHost } from "./NativePanelHost";

const f = (id: string, min: number, max: number, def: number, skew?: number, unit?: string): ParamDef =>
  ({ id, name: id, group: "G", type: "float", min, max, value: def, default: def, skew, unit });

describe("hostNorm/hostValue follow the host skew", () => {
  it.each([
    ["linear", f("a", -24, 12, 0)],
    ["skew .5 (Time)", f("timeMs", 1, 2000, 375, 0.5, "ms")],
    ["skew .4 (cut)", f("lowCut", 20, 1000, 120, 0.4, "Hz")],
    ["0..1", f("mix", 0, 1, 0.3)],
  ])("round-trips %s", (_n, p) => {
    for (const v of [p.min, p.min + (p.max - p.min) * 0.1, p.default ?? p.min, p.max]) {
      expect(hostValue(p, hostNorm(p, v))).toBeCloseTo(v, 4);
    }
  });

  it("matches JUCE NormalisableRange: norm = ((v-min)/(max-min))^skew", () => {
    const p = f("timeMs", 1, 2000, 375, 0.5, "ms");
    expect(hostNorm(p, 375)).toBeCloseTo(Math.pow((375 - 1) / 1999, 0.5), 8);
  });

  it("choice and bool", () => {
    const c: ParamDef = { id: "mode", name: "Mode", group: "G", type: "choice", min: 0, max: 5, value: 3, default: 0, choices: ["a", "b", "c", "d", "e", "f"] };
    expect(hostNorm(c, 3)).toBeCloseTo(0.6);
    expect(hostValue(c, 0.6)).toBe(3);
    const b: ParamDef = { id: "sync", name: "Sync", group: "G", type: "bool", min: 0, max: 1, value: 1, default: 1 };
    expect(hostNorm(b, 1)).toBe(1);
    expect(hostValue(b, 0.2)).toBe(0);
  });
});

describe("display spec agrees with the host mapping", () => {
  it("panel toValue/toNorm on the host spec reproduces the host value", () => {
    const p = f("timeMs", 1, 2000, 375, 0.5, "ms");
    const spec = specOf(p)!;
    expect(toValue(hostNorm(p, 375), spec)).toBeCloseTo(375, 3);
    expect(toNorm(375, spec)).toBeCloseTo(hostNorm(p, 375), 6);
  });
  it("unit-less 0..1 reads as percent, and a panel log curve cannot leak in", () => {
    const p = f("mix", 0, 1, 0.3);
    const spec = specOf(p)!;
    expect(spec).toMatchObject({ min: 0, max: 100, unit: "%", curve: "lin" });
    expect(toValue(hostNorm(p, 0.3), spec)).toBeCloseTo(30, 6);
  });
  it("reset target is the host default, not the min", () => {
    const state = { params: [f("timeMs", 1, 2000, 375, 0.5, "ms")], panelMap: { timeMs: "timeMs" } } as unknown as PluginState;
    expect(specsFor(state).timeMs.def).toBeCloseTo(hostNorm(state.params[0], 375), 8);
    expect(specsFor(state).timeMs.def).toBeGreaterThan(0);
  });
});

describe("store", () => {
  const p = f("timeMs", 1, 2000, 375, 0.5, "ms");
  const mk = () => {
    const onChange = vi.fn(); const gesture = vi.fn(); const runAction = vi.fn();
    const src: NativeSource = { byId: new Map([[p.id, p]]), actions: ["tap"], onChange, gesture, runAction };
    const s = createNativeStore(); s.update(src);
    return { s, onChange, gesture, runAction };
  };
  it("reads normalised, writes REAL units to the host", () => {
    const { s, onChange } = mk();
    expect(s.get("timeMs")).toBeCloseTo(hostNorm(p, 375), 8);
    s.set("timeMs", hostNorm(p, 500));
    expect(onChange).toHaveBeenCalledWith("timeMs", expect.closeTo(500, 3));
  });
  it("unknown ids are unbound; only registered actions are reported", () => {
    const { s, runAction } = mk();
    expect(s.get("nope")).toBeUndefined();
    expect(s.hasAction!("tap")).toBe(true);
    expect(s.hasAction!("dice")).toBe(false);
    s.action!("tap");
    expect(runAction).toHaveBeenCalledWith("tap");
  });
  it("forwards gesture brackets", () => {
    const { s, gesture } = mk();
    s.gesture!("timeMs", "start"); s.gesture!("timeMs", "end");
    expect(gesture.mock.calls).toEqual([["timeMs", "start"], ["timeMs", "end"]]);
  });
});

describe("NativePanelHost", () => {
  it("draws only controls the plugin maps (no placebo controls)", () => {
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class { observe() {} disconnect() {} unobserve() {} };
    const params = [
      f("feedback", 0, 1.1, 0.35, 1), f("mix", 0, 1, 0.3), f("output", -24, 12, 0, 1, "dB"),
    ];
    const state = {
      plugin: "delay", title: "Delay", subtitle: "", viz: "delay", params, panel: "delay",
      panelMap: { feedback: "feedback", mix: "mix", output: "output" }, panelActions: [],
    } as unknown as PluginState;
    const peaks = { current: { in: 0, outL: 0, outR: 0, gr: 0 } };
    render(<NativePanelHost state={state} peaks={peaks} onChange={() => {}} onPresetIndex={() => {}} />);
    expect(screen.getAllByText(/feedback/i).length).toBeGreaterThan(0);
    expect(screen.queryByText(/swing/i)).toBeNull();
    expect(screen.queryByText(/freeze/i)).toBeNull();
    expect(screen.queryByRole("button", { name: /^tap$/i })).toBeNull();
  });

  it("never passes the registry's preview props (demo sample names) to a plugin", () => {
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class { observe() {} disconnect() {} unobserve() {} };
    const state = {
      plugin: "retro_color", title: "Lo-Fi", subtitle: "", viz: "sample", params: [f("noiseLevel", 0, 1, 0.25)], panel: "lofi",
      panelMap: { noiseLevel: "noiseLevel" }, panelActions: [],
    } as unknown as PluginState;
    const peaks = { current: { in: 0, outL: 0, outR: 0, gr: 0 } };
    render(<NativePanelHost state={state} peaks={peaks} onChange={() => {}} onPresetIndex={() => {}} />);
    expect(screen.queryByText(/crackle_rec_01/)).toBeNull();
    // no sampleName reported -> the plugin has no loader -> no Load key
    expect(screen.queryByRole("button", { name: "Load" })).toBeNull();
  });

  it("Load runs the host's file chooser when the plugin reports a sample", () => {
    (globalThis as unknown as { ResizeObserver: unknown }).ResizeObserver = class { observe() {} disconnect() {} unobserve() {} };
    const state = {
      plugin: "retro_color", title: "Lo-Fi", subtitle: "", viz: "sample", params: [f("noiseLevel", 0, 1, 0.25)], panel: "lofi",
      panelMap: { noiseLevel: "noiseLevel" }, panelActions: [], sampleName: "dust.wav",
    } as unknown as PluginState;
    const peaks = { current: { in: 0, outL: 0, outR: 0, gr: 0 } };
    const load = vi.fn();
    render(<NativePanelHost state={state} peaks={peaks} onChange={() => {}} onPresetIndex={() => {}} onLoadSample={load} />);
    expect(screen.getByText("dust.wav")).toBeTruthy();
    fireEvent.click(screen.getByRole("button", { name: "Load" }));
    expect(load).toHaveBeenCalledTimes(1);
  });
});

describe("live display adapters", () => {
  it("spectrum: linear dB bins -> log-spaced 0..1; empty -> zeros (never a synthetic preview)", () => {
    expect(Array.from(panelSpectrum([]))).toEqual(new Array(84).fill(0));
    expect(Array.from(panelSpectrum(undefined)).every((v) => v === 0)).toBe(true);
    // 1024 bins over 24 kHz; put a 0 dB peak at 1 kHz and -90 dB elsewhere.
    const bins = new Array(1024).fill(-100);
    const k = Math.floor((1000 / 24000) * 1024);
    bins[k] = 0;
    const s = panelSpectrum(bins, 24000);
    const i1k = Math.floor(Math.log(1000 / 20) / Math.log(1000) * 84);
    const hot = Array.from(s).map((v, i) => (v > 0.9 ? i : -1)).filter((i) => i >= 0);
    expect(hot.length).toBeGreaterThanOrEqual(1);
    expect(hot.every((i) => Math.abs(i - i1k) <= 1)).toBe(true);
    expect(Math.max(...Array.from(s).filter((_, i) => Math.abs(i - i1k) > 2))).toBe(0);
  });

  it("file actions are offered only when the plugin reports a sample", () => {
    expect(panelActionsFor({ panelActions: ["dice"] } as unknown as PluginState)).toEqual(["dice"]);
    expect(panelActionsFor({ panelActions: [], sampleName: "x.wav" } as unknown as PluginState)).toContain("loadNoise");
  });

  it("master analysis passes through untouched (loudness, band activity, scope, tonal balance)", () => {
    const viz = { lufs: { momentary: -9, shortTerm: -10, integrated: -11, lra: 5 }, truePeakDb: -1, meters: { in: 0.5, outL: 0.6, outR: 0.7, gr: 2 },
      dynGr: [1, 2, 3, 4], deqGain: [0, -3, 0, 0], correlation: 0.5, scopeL: [0.1], scopeR: [0.2], tonal: [1, 2], compareMatchDb: 6, latency: 98 };
    expect(panelFrame(viz)).toMatchObject(viz);
    expect(panelFrame(undefined).lufs).toBeUndefined();
  });

  it("delay echo train: flattened [ms, level] pairs become taps; absent = undefined (renderer keeps its own)", () => {
    const f = panelFrame({ echoL: [250, 1, 500, 0.5], echoR: [375, 0.8], duckGain: 0.6 });
    expect(f.left).toEqual([{ ms: 250, level: 1 }, { ms: 500, level: 0.5 }]);
    expect(f.right).toEqual([{ ms: 375, level: 0.8 }]);
    expect(f.duck).toBe(0.6);
    expect(panelFrame({}).left).toBeUndefined();
  });
});
