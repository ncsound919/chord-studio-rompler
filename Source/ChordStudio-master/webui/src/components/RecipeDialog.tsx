import { useEffect, useRef, useState } from "react";
import type { Settings } from "../types";
import { Key, Lcd } from "../console-ui/Surface";
import { color } from "../console-ui/tokens";
import {
  deleteRecipe,
  exportRecipeJson,
  importRecipeJson,
  listRecipes,
  saveRecipe,
  type Recipe,
} from "../lib/presets";

interface RecipeDialogProps {
  settings: Settings;
  onApply: (settings: Settings) => void;
  onClose: () => void;
}

export function RecipeDialog({ settings, onApply, onClose }: RecipeDialogProps) {
  const [recipes, setRecipes] = useState<Recipe[]>(() => listRecipes());
  const [name, setName] = useState("");
  const [error, setError] = useState("");
  const fileRef = useRef<HTMLInputElement>(null);

  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === "Escape") onClose();
    };
    window.addEventListener("keydown", onKeyDown);
    return () => window.removeEventListener("keydown", onKeyDown);
  }, [onClose]);

  const refresh = () => setRecipes(listRecipes());

  const handleSave = () => {
    setRecipes(saveRecipe(name, settings));
    setName("");
    setError("");
  };

  const handleExport = (recipe: Recipe) => {
    const blob = new Blob([exportRecipeJson(recipe)], { type: "application/json" });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = `${recipe.name.replace(/[^\w-]+/g, "_")}.recipe.json`;
    a.click();
    URL.revokeObjectURL(url);
  };

  const handleImportFile = async (file: File) => {
    const text = await file.text();
    const recipe = importRecipeJson(text);
    if (!recipe) {
      setError("That file isn't a valid ChordStudio recipe.");
      return;
    }
    setRecipes(saveRecipe(recipe.name, recipe.settings));
    setError("");
  };

  return (
    <div
      style={{
        position: "fixed",
        inset: 0,
        zIndex: 50,
        display: "flex",
        alignItems: "center",
        justifyContent: "center",
        padding: 16,
        background: "rgba(0,0,0,.7)",
      }}
    >
      <div onClick={onClose} aria-hidden="true" style={{ position: "absolute", inset: 0 }} />
      <div
        style={{
          position: "relative",
          display: "flex",
          flexDirection: "column",
          width: "100%",
          maxWidth: 480,
          maxHeight: "80vh",
          overflow: "hidden",
          borderRadius: 14,
          background: "var(--cs-panel)",
          border: "1px solid rgba(255,255,255,.1)",
        }}
      >
        <header
          style={{
            display: "flex",
            flexShrink: 0,
            alignItems: "center",
            justifyContent: "space-between",
            gap: 12,
            padding: "12px 20px",
            borderBottom: "1px solid rgba(255,255,255,.06)",
          }}
        >
          <div style={{ display: "flex", flexDirection: "column", gap: 2 }}>
            <span className="cs-mt">Recipes</span>
            <span className="cs-sub">Saved facet snapshots. Load one to restore the exact recipe.</span>
          </div>
          <div style={{ display: "flex", flexShrink: 0, alignItems: "center", gap: 8 }}>
            <span title="Import a .recipe.json" style={{ display: "inline-flex" }}>
              <Key onClick={() => fileRef.current?.click()}>Import</Key>
            </span>
            <Key onClick={onClose}>Close</Key>
          </div>
          <input
            ref={fileRef}
            type="file"
            accept="application/json,.json"
            style={{ display: "none" }}
            onChange={(e) => {
              const file = e.target.files?.[0];
              if (file) void handleImportFile(file);
              e.target.value = "";
            }}
          />
        </header>

        <div style={{ minHeight: 0, flex: 1, overflowY: "auto", padding: "16px 20px" }}>
          <div style={{ display: "flex", alignItems: "center", gap: 8, marginBottom: 16 }}>
            <input
              value={name}
              onChange={(event) => setName(event.target.value)}
              onKeyDown={(event) => {
                if (event.key === "Enter") handleSave();
              }}
              placeholder="Name this recipe…"
              aria-label="Recipe name"
              className="cs-lcd"
              style={{ height: 32, minWidth: 0, flex: 1, padding: "0 10px", fontSize: 11, outline: "none" }}
            />
            <Key onClick={handleSave} disabled={!name.trim()}>
              Save current
            </Key>
          </div>

          {error ? (
            <Lcd style={{ marginBottom: 12, height: 28, fontSize: 11, color: color.danger }}>
              {error}
            </Lcd>
          ) : null}

          {recipes.length === 0 ? (
            <span className="cs-sub" style={{ display: "block", padding: "24px 0", textAlign: "center" }}>
              No saved recipes. Set up a sound you like and hit “Save current”.
            </span>
          ) : (
            <ul style={{ display: "flex", flexDirection: "column", gap: 8, listStyle: "none", margin: 0, padding: 0 }}>
              {recipes.map((recipe) => (
                <li
                  key={recipe.name}
                  style={{
                    display: "flex",
                    alignItems: "center",
                    gap: 8,
                    borderRadius: 12,
                    background: "var(--cs-panel-hi)",
                    border: "1px solid rgba(255,255,255,.05)",
                    padding: "8px 12px",
                  }}
                >
                  <div style={{ minWidth: 0, flex: 1 }}>
                    <p
                      style={{
                        margin: 0,
                        overflow: "hidden",
                        textOverflow: "ellipsis",
                        whiteSpace: "nowrap",
                        fontSize: 11,
                        color: color.text,
                      }}
                    >
                      {recipe.name}
                    </p>
                    <span className="cs-sub" style={{ display: "block", overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}>
                      {summaryOf(recipe.settings)}
                    </span>
                  </div>
                  <Key onClick={() => onApply(recipe.settings)}>Load</Key>
                  <Key onClick={() => handleExport(recipe)}>Export</Key>
                  <Key
                    onClick={() => {
                      deleteRecipe(recipe.name);
                      refresh();
                    }}
                    style={{ color: color.danger }}
                  >
                    Del
                  </Key>
                </li>
              ))}
            </ul>
          )}
        </div>
      </div>
    </div>
  );
}

// Track the latest settings so Save uses the live draft without a prop thread.
function summaryOf(settings: Settings): string {
  const bits = [settings.styleId, settings.writerId];
  if (settings.archetypeId) bits.push(settings.archetypeId);
  const personas = [
    settings.keysPersonaId,
    settings.bassPersonaId,
    settings.guitarPersonaId,
  ].filter(Boolean);
  if (personas.length) bits.push(personas.join("+"));
  if ((settings.excludePatterns ?? []).length) bits.push(`-${settings.excludePatterns.length} devices`);
  return bits.join(" · ");
}
