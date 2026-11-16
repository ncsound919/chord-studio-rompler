import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { RecipeDialog } from "./RecipeDialog";
import { saveRecipe } from "../lib/presets";
import type { Settings } from "../types";

function makeSettings(overrides: Partial<Settings> = {}): Settings {
  return {
    keyPc: 3,
    scale: "major",
    styleId: "jazz",
    writerId: "sparse-jazz-form",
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
    tempo: 96,
    ...overrides,
  };
}

beforeEach(() => {
  localStorage.clear();
});

describe("RecipeDialog", () => {
  it("shows the empty state with no saved recipes", () => {
    render(<RecipeDialog settings={makeSettings()} onApply={() => {}} onClose={() => {}} />);
    expect(screen.getByText(/No saved recipes/)).toBeInTheDocument();
  });

  it("saves the current settings under a trimmed name", async () => {
    render(<RecipeDialog settings={makeSettings()} onApply={() => {}} onClose={() => {}} />);

    await userEvent.type(screen.getByLabelText("Recipe name"), "My Sound");
    await userEvent.click(screen.getByRole("button", { name: "Save current" }));

    expect(screen.getByText("My Sound")).toBeInTheDocument();
    expect(screen.getByLabelText("Recipe name")).toHaveValue("");
  });

  it("keeps Save current disabled until a name is entered", () => {
    render(<RecipeDialog settings={makeSettings()} onApply={() => {}} onClose={() => {}} />);
    expect(screen.getByRole("button", { name: "Save current" })).toBeDisabled();
  });

  it("loads a saved recipe through onApply", async () => {
    saveRecipe("Bright", makeSettings({ styleId: "gospel", writerId: "velvet-ballad-form" }));
    const onApply = vi.fn();
    render(<RecipeDialog settings={makeSettings()} onApply={onApply} onClose={() => {}} />);

    await userEvent.click(screen.getByRole("button", { name: "Load" }));

    expect(onApply).toHaveBeenCalledWith(
      expect.objectContaining({ styleId: "gospel", writerId: "velvet-ballad-form" }),
    );
  });

  it("deletes a recipe without a confirmation step", async () => {
    saveRecipe("Doomed", makeSettings());
    render(<RecipeDialog settings={makeSettings()} onApply={() => {}} onClose={() => {}} />);

    await userEvent.click(screen.getByRole("button", { name: "Del" }));
    expect(screen.queryByText("Doomed")).not.toBeInTheDocument();
  });

  it("closes on Escape", () => {
    const onClose = vi.fn();
    render(<RecipeDialog settings={makeSettings()} onApply={() => {}} onClose={onClose} />);

    fireEvent.keyDown(window, { key: "Escape" });
    expect(onClose).toHaveBeenCalledTimes(1);
  });
});
