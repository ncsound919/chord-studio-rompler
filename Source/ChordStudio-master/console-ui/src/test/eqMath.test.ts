import vectors from "./eq-vectors.json";
import { bandAudible, eqResponseDb, type EqBandDef } from "../eqMath";

// eq-vectors.json is written by the C++ contract test from the Master's EQ
// module (fx::DynamicEqBand sections), so the curve the panel draws is the
// filter the plugin runs.
describe("Master EQ maths matches the plugin", () => {
  it.each(vectors.bands.map((b) => [`${["Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Notch"][b.type]} ${b.freq} Hz ${b.gain} dB q${b.q} s${b.slope}`, b] as const))("%s", (_n, b) => {
    const band: EqBandDef = { on: true, type: b.type, freq: b.freq, gain: b.gain, q: b.q, slope: b.slope };
    for (const [f, want] of b.values as [number, number][]) expect(Math.abs(eqResponseDb([band], f, vectors.sampleRate) - want), `${f} Hz`).toBeLessThan(0.01);
  });

  it("off bands and 0 dB bells are inaudible; cuts are audible at any gain", () => {
    expect(bandAudible({ on: false, type: 0, freq: 1000, gain: 6, q: 1, slope: 0 })).toBe(false);
    expect(bandAudible({ on: true, type: 0, freq: 1000, gain: 0, q: 1, slope: 0 })).toBe(false);
    expect(bandAudible({ on: true, type: 3, freq: 100, gain: 0, q: 1, slope: 0 })).toBe(true);
  });
});
