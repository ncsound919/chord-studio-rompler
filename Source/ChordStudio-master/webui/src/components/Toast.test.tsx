import { describe, expect, it } from "vitest";
import { render, screen } from "@testing-library/react";

import { Toast } from "./Toast";

describe("Toast", () => {
  it("announces success as a polite status", () => {
    render(<Toast success message="Export complete" />);

    const status = screen.getByRole("status");
    expect(status).toHaveTextContent("Export complete");
    expect(status).toHaveAttribute("aria-live", "polite");
  });

  it("announces errors assertively as an alert", () => {
    render(<Toast success={false} message="Render failed" />);

    const alert = screen.getByRole("alert");
    expect(alert).toHaveTextContent("Render failed");
    expect(alert).toHaveAttribute("aria-live", "assertive");
  });

  it("tints success green and errors rose from kit tokens", () => {
    const { unmount } = render(<Toast success message="ok" />);
    const success = screen.getByRole("status") as HTMLElement;
    expect(success.style.backgroundColor).toMatch(/84[,\s]+211[,\s]+138/);
    unmount();

    render(<Toast success={false} message="bad" />);
    const error = screen.getByRole("alert") as HTMLElement;
    expect(error.style.backgroundColor).toMatch(/255[,\s]+90[,\s]+74/);
  });
});
