// Record-glue traits: vocal opto deep + parallel Fairchild, SSL-style bus
// compression (~1.5 dB), tempo-synced release. Named by function, not after a
// person — see the note in vocal-forward.ts.
import type { Provenance } from "../plan/schema.js";
import { levels, DEFAULT_HPF, type StyleProfile } from "./types.js";

const S = (source: string, quote?: string): Provenance =>
  quote === undefined ? { kind: "sourced", source } : { kind: "sourced", source, quote };
const H = (note?: string): Provenance => ({ kind: "handtuned", note });

const { values: roleLevelLu } = levels({}, H("mix balance default, no citation"));

export const recordGlue: StyleProfile = {
  id: "record-glue",
  name: "Record Glue",
  description: "Opto vocal + parallel Fairchild flavour, gentle SSL-style bus glue.",
  sources: {
    "vocal-opto": "vocal opto with deep threshold.",
    "parallel-fairchild": "parallel Fairchild on vocals.",
    "ssl-bus": "SSL-style bus compression, ~1.5 dB.",
  },
  roleLevelLu,
  hpfBoundsHz: { ...DEFAULT_HPF },
  vocalBoosts: [
    { freq: 4500, gainDb: 2, q: 1 },
    { freq: 12000, gainDb: 3, q: 0.8 },
  ],
  compByRole: {
    leadVocal: { character: "opto", ratio: 3, targetGrDb: 4, attackMs: 20, releaseNote: "1/8", kneeDb: 6, mix: 0.7 },
    rapVocal: { character: "opto", ratio: 3, targetGrDb: 4, attackMs: 20, releaseNote: "1/8", kneeDb: 6, mix: 0.7 },
  },
  defaultComp: { character: "clean", ratio: 2, targetGrDb: 2, attackMs: 10, releaseNote: "1/16", kneeDb: 6, mix: 1 },
  secondDeesser: false,
  deessRangeDb: 6,
  duckDepthDb: 4,
  delayBeats: 1,
  delayReturnHpfHz: 400,
  verbPredelayNote: "1/16",
  verbReturnHpfHz: 275,
  verbReturnLpfHz: 4500,
  rapGetsReverb: true,
  eightOhEightDry: true,
  snareVerbDecayMs: 110,
  snareVerbPredelayMs: 40,
  drumParallelMix: 0.3,
  busComp: { thresholdDb: -14, ratio: 2, attackMs: 30, releaseMs: 120 },
  premasterLufs: -18,
  maskImpact: 1.0,
  provenance: {
    "comp.leadVocal": S("vocal-opto", "vocal opto with deep threshold"),
    "comp.leadVocal.parallel": S("parallel-fairchild", "parallel Fairchild on vocals"),
    "master.busComp": S("ssl-bus", "SSL-style bus compression"),
    "master.busComp.amount": H("~1.5 dB amount, no citation"),
    "masking.impact": H("masking Group Impact 1.0"),
    "levels.*": H("mix balance default, no citation"),
  },
};
