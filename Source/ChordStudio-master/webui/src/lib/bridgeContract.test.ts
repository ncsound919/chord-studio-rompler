import { readdirSync, readFileSync } from "node:fs";
import { resolve } from "node:path";
import { describe, expect, it } from "vitest";

import { NATIVE_ROUTES } from "./nativeRoutes.generated";

/**
 * Cross-language contract: every native function the UI asks for must be a row
 * in the host's routing table in `Source/app/MainComponent_Bridge.cpp`.
 *
 * `bridge.test.ts` mocks `./juce`, so it can only prove the JS calls a string
 * equal to its own method name — deleting a route on the C++ side would pass.
 * This reads the actual routing table and cross-checks it, which is the drift
 * the docs claim is caught.
 */

const repoRoot = resolve(process.cwd(), "..");

function uiNativeCalls(): Set<string> {
  // Every route the UI can invoke: `call<...>("name")` in bridge.ts plus any
  // direct `getNativeFunction("name")` elsewhere in src/lib (e.g. recourse.ts),
  // which bypasses the NativeRoute typing and must still be registered.
  const libDir = resolve(process.cwd(), "src/lib");
  const walk = (dir: string): string[] => {
    const out: string[] = [];
    for (const entry of readdirSync(dir, { withFileTypes: true })) {
      const p = resolve(dir, entry.name);
      if (entry.isDirectory()) out.push(...walk(p));
      else if (entry.isFile() && /\.tsx?$/.test(entry.name) && !/\.test\.tsx?$/.test(entry.name)) out.push(p);
    }
    return out;
  };
  const names = new Set<string>();

  for (const file of walk(libDir)) {
    const source = readFileSync(file, "utf8");
    // `.+?` (not `[^>]*`) so a future `call<Array<string>>` still matches.
    for (const match of source.matchAll(/call<.+?>\s*\(\s*"([^"]+)"/g)) names.add(match[1]);
    for (const match of source.matchAll(/getNativeFunction\(\s*"([^"]+)"/g)) names.add(match[1]);
  }

  return names;
}

/** All route names, in order, including duplicates. */
function registeredRouteNames(): string[] {
  const raw = readFileSync(
    resolve(repoRoot, "Source/app/MainComponent_Bridge.cpp"),
    "utf8",
  );
  const source = raw.replace(/\r\n/g, "\n");
  const names: string[] = [];

  // Scope to the routes[] table (`nonMutating` immediately follows it) so a
  // similarly-shaped `{ "x", ... }` initializer elsewhere can neither be
  // picked up nor mask a missing row. Match a row `{ "name", ... }` whatever
  // the lambda captures; `[ \t]*` (not `\s*`) keeps the match on one line.
  const tableStart = source.indexOf("routes[]");
  const tableEnd = source.indexOf("nonMutating", tableStart);
  if (tableStart < 0 || tableEnd < 0 || tableEnd <= tableStart) {
    throw new Error("Cannot locate the routes[] table; the table shape probably changed.");
  }
  const region = source.slice(tableStart, tableEnd);
  for (const match of region.matchAll(/\{[ \t]*"([A-Za-z0-9_]+)"[ \t]*,/g)) {
    names.push(match[1]);
  }

  return names;
}

/** Names in the hand-maintained C++ `nonMutating` set (read-only routes). */
function readOnlyRoutes(): string[] {
  const source = readFileSync(
    resolve(repoRoot, "Source/app/MainComponent_Bridge.cpp"),
    "utf8",
  );
  const block = source.match(/\bnonMutating\s*=\s*\{([\s\S]*?)\};/);
  if (!block) return [];

  return [...block[1].matchAll(/"([A-Za-z0-9_]+)"/g)].map((m) => m[1]);
}

describe("native function contract", () => {
  it("reads a non-trivial routing table from the host", () => {
    // Guards against the regex silently matching nothing (e.g. after a refactor).
    expect(registeredRouteNames().length).toBeGreaterThan(50);
    expect(uiNativeCalls().size).toBeGreaterThan(50);
  });

  it("the generated route list matches the host's routing table", () => {
    // Catches a stale nativeRoutes.generated.ts: a C++ route changed without
    // running `npm run gen:routes`. (The generated list types `call(name)`.)
    expect([...NATIVE_ROUTES]).toEqual(registeredRouteNames());
  });

  it("registers each route exactly once", () => {
    const names = registeredRouteNames();
    const duplicates = names.filter((name, i) => names.indexOf(name) !== i);

    expect([...new Set(duplicates)]).toEqual([]);
  });

  it("every call the UI makes is registered in the C++ routing table", () => {
    const registered = new Set(registeredRouteNames());
    const missing = [...uiNativeCalls()].filter((name) => !registered.has(name));

    expect(missing).toEqual([]);
  });

  it("the read-only (non-mutating) list names only registered routes", () => {
    // A renamed/removed route left in `nonMutating` would silently mark a
    // mutating call as read-only, so the project would not be flagged dirty.
    // The non-emptiness guard stops a renamed set from vacuous-passing.
    expect(readOnlyRoutes().length).toBeGreaterThan(0);
    const registered = new Set(registeredRouteNames());
    const orphans = readOnlyRoutes().filter((name) => !registered.has(name));

    expect(orphans).toEqual([]);
  });
});
