import { defineConfig } from "@playwright/test";

/**
 * End-to-end tests drive the REAL ChordStudio app: they launch the built
 * executable with WebView2 remote debugging enabled, attach to its embedded
 * page over CDP, and assert how the native-backed UI responds.
 *
 * There is no Playwright-managed browser here (connectOverCDP attaches to the
 * app's own WebView2), so no `npx playwright install` is needed.
 */
export default defineConfig({
  testDir: "./e2e",
  timeout: 90_000,
  expect: { timeout: 20_000 },
  fullyParallel: false,
  workers: 1,
  reporter: [["list"]],
  use: { trace: "retain-on-failure" },
});
