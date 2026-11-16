import { describe, expect, it } from "vitest";
import type { ParamDef } from "../types";
import { bandGainDb, type Band } from "./curve";
import { channelStripBands, masterBands } from "./eq";
import { bypassParam, isEqGroup } from "./groups";
import { defaultNorm, specOf } from "./knobSpec";
import { toValue } from "../console-ui";

const p = (id: string, value: number, extra: Partial<ParamDef> = {}): ParamDef => ({
  id, name: id, group: "EQ", type: "float", min: 0, max: 1, value, ...extra,
});
const b = (id: string, value: number): ParamDef => ({ ...p(id, value), type: "bool" });

describe("UI matches the DSP", () => {
  it("bypass chips use the module's real switch, not the first bool", () => {
    const eq = [b("hpfOn", 1), b("eqOn", 1)];
    expect(bypassParam("channel_strip", "EQ", eq)?.id).toBe("eqOn");
    expect(bypassParam("channel_strip", "Dynamics", [b("dynPreEq", 0), b("compOn", 1)])?.id).toBe("compOn");
    expect(bypassParam("channel_strip", "Output", [b("mono", 0)])).toBeUndefined();
  });

  it("recognises the EQ group by the names native actually sends", () => {
    expect(isEqGroup("EQ")).toBe(true);
    expect(isEqGroup("Equalizer")).toBe(true);
    expect(isEqGroup("Dynamic EQ")).toBe(false);
  });

  it("cuts are Butterworth cascades: -3 dB at cutoff at every slope", () => {
    for (const order of [1, 2, 3, 4]) {
      const hp: Band = { id: "hpf", kind: "highPass", freqId: "f", freq: 200, gain: 0, q: 0.707, on: true, order };
      expect(bandGainDb(hp, 200)).toBeCloseTo(-3.01, 1);
    }
  });

  it("HP/LP follow their own switches even when the EQ is off", () => {
    const bands = channelStripBands([b("eqOn", 0), b("hpfOn", 1), p("hpfFreq", 100), p("lpfFreq", 12000), b("lpfOn", 1)]);
    expect(bands.find((x) => x.id === "hpf")?.on).toBe(true);
    expect(bands.find((x) => x.id === "lpf")?.on).toBe(true);
    expect(bands.find((x) => x.id === "lm")?.on).toBe(false);
  });

  it("notch/band-pass/all-pass bands have no gain to drag", () => {
    const shapes = { choices: ["Bell", "Low Shelf", "High Shelf", "Notch", "Band Pass", "All Pass"], type: "choice" as const, max: 5 };
    const bands = channelStripBands([b("eqOn", 1), p("lmfGain", 6), p("lmfShape", 3, shapes)]);
    const lm = bands.find((x) => x.id === "lm")!;
    expect(lm.kind).toBe("notch");
    expect(lm.gain).toBe(0);
    expect(lm.gainId).toBeUndefined();
  });

  it("master mid bands use the DSP's Q of 1.0", () => {
    expect(masterBands([b("eqOn", 1)]).filter((x) => x.kind === "peak").every((x) => x.q === 1)).toBe(true);
  });

  it("knobs use the host skew and reset to the host default", () => {
    const cutoff = p("freq", 700, { min: 200, max: 2500, skew: 0.4, default: 700, unit: "Hz" });
    const spec = specOf(cutoff);
    expect(spec.skew).toBe(0.4);
    expect(toValue(defaultNorm(cutoff), spec)).toBeCloseTo(700, 3);
    // JUCE: 200 + 2300 * 0.5^(1/0.4)
    expect(toValue(0.5, spec)).toBeCloseTo(200 + 2300 * Math.pow(0.5, 1 / 0.4), 3);
  });
});
