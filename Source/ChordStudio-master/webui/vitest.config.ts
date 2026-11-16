import { defineConfig } from "vitest/config";
import react from "@vitejs/plugin-react";

// Kept separate from vite.config.ts so the production bundle config stays
// untouched by test tooling.
export default defineConfig({
  // Needed to compile JSX in component tests. Deliberately not pulling in the
  // Tailwind plugin: tests assert on behaviour and on class names, never on
  // computed styles, so generating the stylesheet would only cost time.
  plugins: [react()],
  test: {
    // jsdom, not node. The previous `node` environment meant anything touching
    // `window` could not be tested at all -- which ruled out both the native
    // bridge and every component.
    environment: "jsdom",
    setupFiles: ["./src/test/setup.ts"],
    globals: false,
    restoreMocks: true,
    include: ["src/**/*.test.{ts,tsx}"],
    coverage: {
      provider: "v8",
      reporter: ["text-summary", "html", "lcov", "json"],
      reportsDirectory: "./coverage",
      // Overall UI coverage floor. Measured 2026-09-23 at ~71% statements /
      // ~79% branches / ~52% functions source-only, so these floors lock the
      // overall level without forcing presentational branches (SynthPanel,
      // PatchBrowser, etc.) to be fully exercised.
      include: ["src/**/*.{ts,tsx}"],
      exclude: [
        "src/**/*.test.{ts,tsx}",
        "src/test/**",
        "src/main.tsx",
        "src/vite-env.d.ts",
        // Pure lookup tables, no logic to cover. tokenToChord.ts is a single
        // exported object literal: importing it covered all 4148 of its
        // "statements", which is 32% of the whole denominator and inflated the
        // global number well above what the logic-bearing code actually earns.
        // Its contents are still asserted by src/data/tokenToChord.test.ts.
        "src/data/**",
        // Generated console-ui kit copy (do not edit; `console-ui/npm test`
        // owns its coverage). Without this the vendored canvas renderers drag
        // the global function floor below its gate.
        "src/console-ui/**",
      ],
      thresholds: {
        statements: 65,
        branches: 60,
        functions: 50,
        lines: 65,
        // The overall floor must not dilute the contract files: the bridge,
        // the dev mock, drum addressing and error formatting keep the 95%
        // floor they had before the global one was introduced (a 65% global
        // floor alone let bridge.ts fall to near zero without failing CI).
        "src/lib/bridge.ts": { statements: 95, branches: 90, functions: 90, lines: 95 },
        "src/lib/mock.ts": { statements: 95, branches: 90, functions: 90, lines: 95 },
        "src/lib/drums.ts": { statements: 95, branches: 90, functions: 90, lines: 95 },
        "src/lib/errors.ts": { statements: 95, branches: 90, functions: 90, lines: 95 },
        // App.tsx owns every bridge call, the connect-failure path, the scan
        // poll loop and the export routing, and is the weakest-tested file that
        // matters. These are ratchets at its measured level (45.8% statements /
        // 11.1% functions as of 2026-10-04), not a claim that it is well tested:
        // they exist so coverage cannot quietly slide further. Raise them as
        // tests are added.
        "src/App.tsx": { statements: 45, functions: 10 },
      },
    },
  },
});
