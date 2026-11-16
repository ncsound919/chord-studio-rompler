import { describe, expect, it } from "vitest";
import type { ParamDef } from "../types";
import { describe as describeParam, fmt } from "./format";

const param = (over: Partial<ParamDef>): ParamDef => ({
  id: "x", name: "X", group: "Test", type: "float", min: 0, max: 1, value: 0.5, ...over,
});

describe("fmt", () => {
  it("uses zero decimals for wide ranges and appends the unit", () => {
    expect(fmt(param({ min: 0, max: 1000, value: 123.456, unit: "Hz" }))).toBe("123 Hz");
  });

  it("uses one decimal for mid ranges", () => {
    expect(fmt(param({ min: 0, max: 20, value: 12.34, unit: "dB" }))).toBe("12.3 dB");
  });

  it("uses two decimals for narrow ranges and omits a missing unit", () => {
    expect(fmt(param({ min: 0, max: 1, value: 0.456 }))).toBe("0.46");
  });
});

describe("describeParam", () => {
  it("prefers an explicit description", () => {
    expect(describeParam(param({ description: "Custom" }))).toBe("Custom");
  });

  it("matches known parameter ids by regex", () => {
    expect(describeParam(param({ id: "compThresh" }))).toContain("starts acting");
  });

  it("falls back to a range summary", () => {
    const text = describeParam(param({ id: "mystery", group: "Util", min: 2, max: 9, unit: "x" }));
    expect(text).toContain("Util parameter");
    expect(text).toContain("2–9 x");
  });
});
