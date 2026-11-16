import React, { useEffect, useRef, useState } from "react";
import type { PluginState } from "./types";
import { hasHost, onState } from "./bridge";
import { AppShell, Badge, PluginProvider } from "./ui";
import { DelayView, ReverbView, AeroView } from "./views/effects";
import { PercussionView, ChopView } from "./views/instruments";
import { OrchestraView } from "./views/orchestra";

const TITLES: Record<string, { title: string; subtitle: string; accent: string }> = {
  temporal: {
    title: "TEMPORAL DELAY",
    subtitle: "Tape echo · diffusion · modulation",
    accent: "#e2a45f",
  },
  nexus: {
    title: "NEXUS REVERB",
    subtitle: "Feedback delay network · early reflections",
    accent: "#7fa9f5",
  },
  aero: {
    title: "AERO AMP",
    subtitle: "Tube amplifier · cabinet · TS-808",
    accent: "#d9a05d",
  },
  percussion: {
    title: "PERCUSSION",
    subtitle: "24-voice drum instrument",
    accent: "#f0a54b",
  },
  chop: {
    title: "CHOP STATION",
    subtitle: "Sample slicer · 16-step sequencer",
    accent: "#e5a44f",
  },
  orchestra: {
    title: "ORCHESTRA SYNTH",
    subtitle: "Section stack · FOLLOW accompaniment",
    accent: "#58C7E6",
  },
};

function statusFor(state: PluginState) {
  switch (state.plugin) {
    case "temporal":
      return (
        <Badge tone={state.params.sync > 0.5 ? "teal" : "muted"}>
          {state.params.sync > 0.5 ? "TEMPO SYNC" : "FREE TIME"}
        </Badge>
      );
    case "nexus":
      return (
        <Badge tone={state.params.freeze > 0.5 ? "teal" : "muted"}>
          {state.params.freeze > 0.5 ? "FROZEN TAIL" : "ALGORITHMIC"}
        </Badge>
      );
    case "aero":
      return (
        <Badge tone={state.params.bypass > 0.5 ? "muted" : "teal"}>
          {state.params.bypass > 0.5 ? "BYPASSED" : state.params.ts_enable > 0.5 ? "TS-808 ENGAGED" : "AMP ONLY"}
        </Badge>
      );
    case "chop":
      return (
        <Badge tone={state.sampleName ? "teal" : "muted"}>
          {state.sampleName ? "SAMPLE LOADED" : "EMPTY SLOT"}
        </Badge>
      );
    case "orchestra":
      return (
        <Badge tone={state.hasBank ? "teal" : "muted"}>
          {state.hasBank ? "LIBRARY READY" : "NO LIBRARY"}
        </Badge>
      );
    default:
      return <Badge tone="muted">24 VOICES</Badge>;
  }
}

type ConnectionState = "connecting" | "connected" | "lost" | "unavailable";

function BootScreen({ status, onRetry }: { status: ConnectionState; onRetry: () => void }) {
  const unavailable = status === "unavailable";
  const lost = status === "lost";
  const title = status === "connecting"
    ? "CHORDSTUDIO"
    : unavailable
      ? "NATIVE BRIDGE UNAVAILABLE"
      : "AUDIO ENGINE DISCONNECTED";
  const detail = status === "connecting"
    ? "Connecting to the audio engine…"
    : unavailable
      ? "The native bridge did not load. Open this editor inside the plugin, then retry."
      : "The editor stopped receiving state updates. Reopen the plugin or retry.";

  return (
    <div className={"boot" + (status === "connecting" ? "" : " error")} role="status" aria-live="polite">
      <div className="boot-mark">CS</div>
      <div className="boot-copy">
        <strong>{title}</strong>
        <span>{detail}</span>
        {(unavailable || lost) && (
          <button type="button" className="action boot-retry" onClick={onRetry}>
            RETRY CONNECTION
          </button>
        )}
      </div>
    </div>
  );
}

export default function App() {
  const [state, setState] = useState<PluginState | null>(null);
  const [connection, setConnection] = useState<ConnectionState>("connecting");
  const [retryKey, setRetryKey] = useState(0);
  const lastStateAt = useRef(0);

  useEffect(() => {
    if (!hasHost()) {
      setConnection("unavailable");
      return;
    }

    let active = true;
    lastStateAt.current = 0;
    setConnection("connecting");

    const off = onState((next) => {
      if (!active) return;
      lastStateAt.current = Date.now();
      setState(next);
      setConnection("connected");
    });

    const connectTimer = window.setTimeout(() => {
      if (active && lastStateAt.current === 0) setConnection("lost");
    }, 6000);
    const heartbeat = window.setInterval(() => {
      if (!active || document.visibilityState !== "visible") return;
      if (lastStateAt.current > 0 && Date.now() - lastStateAt.current > 6000) {
        setConnection("lost");
      }
    }, 1000);
    const onVisibility = () => {
      if (document.visibilityState === "visible" && lastStateAt.current > 0) {
        lastStateAt.current = Date.now();
      }
    };
    document.addEventListener("visibilitychange", onVisibility);

    return () => {
      active = false;
      off();
      window.clearTimeout(connectTimer);
      window.clearInterval(heartbeat);
      document.removeEventListener("visibilitychange", onVisibility);
    };
  }, [retryKey]);

  const retry = () => {
    setState(null);
    setConnection(hasHost() ? "connecting" : "unavailable");
    setRetryKey((value) => value + 1);
  };

  if (!state || connection !== "connected") {
    return <BootScreen status={connection} onRetry={retry} />;
  }

  const info = TITLES[state.plugin] ?? {
    title: state.plugin.toUpperCase(),
    subtitle: "ChordStudio instrument",
    accent: "#c9b78c",
  };

  return (
    <PluginProvider plugin={state.plugin}>
      <AppShell
        plugin={state.plugin}
        title={info.title}
        subtitle={info.subtitle}
        accent={info.accent}
        status={statusFor(state)}
      >
        {state.plugin === "temporal" && <DelayView state={state} />}
        {state.plugin === "nexus" && <ReverbView state={state} />}
        {state.plugin === "aero" && <AeroView state={state} />}
        {state.plugin === "percussion" && <PercussionView state={state} />}
        {state.plugin === "chop" && <ChopView state={state} />}
        {state.plugin === "orchestra" && <OrchestraView state={state} />}
        {!TITLES[state.plugin] && <div className="empty-note">Unknown plugin surface: {state.plugin}</div>}
      </AppShell>
    </PluginProvider>
  );
}
