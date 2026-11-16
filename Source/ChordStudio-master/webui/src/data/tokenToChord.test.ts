import { describe, expect, it } from "vitest";
import { resolve } from "node:path";
import { tokenToChord } from "./tokenToChord";
import { readOnnxOutputShape } from "../test/onnx";

/**
 * tokenToChord is the ChordSeqAI model's vocabulary: 4,000+ entries mapping a
 * model token to the chord symbols it denotes. chordseq.ts derives CHORD_TOKENS
 * (and from it START_TOKEN / END_TOKEN) from this object's size, so a damaged
 * or truncated table silently shifts the special tokens and corrupts every
 * inference rather than failing loudly.
 *
 * These are structural guards, not a re-derivation of the vocabulary.
 */
describe("tokenToChord vocabulary integrity", () => {
  const keys = Object.keys(tokenToChord);

  it("is populated", () => {
    expect(keys.length).toBeGreaterThan(1000);
  });

  it("is keyed by a contiguous range of token ids starting at 0", () => {
    const ids = keys.map(Number).sort((a, b) => a - b);
    expect(ids[0]).toBe(0);
    expect(ids[ids.length - 1]).toBe(ids.length - 1);
    expect(ids.some(Number.isNaN)).toBe(false);
  });

  it("maps every token to at least one non-empty chord symbol", () => {
    const offenders: string[] = [];

    for (const [token, variants] of Object.entries(tokenToChord)) {
      if (!Array.isArray(variants) || variants.length === 0) {
        offenders.push(token);
        continue;
      }
      if (variants.some((v) => typeof v !== "string" || v.trim().length === 0)) {
        offenders.push(token);
      }
    }

    expect(offenders).toEqual([]);
  });

  it("keeps slash-chord variants well formed", () => {
    // chordseq.ts splits on "/" to build its reverse lookup, so an empty side
    // would map the empty string to a token.
    const malformed = Object.values(tokenToChord)
      .flat()
      .filter((symbol) => symbol.includes("/"))
      .filter((symbol) => {
        const [base, bass] = symbol.split("/");
        return !base || !bass;
      });

    expect(malformed).toEqual([]);
  });

  it("still matches the vocabulary of the model it ships with", () => {
    // The table and webui/public/models/transformer_small.onnx are a pair:
    // chordseq.ts scores `CHORD_TOKENS + 2` outputs (chord tokens + START +
    // END). Swapping either half alone shifts every token, so this reads the
    // model's real output dimension and asserts the pairing. Resolved from the
    // vitest working directory (webui/), which is how `npm test` runs it.
    const modelPath = resolve(process.cwd(), "public/models/transformer_small.onnx");
    const shape = readOnnxOutputShape(modelPath);
    const modelVocab = shape[shape.length - 1];

    expect(modelVocab).toBe(keys.length + 2);
  });
});
