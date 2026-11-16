import { describe, expect, it } from "vitest";

import { cn, midiToName, midiToPitchClass } from "./utils";

describe("cn", () => {
  it("joins truthy parts with spaces", () => {
    expect(cn("a", "b", "c")).toBe("a b c");
  });

  it("drops false, null and undefined", () => {
    expect(cn("a", false, null, undefined, "b")).toBe("a b");
  });

  it("returns an empty string when nothing is truthy", () => {
    expect(cn(false, null, undefined)).toBe("");
  });
});

describe("midiToName", () => {
  it("maps middle C and wraps pitch classes", () => {
    expect(midiToName(60)).toBe("C4");
    expect(midiToName(69)).toBe("A4");
    expect(midiToName(61)).toBe("C#4");
  });

  it("handles values below zero", () => {
    expect(midiToName(-1)).toBe("B-2");
  });
});

describe("midiToPitchClass", () => {
  it("returns the pitch class without an octave", () => {
    expect(midiToPitchClass(60)).toBe("C");
    expect(midiToPitchClass(63)).toBe("D#");
    expect(midiToPitchClass(72)).toBe("C");
  });
});
