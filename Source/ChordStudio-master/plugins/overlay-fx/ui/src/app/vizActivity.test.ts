import { describe, expect, it } from "vitest";
import {
  initVizGate,
  notifyVizActivity,
  simulatedActivity,
  updateVizGate,
  VIZ_HOLD_MS,
} from "./vizActivity";

describe("viz idle gate", () => {
  it("holds frames once activity stays at zero past the hold window", () => {
    let gate = initVizGate(0);
    gate = updateVizGate(gate, 0, 500);
    expect(gate.frozen).toBe(false);
    gate = updateVizGate(gate, 0, VIZ_HOLD_MS + 1);
    expect(gate.frozen).toBe(true);
  });

  it("stays unfrozen while activity is in the grace window", () => {
    const gate = updateVizGate(initVizGate(0), 0, VIZ_HOLD_MS - 1);
    expect(gate.frozen).toBe(false);
  });

  it("resumes from frozen as soon as activity rises", () => {
    let gate = updateVizGate(initVizGate(0), 0, VIZ_HOLD_MS + 100);
    expect(gate.frozen).toBe(true);
    gate = updateVizGate(gate, 0.5, VIZ_HOLD_MS + 200);
    expect(gate.frozen).toBe(false);
  });

  it("uses the ~0.02 activity threshold", () => {
    expect(updateVizGate(initVizGate(0), 0.01, VIZ_HOLD_MS + 1).frozen).toBe(true);
    expect(updateVizGate(initVizGate(0), 0.02, VIZ_HOLD_MS + 1).frozen).toBe(false);
  });
});

describe("simulated DEV activity", () => {
  it("decays to zero after the last edit so the mock graph settles", () => {
    notifyVizActivity(1000);
    expect(simulatedActivity(1000)).toBe(1);
    expect(simulatedActivity(1750)).toBeCloseTo(0.5, 5);
    expect(simulatedActivity(3000)).toBe(0);
  });
});
