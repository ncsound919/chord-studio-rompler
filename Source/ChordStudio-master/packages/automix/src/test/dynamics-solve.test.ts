import { describe, expect, it } from "vitest";
import { automix } from "../engine/automix.js";
import { renderChain } from "../render/chain.js";
import { monoAverage } from "../dsp/channels.js";
import { getProfile } from "../profiles/index.js";
import type { Stage } from "../plan/schema.js";
import { bass808, hatsLike, kickLike, vocalLike } from "./synth.js";

const FS = 22050, BPM = 140, SECS = 4;

function p95BlockGr(x: Float32Array[], y: Float32Array[]): number {
  const g: number[] = [];
  for (let b = 0; b * 256 < x[0].length; b++) {
    let ei = 0, eo = 0, k = 0;
    for (let c = 0; c < x.length; c++) for (let i = b * 256; i < Math.min(x[0].length, (b + 1) * 256); i++) { ei += x[c][i] ** 2; eo += y[c][i] ** 2; k++; }
    if (k && ei / k > 1e-6) g.push(-10 * Math.log10(Math.max(eo, 1e-30) / ei));
  }
  g.sort((a, b) => a - b);
  return g[Math.floor(0.95 * (g.length - 1))];
}

describe("on-signal dynamics solve", () => {
  it("every track compressor hits the profile's p95 GR target on the signal it actually sees", () => {
    const tracks = [
      { id: "kick", name: "Kick", channels: [kickLike(BPM, SECS, FS)], sampleRate: FS },
      { id: "bass", name: "808 Sub", channels: [bass808(BPM, SECS, FS)], sampleRate: FS },
      { id: "vox", name: "Lead Vocal", channels: [vocalLike(SECS, FS)], sampleRate: FS },
      { id: "hats", name: "Hats", channels: [hatsLike(BPM, SECS, FS)], sampleRate: FS },
    ];
    for (const profileId of ["guru", "jaycen", "ali"]) {
      const { plan } = automix({ tracks, bpm: BPM, sampleRate: FS }, { profile: profileId });
      const profile = getProfile(profileId);
      const keys = { monoByTrack: new Map(tracks.map((t) => [t.id, monoAverage(t.channels)])) };
      for (const t of plan.tracks) {
        const idx = t.chain.findIndex((s) => s.type === "compressor");
        if (idx < 0) continue;
        const src = tracks.find((x) => x.id === t.trackId)!.channels;
        const pre = renderChain(t.chain.slice(0, idx), src, FS, keys);
        const c = t.chain[idx] as Extract<Stage, { type: "compressor" }>;
        const probe: Stage = { ...c, makeupDb: { ...c.makeupDb, value: 0 }, mix: { ...c.mix, value: 1 } };
        const got = p95BlockGr(pre, renderChain([probe], pre, FS));
        const target = (profile.compByRole[t.role] ?? profile.defaultComp).targetGrDb;
        expect(Math.abs(got - target), `${profileId}/${t.trackId}: p95 GR ${got.toFixed(2)} vs ${target}`).toBeLessThan(0.2);
      }
    }
  });
});
