// Six more style profiles, each value tagged per the same rule as
// vocal-forward/club-submix/record-glue: `sourced` only when the cited article
// states it (quote attached), otherwise `handtuned`. Citations are the
// published articles the quotes were taken from (fetched 2026-09-25).
//
// NAMED BY FUNCTION, NOT BY PERSON. A preset presented as a named engineer's
// sound is a false-endorsement / right-of-publicity exposure, so the profile
// names and ids carry only the technique. The published interviews stay cited
// in `sources`/`provenance` (a reference, not a claim of association) so every
// trait stays traceable and falsifiable.
import type { Provenance } from "../plan/schema.js";
import { levels, DEFAULT_HPF, type StyleProfile, type CompSpec } from "./types.js";

const S = (source: string, quote?: string): Provenance =>
  quote === undefined ? { kind: "sourced", source } : { kind: "sourced", source, quote };
const H = (note?: string): Provenance => ({ kind: "handtuned", note });

const { values: roleLevelLu } = levels({}, H("mix balance default, no citation"));

const SOS = {
  tempoFx: "Sound On Sound, 'Secrets Of The Mix Engineers: David Pensado' \u2014 https://www.soundonsound.com/techniques/secrets-mix-engineers-david-pensado",
  bigPolished: "Sound On Sound, 'Secrets Of The Mix Engineers: Tony Maserati' \u2014 https://www.soundonsound.com/techniques/secrets-mix-engineers-tony-maserati",
  rapVocalChain: "Mixing A Band / Waves, 'How to Mix Rap Vocals with Leslie Brathwaite' \u2014 https://mixingaband.com/how-to-mix-rap-vocals-leslie-brathwaite",
  lofiBed: "Sound On Sound, 'Noah \"40\" Shebib: Recording Drake's Headlines' \u2014 https://www.soundonsound.com/techniques/noah-40-shebib-recording-drakes-headlines",
  transparent2to1: "Sound On Sound, 'Mixing Advice From Roger Nichols' \u2014 https://www.soundonsound.com/people/mixing-advice-roger-nichols",
  dynamicDeep: "Sound On Sound, 'Bruce Swedien: Recording Michael Jackson' \u2014 https://www.soundonsound.com/people/bruce-swedien-recording-michael-jackson",
};

const neutral: Omit<StyleProfile, "id" | "name" | "description" | "sources" | "provenance"> = {
  roleLevelLu,
  hpfBoundsHz: { ...DEFAULT_HPF },
  vocalBoosts: [],
  compByRole: {},
  defaultComp: { character: "clean", ratio: 2, targetGrDb: 2, attackMs: 10, releaseNote: "1/16", kneeDb: 6, mix: 1 },
  secondDeesser: false,
  deessRangeDb: 6,
  duckDepthDb: 4,
  delayBeats: 1,
  delayReturnHpfHz: 300,
  verbPredelayNote: "1/32",
  verbReturnHpfHz: 250,
  verbReturnLpfHz: 8000,
  rapGetsReverb: true,
  eightOhEightDry: false,
  snareVerbDecayMs: 110,
  snareVerbPredelayMs: 40,
  drumParallelMix: 0.25,
  // No bus compressor by default. Each profile opts in only where a source
  // calls for it (transparent-2to1), and vocal-forward/dynamic-deep explicitly
  // have none. Inheriting a processor here would assert a trait nobody cited.
  busComp: null,
  premasterLufs: -18,
  maskImpact: 1.0,
};

// ---------------------------------------------------------------------------------------------
export const tempoFx: StyleProfile = {
  ...neutral,
  id: "tempo-fx-delay",
  name: "Tempo-FX Delay",
  description:
    "Light compression, natural dynamics, 1/8 vocal delay, plate with 1/16 pre-delay filtered 300 Hz\u20134.5 kHz. " +
    "Not expressible yet: Supertap multi-tap (1/16 + 1/8 + 1/2), Doubler/Pitch Blender widening.",
  sources: { "tempo-fx-sos": SOS.tempoFx },
  compByRole: {
    leadVocal: { character: "clean", ratio: 2.5, targetGrDb: 3, attackMs: 15, releaseNote: "1/16", kneeDb: 6, mix: 1 },
    rapVocal: { character: "fet", ratio: 3, targetGrDb: 4, attackMs: 5, releaseNote: "1/16", kneeDb: 6, mix: 1 },
  },
  defaultComp: { character: "clean", ratio: 2, targetGrDb: 1.5, attackMs: 20, releaseNote: "1/16", kneeDb: 6, mix: 1 },
  delayBeats: 0.5,
  verbPredelayNote: "1/16",
  verbReturnHpfHz: 300,
  verbReturnLpfHz: 4500,
  provenance: {
    "comp.*": S("tempo-fx-sos", "Resists compression; emphasizes natural dynamics"),
    "comp.amounts": H("targets 1.5\u20134 dB are our reading of 'resists compression'"),
    "sends.delayBeats": S("tempo-fx-sos", "Supertap delay (149, 298, 587ms delays = 16th, 8th, half-note delays)"),
    "sends.verbPredelay": S("tempo-fx-sos", "long 16th/32nd-note pre-delay"),
    "sends.verbHpf": S("tempo-fx-sos", "rolls off bottom starting 300Hz"),
    "sends.verbLpf": S("tempo-fx-sos", "Rolls off top end around 4-5kHz"),
    "levels.*": H("mix balance default, no citation"),
  },
};

// ---------------------------------------------------------------------------------------------
export const bigPolished: StyleProfile = {
  ...neutral,
  id: "big-polished",
  name: "Big & Polished",
  description:
    "Slow-attack vocal leveling, short gated snare verb (110 ms decay / 40 ms pre-delay), full-range loops high-passed up to 146.6 Hz. " +
    "Not expressible yet: snare 248 Hz boxiness cut + 5.7 kHz top (per-role static EQ), gated verb key, bass-loop LPF at 2.84 kHz.",
  sources: { "big-polished-sos": SOS.bigPolished },
  hpfBoundsHz: { ...DEFAULT_HPF, sample: { min: 30, max: 146.6 } },
  compByRole: {
    leadVocal: { character: "opto", ratio: 3, targetGrDb: 4, attackMs: 40, releaseNote: "1/8", kneeDb: 6, mix: 1 },
    guitar: { character: "opto", ratio: 3, targetGrDb: 3, attackMs: 20, releaseNote: "1/8", kneeDb: 6, mix: 1 },
  },
  snareVerbDecayMs: 110,
  snareVerbPredelayMs: 40,
  provenance: {
    "comp.leadVocal.attack": S("big-polished-sos", "leveling things out a bit with a really slow attack"),
    "comp.leadVocal.attackMs": H("40 ms is our reading of 'really slow'"),
    "comp.guitar.targetGr": S("big-polished-sos", "Renaissance Compressor: reducing 3dB"),
    "sends.snareVerb": S("big-polished-sos", "decay time, 110ms, with a pre-delay of 40ms"),
    "hpf.sample.max": S("big-polished-sos", "removes lows at 146.6Hz"),
    "levels.*": H("mix balance default, no citation"),
  },
};

// ---------------------------------------------------------------------------------------------
const heavy1176: CompSpec = { character: "fet", ratio: 4, targetGrDb: 6, attackMs: 1, releaseNote: "1/16", kneeDb: 0, mix: 1 };
export const rapVocalChain: StyleProfile = {
  ...neutral,
  id: "rap-vocal-chain",
  name: "Rap Vocal Chain",
  description:
    "Subtractive first: ~60 Hz roll-off, slight 3 kHz cut, top-end sheen, 1176-style heavy compression, a second de-esser after it, quarter-note delay with a high-passed return. " +
    "Not expressible yet: the light transparent RVox stage after the 1176 (one compressor per role), S1 widening on ad-libs.",
  sources: { "rap-vocal-chain-mab": SOS.rapVocalChain },
  hpfBoundsHz: { ...DEFAULT_HPF, leadVocal: { min: 60, max: 100 }, rapVocal: { min: 60, max: 90 } },
  vocalBoosts: [
    { freq: 3000, gainDb: -1.5, q: 1.5 },
    { freq: 10000, gainDb: 2, q: 0.7 },
  ],
  compByRole: { leadVocal: heavy1176, rapVocal: heavy1176, adlib: heavy1176 },
  secondDeesser: true,
  delayBeats: 1,
  delayReturnHpfHz: 400,
  provenance: {
    "hpf.vocal.min": S("rap-vocal-chain-mab", "Low-end reduction around 60Hz to remove muddiness"),
    "eq.3k": S("rap-vocal-chain-mab", "slight 3kHz cut for edginess reduction"),
    "eq.top": S("rap-vocal-chain-mab", "high-end boost for sheen"),
    "eq.amounts": H("-1.5 dB / +2 dB amounts, no citation"),
    "comp.vocal": S("rap-vocal-chain-mab", "1176 Compressor \u2014 'Heavy lifting' compression"),
    "comp.vocal.amount": H("6 dB target GR is our reading of 'heavy lifting'"),
    "deess.second": S("rap-vocal-chain-mab", "De-esser (Second) \u2014 tames brittle high frequencies post-compression"),
    "sends.delayBeats": S("rap-vocal-chain-mab", "H-Delay \u2014 Quarter-note delays"),
    "sends.delayHpf": S("rap-vocal-chain-mab", "with high-pass filtering on delayed signal"),
    "sends.delayHpfHz": H("400 Hz picked, no citation"),
    "levels.*": H("mix balance default, no citation"),
  },
};

// ---------------------------------------------------------------------------------------------
export const lofiBed: StyleProfile = {
  ...neutral,
  id: "lofi-bed",
  name: "Lo-Fi Bed",
  description:
    "Clean RVox-style vocal leveling, barely-touched drum bus. " +
    "Not expressible yet \u2014 and they ARE the sound: Avid Lo-Fi sample-rate reduction to 4400 Hz on bass/keys, bass EQ dip at 95 Hz, SPL Transient Designer on the kick. The Overlay adapter can realise lo-fi via Overlay Lo-Fi once the schema carries it.",
  sources: { "lofi-bed-sos": SOS.lofiBed },
  compByRole: {
    leadVocal: { character: "clean", ratio: 3, targetGrDb: 4, attackMs: 10, releaseNote: "1/8", kneeDb: 6, mix: 1 },
    rapVocal: { character: "clean", ratio: 3, targetGrDb: 4, attackMs: 10, releaseNote: "1/8", kneeDb: 6, mix: 1 },
  },
  drumParallelMix: 0.15,
  provenance: {
    "comp.vocal": S("lofi-bed-sos", "Waves Vox Compressor (RVox) in the main vocal chain"),
    "comp.vocal.amount": H("ratio/target not stated"),
    "drums.bus": S("lofi-bed-sos", "Renaissance Axe on drum master with '-1 setting on the threshold'"),
    "drums.parallelMix": H("0.15 parallel blend is our mapping of a -1 dB threshold"),
    "levels.*": H("mix balance default, no citation"),
  },
};

// ---------------------------------------------------------------------------------------------
const twoToOne: CompSpec = { character: "vca", ratio: 2, targetGrDb: 3.5, attackMs: 20, releaseNote: "1/8", kneeDb: 6, mix: 1 };
export const transparent2to1: StyleProfile = {
  ...neutral,
  id: "transparent-2to1",
  name: "Transparent 2:1",
  description: "2:1 compression peaking at 3\u20134 dB on every compressed source and the bus; reverb returns high-passed at 250 Hz.",
  sources: { "transparent-2to1-sos": SOS.transparent2to1 },
  compByRole: {
    leadVocal: twoToOne, rapVocal: twoToOne, bgVocal: twoToOne, adlib: twoToOne, snare: twoToOne,
    "808": twoToOne, bass: twoToOne, keys: twoToOne, sample: twoToOne, guitar: twoToOne,
  },
  defaultComp: twoToOne,
  verbReturnHpfHz: 250,
  busComp: { thresholdDb: -14, ratio: 2, attackMs: 30, releaseMs: 120 },
  provenance: {
    "comp.ratio": S("transparent-2to1-sos", "Set the ratio to 2:1"),
    "comp.targetGr": S("transparent-2to1-sos", "adjust threshold until gain reduction peaks at -3dB to -4dB"),
    "sends.verbHpf": S("transparent-2to1-sos", "Insert a high-pass filter at 250Hz after reverb"),
    "master.busComp.ratio": S("transparent-2to1-sos", "Set the ratio to 2:1"),
    "levels.*": H("mix balance default, no citation"),
  },
};

// ---------------------------------------------------------------------------------------------
export const dynamicDeep: StyleProfile = {
  ...neutral,
  id: "dynamic-deep",
  name: "Dynamic & Deep",
  description:
    "No master-bus compression, vocal LA-2A barely touching (1\u20132 dB), wider reverb pre-delay, extra headroom. " +
    "Not expressible yet: Blumlein-style stereo widening of backgrounds.",
  sources: { "dynamic-deep-sos": SOS.dynamicDeep },
  compByRole: {
    leadVocal: { character: "opto", ratio: 3, targetGrDb: 1.5, attackMs: 10, releaseNote: "1/8", kneeDb: 6, mix: 1 },
  },
  defaultComp: { character: "opto", ratio: 2, targetGrDb: 1.5, attackMs: 10, releaseNote: "1/8", kneeDb: 6, mix: 1 },
  verbPredelayNote: "1/16",
  busComp: null,
  premasterLufs: -20,
  provenance: {
    "master.busComp": S("dynamic-deep-sos", "I would never have a compressor or limiter on the [master] bus"),
    "comp.leadVocal.targetGr": S("dynamic-deep-sos", "LA2As only to 'tickle the meter, at the most one or two decibels'"),
    "sends.verbPredelay": S("dynamic-deep-sos", "open up the pre-delay of any reverb wide enough to not cover those early reflections"),
    "sends.verbPredelayNote": H("1/16 note is our reading of 'wide enough'"),
    "master.premaster": H("'keep it at zero or less on the bus' mapped to -20 LUFS"),
    "levels.*": H("mix balance default, no citation"),
  },
};

export const MORE_PROFILES: StyleProfile[] = [
  tempoFx, bigPolished, rapVocalChain, lofiBed, transparent2to1, dynamicDeep,
];
