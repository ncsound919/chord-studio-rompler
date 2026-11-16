import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { RandomProgressionDialog } from "./RandomProgressionDialog";
import type { OptionCatalog } from "../types";

const mocks = vi.hoisted(() => ({
  generateRandomProgression: vi.fn(async () => undefined),
}));

vi.mock("../lib/bridge", () => ({ backend: mocks }));

const OPTIONS: OptionCatalog = {
  keys: ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"],
  scales: [{ id: "major", name: "Major" }, { id: "minor", name: "Natural Minor" }],
  styles: [{ id: "jazz", name: "Jazz" }, { id: "gospel", name: "Gospel" }],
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
  numTracks: 8,
};

beforeEach(() => {
  mocks.generateRandomProgression.mockReset();
  mocks.generateRandomProgression.mockResolvedValue(undefined);
});

describe("RandomProgressionDialog", () => {
  it("generates with only the pinned-when-set defaults and closes", async () => {
    const onClose = vi.fn();
    render(<RandomProgressionDialog options={OPTIONS} onClose={onClose} />);

    await userEvent.click(screen.getByRole("button", { name: "Generate" }));

    expect(mocks.generateRandomProgression).toHaveBeenCalledWith({ keyPc: -1, complexity: 0 });
    await waitFor(() => expect(onClose).toHaveBeenCalledTimes(1));
  });

  it("passes the pinned key, scale, style and complexity", async () => {
    const onClose = vi.fn();
    render(<RandomProgressionDialog options={OPTIONS} onClose={onClose} />);

    await userEvent.selectOptions(screen.getByLabelText("Key"), "3");
    await userEvent.selectOptions(screen.getByLabelText("Scale"), "minor");
    await userEvent.selectOptions(screen.getByLabelText("Style"), "jazz");
    await userEvent.selectOptions(screen.getByLabelText("Complexity"), "2");
    await userEvent.click(screen.getByRole("button", { name: "Generate" }));

    expect(mocks.generateRandomProgression).toHaveBeenCalledWith({
      keyPc: 3,
      scale: "minor",
      styleId: "jazz",
      complexity: 2,
    });
  });

  it("surfaces a backend failure and keeps the dialog open", async () => {
    mocks.generateRandomProgression.mockRejectedValueOnce(new Error("engine offline"));
    const onClose = vi.fn();
    render(<RandomProgressionDialog options={OPTIONS} onClose={onClose} />);

    await userEvent.click(screen.getByRole("button", { name: "Generate" }));

    expect(await screen.findByText("engine offline")).toBeInTheDocument();
    expect(onClose).not.toHaveBeenCalled();
  });

  it("cancels and closes on Escape", async () => {
    const onClose = vi.fn();
    render(<RandomProgressionDialog options={OPTIONS} onClose={onClose} />);

    await userEvent.click(screen.getByRole("button", { name: "Cancel" }));
    expect(onClose).toHaveBeenCalledTimes(1);

    fireEvent.keyDown(window, { key: "Escape" });
    expect(onClose).toHaveBeenCalledTimes(2);
  });
});
