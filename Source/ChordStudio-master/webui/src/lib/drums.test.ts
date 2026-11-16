import { describe, expect, it } from "vitest";
import {
  bankOf,
  fileToBase64,
  formatPadTargets,
  isAudioFile,
  isWithinUploadLimit,
  MAX_SAMPLE_UPLOAD_BYTES,
  padCaption,
  padIndex,
  PADS_PER_BANK,
  parsePadTargets,
} from "./drums";
import type { DrumPadState } from "../types";

describe("pad addressing", () => {
  it("round-trips a bank/slot pair through a pad index", () => {
    for (let bank = 0; bank < 4; bank++) {
      for (const slot of [0, 7, PADS_PER_BANK - 1]) {
        expect(bankOf(padIndex(bank, slot))).toBe(bank);
      }
    }
  });

  it("puts the first pad of each bank on a bank boundary", () => {
    expect(padIndex(0, 0)).toBe(0);
    expect(padIndex(1, 0)).toBe(16);
    expect(padIndex(3, 15)).toBe(63);
  });
});

describe("padCaption", () => {
  const pad = (over: Partial<DrumPadState> = {}) =>
    ({ note: 36, sample: "", ...over }) as DrumPadState;

  it("shows the sample name when a pad is loaded", () => {
    expect(padCaption(pad({ sample: "Kick 01" }), 0)).toBe("Kick 01");
  });

  it("falls back to the note number for a loaded-but-unnamed pad", () => {
    expect(padCaption(pad({ note: 42 }), 3)).toBe("#42");
  });

  it("shows a 1-based slot number when there is no pad at all", () => {
    expect(padCaption(undefined, 0)).toBe("1");
    expect(padCaption(undefined, 15)).toBe("16");
  });
});

describe("isAudioFile", () => {
  const file = (name: string, type = "") =>
    new File([new Uint8Array([0])], name, { type });

  it("accepts anything the browser reports as audio", () => {
    expect(isAudioFile(file("weird-name", "audio/wav"))).toBe(true);
  });

  it("accepts known extensions when the browser reports no type", () => {
    // Dragging from Explorer frequently yields an empty MIME type.
    for (const name of ["kick.wav", "snare.AIF", "hat.aiff", "loop.flac", "x.ogg", "y.mp3"]) {
      expect(isAudioFile(file(name))).toBe(true);
    }
  });

  it("rejects everything else", () => {
    for (const name of ["program.xpm", "notes.txt", "kick.wav.bak", "wav"]) {
      expect(isAudioFile(file(name))).toBe(false);
    }
  });
});

describe("fileToBase64", () => {
  // The native upload bridge expects a base64 payload, and it handles large
  // samples (multi-MB), so the chunking path is exercised, not just the happy
  // path of a few bytes. `size` must be present: fileToBase64 refuses anything
  // over MAX_SAMPLE_UPLOAD_BYTES before it reads the file.
  const fakeFile = (bytes: number[]) =>
    ({
      size: bytes.length,
      arrayBuffer: async () => new Uint8Array(bytes).buffer,
    }) as unknown as File;

  it("encodes bytes as standard base64", async () => {
    expect(await fileToBase64(fakeFile([1, 2, 3]))).toBe("AQID");
  });

  it("encodes an empty file to an empty string", async () => {
    expect(await fileToBase64(fakeFile([]))).toBe("");
  });

  it("agrees with a reference encoder across the chunk boundary", async () => {
    const bytes = Array.from({ length: 0x8000 + 5 }, (_, i) => i % 256);
    expect(await fileToBase64(fakeFile(bytes))).toBe(
      Buffer.from(bytes).toString("base64"),
    );
  });

  it("refuses an oversized file before reading it", async () => {
    // The point of the cap: never call arrayBuffer on a file we will reject,
    // because that read is what materialises the bytes in memory.
    let read = false;
    const huge = {
      name: "huge.wav",
      size: MAX_SAMPLE_UPLOAD_BYTES + 1,
      arrayBuffer: async () => {
        read = true;
        return new ArrayBuffer(0);
      },
    } as unknown as File;

    await expect(fileToBase64(huge)).rejects.toThrow(/too large|limit/i);
    expect(read).toBe(false);
  });

  it("reports the limit boundary exactly", () => {
    const at = { size: MAX_SAMPLE_UPLOAD_BYTES } as File;
    const over = { size: MAX_SAMPLE_UPLOAD_BYTES + 1 } as File;
    expect(isWithinUploadLimit(at)).toBe(true);
    expect(isWithinUploadLimit(over)).toBe(false);
  });
});

describe("pad target lists", () => {
  it("parses up to four 1-based pads and pads with empty slots", () => {
    expect(parsePadTargets("5, 9")).toEqual([5, 9, 0, 0]);
    expect(parsePadTargets("1 2 3 4 5")).toEqual([1, 2, 3, 4]);
    expect(parsePadTargets("0, 129, x, 2.5, 7")).toEqual([7, 0, 0, 0]);
    expect(parsePadTargets("")).toEqual([0, 0, 0, 0]);
  });

  it("formats only the filled slots", () => {
    expect(formatPadTargets([5, 9, 0, 0])).toBe("5, 9");
    expect(formatPadTargets(undefined)).toBe("");
  });
});
