/**
 * Client for Recourse's cross-app pairwise rating store
 * (`/api/recourse/rating/*`).
 *
 * ChordStudio renders variations locally with the JUCE engine; this module only
 * ships the opaque variation descriptors and the human's blind choice to
 * Recourse and reads back Elo standings. It never asks Recourse to render or
 * re-compose anything.
 *
 * Configure with Vite env vars:
 *   VITE_RECOURSE_URL     default http://127.0.0.1:3050
 *   VITE_RECOURSE_SECRET  optional; sent as X-Api-Secret when the host requires
 *                         RECOURSE_API_SECRET (mutating routes are open when the
 *                         secret is unset on the Recourse side).
 * Inside the JUCE app the secret/URL are read natively from CHORDSTUDIO_RECOURSE_*
 * (see Source/MainComponent.cpp) and requests go through the native bridge.
 */
import { getNativeFunction, isEmbedded } from "./juce";

export interface RatingVariationInput {
  source: string;
  params: Record<string, unknown>;
  paramHash?: string;
  label?: string;
  seedId?: string;
  generation?: number;
  origin?: string;
}

export interface Standing {
  paramHash: string;
  source: string;
  label?: string;
  elo: number;
  matches: number;
  wins: number;
  losses: number;
  winRate: number;
}

export interface PairResult {
  ok: boolean;
  error?: string;
  a?: Standing | null;
  b?: Standing | null;
}

export interface Suggestion extends Standing {
  params: Record<string, unknown>;
}

export interface SuggestResult {
  suggestions: Suggestion[];
  coldStart: boolean;
}

const DEFAULT_TIMEOUT_MS = 6000;

export function recourseBaseUrl(): string {
  const raw = import.meta.env.VITE_RECOURSE_URL;
  return (raw && raw.trim()) || "http://127.0.0.1:3050";
}

function authHeaders(): Record<string, string> {
  const secret = import.meta.env.VITE_RECOURSE_SECRET;
  const headers: Record<string, string> = { "Content-Type": "application/json" };
  if (secret && secret.trim()) headers["X-Api-Secret"] = secret.trim();
  return headers;
}

interface NativeHttpResult {
  ok: boolean;
  status: number;
  body: string;
  error?: string;
}

/**
 * When running inside the JUCE WebView the page origin is `juce://...`, where a
 * direct cross-origin fetch to http://127.0.0.1 can be blocked by WebView2's
 * origin/mixed-content rules. Route through a native function instead, which
 * performs the HTTP from C++ where none of those rules apply.
 */
async function nativeRequest(path: string, init?: RequestInit): Promise<unknown> {
  const method = (init?.method ?? "GET").toUpperCase();
  const body = typeof init?.body === "string" ? init.body : "";
  const fn = getNativeFunction("recourseRequest");
  const raw = (await fn(method, path, body)) as NativeHttpResult | undefined;
  if (!raw || raw.ok === false) {
    let message = raw?.error ?? `HTTP ${raw?.status ?? 0}`;
    try {
      const parsed = JSON.parse(raw?.body ?? "") as { error?: string };
      if (parsed?.error) message = parsed.error;
    } catch {
      /* body was not JSON — keep the status message */
    }
    throw new Error(message);
  }
  try {
    return raw.body ? JSON.parse(raw.body) : null;
  } catch {
    throw new Error("malformed response from native bridge");
  }
}

async function request<T>(path: string, init?: RequestInit): Promise<T> {
  if (isEmbedded()) return (await nativeRequest(path, init)) as T;

  const controller = new AbortController();
  const timer = window.setTimeout(() => controller.abort(), DEFAULT_TIMEOUT_MS);
  try {
    const res = await fetch(`${recourseBaseUrl()}${path}`, {
      ...init,
      headers: { ...authHeaders(), ...(init?.headers ?? {}) },
      signal: controller.signal,
    });
    const text = await res.text();
    let data: unknown = null;
    try {
      data = text ? JSON.parse(text) : null;
    } catch {
      throw new Error(`bad response (${res.status})`);
    }
    if (!res.ok) {
      const err = (data as { error?: string } | null)?.error ?? `HTTP ${res.status}`;
      throw new Error(err);
    }
    return data as T;
  } finally {
    window.clearTimeout(timer);
  }
}

/** True when the Recourse rating API is reachable. */
export async function isOnline(): Promise<boolean> {
  try {
    await request<unknown>("/api/recourse/rating/ledger");
    return true;
  } catch {
    return false;
  }
}

export async function getStandings(source = "chordstudio"): Promise<Standing[]> {
  const data = await request<{ standings: Standing[] }>(
    `/api/recourse/rating/standings?source=${encodeURIComponent(source)}`,
  );
  return data.standings ?? [];
}

/** Top ranked variations to seed the next generation from (the loop's return leg). */
export async function getSuggestions(
  source = "chordstudio",
  count = 8,
): Promise<SuggestResult> {
  const data = await request<{ suggestions: Suggestion[]; coldStart: boolean }>(
    `/api/recourse/rating/suggest?source=${encodeURIComponent(source)}&count=${count}`,
  );
  return { suggestions: data.suggestions ?? [], coldStart: data.coldStart ?? true };
}

export interface PairChoiceInput {
  source: string;
  a: RatingVariationInput;
  b: RatingVariationInput;
  winner: "A" | "B";
  sessionId?: string;
  confidence?: 1 | 2 | 3;
  listenMsA?: number;
  listenMsB?: number;
  elapsedMs?: number;
  dimensions?: { tags?: string[]; note?: string };
}

/** Record one blind A/B choice. Never throws; returns a discriminated result. */
export async function recordPair(input: PairChoiceInput): Promise<PairResult> {
  try {
    const data = await request<{ a: Standing | null; b: Standing | null }>(
      "/api/recourse/rating/pair",
      { method: "POST", body: JSON.stringify(input) },
    );
    return { ok: true, a: data.a, b: data.b };
  } catch (err) {
    return { ok: false, error: err instanceof Error ? err.message : String(err) };
  }
}
