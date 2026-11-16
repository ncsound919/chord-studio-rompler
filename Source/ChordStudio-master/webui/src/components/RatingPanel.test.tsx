import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor, type RenderResult } from "@testing-library/react";
import type { ComponentProps } from "react";

import { RatingPanel } from "./RatingPanel";
import type { AppState, OptionCatalog, Settings } from "../types";

const standingA = {
  paramHash: "hash-a",
  source: "chordstudio",
  elo: 1042,
  matches: 3,
  wins: 2,
  losses: 1,
  winRate: 2 / 3,
};
const standingB = {
  paramHash: "hash-b",
  source: "chordstudio",
  elo: 986,
  matches: 3,
  wins: 1,
  losses: 2,
  winRate: 1 / 3,
};

const mocks = vi.hoisted(() => ({
  isOnline: vi.fn(async () => true),
  getStandings: vi.fn(async (): Promise<unknown[]> => []),
  getSuggestions: vi.fn(async () => ({ suggestions: [], coldStart: true })),
  recordPair: vi.fn(),
}));

vi.mock("../lib/recourse", () => ({
  isOnline: mocks.isOnline,
  getStandings: mocks.getStandings,
  getSuggestions: mocks.getSuggestions,
  recordPair: mocks.recordPair,
}));

const baseline: Settings = {
  keyPc: 0,
  scale: "major",
  styleId: "pop",
  writerId: "w1",
  archetypeId: "",
  keysPersonaId: "",
  bassPersonaId: "",
  guitarPersonaId: "",
  excludePatterns: [],
  styleWeights: {},
  writerWeights: {},
  voicingWeights: {},
  groove: { density: 0.5, sustain: 0.5, strum: 0, swing: 0, humanize: 0.5 },
  complexity: 1,
  reharm: 0,
  sections: 0,
  barsPerSection: 0,
  tempo: 120,
};

const options: OptionCatalog = {
  keys: [],
  scales: [],
  styles: [],
  writers: [],
  archetypes: [],
  keysPersonas: [],
  bassPersonas: [],
  guitarPersonas: [],
  excludeOptions: [],
  voicingStyles: [],
  complexities: [],
  reharm: [],
  roles: [],
  numTracks: 0,
};

const appState = {
  composition: { sections: [], flat: [{ symbol: "Cmaj7" }], summary: {} },
  critique: { score: 82, summary: "Solid", findings: [], contradictions: 0, scoreDelta: 0 },
} as unknown as AppState;

function setup(
  extra: Partial<ComponentProps<typeof RatingPanel>> = {},
): { handlers: { onPreview: ReturnType<typeof vi.fn>; onApply: ReturnType<typeof vi.fn>; onRestore: ReturnType<typeof vi.fn>; onClose: ReturnType<typeof vi.fn> }; view: RenderResult } {
  const handlers = {
    onPreview: vi.fn(async () => appState),
    onApply: vi.fn(),
    onRestore: vi.fn(),
    onClose: vi.fn(),
  };
  const view = render(
    <RatingPanel
      baseline={baseline}
      options={options}
      embedded
      onPreview={handlers.onPreview}
      onApply={handlers.onApply}
      onRestore={handlers.onRestore}
      onClose={handlers.onClose}
      {...extra}
    />,
  );
  return { handlers, view };
}

beforeEach(() => {
  vi.clearAllMocks();
  mocks.isOnline.mockResolvedValue(true);
  mocks.getStandings.mockResolvedValue([]);
  mocks.getSuggestions.mockResolvedValue({ suggestions: [], coldStart: true });
  mocks.recordPair.mockResolvedValue({ ok: true, a: standingA, b: standingB });
});

describe("RatingPanel blind A/B flow", () => {
  it("starts blind and gates the choice until both takes play", () => {
    setup();

    expect(screen.getAllByText("Blind — hidden until you choose.")).toHaveLength(2);
    expect(screen.getByRole("button", { name: "A better" })).toBeDisabled();

    const plays = screen.getAllByRole("button", { name: "Play" });
    fireEvent.click(plays[0]);
    fireEvent.click(plays[1]);

    return waitFor(() => {
      expect(screen.getByRole("button", { name: "A better" })).toBeEnabled();
    });
  });

  it("previews both takes, records the winner and adopts it", async () => {
    const { handlers } = setup();

    const plays = screen.getAllByRole("button", { name: "Play" });
    fireEvent.click(plays[0]);
    fireEvent.click(plays[1]);
    await waitFor(() => expect(handlers.onPreview).toHaveBeenCalledTimes(2));

    fireEvent.click(screen.getByRole("button", { name: "A better" }));
    await waitFor(() => expect(mocks.recordPair).toHaveBeenCalledTimes(1));
    expect(mocks.recordPair).toHaveBeenCalledWith(
      expect.objectContaining({ winner: "A", source: "chordstudio" }),
    );

    const adopt = await screen.findByRole("button", { name: "Adopt Take A" });
    fireEvent.click(adopt);
    expect(handlers.onApply).toHaveBeenCalled();
  });

  it("reports a failed record instead of pretending it saved", async () => {
    mocks.recordPair.mockResolvedValueOnce({ ok: false, error: "recourse unreachable" });
    setup();

    const plays = screen.getAllByRole("button", { name: "Play" });
    fireEvent.click(plays[0]);
    fireEvent.click(plays[1]);
    await waitFor(() => expect(screen.getByRole("button", { name: "A better" })).toBeEnabled());
    fireEvent.click(screen.getByRole("button", { name: "A better" }));

    expect(await screen.findByText(/Not saved: recourse unreachable/)).toBeInTheDocument();
  });

  it("starts a new pair on New pair", async () => {
    setup();

    const plays = screen.getAllByRole("button", { name: "Play" });
    fireEvent.click(plays[0]);
    fireEvent.click(plays[1]);
    await waitFor(() => expect(screen.getByRole("button", { name: "A better" })).toBeEnabled());

    fireEvent.click(screen.getByRole("button", { name: "New pair" }));

    expect(screen.getAllByText("Blind — hidden until you choose.")).toHaveLength(2);
    expect(screen.getByRole("button", { name: "A better" })).toBeDisabled();
  });
});

describe("RatingPanel shell", () => {
  it("restores the baseline and closes once confirmed", () => {
    const confirm = vi.spyOn(window, "confirm").mockReturnValue(true);
    const { handlers } = setup();

    fireEvent.click(screen.getByRole("button", { name: "Close" }));

    expect(confirm).toHaveBeenCalled();
    expect(handlers.onRestore).toHaveBeenCalled();
    expect(handlers.onClose).toHaveBeenCalled();
    confirm.mockRestore();
  });

  // Dismissing the panel discards the audited takes and regenerates the
  // baseline, so it must not happen on a stray click without asking.
  it("keeps the mix when the confirmation is declined", () => {
    const confirm = vi.spyOn(window, "confirm").mockReturnValue(false);
    const { handlers } = setup();

    fireEvent.click(screen.getByRole("button", { name: "Close" }));

    expect(confirm).toHaveBeenCalled();
    expect(handlers.onRestore).not.toHaveBeenCalled();
    expect(handlers.onClose).not.toHaveBeenCalled();
    confirm.mockRestore();
  });

  it("closes on Escape and on a backdrop click", () => {
    const confirm = vi.spyOn(window, "confirm").mockReturnValue(true);
    const { handlers } = setup();

    fireEvent.keyDown(window, { key: "Escape" });
    fireEvent.click(screen.getByRole("dialog").parentElement as HTMLElement);

    expect(handlers.onRestore).toHaveBeenCalledTimes(2);
    expect(handlers.onClose).toHaveBeenCalledTimes(2);
    confirm.mockRestore();
  });

  it("adopts without restoring the baseline or asking", async () => {
    const confirm = vi.spyOn(window, "confirm").mockReturnValue(true);
    const { handlers } = setup();

    const plays = screen.getAllByRole("button", { name: "Play" });
    fireEvent.click(plays[0]);
    fireEvent.click(plays[1]);
    await waitFor(() => expect(handlers.onPreview).toHaveBeenCalledTimes(2));

    fireEvent.click(screen.getByRole("button", { name: "A better" }));

    const adopt = await screen.findByRole("button", { name: "Adopt Take A" });
    fireEvent.click(adopt);

    // Adopt keeps the chosen take, so it must not ask and must not restore.
    expect(confirm).not.toHaveBeenCalled();
    expect(handlers.onRestore).not.toHaveBeenCalled();
    expect(handlers.onApply).toHaveBeenCalled();
    expect(handlers.onClose).toHaveBeenCalled();
    confirm.mockRestore();
  });

  it("disables rating in the dev preview", () => {
    setup({ embedded: false });

    expect(screen.getByText(/Dev preview/)).toBeInTheDocument();
    expect(screen.getByRole("button", { name: "A better" })).toBeDisabled();
    expect(screen.getByRole("button", { name: "Start auto-loop" })).toBeDisabled();
  });

  it("shows the standings it reads back", async () => {
    mocks.getStandings.mockResolvedValueOnce([
      { ...standingA, label: "Take one" },
    ]);
    setup();

    expect(await screen.findByText("Take one")).toBeInTheDocument();
    expect(screen.getByText("1042")).toBeInTheDocument();
  });
});
