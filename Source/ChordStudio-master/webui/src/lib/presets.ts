import type { Settings } from "../types";

/**
 * Recipe presets: named snapshots of the full facet Settings (style, writer,
 * archetype, personas, exclusions, blends, groove). LocalStorage-backed so a
 * user can save the exact recipe that sounded right and reload it, matching
 * Suno/Udio preset workflows. Shareable via JSON export/import.
 */

const STORAGE_KEY = "chordstudio.recipes.v1";

export interface Recipe {
  name: string;
  savedAt: number;
  settings: Settings;
}

/** A known-good baseline so an imported/corrupt recipe can never crash the UI. */
function baseline(): Settings {
  return {
    keyPc: 0,
    scale: "major",
    styleId: "soul",
    writerId: "velvet-ballad-form",
    archetypeId: "",
    keysPersonaId: "",
    bassPersonaId: "",
    guitarPersonaId: "",
    excludePatterns: [],
    styleWeights: {},
    writerWeights: {},
    voicingWeights: {},
    groove: { density: 0.5, sustain: 0.5, strum: 0, swing: -1, humanize: 0.5 },
    complexity: 2,
    reharm: 0,
    sections: 0,
    barsPerSection: 0,
    tempo: 92,
  };
}

/** Coerce arbitrary imported JSON into a complete, well-typed Settings. */
function normalizeSettings(raw: unknown): Settings {
  const base = baseline();
  const obj = (raw && typeof raw === "object" ? raw : {}) as Record<string, unknown>;

  const str = (v: unknown, fallback: string) => (typeof v === "string" ? v : fallback);
  const num = (v: unknown, fallback: number) =>
    typeof v === "number" && Number.isFinite(v) ? v : fallback;
  const arr = (v: unknown): string[] =>
    typeof v === "string" ? [v] : Array.isArray(v) ? v.filter((x) => typeof x === "string") : [];

  const groove = (obj.groove && typeof obj.groove === "object"
    ? (obj.groove as Record<string, unknown>)
    : {}) as Record<string, unknown>;

  const weights = (v: unknown): Record<string, number> => {
    const out: Record<string, number> = {};
    if (v && typeof v === "object") {
      for (const [k, val] of Object.entries(v as Record<string, unknown>)) {
        if (typeof val === "number" && val > 0) out[k] = val;
      }
    }
    return out;
  };

  const normalized: Settings = {
    ...base,
    keyPc: Math.floor(num(obj.keyPc, base.keyPc)),
    scale: str(obj.scale, base.scale),
    styleId: str(obj.styleId, base.styleId),
    writerId: str(obj.writerId, base.writerId),
    archetypeId: str(obj.archetypeId, ""),
    keysPersonaId: str(obj.keysPersonaId, ""),
    bassPersonaId: str(obj.bassPersonaId, ""),
    guitarPersonaId: str(obj.guitarPersonaId, ""),
    excludePatterns: arr(obj.excludePatterns),
    styleWeights: weights(obj.styleWeights),
    writerWeights: weights(obj.writerWeights),
    voicingWeights: weights(obj.voicingWeights),
    groove: {
      density: num(groove.density, base.groove.density),
      sustain: num(groove.sustain, base.groove.sustain),
      strum: num(groove.strum, base.groove.strum),
      swing: num(groove.swing, base.groove.swing),
      humanize: num(groove.humanize, base.groove.humanize),
    },
    complexity: Math.floor(num(obj.complexity, base.complexity)),
    reharm: Math.floor(num(obj.reharm, base.reharm)),
    sections: Math.floor(num(obj.sections, base.sections)),
    barsPerSection: Math.floor(num(obj.barsPerSection, base.barsPerSection)),
    tempo: Math.floor(num(obj.tempo, base.tempo)),
  };

  normalized.keyPc = ((normalized.keyPc % 12) + 12) % 12;
  normalized.complexity = Math.min(3, Math.max(1, normalized.complexity));
  normalized.tempo = Math.min(300, Math.max(30, normalized.tempo));
  normalized.reharm = Math.min(11, Math.max(0, normalized.reharm));
  normalized.sections = Math.min(12, Math.max(0, normalized.sections));
  normalized.barsPerSection = Math.min(64, Math.max(0, normalized.barsPerSection));
  return normalized;
}

function read(): Recipe[] {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (!raw) return [];
    const parsed = JSON.parse(raw);
    return Array.isArray(parsed) ? parsed : [];
  } catch {
    return [];
  }
}

function write(recipes: Recipe[]): void {
  try {
    localStorage.setItem(STORAGE_KEY, JSON.stringify(recipes));
  } catch {
    // Quota / private-mode: presets simply don't persist.
  }
}

export function listRecipes(): Recipe[] {
  return read().sort((a, b) => b.savedAt - a.savedAt);
}

export function saveRecipe(name: string, settings: Settings): Recipe[] {
  const trimmed = name.trim();
  if (!trimmed) return listRecipes();

  const existing = read().filter((r) => r.name !== trimmed);
  existing.push({ name: trimmed, savedAt: Date.now(), settings: normalizeSettings(settings) });
  write(existing);
  return listRecipes();
}

export function deleteRecipe(name: string): Recipe[] {
  write(read().filter((r) => r.name !== name));
  return listRecipes();
}

/** Full settings snapshot, JSON-encoded. */
export function exportRecipeJson(recipe: Recipe): string {
  return JSON.stringify({ schema: "chordstudio.recipe.v1", ...recipe }, null, 2);
}

/** Parse and validate an imported recipe JSON. Returns null on bad input. */
export function importRecipeJson(json: string): Recipe | null {
  try {
    const parsed = JSON.parse(json);
    if (!parsed || typeof parsed !== "object") return null;
    if (!parsed.settings || typeof parsed.settings !== "object") return null;
    const name =
      typeof parsed.name === "string" && parsed.name.trim()
        ? parsed.name.trim()
        : "Imported recipe";
    return {
      name,
      savedAt: typeof parsed.savedAt === "number" ? parsed.savedAt : Date.now(),
      // Never trust the file: coerce every field onto a known-good baseline so
      // a corrupt or partial recipe cannot crash the UI or the backend.
      settings: normalizeSettings(parsed.settings),
    };
  } catch {
    return null;
  }
}