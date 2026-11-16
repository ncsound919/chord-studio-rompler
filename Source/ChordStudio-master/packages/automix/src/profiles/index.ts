import type { StyleProfile } from "./types.js";
import { vocalForward } from "./vocal-forward.js";
import { clubSubmix } from "./club-submix.js";
import { recordGlue } from "./record-glue.js";
import { MORE_PROFILES } from "./more.js";

export type { StyleProfile, CompSpec, CompCharacter } from "./types.js";
export { roleBus, MASK_PRIORITY, ROLE_LAYER, layerRank, masksHigher, type MaskLayer } from "./types.js";

export const PROFILES: Record<string, StyleProfile> = {
  [vocalForward.id]: vocalForward,
  [clubSubmix.id]: clubSubmix,
  [recordGlue.id]: recordGlue,
  ...Object.fromEntries(MORE_PROFILES.map((p) => [p.id, p])),
};

/**
 * Profiles used to be named after the engineers the traits were read from.
 * A preset presented as a named engineer's sound is a false-endorsement /
 * right-of-publicity exposure, so the ids are now function-only. The old ids
 * resolved into saved overlay sessions (`planProfile`) and into settings, so
 * they stay here as load aliases — the same migration the chord/writer
 * profiles did (`Source/chords/Harmony.cpp` styleAliases/writerAliases).
 * No person's name is a live id.
 */
export const PROFILE_ALIASES: Record<string, string> = {
  guru: "vocal-forward",
  jaycen: "club-submix",
  ali: "record-glue",
  pensado: "tempo-fx-delay",
  maserati: "big-polished",
  brathwaite: "rap-vocal-chain",
  forty: "lofi-bed",
  nichols: "transparent-2to1",
  swedien: "dynamic-deep",
};

export function canonicalProfileId(id: string): string {
  return PROFILE_ALIASES[id] ?? id;
}

export function getProfile(id: string): StyleProfile {
  const p = PROFILES[canonicalProfileId(id)];
  if (!p) throw new Error(`unknown profile "${id}" (have: ${Object.keys(PROFILES).join(", ")})`);
  return p;
}
