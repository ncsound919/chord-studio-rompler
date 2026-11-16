import { beforeEach, describe, expect, it } from "vitest";
import type { Settings } from "../types";
import {
  deleteRecipe,
  exportRecipeJson,
  importRecipeJson,
  listRecipes,
  saveRecipe,
} from "./presets";

function settings(over: Partial<Settings> = {}): Settings {
  return {
    keyPc: 0,
    scale: "major",
    styleId: "dusty-loop-jazz",
    writerId: "velvet-ballad-form",
    archetypeId: "world-loop",
    keysPersonaId: "smoked-glass",
    bassPersonaId: "counterpoint-pocket",
    guitarPersonaId: "wah-pocket",
    excludePatterns: ["sub("],
    styleWeights: {},
    writerWeights: {},
    voicingWeights: {},
    groove: { density: 0.5, sustain: 0.5, strum: 0.2, swing: -1, humanize: 0.5 },
    complexity: 3,
    reharm: 0,
    sections: 0,
    barsPerSection: 0,
    tempo: 92,
    ...over,
  };
}

beforeEach(() => {
  localStorage.clear();
});

describe("presets", () => {
  it("saves, lists and deletes a recipe", () => {
    expect(listRecipes()).toEqual([]);

    saveRecipe(" Night Loop ", settings());
    const listed = listRecipes();
    expect(listed).toHaveLength(1);
    expect(listed[0].name).toBe("Night Loop");
    expect(listed[0].settings.archetypeId).toBe("world-loop");

    deleteRecipe("Night Loop");
    expect(listRecipes()).toEqual([]);
  });

  it("overwrites a recipe with the same name", () => {
    saveRecipe("A", settings({ tempo: 80 }));
    saveRecipe("A", settings({ tempo: 120 }));
    expect(listRecipes()).toHaveLength(1);
    expect(listRecipes()[0].settings.tempo).toBe(120);
  });

  it("round-trips through JSON export/import", () => {
    const recipe = saveRecipe("Shareable", settings())[0];
    const json = exportRecipeJson(recipe);
    const imported = importRecipeJson(json);
    expect(imported).not.toBeNull();
    expect(imported!.name).toBe("Shareable");
    expect(imported!.settings.keysPersonaId).toBe("smoked-glass");
    expect(imported!.settings.excludePatterns).toEqual(["sub("]);
  });

  it("rejects malformed import JSON", () => {
    expect(importRecipeJson("not json")).toBeNull();
    expect(importRecipeJson(JSON.stringify({ nope: true }))).toBeNull();
  });

  it("normalizes a hostile recipe onto a safe baseline", () => {
    // A corrupted/shared file must never crash the UI or the backend.
    const imported = importRecipeJson(
      JSON.stringify({
        name: "Evil",
        settings: {
          excludePatterns: "sub(", // string where an array is required
          groove: { density: "x" }, // wrong type
          complexity: 99,
          tempo: 999999,
          keyPc: -3,
        },
      }),
    );

    expect(imported).not.toBeNull();
    expect(Array.isArray(imported!.settings.excludePatterns)).toBe(true);
    expect(imported!.settings.excludePatterns).toEqual(["sub("]);
    expect(imported!.settings.groove.density).toBeTypeOf("number");
    expect(imported!.settings.complexity).toBe(3); // clamped
    expect(imported!.settings.tempo).toBe(300); // clamped
    expect(imported!.settings.keyPc).toBe(9); // -3 mod 12
    expect(imported!.settings.writerId).toBe("velvet-ballad-form"); // baseline fallback
  });
});