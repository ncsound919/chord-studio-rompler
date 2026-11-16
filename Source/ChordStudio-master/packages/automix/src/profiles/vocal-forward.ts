// Vocal-forward streaming hip-hop traits. Only the cited values are `sourced`;
// every relative level, depth and amount without a citation is `handtuned`.
//
// Profiles are named by FUNCTION, never after a person. The codebase has done
// this for the chord/writer profiles since the artist ids were retired (see
// Source/chords/Harmony.cpp styleAliases); naming a preset after a living
// engineer is a false-endorsement / right-of-publicity exposure, not a credit.
// The published interviews the traits were read from stay cited in `sources`
// for traceability.
import type { Provenance } from "../plan/schema.js";
import { levels, DEFAULT_HPF, type StyleProfile } from "./types.js";

const S = (source: string, quote?: string): Provenance =>
  quote === undefined ? { kind: "sourced", source } : { kind: "sourced", source, quote };
const H = (note?: string): Provenance => ({ kind: "handtuned", note });
const R = (rule: string): Provenance => ({ kind: "rule", rule });

const { values: roleLevelLu } = levels({}, H("mix balance default, no citation"));

export const vocalForward: StyleProfile = {
  id: "vocal-forward",
  name: "Vocal-Forward (streaming)",
  description: "Vocal-forward hip-hop: rumble cut, 1/4 delay, dry 808, no bus comp.",
  sources: {
    "vocal-rumble": "cut vocal rumble below ~70 Hz.",
    "vocal-deess": "de-ess around 5 kHz.",
    "vocal-delay": "1/4-note vocal delay.",
    "808-dry": "808 stays dry.",
    "no-bus-comp": "no mix-bus compression.",
  },
  roleLevelLu,
  hpfBoundsHz: { ...DEFAULT_HPF, leadVocal: { min: 70, max: 120 }, rapVocal: { min: 70, max: 120 } },
  vocalBoosts: [
    { freq: 5000, gainDb: 2, q: 1 },
    { freq: 12000, gainDb: 2, q: 0.8 },
  ],
  compByRole: {
    leadVocal: { character: "opto", ratio: 3, targetGrDb: 3, attackMs: 10, releaseNote: "1/8", kneeDb: 6, mix: 1 },
  },
  defaultComp: { character: "clean", ratio: 2, targetGrDb: 2, attackMs: 10, releaseNote: "1/16", kneeDb: 6, mix: 1 },
  secondDeesser: false,
  deessRangeDb: 6,
  duckDepthDb: 4,
  delayBeats: 1,
  delayReturnHpfHz: 400,
  verbPredelayNote: "1/32",
  verbReturnHpfHz: 275,
  verbReturnLpfHz: 4500,
  rapGetsReverb: true,
  eightOhEightDry: true,
  snareVerbDecayMs: 110,
  snareVerbPredelayMs: 40,
  drumParallelMix: 0.25,
  busComp: null,
  premasterLufs: -18,
  maskImpact: 1.0,
  provenance: {
    "hpf.leadVocal.min": S("vocal-rumble", "cut vocal rumble below ~70 Hz"),
    "deess.freq": S("vocal-deess", "de-ess around 5 kHz"),
    "sends.delayBeats": S("vocal-delay", "1/4-note vocal delay"),
    "sends.808dry": S("808-dry", "808 stays dry"),
    "master.busComp": S("no-bus-comp", "no mix-bus compression"),
    "masking.impact": H("masking Group Impact 1.0"),
    "levels.*": H("mix balance default, no citation"),
    "master.premaster": H("pre-master mix target"),
  },
};

void R;
