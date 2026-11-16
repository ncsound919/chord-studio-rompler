import { describe, expect, it } from "vitest";
import { referenceAdapter } from "../adapters/adapter.js";
import { automix } from "../engine/automix.js";
import { kickLike, vocalLike } from "./synth.js";

const FS = 22050;

describe("reference adapter", () => {
  it("maps chains to params and reports unmapped stages", () => {
    const { plan } = automix(
      {
        tracks: [
          { id: "vox", name: "Lead Vocal", channels: [vocalLike(3, FS)], sampleRate: FS },
          { id: "kick", name: "Kick", channels: [kickLike(120, 3, FS)], sampleRate: FS },
        ],
        bpm: 120,
        sampleRate: FS,
      },
      {},
    );
    const vox = plan.tracks.find((t) => t.trackId === "vox");
    if (!vox) throw new Error("missing vox");
    const mapped = referenceAdapter.mapTrackChain(vox);
    expect(mapped.params.some((p) => p.id === "faderDb")).toBe(true);
    expect(mapped.params.some((p) => p.id.startsWith("track.0.trimDb"))).toBe(true);
    // Dynamic resonance bands map to params, never to unmapped.
    expect(mapped.params.some((p) => p.id.includes("dynFreq"))).toBe(true);
    expect(mapped.unmapped).not.toContain("dyneq");
    const master = referenceAdapter.mapMasterChain(plan.master);
    expect(master.params.some((p) => p.id.endsWith(".drive"))).toBe(true);
  });
});
