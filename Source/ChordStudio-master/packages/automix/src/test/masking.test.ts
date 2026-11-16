import { describe, expect, it } from "vitest";
import { THIRD_OCTAVE_CENTERS } from "../analysis/features.js";
import {
  bark,
  excitationDb,
  maskingRound,
  spreadingDb,
  type MaskingInput,
} from "../analysis/masking.js";
import { getProfile } from "../profiles/index.js";

function synthInput(
  trackId: string,
  role: "leadVocal" | "keys" | "hats",
  hotFreq: number,
  hotEnergy: number,
  bus: "drums" | "music" | "vocals" | "fx" = "music",
): MaskingInput {
  return {
    trackId,
    role,
    bus,
    bandCenters: [...THIRD_OCTAVE_CENTERS],
    bandEnergies: THIRD_OCTAVE_CENTERS.map((c) => (c === hotFreq ? hotEnergy : 1e-9)),
    trimDb: 0,
  };
}

const OPTS = { impact: 1, round: 0, existing: new Map<string, number[]>(), perRoundCap: 2, totalCap: 4 };

describe("masking 2.0", () => {
  it("spreading is asymmetric: upward exceeds downward", () => {
    expect(spreadingDb(0)).toBeCloseTo(0, 1);
    expect(spreadingDb(1)).toBeGreaterThan(spreadingDb(-1));
  });

  it("bark scale increases with frequency", () => {
    expect(bark(2000)).toBeGreaterThan(bark(1000));
    expect(bark(1000)).toBeGreaterThan(bark(100));
  });

  it("excitation peaks at the masker band and spreads upward", () => {
    const ex = excitationDb([...THIRD_OCTAVE_CENTERS], THIRD_OCTAVE_CENTERS.map((c) => (c === 1000 ? 1 : 1e-9)));
    const at = (f: number) => ex[THIRD_OCTAVE_CENTERS.indexOf(f)];
    expect(at(1000)).toBeGreaterThan(at(800));
    expect(at(1250)).toBeGreaterThan(at(800));
  });

  it("cuts the lower track where excitation overlaps, with scores", () => {
    const profile = getProfile("guru");
    const H = synthInput("vox", "leadVocal", 1000, 1.0, "music");
    const L = synthInput("keys", "keys", 1000, 0.6, "music");
    const { perTrack, scores } = maskingRound([H, L], profile, OPTS);
    const cuts = perTrack.get("keys")?.bands ?? [];
    expect(cuts.length).toBe(1);
    expect(cuts[0].freq.value).toBe(1000);
    // overlap = 3 - (0 - -2.2) = 0.8 -> cut -(0.8+1.5) = -2.3
    expect(cuts[0].gainDb.value).toBeCloseTo(-2.3, 1);
    expect(scores.length).toBe(1);
    expect(scores[0].higherTrackId).toBe("vox");
    expect(scores[0].overlapDb).toBeCloseTo(0.8, 1);
  });

  it("leaves tracks alone when 10 dB apart", () => {
    const profile = getProfile("guru");
    const H = synthInput("vox", "leadVocal", 1000, 1.0);
    const L = synthInput("keys", "keys", 1000, 0.05);
    const { perTrack } = maskingRound([H, L], profile, OPTS);
    expect(perTrack.get("keys")?.bands ?? []).toEqual([]);
  });

  it("never cuts a lead for a background track", () => {
    const profile = getProfile("guru");
    const H = synthInput("hats", "hats", 1000, 1.0);
    const L = synthInput("vox", "leadVocal", 1000, 0.6);
    const { perTrack } = maskingRound([H, L], profile, OPTS);
    expect(perTrack.get("vox")?.bands ?? []).toEqual([]);
    // ...but the background track takes the cut instead.
    expect((perTrack.get("hats")?.bands ?? []).length).toBe(1);
  });

  it("impact 0 disables, 1.5 deepens", () => {
    const profile = getProfile("guru");
    const H = synthInput("vox", "leadVocal", 1000, 1.0);
    const L = synthInput("keys", "keys", 1000, 0.6);
    const off = maskingRound([H, L], profile, { ...OPTS, impact: 0 });
    expect(off.perTrack.get("keys")?.bands ?? []).toEqual([]);
    const base = (maskingRound([H, L], profile, OPTS).perTrack.get("keys")?.bands ?? [])[0].gainDb.value;
    const hot = (maskingRound([H, L], profile, { ...OPTS, impact: 1.5 }).perTrack.get("keys")?.bands ?? [])[0].gainDb.value;
    expect(hot).toBeLessThan(base);
  });

  it("later rounds are damped and existing bands are not re-cut", () => {    const profile = getProfile("guru");
    const H = synthInput("vox", "leadVocal", 1000, 1.0);
    const L = synthInput("keys", "keys", 1000, 0.6);
    const r0 = (maskingRound([H, L], profile, OPTS).perTrack.get("keys")?.bands ?? [])[0].gainDb.value;
    const r1 = (maskingRound([H, L], profile, { ...OPTS, round: 1 }).perTrack.get("keys")?.bands ?? [])[0].gainDb.value;
    expect(r1).toBeCloseTo(r0 * 0.5, 6);
    const dup = maskingRound([H, L], profile, { ...OPTS, existing: new Map([["keys", [1000]]]) });
    expect(dup.perTrack.get("keys")?.bands ?? []).toEqual([]);
    expect(dup.scores).toEqual([]);
  });

  it("cross-bus pairs negotiate at half weight and flag the score", () => {
    const profile = getProfile("guru");
    const H = synthInput("vox", "leadVocal", 1000, 1.0, "music");
    const L = synthInput("keys", "keys", 1000, 0.6, "music");
    const same = (maskingRound([H, L], profile, OPTS).perTrack.get("keys")?.bands ?? [])[0].gainDb.value;
    const Hx = synthInput("vox", "leadVocal", 1000, 1.0, "vocals");
    const cross = maskingRound([Hx, L], profile, OPTS);
    const crossCut = (cross.perTrack.get("keys")?.bands ?? [])[0].gainDb.value;
    expect(crossCut).toBeCloseTo(same * 0.5, 6);
    expect(cross.scores[0].crossBus).toBe(true);
    expect(maskingRound([H, L], profile, OPTS).scores[0].crossBus).toBe(false);
  });
});
