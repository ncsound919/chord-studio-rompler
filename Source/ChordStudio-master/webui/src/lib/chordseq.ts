/**
 * ChordSeqAI next-chord oracle.
 *
 * Runs the MIT-licensed ChordSeqAI ONNX transformer locally in the WebView via
 * onnxruntime-web (WASM backend). The preprocessing here is a faithful port of
 * the upstream app's `process_chords` / `processOutput`:
 *   - a 256-slot int64 sequence of chord tokens, seeded with the START token
 *   - read the logit column for the last chord, mask START/END/previous, softmax
 * See https://github.com/PetrIvan/chord-seq-ai-app (MIT).
 */
import * as ort from "onnxruntime-web/wasm";
import { tokenToChord } from "../data/tokenToChord";

// Vite bundles the wasm-only backend and resolves its .wasm asset via
// import.meta.url, which the JUCE resource provider serves by filename. WebView2
// may not expose SharedArrayBuffer on the custom app scheme, so pin to one
// thread and let ORT use the non-threaded WASM path.
ort.env.wasm.numThreads = 1;

const CHORD_TOKENS = Object.keys(tokenToChord).length;
const START_TOKEN = CHORD_TOKENS; // numTokens - 2
const END_TOKEN = CHORD_TOKENS + 1; // numTokens - 1
const MAX_SEQ = 256;

const reverse = new Map<string, number>();

function buildReverseMap(): void {
  if (reverse.size > 0) return;
  for (const [key, variants] of Object.entries(tokenToChord)) {
    const token = Number(key);
    for (const variant of variants) {
      if (!reverse.has(variant)) reverse.set(variant, token);
      const base = variant.split("/")[0];
      if (!reverse.has(base)) reverse.set(base, token);
    }
  }
}

export function symbolToToken(symbol: string): number | undefined {
  buildReverseMap();
  return reverse.get(symbol);
}

export function tokenSymbols(token: number): string[] {
  return tokenToChord[token] ?? ["?"];
}

export function tokenToSymbol(token: number, variant = 0): string {
  const variants = tokenSymbols(token);
  return variants[Math.min(variant, variants.length - 1)] ?? "?";
}

export interface NextChord {
  token: number;
  symbol: string;
  probability: number;
}

let sessionPromise: Promise<ort.InferenceSession> | null = null;

export function loadModel(): Promise<ort.InferenceSession> {
  if (sessionPromise === null) {
    sessionPromise = ort.InferenceSession.create("/models/transformer_small.onnx", {
      executionProviders: ["wasm"],
      graphOptimizationLevel: "all",
    }).catch((error: unknown) => {
      sessionPromise = null;
      throw error;
    });
  }
  return sessionPromise;
}

function softmax(values: Float32Array): Float32Array {
  let max = -Infinity;
  for (const value of values) if (value > max) max = value;
  let sum = 0;
  const out = new Float32Array(values.length);
  for (let i = 0; i < values.length; i++) {
    const e = Math.exp(values[i] - max);
    out[i] = e;
    sum += e;
  }
  if (sum > 0) for (let i = 0; i < out.length; i++) out[i] /= sum;
  return out;
}

export async function predictNext(tokens: number[], limit = 6): Promise<NextChord[]> {
  if (tokens.length === 0) return [];

  const session = await loadModel();

  const data = new BigInt64Array(MAX_SEQ).fill(0n);
  data[0] = BigInt(START_TOKEN);
  let count = 1;
  for (const token of tokens) {
    if (token < 0) continue;
    if (count >= MAX_SEQ - 1) break;
    if (BigInt(token) === data[count - 1]) continue;
    data[count] = BigInt(token);
    count++;
  }

  const feeds: Record<string, ort.Tensor> = {
    "input.1": new ort.Tensor("int64", data, [1, MAX_SEQ]),
  };

  const results = await session.run(feeds);
  const output = results[session.outputNames[0]];
  const dims = output.dims;
  const columns = Number(dims[1]);
  const vocab = Number(dims[2]);
  const logits = output.data as Float32Array;

  const column = Math.min(count - 1, columns - 1);
  const slice = new Float32Array(vocab);
  for (let k = 0; k < vocab; k++) slice[k] = logits[column * vocab + k];

  slice[END_TOKEN] = -Infinity;
  slice[START_TOKEN] = -Infinity;
  slice[tokens[tokens.length - 1]] = -Infinity;

  const probs = softmax(slice);

  const ranked: NextChord[] = [];
  for (let token = 0; token < CHORD_TOKENS; token++) {
    ranked.push({ token, symbol: tokenToSymbol(token), probability: probs[token] });
  }
  ranked.sort((a, b) => b.probability - a.probability);
  return ranked.slice(0, limit);
}
