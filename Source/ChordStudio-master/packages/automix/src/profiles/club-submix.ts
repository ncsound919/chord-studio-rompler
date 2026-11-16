// Club-submix traits: three submix buses, drum parallel compression, rap
// vocals without reverb. Named by function, not after a person — see the note
// in vocal-forward.ts.
import type { Provenance } from "../plan/schema.js";
import { levels, DEFAULT_HPF, type StyleProfile } from "./types.js";

const S = (source: string, quote?: string): Provenance =>
  quote === undefined ? { kind: "sourced", source } : { kind: "sourced", source, quote };
const H = (note?: string): Provenance => ({ kind: "handtuned", note });

const { values: roleLevelLu } = levels({ rapVocal: 0 }, H("mix balance default, no citation"));

export const clubSubmix: StyleProfile = {
  id: "club-submix",
  name: "Club Submix",
  description: "Drums/music/vocals submixes, drum parallel smash, dry rap vocals.",
  sources: {
    "submix-buses": "drums / music / vocals submixes.",
    "drum-parallel": "drum-bus parallel compression.",
    "no-rap-verb": 'reverb on rap vocals is the "kiss of death".',
  },
  roleLevelLu,
  hpfBoundsHz: { ...DEFAULT_HPF },
  vocalBoosts: [{ freq: 10000, gainDb: 2.5, q: 0.8 }],
  compByRole: {
    leadVocal: { character: "clean", ratio: 2, targetGrDb: 2, attackMs: 15, releaseNote: "1/8", kneeDb: 6, mix: 1 },
    rapVocal: { character: "clean", ratio: 2, targetGrDb: 2.5, attackMs: 15, releaseNote: "1/8", kneeDb: 6, mix: 1 },
  },
  defaultComp: { character: "vca", ratio: 2, targetGrDb: 2, attackMs: 10, releaseNote: "1/16", kneeDb: 6, mix: 1 },
  secondDeesser: false,
  deessRangeDb: 6,
  duckDepthDb: 5,
  delayBeats: 1,
  delayReturnHpfHz: 400,
  verbPredelayNote: "1/16",
  verbReturnHpfHz: 275,
  verbReturnLpfHz: 4500,
  rapGetsReverb: false,
  eightOhEightDry: true,
  snareVerbDecayMs: 110,
  snareVerbPredelayMs: 40,
  drumParallelMix: 0.35,
  busComp: { thresholdDb: -12, ratio: 2, attackMs: 10, releaseMs: 100 },
  premasterLufs: -18,
  maskImpact: 1.0,
  provenance: {
    "buses.layout": S("submix-buses", "drums / music / vocals submixes"),
    "buses.drumParallel": S("drum-parallel", "drum-bus parallel compression"),
    "sends.rapReverb": S("no-rap-verb", 'reverb on rap is the "kiss of death"'),
    "masking.impact": H("masking Group Impact 1.0"),
    "levels.*": H("mix balance default, no citation"),
    "master.busComp.amount": H("bus-comp amount, no citation"),
  },
};
