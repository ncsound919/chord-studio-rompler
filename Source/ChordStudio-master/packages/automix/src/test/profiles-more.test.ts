import { describe, expect, it } from "vitest";
import { automix } from "../engine/automix.js";
import { validateMixPlan } from "../plan/schema.js";
import { PROFILES, getProfile, PROFILE_ALIASES } from "../profiles/index.js";
import { bass808, hatsLike, kickLike, vocalLike } from "./synth.js";

const FS = 22050, BPM = 120, SECS = 3;
const tracks = [
  { id: "kick", name: "Kick", channels: [kickLike(BPM, SECS, FS)], sampleRate: FS },
  { id: "bass", name: "808 Sub", channels: [bass808(BPM, SECS, FS)], sampleRate: FS },
  { id: "vox", name: "Lead Vocal", channels: [vocalLike(SECS, FS)], sampleRate: FS },
  { id: "hats", name: "Hats", channels: [hatsLike(BPM, SECS, FS)], sampleRate: FS },
];

describe("mixing profiles", () => {
  it("ships nine function-named profiles, each citing only sources it lists", () => {
    expect(Object.keys(PROFILES).sort()).toEqual(
      ["big-polished", "club-submix", "dynamic-deep", "lofi-bed", "rap-vocal-chain",
       "record-glue", "tempo-fx-delay", "transparent-2to1", "vocal-forward"],
    );
    for (const p of Object.values(PROFILES)) {
      for (const [path, prov] of Object.entries(p.provenance)) {
        if (prov.kind === "sourced") expect(p.sources[prov.source], `${p.id}:${path} cites ${prov.source}`).toBeTruthy();
      }
    }
  });

  it("resolves every retired person-derived id through the alias table", () => {
    // Right-of-publicity migration fence: saved overlay sessions carry
    // `planProfile` as the old id, so each one must still load. If this fails,
    // an old project opens with a missing profile.
    for (const [oldId, newId] of Object.entries(PROFILE_ALIASES)) {
      expect(getProfile(oldId).id).toBe(newId);
      expect(PROFILES[oldId], `${oldId} must not be a live id`).toBeUndefined();
    }
  });

  it("every profile produces a valid plan", () => {
    for (const id of Object.keys(PROFILES)) {
      const { plan } = automix({ tracks, bpm: BPM, sampleRate: FS }, { profile: id });
      expect(validateMixPlan(plan), id).toEqual([]);
    }
  });

  it("provenance labels come from the profile's citations, not a hard-coded hand-tuned", () => {
    const run = (id: string) => automix({ tracks, bpm: BPM, sampleRate: FS }, { profile: id }).plan;
    const ni = run("nichols");
    const comps = ni.tracks.flatMap((t) => t.chain).filter((s) => s.type === "compressor");
    expect(comps.length).toBeGreaterThan(0);
    // Nichols cites 2:1 ("comp.ratio"): the ratio must say sourced.
    for (const c of comps) if (c.type === "compressor") expect(c.ratio.prov.kind, "nichols ratio").toBe("sourced");
    // Values no profile cites stay labelled hand-tuned (e.g. the limiter release).
    const lim = ni.master.chain.find((s) => s.type === "limiter");
    if (lim && lim.type === "limiter") expect(lim.releaseMs.prov.kind).toBe("handtuned");
  });

  it("sourced traits land in the plan", () => {
    const run = (id: string) => automix({ tracks, bpm: BPM, sampleRate: FS }, { profile: id }).plan;
    const br = run("brathwaite");
    expect(br.tracks.find((t) => t.trackId === "vox")!.chain.filter((s) => s.type === "deesser").length).toBe(2);
    const sw = run("swedien");
    expect(sw.master.chain.some((s) => s.type === "compressor")).toBe(false);
    const ni = run("nichols");
    for (const t of ni.tracks) for (const s of t.chain) if (s.type === "compressor") expect(s.ratio.value).toBe(2);
    const pz = run("pensado");
    const plate = pz.fx.find((f) => f.kind === "reverb")!;
    expect(plate.params["predelayMs"]).toBeCloseTo(60000 / BPM / 4, 3);
    const hp = plate.chain.find((s) => s.type === "filter" && s.mode === "highpass");
    expect(hp && hp.type === "filter" ? hp.freq.value : 0).toBe(300);
  });
});
