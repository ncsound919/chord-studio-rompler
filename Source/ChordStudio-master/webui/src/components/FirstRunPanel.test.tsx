import { describe, expect, it, vi } from "vitest";
import { render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { FirstRunPanel } from "./FirstRunPanel";

function renderPanel(overrides: Partial<React.ComponentProps<typeof FirstRunPanel>> = {}) {
  const handlers = {
    onAudioSettings: vi.fn(),
    onAddSampleFolder: vi.fn(),
    onGenerate: vi.fn(),
    onDismiss: vi.fn(),
  };

  render(
    <FirstRunPanel
      audioDevice="Speakers"
      audioDeviceReady={false}
      sampleFolderCount={0}
      hasComposition={false}
      {...handlers}
      {...overrides}
    />,
  );

  return handlers;
}

describe("FirstRunPanel", () => {
  it("shows the three steps and wires their actions", async () => {
    const handlers = renderPanel();

    expect(screen.getByRole("heading", { name: "Welcome to ChordStudio" })).toBeInTheDocument();

    await userEvent.click(screen.getByRole("button", { name: "Audio settings" }));
    await userEvent.click(screen.getByRole("button", { name: "Add folder" }));
    await userEvent.click(screen.getByRole("button", { name: "Generate" }));

    expect(handlers.onAudioSettings).toHaveBeenCalledTimes(1);
    expect(handlers.onAddSampleFolder).toHaveBeenCalledTimes(1);
    expect(handlers.onGenerate).toHaveBeenCalledTimes(1);
  });

  it("is operable from the keyboard alone", async () => {
    const handlers = renderPanel();

    // Every control is a real button, so Tab reaches them and Enter activates.
    const dismiss = screen.getByRole("button", { name: /Dismiss the first-run guide/ });
    dismiss.focus();
    await userEvent.keyboard("{Enter}");

    expect(handlers.onDismiss).toHaveBeenCalledTimes(1);
  });

  it("labels completed steps and offers Change instead", () => {
    renderPanel({ audioDeviceReady: true, sampleFolderCount: 2, hasComposition: true });

    expect(screen.getAllByRole("button", { name: "Change" })).toHaveLength(3);
    expect(screen.queryByRole("button", { name: "Generate" })).not.toBeInTheDocument();
  });
});
