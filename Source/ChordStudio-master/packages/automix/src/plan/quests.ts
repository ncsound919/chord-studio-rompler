// Quest projection: a read-only view over AutomixResult for assistive UI.
// The engine stays the single writer — applying a quest means re-invoking
// automix() with an explicit accept-list, never editing the plan by hand.
// Deterministic: stable ids, stable priority sort, no RNG, no clock.
import type { AutomixResult } from "./schema.js";

export type QuestKind = "eq" | "dynamics" | "levels" | "routing" | "info";
export type AutonomyTier = "manual" | "copilot" | "autopilot";

export interface Quest {
  id: string;
  kind: QuestKind;
  title: string;
  detail: string;
  trackId?: string;
  confidence: number;
  /** e.g. "-2.3 dB", "up to -4.0 dB". Omitted when there is no level effect. */
  predictedDelta?: string;
  /** Whether this tier would have applied the move without asking. */
  autoApply: boolean;
}

const KIND_BY_RULE: Record<string, QuestKind> = {
  masking: "eq",
  "dynamic-resonance": "eq",
  "de-ess": "eq",
  "presence-boost": "eq",
  hpf: "eq",
  compression: "dynamics",
  sidechain: "dynamics",
  normalize: "levels",
  sends: "routing",
  buses: "routing",
  automation: "routing",
};

const TITLE_BY_RULE: Record<string, (track: string) => string> = {
  masking: (t) => `Unmask clash on ${t}`,
  "dynamic-resonance": (t) => `Tame resonance on ${t}`,
  "de-ess": (t) => `De-ess ${t}`,
  "presence-boost": (t) => `Presence lift on ${t}`,
  hpf: (t) => `Clean low end on ${t}`,
  compression: (t) => `Control dynamics on ${t}`,
  sidechain: (t) => `Ducking on ${t}`,
  normalize: (t) => `Gain-stage ${t}`,
  sends: (t) => `Send routing on ${t}`,
  buses: () => `Bus processing`,
  automation: () => `Section automation`,
};

/** Confidence at or above which a tier auto-applies instead of asking. */
export const TIER_THRESHOLDS: Record<Exclude<AutonomyTier, "manual">, number> = {
  copilot: 0.85,
  autopilot: 0.6,
};

/** Fader corrections at or above this magnitude become "check source" quests. */
export const FADER_QUEST_THRESHOLD_DB = 3;

/** Classifications below this confidence become "verify role" quests. */
export const ROLE_QUEST_THRESHOLD = 0.7;

function deltaText(rule: string, deltaDb: number): string {
  const sign = deltaDb > 0 ? "+" : "";
  const body = `${sign}${deltaDb.toFixed(1)} dB`;
  return rule === "dynamic-resonance" ? `up to ${body}` : body;
}

export function questsFromResult(
  result: AutomixResult,
  tier: AutonomyTier = "copilot",
): Quest[] {
  const quests: Quest[] = [];
  const counts = new Map<string, number>();
  const idFor = (rule: string, trackId: string | undefined): string => {
    const key = `${rule}:${trackId ?? "mix"}`;
    const n = counts.get(key) ?? 0;
    counts.set(key, n + 1);
    return `${key}:${n}`;
  };
  const autoFor = (kind: QuestKind, confidence: number): boolean => {
    if (tier === "manual" || kind === "info") return false;
    return confidence >= TIER_THRESHOLDS[tier];
  };

  for (const d of result.report.decisions) {
    const kind = KIND_BY_RULE[d.rule];
    // Routine machinery (iter summaries, master drive) stays in the log;
    // quests are moves the user might question.
    if (kind === undefined) continue;
    if (d.rule === "normalize" || d.rule === "hpf" || d.rule === "buses" || d.rule === "automation") continue;
    const title = (TITLE_BY_RULE[d.rule] ?? ((t: string) => t))(d.trackId ?? "mix");
    quests.push({
      id: idFor(d.rule, d.trackId),
      kind,
      title,
      detail: d.detail,
      trackId: d.trackId,
      confidence: d.confidence,
      predictedDelta: d.deltaDb === undefined ? undefined : deltaText(d.rule, d.deltaDb),
      autoApply: autoFor(kind, d.confidence),
    });
  }

  // Low-confidence classifications become verify-role quests.
  for (const t of result.report.perTrack) {
    if (t.roleConfidence < ROLE_QUEST_THRESHOLD) {
      quests.push({
        id: idFor("verify-role", t.trackId),
        kind: "info",
        title: `Verify ${t.trackId} role (${t.role}, ${t.roleConfidence.toFixed(2)})`,
        detail: `Low role confidence — overrides change EQ, sends and level targets.`,
        trackId: t.trackId,
        confidence: t.roleConfidence,
        autoApply: false,
      });
    }
  }

  // Large fader corrections become check-the-source quests.
  for (const t of result.plan.tracks) {
    const fader = t.faderDb.value;
    if (Math.abs(fader) >= FADER_QUEST_THRESHOLD_DB) {
      const sign = fader > 0 ? "+" : "";
      quests.push({
        id: idFor("fader-check", t.trackId),
        kind: "levels",
        title: `Large level correction on ${t.trackId}`,
        detail: `Closed loop applied ${sign}${fader.toFixed(1)} dB — check the source gain.`,
        trackId: t.trackId,
        confidence: 0.9,
        predictedDelta: `${sign}${fader.toFixed(1)} dB`,
        autoApply: autoFor("levels", 0.9),
      });
    }
  }

  // Every warning becomes an info quest.
  for (const w of result.report.warnings) {
    quests.push({
      id: idFor("warning", undefined),
      kind: "info",
      title: w,
      detail: w,
      confidence: 0.6,
      autoApply: false,
    });
  }

  // Priority order: biggest predicted effect first, infos last. Stable sort.
  const weight = (q: Quest): number => {
    const m = q.predictedDelta?.match(/([+-]?\d+\.\d+)/);
    return m ? -Math.abs(Number(m[1])) : 0;
  };
  return quests
    .map((q, i) => ({ q, i }))
    .sort((a, b) => {
      const ka = a.q.kind === "info" ? 1 : 0;
      const kb = b.q.kind === "info" ? 1 : 0;
      if (ka !== kb) return ka - kb;
      const w = weight(a.q) - weight(b.q);
      return w !== 0 ? w : a.i - b.i;
    })
    .map(({ q }) => q);
}
