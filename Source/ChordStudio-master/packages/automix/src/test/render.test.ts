import { describe, expect, it } from "vitest";
import { measureLoudness } from "../dsp/loudness.js";
import { renderChain } from "../render/chain.js";
import { applyFaderPan } from "../render/mix.js";
import { sine, stereo } from "./synth.js";

const FS = 48000;

describe("renderer", () => {
  it("+6 dB trim measures +6 LU", () => {
    const m = [sine(1000, 3, FS, 0.5)];
    const before = measureLoudness(m, FS).integrated;
    const after = renderChain(
      [{ type: "trim", gainDb: { value: 6, unit: "dB", prov: { kind: "rule", rule: "t" } } }],
      m,
      FS,
    );
    expect(measureLoudness(after, FS).integrated - before).toBeCloseTo(6, 1);
  });

  it("limiter holds true peak near the ceiling", () => {
    const hot = [sine(100, 2, FS, 1.5)];
    const out = renderChain(
      [{
        type: "limiter",
        ceilingDbtp: { value: -1, unit: "dBTP", prov: { kind: "rule", rule: "t" } },
        driveDb: { value: 0, unit: "dB", prov: { kind: "rule", rule: "t" } },
        releaseMs: { value: 50, unit: "ms", prov: { kind: "handtuned" } },
      }],
      hot,
      FS,
    );
    const peak = Math.max(...out[0].map(Math.abs));
    expect(20 * Math.log10(peak)).toBeLessThan(-0.5);
  });

  it("dyneq cuts a hot band up to its range and passes quiet bands", () => {
    const hot = [sine(200, 2, FS, 0.4)];
    const stage = {
      type: "dyneq",
      freq: { value: 200, unit: "Hz", prov: { kind: "rule" as const, rule: "t" } },
      q: { value: 2.5, prov: { kind: "rule" as const, rule: "t" } },
      thresholdDb: { value: -30, unit: "dB", prov: { kind: "rule" as const, rule: "t" } },
      rangeDb: { value: 4, unit: "dB", prov: { kind: "rule" as const, rule: "t" } },
    } as const;
    const out = renderChain([stage], hot, FS);
    const before = measureLoudness(hot, FS).integrated;
    const after = measureLoudness(out, FS).integrated;
    // Band envelope well above threshold -> full 4 dB range applies.
    expect(before - after).toBeGreaterThan(2.5);
    expect(before - after).toBeLessThan(5.5);
    // Far above threshold in level terms would still cap at the range.
    const quiet = [sine(200, 2, FS, 0.004)];
    const qout = renderChain(
      [{ ...stage, thresholdDb: { value: -20, unit: "dB", prov: { kind: "rule" as const, rule: "t" } } }],
      quiet,
      FS,
    );
    const qb = measureLoudness(quiet, FS).integrated;
    const qa = measureLoudness(qout, FS).integrated;
    expect(Math.abs(qb - qa)).toBeLessThan(1.0);
  });

  it("24 dB/oct filters cut steeper than 12 dB/oct", () => {
    const m = [sine(100, 3, FS, 0.5)];
    const mk = (slope: 12 | 24) => ({
      type: "filter",
      mode: "highpass",
      freq: { value: 400, unit: "Hz", prov: { kind: "rule" as const, rule: "t" } },
      slope,
    }) as const;
    const l12 = measureLoudness(renderChain([mk(12)], m, FS), FS).integrated;
    const l24 = measureLoudness(renderChain([mk(24)], m, FS), FS).integrated;
    // Two octaves below cutoff: 24 dB/oct removes clearly more.
    expect(l12 - l24).toBeGreaterThan(6);
  });

  it("pan follows a constant-power balance law", () => {
    const x = sine(440, 1, FS, 0.5);
    const g = Math.SQRT1_2;
    const [cL, cR] = applyFaderPan([x, Float32Array.from(x)], 0, 0);
    expect(cL[100]).toBeCloseTo(x[100] * g, 6);
    expect(cR[100]).toBeCloseTo(x[100] * g, 6);
    // Hard-panned stereo keeps its image: left stays, right mutes and back.
    const left = [x, new Float32Array(x.length)];
    const [hL, hR] = applyFaderPan(left, 0, -1);
    expect(hL[100]).toBeCloseTo(x[100], 6);
    expect(hR[100]).toBeCloseTo(0, 6);
    const [hL2, hR2] = applyFaderPan(left, 0, 1);
    expect(hL2[100]).toBeCloseTo(0, 6);
    expect(hR2[100]).toBeCloseTo(0, 6);
  });

  it("unrendered v1 stages pass audio through", () => {
    const m = stereo(sine(440, 1, FS, 0.4));
    const out = renderChain(
      [
        { type: "transient", attack: { value: 0, prov: { kind: "rule", rule: "t" } }, sustain: { value: 0, prov: { kind: "rule", rule: "t" } } },
        { type: "width", amount: { value: 1, prov: { kind: "rule", rule: "t" } } },
      ],
      m,
      FS,
    );
    expect(out[0]).toEqual(m[0]);
  });
});
