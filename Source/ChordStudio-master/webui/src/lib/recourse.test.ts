import { afterEach, describe, expect, it, vi } from "vitest";

import {
  getStandings,
  getSuggestions,
  isOnline,
  recourseBaseUrl,
  recordPair,
} from "./recourse";

function mockFetchOnce(handler: (url: string, init?: RequestInit) => unknown) {
  const fetchMock = vi.fn(async (url: string, init?: RequestInit) => handler(url, init));
  vi.stubGlobal("fetch", fetchMock as unknown as typeof fetch);
  return fetchMock;
}

function jsonResponse(data: unknown, status = 200) {
  return {
    ok: status >= 200 && status < 300,
    status,
    text: async () => JSON.stringify(data),
  };
}

afterEach(() => {
  vi.unstubAllGlobals();
  vi.unstubAllEnvs();
});

describe("recourseBaseUrl", () => {
  it("defaults to the local Recourse port", () => {
    vi.stubEnv("VITE_RECOURSE_URL", "");
    expect(recourseBaseUrl()).toBe("http://127.0.0.1:3050");
  });

  it("trims a configured URL", () => {
    vi.stubEnv("VITE_RECOURSE_URL", "  http://lan-host:3050  ");
    expect(recourseBaseUrl()).toBe("http://lan-host:3050");
  });
});

describe("isOnline", () => {
  it("is true when the ledger answers", async () => {
    mockFetchOnce(() => jsonResponse({}));
    await expect(isOnline()).resolves.toBe(true);
  });

  it("is false when fetch throws", async () => {
    mockFetchOnce(() => {
      throw new Error("connection refused");
    });
    await expect(isOnline()).resolves.toBe(false);
  });
});

describe("getStandings / getSuggestions", () => {
  it("returns standings and defaults missing lists to []", async () => {
    mockFetchOnce(() => jsonResponse({ standings: [{ paramHash: "a" }] }));
    await expect(getStandings()).resolves.toEqual([{ paramHash: "a" }]);

    mockFetchOnce(() => jsonResponse({}));
    await expect(getStandings()).resolves.toEqual([]);
  });

  it("returns suggestions with a coldStart default", async () => {
    mockFetchOnce(() => jsonResponse({ suggestions: [], coldStart: false }));
    await expect(getSuggestions()).resolves.toEqual({ suggestions: [], coldStart: false });

    mockFetchOnce(() => jsonResponse({}));
    await expect(getSuggestions()).resolves.toEqual({ suggestions: [], coldStart: true });
  });

  it("surfaces server errors instead of returning empty", async () => {
    mockFetchOnce(() => jsonResponse({ error: "nope" }, 500));
    await expect(getStandings()).rejects.toThrow("nope");
  });
});

describe("recordPair", () => {
  const input = {
    source: "chordstudio",
    a: { source: "chordstudio", params: {} },
    b: { source: "chordstudio", params: {} },
    winner: "A" as const,
  };

  it("returns the updated standings on success", async () => {
    mockFetchOnce(() => jsonResponse({ a: { elo: 1500 }, b: { elo: 1400 } }));
    await expect(recordPair(input)).resolves.toEqual({
      ok: true,
      a: { elo: 1500 },
      b: { elo: 1400 },
    });
  });

  it("never throws: failures become a discriminated result", async () => {
    mockFetchOnce(() => {
      throw new Error("offline");
    });
    await expect(recordPair(input)).resolves.toEqual({ ok: false, error: "offline" });
  });
});
