import { describe, expect, it } from "vitest";
import { analyzeLoudness, loudnessRange, measureLoudness, truePeakDbtp } from "../dsp/loudness.js";
import { noise, sine, stereo } from "./synth.js";

const FS = 48000;

describe("bs.1770-4 loudness", () => {
  it("silence gates to -70", () => {
    const r = measureLoudness([new Float32Array(FS * 2)], FS);
    expect(r.integrated).toBe(-70);
    expect(r.gatedBlockCount).toBe(0);
  });

  it("1 kHz full-scale sine reads ~-3 LUFS", () => {
    // RMS of a peak-1.0 sine is -3.01 dBFS; K-weighting at 1 kHz is +0.69 dB
    // by design (it cancels the -0.691 offset for the 3341 reference).
    const r = measureLoudness([sine(1000, 3, FS, 1.0)], FS);
    expect(r.integrated).toBeGreaterThan(-3.4);
    expect(r.integrated).toBeLessThan(-2.6);
  });

  it("EBU 3341 case 1: stereo 1 kHz at -23 dBFS peak reads -23.0 LUFS", () => {
    const peak = Math.pow(10, -23 / 20);
    const r = measureLoudness(stereo(sine(1000, 5, FS, peak)), FS);
    expect(Math.abs(r.integrated - -23)).toBeLessThan(0.1);
  });

  it("6 dB level difference measures as 6 LU", () => {
    const a = measureLoudness([sine(1000, 3, FS, 1.0)], FS).integrated;
    const b = measureLoudness([sine(1000, 3, FS, 0.5)], FS).integrated;
    expect(a - b).toBeCloseTo(6.02, 1);
  });

  it("dual-mono sums to +3 LU (1770 channel summation)", () => {
    const m = sine(1000, 3, FS, 0.5);
    const mono = measureLoudness([m], FS).integrated;
    const dual = measureLoudness(stereo(m), FS).integrated;
    expect(dual - mono).toBeCloseTo(3.01, 1);
  });

  it("single-pass analysis matches the separate entry points", () => {
    const m = stereo(noise(5, FS));
    const a = analyzeLoudness(m, FS);
    expect(a.integrated).toBe(measureLoudness(m, FS).integrated);
    expect(a.lra).toBe(loudnessRange(m, FS));
    expect(a.shortTermMax).toBe(measureLoudness(m, FS).shortTermMax);
  });

  it("is deterministic", () => {
    const m = stereo(sine(440, 3, FS, 0.7));
    const a = measureLoudness(m, FS);
    const b = measureLoudness(m, FS);
    expect(a).toEqual(b);
  });

  it("true peak of a 0.5-peak sine is ~-6 dBTP", () => {
    const tp = truePeakDbtp([sine(440, 1, FS, 0.5)]);
    expect(tp).toBeGreaterThan(-6.5);
    expect(tp).toBeLessThan(-5.5);
  });

  it("LRA of steady noise is small, of gated bursts is larger", () => {
    const steady = stereo(noise(12, FS));
    const lraSteady = loudnessRange(steady, FS);
    // Bursts: 1 s on / 1 s off square modulation.
    const n = 12 * FS;
    const burst = new Float32Array(n);
    const nz = noise(12, FS, 99);
    for (let i = 0; i < n; i++) burst[i] = Math.floor(i / FS) % 2 === 0 ? nz[i] * 0.8 : 0;
    const lraBurst = loudnessRange(stereo(burst), FS);
    expect(lraSteady).toBeLessThan(3);
    expect(lraBurst).toBeGreaterThan(lraSteady + 2);
  });
});
