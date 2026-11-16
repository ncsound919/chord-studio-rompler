import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import type { ParamDef } from "../types";
import { Knob } from "./Knob";

afterEach(() => cleanup());

const def: ParamDef = {
  id: "gain", name: "Gain", group: "EQ", type: "float",
  min: -18, max: 18, value: 0, unit: "dB",
};

function slider(onChange: (id: string, value: number) => void = () => {}) {
  render(<Knob def={def} onChange={onChange} />);
  return screen.getByRole("slider", { name: "Gain" });
}

describe("Knob accessibility", () => {
  it("exposes role=slider with value bounds and text", () => {
    const el = slider();
    expect(el.getAttribute("aria-valuemin")).toBe("-18");
    expect(el.getAttribute("aria-valuemax")).toBe("18");
    expect(el.getAttribute("aria-valuenow")).toBe("0");
    expect(el.getAttribute("aria-valuetext")).toContain("dB");
  });

  it("is keyboard-focusable", () => {
    expect(slider().tabIndex).toBe(0);
  });

  it("ArrowRight nudges up by one keyboard step (2% of range)", () => {
    const onChange = vi.fn();
    const el = slider(onChange);
    fireEvent.keyDown(el, { key: "ArrowRight" });
    expect(onChange).toHaveBeenCalledTimes(1);
    expect(onChange.mock.calls[0][0]).toBe("gain");
    expect(onChange.mock.calls[0][1]).toBeCloseTo(0.72, 10);
  });

  it("ArrowLeft nudges down", () => {
    const onChange = vi.fn();
    const el = slider(onChange);
    fireEvent.keyDown(el, { key: "ArrowLeft" });
    expect(onChange.mock.calls[0][1]).toBeCloseTo(-0.72, 10);
  });

  it("Home and End jump to min and max", () => {
    const onChange = vi.fn();
    const el = slider(onChange);
    fireEvent.keyDown(el, { key: "End" });
    expect(onChange.mock.calls[0][1]).toBe(18);
    fireEvent.keyDown(el, { key: "Home" });
    expect(onChange.mock.calls[1][1]).toBe(-18);
  });

  it("shift+Arrow fines the step down", () => {
    const onChange = vi.fn();
    const el = slider(onChange);
    fireEvent.keyDown(el, { key: "ArrowUp", shiftKey: true });
    expect(onChange.mock.calls[0][1]).toBeCloseTo(0.072, 10);
  });

  it("reflects external value changes in aria-valuenow", () => {
    const { rerender } = render(<Knob def={def} onChange={() => {}} />);
    rerender(<Knob def={{ ...def, value: 6 }} onChange={() => {}} />);
    expect(screen.getByRole("slider", { name: "Gain" }).getAttribute("aria-valuenow")).toBe("6");
  });
});
