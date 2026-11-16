import { describe, expect, it } from "vitest";
import { bandGainDb, type Band } from "./curve";

const peak = (gain: number): Band => ({
  id: "p", kind: "peak", freqId: "f", gainId: "g", freq: 1000, gain, q: 1, on: true,
});

describe("bandGainDb", () => {
  it("is unity when the band gain is 0 dB", () => {
    expect(bandGainDb(peak(0), 1000)).toBeCloseTo(0, 5);
    expect(bandGainDb(peak(0), 100)).toBeCloseTo(0, 5);
  });

  it("matches the requested gain at the peak centre", () => {
    expect(bandGainDb(peak(6), 1000)).toBeCloseTo(6, 1);
    expect(bandGainDb(peak(-6), 1000)).toBeCloseTo(-6, 1);
  });

  it("rolls off a high-pass well below cutoff", () => {
    const hp: Band = { id: "h", kind: "highPass", freqId: "f", freq: 1000, gain: 0, q: 0.707, on: true };
    expect(bandGainDb(hp, 20)).toBeLessThan(-30);
  });

  it("rolls off a low-pass well above cutoff", () => {
    const lp: Band = { id: "l", kind: "lowPass", freqId: "f", freq: 100, gain: 0, q: 0.707, on: true };
    expect(bandGainDb(lp, 20000)).toBeLessThan(-30);
  });

  it("is bypassed when the band is off", () => {
    const off: Band = { ...peak(12), on: false };
    expect(bandGainDb(off, 1000)).toBe(0);
  });

  it("notches deeply at the centre", () => {
    const notch: Band = { id: "n", kind: "notch", freqId: "f", freq: 1000, gain: 0, q: 1, on: true };
    expect(bandGainDb(notch, 1000)).toBeLessThan(-30);
  });

  it("band-pass is near unity at the centre", () => {
    const bp: Band = { id: "b", kind: "bandPass", freqId: "f", freq: 1000, gain: 0, q: 1, on: true };
    expect(Math.abs(bandGainDb(bp, 1000))).toBeLessThan(0.5);
  });

  it("steeper order increases stop-band attenuation", () => {
    const lp = (order: number): Band => ({
      id: "l", kind: "lowPass", freqId: "f", freq: 1000, gain: 0, q: 0.707, on: true, order,
    });
    expect(bandGainDb(lp(4), 8000)).toBeLessThan(bandGainDb(lp(1), 8000) - 20);
  });

  it("preserves the plateau gain as order rises", () => {
    const bell = (order: number): Band => ({ ...peak(12), order });
    expect(bandGainDb(bell(1), 1000)).toBeCloseTo(12, 0);
    expect(bandGainDb(bell(4), 1000)).toBeCloseTo(12, 0);
  });
});
