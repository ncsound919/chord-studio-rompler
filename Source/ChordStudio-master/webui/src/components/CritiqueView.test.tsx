import { describe, expect, it } from "vitest";
import { render, screen } from "@testing-library/react";

import type { Critique } from "../types";
import { CritiqueView } from "./CritiqueView";

function critique(overrides: Partial<Critique> = {}): Critique {
  return {
    score: 82,
    summary: "Solid functional harmony.",
    findings: [],
    contradictions: 0,
    scoreDelta: 0,
    ...overrides,
  };
}

describe("CritiqueView", () => {
  it("shows the score, a meter and the empty state", () => {
    render(<CritiqueView critique={critique()} />);
    expect(screen.getByText("82")).toBeInTheDocument();
    expect(
      screen.getByRole("meter", { name: "Arrangement score 82 of 100" }),
    ).toBeInTheDocument();
    expect(
      screen.getByText("Nothing to critique yet. Generate a progression first."),
    ).toBeInTheDocument();
  });

  it("renders findings with their messages and categories", () => {
    render(
      <CritiqueView
        critique={critique({
          findings: [
            {
              id: "f1",
              category: "voice_leading",
              severity: "warning",
              adjustedSeverity: "warning",
              sectionIndex: 0,
              bar: 3,
              message: "Parallel fifths into bar 3.",
              suggestion: "Break the motion.",
              fixType: "revoice",
              styleExcused: false,
              styleNote: "",
            },
          ],
        })}
      />,
    );
    expect(screen.getByText("Parallel fifths into bar 3.")).toBeInTheDocument();
    expect(screen.getByText(/voice leading/)).toBeInTheDocument();
    expect(screen.queryByText("Nothing to critique yet. Generate a progression first.")).not.toBeInTheDocument();
  });

  it("marks style-excused findings and contradiction counts", () => {    render(
      <CritiqueView
        critique={critique({
          score: 64,
          contradictions: 2,
          scoreDelta: 5,
          findings: [
            {
              id: "f2",
              category: "harmony",
              severity: "problem",
              adjustedSeverity: "suggestion",
              sectionIndex: 0,
              bar: 1,
              message: "Borrowed chord.",
              suggestion: "Keep it.",
              fixType: "none",
              styleExcused: true,
              styleNote: "Writer allows modal mixture.",
            },
          ],
        })}
      />,
    );
    expect(screen.getByText(/2 style-excused/)).toBeInTheDocument();
    expect(screen.getByText(/Writer allows modal mixture/)).toBeInTheDocument();
  });

  it("signals findings beyond the visible cap", () => {
    const many = Array.from({ length: 30 }, (_, i) => ({
      id: `f${i}`,
      category: "harmony",
      severity: "warning" as const,
      adjustedSeverity: "warning" as const,
      sectionIndex: 0,
      bar: i + 1,
      message: `Finding ${i}`,
      suggestion: "Break the motion.",
      fixType: "revoice",
      styleExcused: false,
      styleNote: "",
    }));
    render(<CritiqueView critique={critique({ findings: many })} />);
    expect(screen.getByText("+6 more")).toBeInTheDocument();
  });
});
