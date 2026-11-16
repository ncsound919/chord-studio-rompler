import { describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { WorkspaceTabs } from "./WorkspaceTabs";

const TABS = [
  { id: "compose", label: "Compose", hint: "Describe, generate, inspect chords" },
  { id: "sketch", label: "Sketch", hint: "ChordSeqAI next-chord sketching" },
  { id: "drums", label: "Drums", hint: "MPC-style pads, one-shots and kits" },
];

describe("WorkspaceTabs", () => {
  it("marks only the active tab with aria-current and echoes its hint", () => {
    render(<WorkspaceTabs tabs={TABS} active="sketch" onSelect={() => {}} />);

    expect(screen.getByRole("button", { name: "Sketch" })).toHaveAttribute(
      "aria-current",
      "page",
    );
    expect(screen.getByRole("button", { name: "Compose" })).not.toHaveAttribute(
      "aria-current",
    );
    expect(screen.getByText(/ChordSeqAI next-chord sketching/)).toBeInTheDocument();
    expect(screen.getByText(/press 1\u20137/)).toBeInTheDocument();
  });

  it("renders the Seg-style kit container without a tablist role", () => {
    render(<WorkspaceTabs tabs={TABS} active="compose" onSelect={() => {}} />);

    const nav = screen.getByRole("navigation", { name: "Workspace" });
    expect(nav).toHaveClass("cs-seg");
    expect(screen.queryByRole("tablist")).not.toBeInTheDocument();
  });

  it("selects a tab on click", async () => {
    const onSelect = vi.fn();
    render(<WorkspaceTabs tabs={TABS} active="compose" onSelect={onSelect} />);

    await userEvent.click(screen.getByRole("button", { name: "Drums" }));
    expect(onSelect).toHaveBeenCalledWith("drums");
  });

  it("gives the accent treatment only to the active tab", () => {
    render(<WorkspaceTabs tabs={TABS} active="compose" onSelect={() => {}} />);

    const active = screen.getByRole("button", { name: "Compose" });
    const inactive = screen.getByRole("button", { name: "Sketch" });
    expect(active.getAttribute("style")).toContain("linear-gradient");
    expect(inactive.getAttribute("style")).toBeNull();
  });

  it("moves focus with the arrow keys and wraps at both ends", () => {
    render(<WorkspaceTabs tabs={TABS} active="compose" onSelect={() => {}} />);

    const compose = screen.getByRole("button", { name: "Compose" });
    const sketch = screen.getByRole("button", { name: "Sketch" });
    const drums = screen.getByRole("button", { name: "Drums" });

    compose.focus();
    fireEvent.keyDown(compose, { key: "ArrowRight" });
    expect(sketch).toHaveFocus();

    fireEvent.keyDown(sketch, { key: "ArrowRight" });
    expect(drums).toHaveFocus();

    fireEvent.keyDown(drums, { key: "ArrowRight" });
    expect(compose).toHaveFocus();

    fireEvent.keyDown(compose, { key: "ArrowLeft" });
    expect(drums).toHaveFocus();
  });
});
