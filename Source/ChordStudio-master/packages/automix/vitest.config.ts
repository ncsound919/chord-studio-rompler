import { defineConfig } from "vitest/config";
export default defineConfig({
  test: {
    environment: "node",
    globals: true,
    // Offline DSP: a full automix run is seconds, not milliseconds.
    testTimeout: 120000,
  },
});
