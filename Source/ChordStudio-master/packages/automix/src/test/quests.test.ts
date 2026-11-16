import { describe, expect, it } from "vitest";
import { automix } from "../engine/automix.js";
import { questsFromResult } from "../plan/quests.js";
import { bass808, hatsLike, kickLike, vocalLike } from "./synth.js";

const FS = 22050;
const BPM = 140;

function mix() {
  const secs = 4;
  return automix(
    {
      tracks: [
        { id: "kick", name: "Kick", channels: [kickLike(BPM, secs, FS)], sampleRate: FS },
        { id: "bass", name: "808 Sub", channels: [bass808(BPM, secs, FS)], sampleRate: FS },
        { id: "vox", name: "Lead Vocal", channels: [vocalLike(secs, FS)], sampleRate: FS },
        { id: "hats", name: "Hats", channels: [hatsLike(BPM, secs, FS)], sampleRate: FS },
      ],
      bpm: BPM,
      sampleRate: FS,
    },
    { profile: "guru", masterTargetLufs: -16 },
  );
}

describe("quest projection", () => {
  it("projects well-formed, unique, deterministic quests", () => {
    const result = mix();
    // Every decision carries a bounded confidence.
    for (const d of result.report.decisions) {
      expect(d.confidence).toBeGreaterThanOrEqual(0);
      expect(d.confidence).toBeLessThanOrEqual(1);
    }
    const a = questsFromResult(result, "copilot");
    const b = questsFromResult(result, "copilot");
    expect(JSON.stringify(a)).toBe(JSON.stringify(b));
    expect(a.length).toBeGreaterThan(0);
    const ids = a.map((q) => q.id);
    expect(new Set(ids).size).toBe(ids.length);
    for (const q of a) {
      expect(q.title.length).toBeGreaterThan(0);
      expect(q.confidence).toBeGreaterThanOrEqual(0);
      expect(q.confidence).toBeLessThanOrEqual(1);
    }
    // Masking moves surface as eq quests with predicted deltas.
    const eq = a.filter((q) => q.kind === "eq");
    expect(eq.length).toBeGreaterThan(0);
    expect(eq.some((q) => q.predictedDelta?.includes("dB"))).toBe(true);
  });

  it("autonomy tiers gate auto-apply by confidence", () => {
    const result = mix();
    const manual = questsFromResult(result, "manual");
    expect(manual.every((q) => !q.autoApply)).toBe(true);
    const copilot = questsFromResult(result, "copilot");
    for (const q of copilot) {
      if (q.autoApply) expect(q.confidence).toBeGreaterThanOrEqual(0.85);
      if (q.kind === "info") expect(q.autoApply).toBe(false);
    }
    const auto = questsFromResult(result, "autopilot");
    for (const q of auto) {
      if (q.autoApply) expect(q.confidence).toBeGreaterThanOrEqual(0.6);
    }
    // Autopilot applies at least as much as copilot.
    const nCopilot = copilot.filter((q) => q.autoApply).length;
    const nAuto = auto.filter((q) => q.autoApply).length;
    expect(nAuto).toBeGreaterThanOrEqual(nCopilot);
  });

  it("infos sort last and warnings become quests", () => {
    const result = mix();
    const quests = questsFromResult(result, "copilot");
    const firstInfo = quests.findIndex((q) => q.kind === "info");
    if (firstInfo >= 0) {
      expect(quests.slice(firstInfo).every((q) => q.kind === "info")).toBe(true);
    }
    if (result.report.warnings.length > 0) {
      expect(quests.some((q) => q.kind === "info")).toBe(true);
    }
  });
});
