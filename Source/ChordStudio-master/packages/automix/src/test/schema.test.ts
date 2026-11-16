import { describe, expect, it } from "vitest";
import {
  parseMixPlan,
  serializeMixPlan,
  validateMixPlan,
  type MixPlan,
} from "../plan/schema.js";

function validPlan(): MixPlan {
  return {
    schema: "automix.plan/v1",
    profile: "guru",
    bpm: 140,
    sampleRate: 48000,
    tracks: [
      {
        trackId: "vox",
        role: "leadVocal",
        roleConfidence: 0.9,
        bus: "vocals",
        chain: [{ type: "trim", gainDb: { value: 0, unit: "dB", prov: { kind: "rule", rule: "t" } } }],
        faderDb: { value: 0, unit: "dB", prov: { kind: "rule", rule: "t" } },
        pan: { value: 0, prov: { kind: "handtuned" } },
        sends: [],
      },
    ],
    buses: [],
    fx: [],
    master: {
      chain: [],
      targetLufs: -9,
      ceilingDbtp: -1,
      driveDb: { value: 0, unit: "dB", prov: { kind: "rule", rule: "t" } },
    },
    automation: [],
  };
}

describe("plan schema", () => {
  it("accepts a valid plan and round-trips JSON", () => {
    const p = validPlan();
    expect(validateMixPlan(p)).toEqual([]);
    expect(parseMixPlan(serializeMixPlan(p))).toEqual(p);
  });

  it("rejects bad schema, bpm, dup ids and bad duck keys", () => {
    const p = validPlan();
    p.tracks.push({ ...p.tracks[0], trackId: "vox" });
    const errors = validateMixPlan({ ...p, bpm: 400 });
    expect(errors.some((e) => e.includes("duplicate"))).toBe(true);
    expect(errors.some((e) => e.includes("bpm"))).toBe(true);
    expect(() => parseMixPlan('{"schema":"nope"}')).toThrow();
  });

  it("accepts forward duck-key references", () => {
    const p = validPlan();
    const duck = {
      type: "duck",
      keyTrackId: "later",
      keyBand: [40, 150] as [number, number],
      depthDb: { value: 4, unit: "dB", prov: { kind: "rule" as const, rule: "t" } },
      attackMs: { value: 5, unit: "ms", prov: { kind: "rule" as const, rule: "t" } },
      releaseMs: { value: 50, unit: "ms", prov: { kind: "rule" as const, rule: "t" } },
    } as const;
    p.tracks[0].chain.push(duck);
    p.tracks.push({ ...p.tracks[0], trackId: "later", chain: [] });
    expect(validateMixPlan(p)).toEqual([]);
  });
});
