import { StrictMode } from "react";
import { createRoot } from "react-dom/client";
import "@fontsource-variable/inter";
import "@fontsource-variable/archivo/wdth.css";
import "@fontsource/share-tech-mono";
import "./index.css";
// Console B shared styles (Phase 0 harness): :root vars + .cs-* classes only.
// No .cs-root wrapper is applied yet, so existing visuals are unchanged.
// WebView2 may be offline — fonts above are bundled locally, never fetched.
import "./console-ui/console.css";
import App from "./App";
import { ConsoleRoot, ErrorBoundary } from "./console-ui";

// Native bridge calls reject on timeout or when the backend goes away. Without
// a terminal handler those surface as unhandled rejections and are invisible in
// the embedded WebView, where there is no console to look at.
window.addEventListener("unhandledrejection", (event) => {
  console.error("Unhandled promise rejection:", event.reason);
});

createRoot(document.getElementById("root")!).render(
  <StrictMode>
    <ConsoleRoot>
      <ErrorBoundary label="ChordStudio">
        <App />
      </ErrorBoundary>
    </ConsoleRoot>
  </StrictMode>,
);
