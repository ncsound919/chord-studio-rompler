// Rule 1: normalize trim so gated integrated loudness is −23 LUFS (measured).
import type { Decision, Stage } from "../../plan/schema.js";
import type { TrackFeatures } from "../../analysis/features.js";
import { NORMALIZE_LUFS, db, decision } from "./common.js";

export function normalizeTrim(
  f: TrackFeatures,
): { stage: Stage; trimDb: number; decisions: Decision[] } {
  if (f.silent) {
    return {
      stage: { type: "trim", gainDb: db(0, { kind: "rule", rule: "normalize:silent" }) },
      trimDb: 0,
      decisions: [decision("normalize", "silent track: no trim, no chain", f.trackId)],
    };
  }
  const trimDb = NORMALIZE_LUFS - f.integratedLufs;
  return {
    stage: {
      type: "trim",
      gainDb: db(trimDb, {
        kind: "measured",
        detail: `integrated ${f.integratedLufs.toFixed(2)} LUFS -> trim ${trimDb.toFixed(2)} dB`,
      }),
    },
    trimDb,
    decisions: [
      decision(
        "normalize",
        `trim ${trimDb.toFixed(2)} dB to reach ${NORMALIZE_LUFS} LUFS`,
        f.trackId,
      ),
    ],
  };
}
