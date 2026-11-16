import { describe, expect, it } from "vitest";
import { automix } from "../engine/automix.js";
import { validateMixPlan } from "../plan/schema.js";
import { getProfile } from "../profiles/index.js";
import { bass808, hatsLike, kickLike, vocalLike } from "./synth.js";

const FS = 22050;
const BPM = 140;
const SECS = 4;

function stems() {
  return [
    { id: "kick", name: "Kick", channels: [kickLike(BPM, SECS, FS)], sampleRate: FS },
    { id: "bass", name: "808 Sub", channels: [bass808(BPM, SECS, FS)], sampleRate: FS },
    { id: "vox", name: "Lead Vocal", channels: [vocalLike(SECS, FS)], sampleRate: FS },
    { id: "hats", name: "Hats", channels: [hatsLike(BPM, SECS, FS)], sampleRate: FS },
  ];
}

describe("automix end-to-end", () => {
  it("produces a valid plan, hits level targets and the master target", () => {
    const { plan, report } = automix(
      { tracks: stems(), bpm: BPM, sampleRate: FS },
      { profile: "guru", masterTargetLufs: -16 },
    );
    expect(validateMixPlan(plan)).toEqual([]);
    // Roles from name hints.
    expect(plan.tracks.find((t) => t.trackId === "vox")?.role).toBe("leadVocal");
    expect(plan.tracks.find((t) => t.trackId === "bass")?.role).toBe("808");
    // Sidechain: 808 ducked from the kick.
    const duck = plan.tracks.find((t) => t.trackId === "bass")?.chain.find((s) => s.type === "duck");
    expect(duck?.type).toBe("duck");
    // Relative levels within +/-1 LU of profile targets.
    const profile = getProfile("guru");
    for (const r of report.perTrack) {
      expect(Math.abs(r.relativeLuVsTarget)).toBeLessThan(1.0);
    }
    void profile;
    // Master near target, peak under control.
    expect(Math.abs(report.mixLufs - -16)).toBeLessThan(1.5);
    expect(report.mixTruePeakDbtp).toBeLessThan(-0.5);
    expect(report.decisions.length).toBeGreaterThan(10);
    // Masking 2.0: scores are the masking-meter data behind every cut.
    expect(Array.isArray(report.maskingScores)).toBe(true);
    const maskDecisions = report.decisions.filter((d) => d.rule === "masking");
    expect(maskDecisions.some((d) => d.detail.includes("round"))).toBe(true);
    for (const s of report.maskingScores) {
      const cut = plan.tracks
        .find((t) => t.trackId === s.lowerTrackId)
        ?.chain.flatMap((c) => (c.type === "eq" ? c.bands : []))
        .find((b) => b.freq.value === s.freq);
      expect(cut?.gainDb.value).toBeCloseTo(s.cutDb, 6);
    }
  }, 120000);

  it("is deterministic byte-for-byte", () => {
    const a = automix({ tracks: stems(), bpm: BPM, sampleRate: FS }, { profile: "jaycen" });
    const b = automix({ tracks: stems(), bpm: BPM, sampleRate: FS }, { profile: "jaycen" });
    expect(JSON.stringify(a)).toBe(JSON.stringify(b));
  }, 120000);
  it("handles silent tracks and rejects non-finite audio", () => {
    const tracks = [
      ...stems(),
      { id: "empty", name: "Empty Pad", channels: [new Float32Array(FS * SECS)], sampleRate: FS },
    ];
    const { plan, report } = automix({ tracks, bpm: BPM, sampleRate: FS }, {});
    expect(plan.tracks.find((t) => t.trackId === "empty")?.role).toBe("other");
    expect(report.warnings.some((w) => w.includes("Empty Pad"))).toBe(true);
    const bad = new Float32Array([1, 2, NaN]);
    expect(() =>
      automix({ tracks: [{ id: "bad", name: "Bad", channels: [bad], sampleRate: FS }], bpm: BPM, sampleRate: FS }, {}),
    ).toThrow(/Bad/);
  }, 120000);

  it("rejects malformed input with named errors", () => {
    const ok = stems()[0];
    expect(() =>
      automix({ tracks: [{ ...ok, id: "x", channels: [] }], bpm: BPM, sampleRate: FS }, {}),
    ).toThrow(/no channels/);
    expect(() =>
      automix({
        tracks: [stems()[0], { ...stems()[1], channels: [new Float32Array(100)] }],
        bpm: BPM,
        sampleRate: FS,
      }, {}),
    ).toThrow(/align stems/);
    expect(() =>
      automix({ tracks: [{ ...ok, sampleRate: 48000 }], bpm: BPM, sampleRate: FS }, {}),
    ).toThrow(/resample/);
    expect(() =>
      automix({ tracks: [stems()[0], stems()[0]], bpm: BPM, sampleRate: FS }, {}),
    ).toThrow(/duplicate track id/);
  });

  it("treats dual-mono stereo like mono (balance pan law)", () => {
    // Level-dependent chains legitimately react to dual-mono's +3.01 LU, so
    // the pan law itself is pinned at unit level in render.test.ts. Here we
    // only require the stereo run to stay valid and hit its targets.
    const stereoTracks = stems().map((t) => ({ ...t, channels: [t.channels[0], Float32Array.from(t.channels[0])] }));
    const { plan, report } = automix({ tracks: stereoTracks, bpm: BPM, sampleRate: FS }, { masterTargetLufs: -16 });
    expect(validateMixPlan(plan)).toEqual([]);
    for (const r of report.perTrack) {
      expect(Math.abs(r.relativeLuVsTarget)).toBeLessThan(1.0);
    }
    expect(Math.abs(report.mixLufs - -16)).toBeLessThan(1.5);
  }, 120000);
});
