import { describe, expect, it, vi } from "vitest";

// chordseq.ts touches onnxruntime-web at module scope (numThreads pin), so
// stub the WASM backend: the pure token-mapping helpers under test never reach
// the session, and predictNext tests inject their own fake session.
vi.mock("onnxruntime-web/wasm", () => ({
  env: { wasm: {} },
  Tensor: class {
    constructor(
      public type: string,
      public data: unknown,
      public dims: number[],
    ) {}
  },
  InferenceSession: { create: vi.fn() },
}));

import { predictNext, symbolToToken, tokenSymbols, tokenToSymbol } from "./chordseq";
import { tokenToChord } from "../data/tokenToChord";

const CHORD_TOKENS = Object.keys(tokenToChord).length;

describe("symbolToToken", () => {
  it("resolves a known symbol to its token", () => {
    expect(symbolToToken("G3")).toBe(0);
  });

  it("resolves slash variants and bare bases to the same token", () => {
    expect(symbolToToken("B5/F#")).toBe(1);
    expect(symbolToToken("B5")).toBe(1);
  });

  it("returns undefined for unknown symbols", () => {
    expect(symbolToToken("not-a-chord-xyz")).toBeUndefined();
  });
});

describe("tokenSymbols / tokenToSymbol", () => {
  it("returns the variant list for a known token", () => {
    expect(tokenSymbols(0)).toEqual(["G3"]);
  });

  it("falls back to ['?'] for unknown tokens", () => {
    expect(tokenSymbols(999_999)).toEqual(["?"]);
    expect(tokenToSymbol(999_999)).toBe("?");
  });

  it("selects a variant and clamps out-of-range indexes to the last one", () => {
    expect(tokenToSymbol(1, 0)).toBe("B5");
    expect(tokenToSymbol(1, 1)).toBe("B5/F#");
    expect(tokenToSymbol(1, 99)).toBe("B5/F#");
  });
});

describe("predictNext", () => {
  it("returns [] without loading a model when there is no history", async () => {
    await expect(predictNext([])).resolves.toEqual([]);
  });

  // The module caches its session after the first load and vitest restores
  // mock implementations between tests, so both tests below share one fake
  // session whose run output is re-stubbed per test.
  it("ranks the session logits, masks specials/previous, and honors limit", async () => {
    const vocab = CHORD_TOKENS + 2;
    const columns = 256;
    // predictNext reads the logit column for the last chord (row count - 1):
    // input [9] becomes [START, 9], so the hot row is row 1.
    const logits = new Float32Array(columns * vocab).fill(-10);
    logits[1 * vocab + 5] = 10; // top chord token
    logits[1 * vocab + 7] = 5; // runner-up
    logits[1 * vocab + 9] = 9; // previous token: high logit but must be masked out

    const ort = await import("onnxruntime-web/wasm");
    const fakeSession = {
      outputNames: ["output"],
      run: vi.fn().mockResolvedValue({
        output: { dims: [1, columns, vocab], data: logits },
      }),
    };
    vi.mocked(ort.InferenceSession.create).mockResolvedValue(
      fakeSession as unknown as import("onnxruntime-web/wasm").InferenceSession,
    );

    const ranked = await predictNext([9], 2);

    expect(ranked).toHaveLength(2);
    // 9 is masked even though its raw logit beats 7.
    expect(ranked.map((r) => r.token)).toEqual([5, 7]);
    expect(ranked[0].probability).toBeGreaterThan(ranked[1].probability);
    expect(ranked[0].symbol).toBe(tokenToSymbol(5));
  });

  it("dedupes repeats and skips negative tokens when building the sequence", async () => {
    // Re-stub the cached session's run: loadModel short-circuits create now.
    const { loadModel } = await import("./chordseq");
    const session = (await loadModel()) as unknown as {
      run: ReturnType<typeof vi.fn>;
      outputNames: string[];
    };
    const vocab = CHORD_TOKENS + 2;
    const columns = 256;
    session.run.mockResolvedValue({
      output: { dims: [1, columns, vocab], data: new Float32Array(columns * vocab).fill(0) },
    });

    const ranked = await predictNext([-3, 4, 4, 6], 1);
    expect(ranked).toHaveLength(1);
    // input.1 tensor: START + deduped [4, 6]
    const calls = session.run.mock.calls as unknown[][];
    expect(calls.length).toBeGreaterThan(0);
    const feeds = calls[calls.length - 1][0] as Record<string, { data: BigInt64Array }>;
    expect(Object.keys(feeds)).toEqual(["input.1"]);
    const tensor = feeds["input.1"];
    expect(Array.from(tensor.data.slice(0, 4))).toEqual([BigInt(CHORD_TOKENS), 4n, 6n, 0n]);
  });
});
