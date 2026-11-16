import { Component, type ErrorInfo, type ReactNode } from "react";

export function BridgeErrorScreen() {
  return (
    <div className="app-bg flex h-full w-full items-center justify-center p-8">
      <div className="surface max-w-md rounded-2xl px-6 py-5 text-center">
        <div className="text-sm font-semibold tracking-tight text-amber-100">UI bridge failed</div>
        <p className="mt-2 text-chrome leading-relaxed text-zinc-400">
          Reopen the plugin, or reload the editor. The interface will not show parameter values without a live bridge.
        </p>
      </div>
    </div>
  );
}

interface Props {
  children: ReactNode;
}

interface State {
  failed: boolean;
}

export class ErrorBoundary extends Component<Props, State> {
  state: State = { failed: false };

  static getDerivedStateFromError(): State {
    return { failed: true };
  }

  componentDidCatch(error: Error, info: ErrorInfo) {
    console.error("UI bridge failed", error, info);
  }

  render() {
    if (this.state.failed) return <BridgeErrorScreen />;
    return this.props.children;
  }
}
