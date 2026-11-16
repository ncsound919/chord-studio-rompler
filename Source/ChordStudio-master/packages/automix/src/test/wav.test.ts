import { describe, expect, it } from "vitest";
import { decodePcm16Base64, encodePcm16Base64, readWav, writeWav } from "../io/wav.js";
import { sine } from "./synth.js";

describe("wav io", () => {
  it("round-trips float32 stereo", () => {
    const L = sine(440, 1, 44100, 0.5);
    const R = sine(660, 1, 44100, 0.25);
    const back = readWav(writeWav([L, R], 44100));
    expect(back.sampleRate).toBe(44100);
    expect(back.channels[0]).toEqual(L);
    expect(back.channels[1]).toEqual(R);
  });

  it("rejects truncated files instead of short-reading", () => {
    const wav = writeWav([sine(440, 1, 44100, 0.5)], 44100);
    expect(() => readWav(wav.slice(0, wav.length - 100))).toThrow(/truncated/);
    expect(() => readWav(new Uint8Array([82, 73, 70, 70]))).toThrow();
  });
});

describe("pcm16 base64 payloads", () => {
  it("round-trips stereo within 16-bit resolution", () => {
    const L = sine(440, 0.05, 8000, 0.5);
    const R = sine(660, 0.05, 8000, 0.25);
    const back = decodePcm16Base64(encodePcm16Base64([L, R]), 2);
    expect(back[0].length).toBe(L.length);
    expect(back[1].length).toBe(R.length);
    for (let n = 0; n < L.length; n++) {
      expect(back[0][n]).toBeCloseTo(L[n], 4);
      expect(back[1][n]).toBeCloseTo(R[n], 4);
    }
  });

  it("keeps the channels interleaved and separated", () => {
    // Left is a ramp, right is its negation: if the interleave were wrong the
    // two decoded channels would come back identical.
    const n = 16;
    const L = Float32Array.from({ length: n }, (_, i) => (i / n) * 2 - 1);
    const R = Float32Array.from(L, (v) => -v);
    const back = decodePcm16Base64(encodePcm16Base64([L, R]), 2);
    expect(back[0][3]).toBeCloseTo(L[3], 4);
    expect(back[1][3]).toBeCloseTo(R[3], 4);
    expect(back[0][3]).not.toBe(back[1][3]);
  });

  it("does not wrap a full-scale sample", () => {
    // +1.0 must clamp to 32767, not wrap round to -32768.
    const back = decodePcm16Base64(encodePcm16Base64([Float32Array.from([1, -1])]), 1);
    expect(back[0][0]).toBeCloseTo(1, 4);
    expect(back[0][1]).toBeCloseTo(-1, 4);
  });

  it("handles a payload larger than one encoding chunk", () => {
    // The encoder batches String.fromCharCode; a large IR must still survive.
    const n = 40000;
    const L = sine(440, n / 8000, 8000, 0.5);
    const back = decodePcm16Base64(encodePcm16Base64([L]), 1);
    expect(back[0].length).toBe(n);
    expect(back[0][n - 1]).toBeCloseTo(L[n - 1], 4);
  });

  it("rejects a payload that is not a whole number of frames", () => {
    const b64 = encodePcm16Base64([new Float32Array(4), new Float32Array(4)]);
    expect(() => decodePcm16Base64(b64, 3)).toThrow(/whole number/);
    expect(() => decodePcm16Base64(b64, 0)).toThrow(/channel/);
  });
});
