import React from "react";
import ReactDOM from "react-dom/client";
import App from "./App";
import "./styles.css";
import "./chop-polish.css";

class UiErrorBoundary extends React.Component<
  { children: React.ReactNode },
  { message: string | null }
> {
  state: { message: string | null } = { message: null };

  static getDerivedStateFromError(error: Error) {
    return { message: error.message || "Unknown UI error" };
  }

  render() {
    if (this.state.message) {
      return (
        <div className="boot error">
          <div className="boot-mark">CS</div>
          <div>
            <strong>UI ERROR</strong>
            <span>{this.state.message}</span>
            <span>Reopen the plugin to reconnect.</span>
          </div>
        </div>
      );
    }

    return this.props.children;
  }
}

ReactDOM.createRoot(document.getElementById("root")!).render(
  <React.StrictMode>
    <UiErrorBoundary>
      <App />
    </UiErrorBoundary>
  </React.StrictMode>,
);
