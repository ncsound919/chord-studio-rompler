import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

// Stable, unhashed output names because JUCE embeds dist/ into BinaryData and
// resolves resources by file name.
export default defineConfig({
  base: "./",
  plugins: [react()],
  build: {
    outDir: "dist",
    emptyOutDir: true,
    rollupOptions: {
      output: {
        entryFileNames: "assets/[name].js",
        chunkFileNames: "assets/[name].js",
        assetFileNames: "assets/[name][extname]",
      },
    },
  },
});
