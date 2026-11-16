import { describe, expect, it, vi } from "vitest";
import { render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { AppHeader } from "./AppHeader";

function renderHeader(overrides: Partial<Parameters<typeof AppHeader>[0]> = {}) {
  const props = {
    summary: "C Major · 4 sections · 32 chords · 120 bpm",
    busy: false,
    onGenerate: vi.fn(),
    onAudioSettings: vi.fn(),
    onOpenRating: vi.fn(),
    onExportMidi: vi.fn(),
    onExportWav: vi.fn(),
    onExportMp3: vi.fn(),
    onExportAac: vi.fn(),
    onExportStems: vi.fn(),
    onExportSamples: vi.fn(),
    ...overrides,
  };

  render(<AppHeader {...props} />);
  return props;
}

describe("AppHeader", () => {
  it("offers every export when idle", () => {
    renderHeader();

    for (const name of ["MIDI", "WAV", "MP3", "AAC", "Stems", "Kit"]) {
      expect(screen.getByRole("button", { name })).toBeEnabled();
    }
  });

  it("disables the bounce-backed exports while one is running", () => {
    renderHeader({ exporting: true });

    // These all go through the engine's render lock, so a second request would
    // just queue behind the first and look like a hang.
    for (const name of ["WAV", "MP3", "AAC", "Stems", "Kit"]) {
      expect(screen.getByRole("button", { name })).toBeDisabled();
    }
  });

  it("keeps MIDI export available during a bounce", () => {
    // Writing a .mid file does not touch the audio graph, so there is no
    // reason to make the user wait for a render to finish.
    renderHeader({ exporting: true });
    expect(screen.getByRole("button", { name: "MIDI" })).toBeEnabled();
  });

  it("says an export is in progress", () => {
    renderHeader({ exporting: true });
    expect(screen.getByText("Exporting")).toBeInTheDocument();
    expect(screen.queryByText("Export")).not.toBeInTheDocument();
  });

  it("labels the export group as busy for assistive tech", () => {
    renderHeader({ exporting: true });
    expect(screen.getByText("Exporting").closest("[aria-busy]")).toHaveAttribute(
      "aria-busy",
      "true",
    );
  });

  it("blocks Generate while generating, but not the rest of the header", async () => {
    const props = renderHeader({ busy: true });

    const generate = screen.getByRole("button", { name: /Generating/ });
    expect(generate).toBeDisabled();

    await userEvent.click(screen.getByRole("button", { name: "Audio / MIDI" }));
    expect(props.onAudioSettings).toHaveBeenCalledOnce();
    expect(props.onGenerate).not.toHaveBeenCalled();
  });

  it("routes each export button to its own handler", async () => {
    const props = renderHeader();

    await userEvent.click(screen.getByRole("button", { name: "Stems" }));
    expect(props.onExportStems).toHaveBeenCalledOnce();
    expect(props.onExportWav).not.toHaveBeenCalled();

    await userEvent.click(screen.getByRole("button", { name: "Kit" }));
    expect(props.onExportSamples).toHaveBeenCalledOnce();
  });
});
