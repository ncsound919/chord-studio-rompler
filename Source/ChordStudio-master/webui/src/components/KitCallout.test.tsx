import { describe, expect, it, vi } from "vitest";
import { render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";

import { KitCallout } from "./KitCallout";

describe("KitCallout", () => {
  it("defaults to a neutral info status", () => {
    render(<KitCallout>No audio output device is open.</KitCallout>);

    expect(screen.getByRole("status")).toHaveTextContent(
      "No audio output device is open.",
    );
  });

  it("uses alert for errors and status otherwise", () => {
    const { unmount } = render(<KitCallout tone="error">Render failed</KitCallout>);
    expect(screen.getByRole("alert")).toHaveTextContent("Render failed");
    unmount();

    render(<KitCallout tone="warning">Recovery available</KitCallout>);
    expect(screen.getByRole("status")).toHaveTextContent("Recovery available");
  });

  it("renders and wires the optional action slot", async () => {
    const onAction = vi.fn();
    render(
      <KitCallout
        tone="warning"
        action={
          <button type="button" onClick={onAction}>
            Restore
          </button>
        }
      >
        An autosave is available.
      </KitCallout>,
    );

    expect(screen.getByText("An autosave is available.")).toBeInTheDocument();
    await userEvent.click(screen.getByRole("button", { name: "Restore" }));
    expect(onAction).toHaveBeenCalledOnce();
  });

  it("tints each tone from kit tokens", () => {
    const { unmount } = render(<KitCallout tone="warning">Heads up</KitCallout>);
    expect((screen.getByRole("status") as HTMLElement).style.color).toMatch(
      /255[,\s]+207[,\s]+138/,
    );
    unmount();

    render(<KitCallout tone="error">Broken</KitCallout>);
    expect((screen.getByRole("alert") as HTMLElement).style.backgroundColor).toMatch(
      /255[,\s]+90[,\s]+74/,
    );
  });
});
