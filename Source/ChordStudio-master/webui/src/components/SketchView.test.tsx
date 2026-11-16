import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/react";

import { SketchView } from "./SketchView";

const mocks = vi.hoisted(() => ({
  previewChord: vi.fn(async () => undefined),
  exportSketch: vi.fn(async () => undefined),
}));

vi.mock("../lib/bridge", () => ({
  backend: { embedded: true, ...mocks },
}));

// chordseq pulls onnxruntime-web in at import time; the view only needs the
// token helpers and a deterministic oracle.
vi.mock("../lib/chordseq", () => ({
  predictNext: vi.fn(async () => [{ token: 3, symbol: "Fmaj7", probability: 0.5 }]),
  symbolToToken: vi.fn((symbol: string) =>
    symbol === "Cmaj7" ? 1 : symbol === "Am7" ? 2 : undefined,
  ),
  tokenToSymbol: vi.fn((token: number) =>
    token === 1 ? "Cmaj7" : token === 2 ? "Am7" : "Fmaj7",
  ),
}));

const props = () => ({ seedSymbols: ["Cmaj7", "Am7"] });

beforeEach(() => {
  vi.clearAllMocks();
});

describe("SketchView", () => {
  it("renders the chord sketch surface", () => {
    render(<SketchView {...props()} />);
    expect(screen.getByText("ChordSeqAI")).toBeInTheDocument();
    expect(screen.getByRole("button", { name: "Use progression" })).toBeEnabled();
    expect(screen.getByRole("button", { name: "Export MIDI" })).toBeDisabled();
  });

  it("previews a seed chord when its pad is selected", () => {
    render(<SketchView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: "Use progression" }));
    fireEvent.click(screen.getByRole("button", { name: "Am7" }));
    expect(mocks.previewChord).toHaveBeenCalledWith("Am7", expect.any(Number));
  });

  it("plays the sketch through previewChord", async () => {
    render(<SketchView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: "Use progression" }));
    fireEvent.click(screen.getByRole("button", { name: "Play" }));
    await waitFor(() =>
      expect(mocks.previewChord).toHaveBeenCalledWith("Cmaj7", expect.any(Number)),
    );
  });

  it("exports the sketch symbols with the tempo and beats per chord", () => {
    render(<SketchView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: "Use progression" }));
    fireEvent.click(screen.getByRole("button", { name: "Export MIDI" }));
    expect(mocks.exportSketch).toHaveBeenCalledWith(["Cmaj7", "Am7"], 92, 2);
  });

  it("shows the current chord on the keys Scope and renders suggestions", async () => {
    render(<SketchView {...props()} />);
    fireEvent.click(screen.getByRole("button", { name: "Use progression" }));
    fireEvent.click(screen.getByRole("button", { name: "Cmaj7" }));
    expect(
      screen.getByRole("img", { name: "Chord tones for Cmaj7" }),
    ).toBeInTheDocument();
    await waitFor(() =>
      expect(screen.getByRole("button", { name: "Fmaj7 50%" })).toBeInTheDocument(),
    );
  });
});
