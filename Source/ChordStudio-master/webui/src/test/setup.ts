// Vitest setup shared by every test file.
import "@testing-library/jest-dom/vitest";
import { cleanup } from "@testing-library/react";
import { afterEach } from "vitest";

// React Testing Library does not auto-clean when `globals` is false, so an
// unmounted tree would leak into the next test's queries.
afterEach(() => {
  cleanup();
});
