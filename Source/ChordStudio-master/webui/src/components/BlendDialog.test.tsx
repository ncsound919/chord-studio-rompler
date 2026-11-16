import { describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { BlendDialog } from "./BlendDialog";
import type { OptionCatalog, Settings } from "../types";

const OPTIONS: OptionCatalog = {
  keys: ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"],
  scales: [{ id: "major", name: "Major" }],
  styles: [{ id: "jazz", name: "Jazz" }, { id: "gospel", name: "Gospel" }],
  writers: [{ id: "sparse-jazz-form", name: "Sparse Jazz" }],
  archetypes: [{ id: "walk", name: "Walk" }],
  keysPersonas: [{ id: "lush", name: "Lush" }],
  bassPersonas: [],
  guitarPersonas: [],
  excludeOptions: [{ id: "piano", name: "Piano" }],
  voicingStyles: [{ id: "open", name: "Open" }],
  complexities: [{ value: 2, label: "Sevenths" }],
  reharm: [{ value: 0, label: "None" }],
  roles: [],
  numTracks: 8,
};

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

function setup(overrides: Partial<Settings> = {}) {
  const onChange = vi.fn();
  const onGenerate = vi.fn();
  const onClose = vi.fn();
  render(
    <BlendDialog
      options={OPTIONS}
      settings={makeSettings(overrides)}
      onChange={onChange}
      onGenerate={onGenerate}
      onClose={onClose}
    />,
  );
  return { onChange, onGenerate, onClose };
}

describe("BlendDialog", () => {
  it("generates and cancels from the footer keys", async () => {
    const { onGenerate, onClose } = setup();

    await userEvent.click(screen.getByRole("button", { name: "Generate blend" }));
    expect(onGenerate).toHaveBeenCalledTimes(1);

    await userEvent.click(screen.getByRole("button", { name: "Cancel" }));
    expect(onClose).toHaveBeenCalledTimes(1);
  });

  it("enables Clear mix only once a weight is active and clears all maps", async () => {
    const { onChange } = setup({ styleWeights: { jazz: 1 } });

    const clear = screen.getByRole("button", { name: "Clear mix" });
    expect(clear).toBeEnabled();
    await userEvent.click(clear);

    expect(onChange).toHaveBeenCalledWith({
      styleWeights: {},
      writerWeights: {},
      voicingWeights: {},
    });
  });

  it("disables Clear mix with no active weights", () => {
    setup();
    expect(screen.getByRole("button", { name: "Clear mix" })).toBeDisabled();
  });

  it("writes a snapped weight through onChange", () => {
    const { onChange } = setup();

    fireEvent.keyDown(screen.getByRole("slider", { name: "Gospel" }), { key: "End" });

    expect(onChange).toHaveBeenCalledWith({ styleWeights: { jazz: 1, gospel: 1 } });
  });

  it("toggles an excluded device", async () => {
    const { onChange } = setup();

    await userEvent.click(screen.getByRole("checkbox"));
    expect(onChange).toHaveBeenCalledWith({ excludePatterns: ["piano"] });
  });

  it("picks a facet from the loop seed select", async () => {
    const { onChange } = setup();

    await userEvent.selectOptions(screen.getByLabelText("Loop seed"), "walk");
    expect(onChange).toHaveBeenCalledWith({ archetypeId: "walk" });
  });

  it("closes on Escape", () => {
    const { onClose } = setup();
    fireEvent.keyDown(window, { key: "Escape" });
    expect(onClose).toHaveBeenCalledTimes(1);
  });
});
