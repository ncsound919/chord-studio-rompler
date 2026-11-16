import React from "react";
import { createRoot } from "react-dom/client";
import "@fontsource-variable/archivo/wdth.css";
import "@fontsource/share-tech-mono";
import "./index.css";
// Console B shared styles (Phase 0 harness): :root vars + .cs-* classes only.
// Synced copy — do not hand-edit; edit console-ui/src instead.
import "./console-ui/console.css";
import App from "./App";
import { ErrorBoundary } from "./components/overlays/ErrorBoundary";
import { ConsoleRoot } from "./console-ui";

createRoot(document.getElementById("root")!).render(
  <React.StrictMode>
    <ErrorBoundary>
      {import.meta.env.VITE_CONSOLE_B === "1" ? (
        <ConsoleRoot>
          <App />
        </ConsoleRoot>
      ) : (
        <App />
      )}
    </ErrorBoundary>
  </React.StrictMode>,
);
