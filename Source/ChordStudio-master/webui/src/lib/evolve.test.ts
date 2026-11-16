import { describe, expect, it } from "vitest";
import type { OptionCatalog, Settings } from "../types";
import { buildVariationPayload, evolveSettings, mulberry32, settingsFromParams } from "./evolve";

function catalog(): OptionCatalog {
  return {
    keys: [],
    scales: [{ id: "major", name: "Major" }],
    styles: [{ id: "velvet-ballad", name: "Velvet Ballad" }],
    writers: [{ id: "velvet-ballad-form", name: "Velvet Ballad Architect" }],
    archetypes: [{ id: "world-loop", name: "World Loop" }],
    keysPersonas: [{ id: "smoked-glass", name: "Smoked Glass Keys" }],
    bassPersonas: [{ id: "counterpoint-pocket", name: "Counterpoint Pocket Bass" }],
    guitarPersonas: [{ id: "wah-pocket", name: "Wah Pocket Guitar" }],
    excludeOptions: [{ id: "sub(", name: "Tritone subs" }],
    voicingStyles: [],
    complexities: [{ value: 2, label: "7ths" }],
    reharm: [{ value: 0, label: "None" }],
    roles: [],
    numTracks: 0,
  };
}

function base(): Settings {
  return {
    keyPc: 0,
    scale: "major",
    styleId: "velvet-ballad",
    writerId: "velvet-ballad-form",
    archetypeId: "",
    keysPersonaId: "",
    bassPersonaId: "",
    guitarPersonaId: "",
    excludePatterns: [],
    styleWeights: {},
    writerWeights: {},
    voicingWeights: {},
    groove: { density: 0.5, sustain: 0.5, strum: 0.2, swing: 0, humanize: 0 },
    complexity: 2,
    reharm: 0,
    sections: 0,
    barsPerSection: 0,
    tempo: 92,
  };
}

describe("mulberry32", () => {
  it("is deterministic per seed", () => {
    const a = mulberry32(7);
    const b = mulberry32(7);
    expect([a(), a(), a()]).toEqual([b(), b(), b()]);
  });
});

describe("evolveSettings", () => {
  it("is reproducible from seed", () => {
    const o = catalog();
    expect(evolveSettings(base(), o, 11)).toEqual(evolveSettings(base(), o, 11));
  });

  it("guarantees differing takes can be forced by caller seeds", () => {
    const o = catalog();
    const a = evolveSettings(base(), o, 1, 0);
    // rate 0 must be identity — no accidental drift in the loop's parents.
    expect(a).toEqual(base());
  });

  it("clears style blend when style re-rolls", () => {
    const o: OptionCatalog = {
      ...catalog(),
      styles: [
        { id: "a", name: "A" },
        { id: "b", name: "B" },
      ],
    };
    const parent: Settings = { ...base(), styleId: "a", styleWeights: { a: 1 } };
    // High rate over many seeds: at least one child must clear the blend.
    const cleared = Array.from({ length: 20 }, (_, i) => evolveSettings(parent, o, i + 1, 1));
    expect(cleared.some((c) => Object.keys(c.styleWeights).length === 0)).toBe(true);
  });
});

describe("settingsFromParams", () => {
  it("strips v2 payload extras instead of polluting Settings", () => {
    const params = { ...buildVariationPayload(base()), schema: "chordstudio.v2" };
    const out = settingsFromParams(base(), params);
    expect(out).toEqual(base());
    expect("progression" in out).toBe(false);
    expect("critiqueScore" in out).toBe(false);
    expect("schema" in out).toBe(false);
  });
});

describe("buildVariationPayload", () => {
  it("pins rendered progression + critic score when available", () => {
    const payload = buildVariationPayload(base(), {
      composition: {
        sections: [],
        flat: [
          {
            bar: 1,
            beat: 1,
            roman: "I",
            symbol: "Cmaj7",
            voicing: [],
            bassMidi: 36,
            sectionIndex: 0,
            sectionName: "Verse",
            role: "",
            roleLabel: "",
          },
        ],
        summary: { sectionCount: 1, chordCount: 1, tempo: 92, keyName: "C", scaleName: "Major" },
      },
      critique: { score: 87, summary: "ok", scoreDelta: 0, contradictions: 0, findings: [] },
    });
    expect(payload.schema).toBe("chordstudio.v2");
    expect(payload.progression?.symbols).toEqual(["Cmaj7"]);
    expect(payload.critiqueScore).toBe(87);
  });
});
