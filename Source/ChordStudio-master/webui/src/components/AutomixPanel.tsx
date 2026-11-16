import { useEffect, useMemo, useRef, useState } from "react";
import { Group, Key, Lcd, Seg } from "../console-ui/Surface";
import { Row } from "../console-ui/panels/controls";
import { system } from "../console-ui/tokens";
import {
  automixProfiles,
  buildInWorker,
  runAutomix,
  type AutomixHost,
  type AutomixOutcome,
  type AutomixPhase,
  type SessionBuilder,
} from "../lib/automix";

const TARGETS = [
  { id: "-14", label: "−14" },
  { id: "-11", label: "−11" },
  { id: "-9", label: "−9" },
] as const;
type TargetId = (typeof TARGETS)[number]["id"];

const PHASE_TEXT: Record<AutomixPhase, string> = {
  capturing: "Listening (playback paused)…",
  analysing: "Analysing…",
  applying: "Loading plugins…",
  measuring: "Measuring loudness…",
  correcting: "Correcting loudness…",
};

const muted = { color: "var(--cs-muted)" } as const;

export interface AutomixPanelProps {
  host: AutomixHost;
  /** Defaults to a worker; tests pass `buildInline`. */
  build?: SessionBuilder;
}

/**
 * Automix: analyse the song's stems with a mixing profile and apply the mix
 * as Overlay FX inserts + fader/pan/routing moves. Revert restores the mix it
 * replaced. Only rendered when a host is attached (it has nothing to analyse
 * otherwise).
 */
export function AutomixPanel({ host, build = buildInWorker }: AutomixPanelProps) {
  const profiles = useMemo(() => automixProfiles(), []);
  const [profile, setProfile] = useState(profiles[0]?.id ?? "vocal-forward");
  const [target, setTarget] = useState<TargetId>("-14");
  const [phase, setPhase] = useState<{ phase: AutomixPhase; detail?: string } | null>(null);
  const [outcome, setOutcome] = useState<AutomixOutcome | null>(null);
  const [applied, setApplied] = useState(false);
  const running = useRef(false);
  const abort = useRef<AbortController | null>(null);
  const mounted = useRef(true);

  // Leaving the Mix tab unmounts this panel. Without this the capture keeps
  // running host-side and then calls automixApplySession, which loads plugins
  // into the user's mix from a component that no longer exists — a silent,
  // invisible change to the mix triggered by a single keypress.
  useEffect(() => {
    mounted.current = true;

    return () => {
      mounted.current = false;
      abort.current?.abort();
    };
  }, []);

  const run = async () => {
    if (running.current) return;
    running.current = true;
    setOutcome(null);
    abort.current = new AbortController();
    const controller = abort.current;
    try {
      const o = await runAutomix(host, { profile, targetLufs: Number(target), build, signal: controller.signal },
        (p, detail) => { if (mounted.current) setPhase({ phase: p, detail }); });
      if (!mounted.current) return;
      setOutcome(o);
      setApplied(o.ok || applied);
    } finally {
      if (mounted.current) setPhase(null);
      running.current = false;
      abort.current = null;
    }
  };

  const cancel = () => abort.current?.abort();

  const revert = async () => {
    const ok = await host.automixRevert().catch(() => false);
    if (!mounted.current) return;
    setOutcome({ ok, message: ok ? "Reverted to your mix." : "Nothing to revert.", targetLufs: Number(target), notes: [] });
    if (ok) setApplied(false);
  };

  const busy = phase !== null;
  const status = busy
    ? `${PHASE_TEXT[phase.phase]}${phase.detail ? ` ${phase.detail}` : ""}`
    : outcome?.message ?? "Hears the whole song · levels tracks + drums · ducks bass under kick";

  return (
    <Group
      title="Automix"
      chip={system.dynamics}
      extra={
        <Row gap={8} align="center">
          {busy && (phase.phase === "capturing" || phase.phase === "analysing") ? (
            <Key onClick={cancel} label="Cancel automix">
              Cancel
            </Key>
          ) : (
            <Key onClick={run} disabled={busy} label="Run automix" pressed={busy}>
              {busy ? "Working…" : "Run"}
            </Key>
          )}
          <Key onClick={revert} disabled={busy || !applied} label="Revert automix">
            Revert
          </Key>
        </Row>
      }
    >
      <Row gap={16} align="center" justify="flex-start" style={{ flexWrap: "wrap" }}>
        <label style={{ display: "flex", alignItems: "center", gap: 8 }}>
          <span style={{ fontSize: 11, letterSpacing: ".08em", textTransform: "uppercase", ...muted }}>Profile</span>
          <select
            aria-label="Automix profile"
            value={profile}
            disabled={busy}
            onChange={(e) => setProfile(e.target.value)}
            className="cs-lcd"
            style={{ height: 34, minWidth: 200, fontSize: 12, padding: "0 8px" }}
          >
            {profiles.map((p) => (
              <option key={p.id} value={p.id}>
                {p.name}
              </option>
            ))}
          </select>
        </label>
        <div style={{ display: "flex", alignItems: "center", gap: 8 }}>
          <span style={{ fontSize: 11, letterSpacing: ".08em", textTransform: "uppercase", ...muted }}>Target LUFS</span>
          <Seg label="Loudness target" options={TARGETS} value={target} onChange={(id) => !busy && setTarget(id)} />
        </div>
      </Row>
      <Lcd style={{ minHeight: 30, marginTop: 10, fontSize: 12 }}>
        <span role="status" aria-live="polite" style={outcome && !outcome.ok ? { color: "var(--cs-danger)" } : undefined}>
          {status}
        </span>
      </Lcd>
      {!busy && outcome && outcome.notes.length > 0 ? (
        <ul aria-label="Automix notes" style={{ margin: "8px 0 0", paddingLeft: 18, fontSize: 11, lineHeight: 1.5, ...muted }}>
          {outcome.notes.slice(0, 6).map((n, i) => (
            <li key={i}>{n}</li>
          ))}
        </ul>
      ) : null}
    </Group>
  );
}
