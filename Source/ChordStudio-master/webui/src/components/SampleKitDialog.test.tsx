import { describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/react";

import { SampleKitDialog } from "./SampleKitDialog";
import type { GenSection, RoleInfo } from "../types";

const sections: GenSection[] = [
  {
    id: "s1",
    name: "Intro",
    role: "intro",
    roleLabel: "Intro",
    lengthBars: 4,
    beatsPerBar: 4,
    chordsPerBar: 1,
    keyShift: 0,
    chords: [],
  },
  {
    id: "s2",
    name: "Verse",
    role: "verse",
    roleLabel: "Verse",
    lengthBars: 8,
    beatsPerBar: 4,
    chordsPerBar: 1,
    keyShift: 0,
    chords: [],
  },
];

const roles: RoleInfo[] = [
  { index: 0, roleId: "keys", roleName: "Keys", blurb: "", controls: [] },
  { index: 1, roleId: "bass", roleName: "Bass", blurb: "", controls: [] },
];

function setup() {
  const handlers = { onCancel: vi.fn(), onExport: vi.fn() };
  render(
    <SampleKitDialog
      sections={sections}
      roles={roles}
      initialTrack={1}
      onCancel={handlers.onCancel}
      onExport={handlers.onExport}
    />,
  );
  return handlers;
}

describe("SampleKitDialog", () => {
  it("exports the legacy defaults", () => {
    const handlers = setup();

    fireEvent.click(screen.getByRole("button", { name: "Export kit" }));

    expect(handlers.onExport).toHaveBeenCalledWith({
      sectionIndex: -1,
      oneShotTrack: 1,
      normalize: "peak",
      targetLufs: -14,
      oneShotBeats: 2,
    });
  });

  it("maps a section scope to its index", () => {
    const handlers = setup();

    fireEvent.change(screen.getByLabelText("Loop scope"), { target: { value: "1" } });
    fireEvent.change(screen.getByLabelText("One-shot instrument"), { target: { value: "0" } });
    fireEvent.click(screen.getByRole("button", { name: "4 beats" }));
    fireEvent.click(screen.getByRole("button", { name: "Export kit" }));

    expect(handlers.onExport).toHaveBeenCalledWith(
      expect.objectContaining({ sectionIndex: 1, oneShotTrack: 0, oneShotBeats: 4 }),
    );
  });

  it("snaps the target LUFS slider to whole units", () => {
    const handlers = setup();

    fireEvent.click(screen.getByRole("button", { name: "Integrated LUFS" }));
    const slider = screen.getByRole("slider", { name: "Target LUFS" });
    fireEvent.keyDown(slider, { key: "End" });
    fireEvent.click(screen.getByRole("button", { name: "Export kit" }));

    expect(handlers.onExport).toHaveBeenCalledWith(
      expect.objectContaining({ normalize: "lufs", targetLufs: -5 }),
    );
  });

  it("cancels from the button, Escape and the backdrop", () => {
    const handlers = setup();

    fireEvent.click(screen.getByRole("button", { name: "Cancel" }));
    fireEvent.keyDown(window, { key: "Escape" });
    fireEvent.click(screen.getByRole("dialog").parentElement as HTMLElement);

    expect(handlers.onCancel).toHaveBeenCalledTimes(3);
  });

  it("does not cancel when the panel itself is clicked", () => {
    const handlers = setup();

    fireEvent.click(screen.getByRole("dialog"));

    expect(handlers.onCancel).not.toHaveBeenCalled();
  });
});
