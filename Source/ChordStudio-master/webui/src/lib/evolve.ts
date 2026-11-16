import type { Composition, Critique, OptionCatalog, Settings } from "../types";

/**
 * Evolutionary step for the Recourse rating loop.
 *
 * Extracted from RatingPanel so the headless loop script and unit tests share
 * the exact same operator. Covers the full EngineSettings surface that
 * CompositionController.applySettingsPatch reads — the old inline version only
 * touched 7 knobs and silently never explored blends, form, or groove.
 *
 * Honesty note: this mutates knob positions, not music. What makes a child
 * better is decided by ears (human A/B) or, as a clearly-labelled bootstrap
 * proxy, the Critic score — never by the fact that it evolved.
 */

export function mulberry32(seed: number): () => number {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) >>> 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function pick<T>(rng: () => number, arr: T[]): T {
  return arr[Math.floor(rng() * arr.length)];
}

function nudge(rng: () => number, value: number, min: number, max: number, step: number): number {
  const dir = rng() < 0.5 ? -1 : 1;
  const next = value + dir * step * (1 + Math.floor(rng() * 2));
  return Math.min(max, Math.max(min, next));
}

/**
 * One evolutionary step from a parent Settings object. Each knob group rolls
 * independently with probability `rate`; groove knobs nudge continuously.
 * Blend maps are cleared when their single-select counterpart rolls, mirroring
 * CompositionController.randomize semantics (a re-rolled style takes effect).
 */
export function evolveSettings(
  base: Settings,
  options: OptionCatalog,
  seed: number,
  rate = 0.3,
): Settings {
  const rng = mulberry32(seed);
  const roll = () => rng() < rate;
  const next: Settings = {
    ...base,
    styleWeights: { ...base.styleWeights },
    writerWeights: { ...base.writerWeights },
    voicingWeights: { ...base.voicingWeights },
    groove: { ...base.groove },
  };

  if (roll()) next.keyPc = Math.floor(rng() * 12);
  if (options.scales.length && roll()) next.scale = pick(rng, options.scales).id;
  if (options.styles.length && roll()) {
    next.styleId = pick(rng, options.styles).id;
    next.styleWeights = {};
  }
  if (options.writers.length && roll()) {
    next.writerId = pick(rng, options.writers).id;
    next.writerWeights = {};
  }
  if (options.complexities.length && roll()) next.complexity = pick(rng, options.complexities).value;
  if (options.reharm.length && roll()) next.reharm = pick(rng, options.reharm).value;
  // Facets roll independently per slot: one dice hit can pair a dusty loop
  // with a mack bass and silk keys. Archetype stays empty ~1/3 of the time.
  if (options.archetypes.length && roll()) {
    next.archetypeId = rng() < 0.33 ? "" : pick(rng, options.archetypes).id;
  }
  if (options.keysPersonas.length && roll()) next.keysPersonaId = pick(rng, options.keysPersonas).id;
  if (options.bassPersonas.length && roll()) next.bassPersonaId = pick(rng, options.bassPersonas).id;
  if (options.guitarPersonas.length && roll()) {
    next.guitarPersonaId = pick(rng, options.guitarPersonas).id;
  }
  // Exclusions mutate: pick a random device to add/remove when the roll hits.
  if (options.excludeOptions.length && roll()) {
    const device = pick(rng, options.excludeOptions).id;
    const set = new Set(next.excludePatterns);
    if (set.has(device)) set.delete(device);
    else set.add(device);
    next.excludePatterns = [...set];
  }
  if (roll()) next.tempo = 70 + Math.floor(rng() * 81);
  // Form knobs: 0 = writer default, so bias toward small non-zero explorations.
  if (roll()) next.sections = rng() < 0.5 ? 0 : 1 + Math.floor(rng() * 4);
  if (roll()) next.barsPerSection = rng() < 0.5 ? 0 : 2 + Math.floor(rng() * 6);
  // Groove: small continuous nudges, not reseeds — feel should drift, not jump.
  if (roll()) next.groove.density = nudge(rng, next.groove.density, 0, 1, 0.1);
  if (roll()) next.groove.sustain = nudge(rng, next.groove.sustain, 0, 1, 0.1);
  if (roll()) next.groove.strum = nudge(rng, next.groove.strum, 0, 1, 0.1);
  if (roll()) next.groove.swing = nudge(rng, next.groove.swing, -1, 1, 0.1);
  return next;
}

const KEY_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];

export function describeSettings(settings: Settings, options: OptionCatalog): string {
  const style = options.styles.find((s) => s.id === settings.styleId)?.name ?? settings.styleId;
  const writer = options.writers.find((w) => w.id === settings.writerId)?.name ?? settings.writerId;
  const scale = options.scales.find((s) => s.id === settings.scale)?.name ?? settings.scale;
  const seed = settings.archetypeId
    ? (options.archetypes.find((a) => a.id === settings.archetypeId)?.name ?? settings.archetypeId)
    : "walk";
  return `${KEY_NAMES[settings.keyPc % 12]} ${scale} | ${style} | ${writer} | ${seed} | ${settings.tempo} bpm`;
}

/** Only real Settings keys - strips v2 payload extras when rehydrating. */
const SETTINGS_KEYS = new Set([
  "keyPc",
  "scale",
  "styleId",
  "writerId",
  "archetypeId",
  "keysPersonaId",
  "bassPersonaId",
  "guitarPersonaId",
  "excludePatterns",
  "styleWeights",
  "writerWeights",
  "voicingWeights",
  "groove",
  "complexity",
  "reharm",
  "sections",
  "barsPerSection",
  "tempo",
]);

/** Rehydrate Settings from opaque Recourse params without payload pollution. */
export function settingsFromParams(baseline: Settings, params: Record<string, unknown>): Settings {
  const out: Settings = { ...baseline };
  for (const key of SETTINGS_KEYS) {
    const value = (params as Record<string, unknown>)[key];
    if (value !== undefined) (out as unknown as Record<string, unknown>)[key] = value;
  }
  return out;
}

export interface ProgressionSnapshot {
  symbols: string[];
  chordCount: number;
  sectionCount: number;
}

export function snapshotProgression(composition: Composition): ProgressionSnapshot {
  return {
    symbols: composition.flat.map((c) => c.symbol),
    chordCount: composition.flat.length,
    sectionCount: composition.sections.length,
  };
}

export interface VariationPayload extends Record<string, unknown> {
  schema: "chordstudio.v2";
  keyPc: number;
  scale: string;
  styleId: string;
  writerId: string;
  archetypeId: string;
  keysPersonaId: string;
  bassPersonaId: string;
  guitarPersonaId: string;
  complexity: number;
  reharm: number;
  tempo: number;
  sections: number;
  barsPerSection: number;
  /** Rendered output — what the variation actually sounded like. */
  progression?: ProgressionSnapshot;
  critiqueScore?: number;
  critiqueSummary?: string;
  critiqueFindings?: number;
}

/**
 * Build the opaque Recourse `params` for one variation. Always includes the
 * full knob state; when the engine render is available it also pins the
 * rendered symbols + Critic score so the ledger records music, not just knobs.
 */
export function buildVariationPayload(
  settings: Settings,
  rendered?: { composition: Composition; critique: Critique },
): VariationPayload {
  const payload: VariationPayload = {
    schema: "chordstudio.v2",
    keyPc: settings.keyPc,
    scale: settings.scale,
    styleId: settings.styleId,
    writerId: settings.writerId,
    archetypeId: settings.archetypeId,
    keysPersonaId: settings.keysPersonaId,
    bassPersonaId: settings.bassPersonaId,
    guitarPersonaId: settings.guitarPersonaId,
    excludePatterns: [...(settings.excludePatterns ?? [])],
    styleWeights: { ...settings.styleWeights },
    writerWeights: { ...settings.writerWeights },
    voicingWeights: { ...settings.voicingWeights },
    groove: { ...settings.groove },
    complexity: settings.complexity,
    reharm: settings.reharm,
    sections: settings.sections,
    barsPerSection: settings.barsPerSection,
    tempo: settings.tempo,
  };
  if (rendered) {
    payload.progression = snapshotProgression(rendered.composition);
    payload.critiqueScore = rendered.critique.score;
    payload.critiqueSummary = rendered.critique.summary;
    payload.critiqueFindings = rendered.critique.findings.length;
  }
  return payload;
}
