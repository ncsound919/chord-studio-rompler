// Role classification: explicit name hint wins, feature heuristics fallback.
// Always reports a confidence; deterministic.
import type { TrackRole } from "../plan/schema.js";
import { bandStrengthDb, hfRatio, lfRatio, type TrackFeatures } from "./features.js";

export interface Classification {
  role: TrackRole;
  confidence: number;
  reason: string;
}

const NAME_RULES: { re: RegExp; role: TrackRole }[] = [
  { re: /808/, role: "808" },
  { re: /\bad.?libs?\b/, role: "adlib" },
  { re: /\b(bg|bvs?|backing|choir|harmony|stack)\b/, role: "bgVocal" },
  { re: /\brap\b|\bmc\b|\bhip.?hop\b/, role: "rapVocal" },
  { re: /\bkick\b|\bbass.?drum\b|\bbd\b/, role: "kick" },
  { re: /\bsnare\b|\bsnr\b/, role: "snare" },
  { re: /\bhi.?hats?\b|\bhh\b|\bhats?\b/, role: "hats" },
  { re: /\bperc\b|\bpercussion\b|\bconga\b|\bshaker\b|\btamb|\bclap\b|\btom\b/, role: "perc" },
  { re: /\bsub.?bass\b|\bbassline\b|\bbass\b/, role: "bass" },
  { re: /\bkeys?\b|\bkeyboard\b|\bpiano\b|\brhodes\b|\borgan\b|\bepiano\b|\bwurly\b/, role: "keys" },
  { re: /\bpad\b|\bstrings\b/, role: "pad" },
  { re: /\bguit|\bgtr\b|\bstrat\b|\bles.?paul\b/, role: "guitar" },
  { re: /\briser\b|\bsweep\b|\bimpact\b|\bdownlifter\b|\bfx\b|\bear.?candy\b/, role: "fx" },
  { re: /\bsample\b|\bloop\b|\bbeat\b|\binstrumental\b/, role: "sample" },
  { re: /\bvox\b|\bvocal|\bvoice\b|\bacapella\b|\bsinger\b/, role: "leadVocal" },
];

export function classifyByName(name: string): Classification | null {
  const lower = name.toLowerCase();
  for (const r of NAME_RULES) {
    if (r.re.test(lower)) return { role: r.role, confidence: 0.9, reason: `name hint "${name}"` };
  }
  return null;
}

export function classifyByFeatures(f: TrackFeatures): Classification {
  if (f.silent) return { role: "other", confidence: 0.9, reason: "silent track" };
  const lf120 = lfRatio(f, 120);
  const hf8k = hfRatio(f, 8000);
  // Band presence: strong (within 6 dB of own peak) in a region.
  const idx = (freq: number) =>
    f.bandCenters.reduce((best, c, i) => (Math.abs(c - freq) < Math.abs(f.bandCenters[best] - freq) ? i : best), 0);
  const strong = (freq: number) => bandStrengthDb(f, idx(freq)) >= -6;
  const crest = f.crestDb;

  if (lf120 > 0.4 && crest < 9) return { role: "808", confidence: 0.55, reason: "sustained sub energy" };
  if (lf120 > 0.35 && crest >= 9) return { role: "kick", confidence: 0.55, reason: "transient sub energy" };
  if (lfRatio(f, 250) > 0.35) return { role: "bass", confidence: 0.5, reason: "low-frequency dominance" };
  if (hf8k > 0.25 && crest > 10) return { role: "hats", confidence: 0.55, reason: "bright transient energy" };
  if ((strong(200) || strong(250)) && crest > 11)
    return { role: "snare", confidence: 0.5, reason: "transient 200Hz body" };
  if (strong(2500) || strong(3150)) {
    // Sibilance + vocal presence.
    if (f.sibilancePeakHz >= 4500)
      return { role: "leadVocal", confidence: 0.45, reason: "vocal presence + sibilance" };
  }
  if (strong(500) || strong(630)) return { role: "keys", confidence: 0.35, reason: "midrange body" };
  return { role: "other", confidence: 0.3, reason: "no heuristic matched" };
}

export function classifyTrack(
  name: string,
  roleHint: TrackRole | undefined,
  f: TrackFeatures,
): Classification {
  if (f.silent) return { role: "other", confidence: 0.9, reason: "silent track" };
  if (roleHint !== undefined) return { role: roleHint, confidence: 1, reason: "user override" };
  return classifyByName(name) ?? classifyByFeatures(f);
}
