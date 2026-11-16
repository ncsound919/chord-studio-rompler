import { afterEach, describe, expect, it, vi } from "vitest";
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import type { ParamDef } from "../../types";
import { ModuleRow, type ParameterGroup } from "./ModuleRow";

afterEach(() => cleanup());

const param = (id: string): ParamDef => ({
  id, name: id, group: "G", type: "bool", min: 0, max: 1, value: 1,
});

const GROUPS: ParameterGroup[] = [
  { group: "EQ", params: [param("eqOn")] },
  { group: "Dynamics", params: [param("compOn")] },
  { group: "Saturation", params: [param("satOn")] },
];

function renderRow(order?: string[], onReorder = vi.fn()) {
  render(
    <ModuleRow
      groups={GROUPS}
      activeGroup="EQ"
      onSelect={() => {}}
      onToggle={() => {}}
      meters={undefined}
      macroParams={[]}
      onChange={() => {}}
      onMenu={() => {}}
      order={order}
      onReorder={onReorder}
    />,
  );
  return onReorder;
}

const chipLabels = () =>
  screen.getAllByRole("button", { name: /Select .* module/ }).map((b) => b.getAttribute("aria-label"));

describe("ModuleRow chain order", () => {
  it("renders chips in chainOrder when present", () => {
    renderRow(["Saturation", "EQ", "Dynamics"]);
    expect(chipLabels()).toEqual([
      "Select Saturation module",
      "Select EQ module",
      "Select Dynamics module",
    ]);
  });

  it("falls back to natural order when chainOrder is absent", () => {
    renderRow();
    expect(chipLabels()).toEqual([
      "Select EQ module",
      "Select Dynamics module",
      "Select Saturation module",
    ]);
  });

  it("reports a reordered chain on Alt+ArrowRight", () => {
    const onReorder = renderRow();
    fireEvent.keyDown(screen.getByRole("button", { name: "Select EQ module" }), {
      key: "ArrowRight",
      altKey: true,
    });
    expect(onReorder).toHaveBeenCalledWith(["Dynamics", "EQ", "Saturation"]);
  });

  it("reports a reordered chain on Alt+ArrowLeft", () => {
    const onReorder = renderRow();
    fireEvent.keyDown(screen.getByRole("button", { name: "Select Saturation module" }), {
      key: "ArrowLeft",
      altKey: true,
    });
    expect(onReorder).toHaveBeenCalledWith(["EQ", "Saturation", "Dynamics"]);
  });

  it("ignores arrows without Alt", () => {
    const onReorder = renderRow();
    fireEvent.keyDown(screen.getByRole("button", { name: "Select EQ module" }), { key: "ArrowRight" });
    expect(onReorder).not.toHaveBeenCalled();
  });
});
