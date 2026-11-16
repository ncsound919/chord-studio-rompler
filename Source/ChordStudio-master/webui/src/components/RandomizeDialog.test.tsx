import { describe, expect, it, vi } from "vitest";
import { render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { RandomizeDialog } from "./RandomizeDialog";
import type { OptionCatalog, RandomizeLocks, Settings } from "../types";

const LOCKS: RandomizeLocks = {
  key: false,
  scale: false,
  style: false,
  writer: false,
  complexity: false,
  reharm: false,
  tempo: false,
  form: false,
  facets: false,
};

const OPTIONS: OptionCatalog = {
  keys: ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"],
  scales: [{ id: "major", name: "Major" }, { id: "minor", name: "Natural Minor" }],
  styles: [{ id: "jazz", name: "Jazz" }, { id: "gospel", name: "Gospel" }],
  writers: [{ id: "sparse-jazz-form", name: "Sparse Jazz" }],
  archetypes: [],
  keysPersonas: [],
  bassPersonas: [],
  guitarPersonas: [],
  excludeOptions: [],
  voicingStyles: [],
  complexities: [
    { value: 1, label: "1 Triads" },
    { value: 2, label: "2 Sevenths" },
    { value: 3, label: "3 Extensions" },
  ],
  reharm: [{ value: 0, label: "None" }, { value: 1, label: "Tritone subs" }],
  roles: [],
  numTracks: 8,
};

function makeSettings(): Settings {
  return {
    keyPc: 3, // Eb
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
  };
}

describe("RandomizeDialog", () => {
  it("pins a locked field and rolls the rest", async () => {
    const onRandomize = vi.fn();
    render(
      <RandomizeDialog
        options={OPTIONS}
        settings={makeSettings()}
        locks={LOCKS}
        onRandomize={onRandomize}
        onClose={() => {}}
      />,
    );

    // Lock the first field (Key). Its chip is the first "Lock field" button.
    await userEvent.click(screen.getAllByRole("button", { name: "Lock field" })[0]);
    await userEvent.click(screen.getByRole("button", { name: "Randomize" }));

    expect(onRandomize).toHaveBeenCalledWith(
      expect.objectContaining({
        locks: expect.objectContaining({ key: true }),
        overrides: expect.objectContaining({ keyPc: 3 }),
      }),
    );
  });

  it("quick-rolls using the incoming locks without overrides", async () => {
    const onRandomize = vi.fn();
    render(
      <RandomizeDialog
        options={OPTIONS}
        settings={makeSettings()}
        locks={LOCKS}
        onRandomize={onRandomize}
        onClose={() => {}}
      />,
    );

    await userEvent.click(screen.getByRole("button", { name: "Roll all unlocked" }));

    const params = onRandomize.mock.calls[0][0];
    expect(params.locks).toEqual(LOCKS);
    expect(params.overrides).toEqual({});
  });
});
