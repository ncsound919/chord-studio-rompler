import { describe, expect, it } from "vitest";
import { describeError } from "./errors";

describe("describeError", () => {
  it("uses an Error's own message", () => {
    expect(describeError(new Error('Native call "renderWav" timed out'))).toBe(
      'Native call "renderWav" timed out',
    );
  });

  it("passes a plain string through", () => {
    expect(describeError("ffmpeg not found")).toBe("ffmpeg not found");
  });

  it("falls back for things that carry no message", () => {
    // A rejected promise can carry anything at all, and an empty toast is
    // worse than a generic one.
    for (const value of [undefined, null, {}, 0, "", new Error("")]) {
      expect(describeError(value)).toBe(
        "Something went wrong talking to the audio engine.",
      );
    }
  });
});
