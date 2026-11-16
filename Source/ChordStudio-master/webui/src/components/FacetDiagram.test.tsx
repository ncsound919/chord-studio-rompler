import { render, screen } from "@testing-library/react";
import { describe, expect, it } from "vitest";
import type { OptionCatalog, Settings } from "../types";
import { FacetDiagram } from "./FacetDiagram";

const CATALOG: OptionCatalog = {
  keys: ["C", "C#", "D"],
  scales: [{ id: "major", name: "Major" }],
  styles: [{ id: "velvet-ballad", name: "Velvet Ballad" }],
  writers: [{ id: "velvet-ballad-form", name: "Velvet Ballad Architect" }],
  archetypes: [
    { id: "world-loop", name: "World Loop", loop: "vi9 · bII7 · vi9" },
    { id: "mack-theme", name: "Mack Theme", loop: "Imaj9 · vi9" },
  ],
  keysPersonas: [
    { id: "smoked-glass", name: "Smoked Glass Keys", effect: "rootless · laidback" },
    { id: "ink-minimal", name: "Ink Minimal Keys", effect: "rootless · sparse voicing" },
  ],
  bassPersonas: [
    { id: "counterpoint-pocket", name: "Counterpoint Pocket Bass", effect: "counterpoint bass" },
  ],
  guitarPersonas: [{ id: "wah-pocket", name: "Wah Pocket Guitar", effect: "close · driving" }],
  excludeOptions: [{ id: "sub(", name: "Tritone subs" }],
  voicingStyles: [{ id: "close", name: "Close" }],
  complexities: [{ value: 2, label: "2 Sevenths" }],
  reharm: [{ value: 1, label: "Tritone subs" }],
  roles: [],
  numTracks: 8,
};

function settings(over: Partial<Settings> = {}): Settings {
  return {
    keyPc: 0,
    scale: "major",
    styleId: "velvet-ballad",
    writerId: "velvet-ballad-form",
    archetypeId: "world-loop",
    keysPersonaId: "smoked-glass",
    bassPersonaId: "counterpoint-pocket",
    guitarPersonaId: "wah-pocket",
    excludePatterns: [],
    styleWeights: {},
    writerWeights: {},
    voicingWeights: {},
    groove: { density: 0.5, sustain: 0.5, strum: 0.2, swing: -1, humanize: 0.5 },
    complexity: 2,
    reharm: 1,
    sections: 0,
    barsPerSection: 0,
    tempo: 92,
    ...over,
  };
}

describe("FacetDiagram", () => {
  it("shows the active recipe end to end", () => {
    render(<FacetDiagram options={CATALOG} settings={settings()} />);

    expect(screen.getByText("Recipe · how these facets combine")).toBeTruthy();
    expect(screen.getByText("World Loop")).toBeTruthy();
    expect(screen.getByText("vi9 · bII7 · vi9")).toBeTruthy();
    expect(screen.getByText("Velvet Ballad")).toBeTruthy();
    expect(screen.getByText("Velvet Ballad Architect")).toBeTruthy();
    expect(screen.getByText("Smoked Glass Keys")).toBeTruthy();
    expect(screen.getByText("Counterpoint Pocket Bass")).toBeTruthy();
    expect(screen.getByText("Wah Pocket Guitar")).toBeTruthy();
  });

  it("labels a style default when a facet is unset", () => {
    render(
      <FacetDiagram
        options={CATALOG}
        settings={settings({ archetypeId: "", keysPersonaId: "" })}
      />,
    );

    expect(screen.getAllByText((content) => content.includes("Walk (no seed)")).length).toBeGreaterThan(0);
    expect(screen.getByText("Style default")).toBeTruthy();
  });

  it("shows the persona effect caption and reharm label", () => {
    render(<FacetDiagram options={CATALOG} settings={settings()} />);

    expect(screen.getByText("rootless · laidback")).toBeTruthy();
    expect(screen.getByText("counterpoint bass")).toBeTruthy();
    expect(screen.getByText("Tritone subs")).toBeTruthy();
  });
});