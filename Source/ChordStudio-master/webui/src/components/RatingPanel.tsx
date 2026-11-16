import { useCallback, useEffect, useMemo, useRef, useState, type CSSProperties } from "react";
import type { AppState, Composition, Critique, OptionCatalog, Settings } from "../types";
import { Key, Lcd, Led, Module } from "../console-ui/Surface";
import { Readout, Row } from "../console-ui/panels/controls";
import { color, system } from "../console-ui/tokens";
import {
  buildVariationPayload,
  describeSettings,
  evolveSettings,
  settingsFromParams,
} from "../lib/evolve";
import {
  getStandings,
  getSuggestions,
  isOnline,
  recordPair,
  type Standing,
} from "../lib/recourse";

interface RatingPanelProps {
  /** Frozen snapshot of the user's composition when the panel opened. */
  baseline: Settings;
  options: OptionCatalog;
  /** False in the browser dev preview, where there is no engine to render. */
  embedded: boolean;
  /**
   * Render + audition a variation through the JUCE engine. Resolves with the
   * rendered state so the panel can pin the actual progression + Critic score
   * into the Recourse ledger (deep wiring — not just knob positions).
   */
  onPreview: (settings: Settings) => Promise<AppState | void>;
  /** Adopt an evolved variation as the working composition. */
  onApply: (settings: Settings) => void;
  /** Regenerate the user's baseline composition after the session. */
  onRestore: () => void;
  onClose: () => void;
}

interface Rendered {
  composition: Composition;
  critique: Critique;
}

const th: CSSProperties = { padding: "2px 0", fontWeight: 700, fontSize: 11, textTransform: "uppercase", letterSpacing: ".08em" };
const td: CSSProperties = { padding: "3px 0" };
const panelStyle: CSSProperties = {
  position: "relative",
  display: "flex",
  flexDirection: "column",
  width: "100%",
  maxWidth: 920,
  maxHeight: "92vh",
  overflow: "hidden",
  borderRadius: 14,
  background: "var(--cs-panel)",
  border: "1px solid rgba(255,255,255,.1)",
};

export function RatingPanel({
  baseline,
  options,
  embedded,
  onPreview,
  onApply,
  onRestore,
  onClose,
}: RatingPanelProps) {
  const [round, setRound] = useState(1);
  const [seedA, setSeedA] = useState(1);
  const [seedB, setSeedB] = useState(2);
  const [parents, setParents] = useState<Settings[]>([]);
  const [coldStart, setColdStart] = useState(true);
  const [played, setPlayed] = useState<{ a: boolean; b: boolean }>({ a: false, b: false });
  const [rendered, setRendered] = useState<{ a: Rendered | null; b: Rendered | null }>({
    a: null,
    b: null,
  });
  const [result, setResult] = useState<{ a: Standing | null; b: Standing | null } | null>(null);
  const [revealed, setRevealed] = useState(false);
  const [message, setMessage] = useState<string | null>(null);
  const [online, setOnline] = useState<boolean | null>(null);
  const [standings, setStandings] = useState<Standing[]>([]);
  // Auto recursive loop (Critic-proxy bootstrap — labelled synthetic, see below).
  const [autoRunning, setAutoRunning] = useState(false);
  const [autoRounds, setAutoRounds] = useState(5);
  const [autoLog, setAutoLog] = useState<string[]>([]);
  const autoStop = useRef(false);
  const openedAt = useRef<number>(Date.now());

  const toSettings = useCallback(
    (params: Record<string, unknown>): Settings => settingsFromParams(baseline, params),
    [baseline],
  );

  const refreshStandings = useCallback(async () => {
    try {
      setStandings(await getStandings("chordstudio"));
      setOnline(true);
    } catch {
      setOnline(false);
    }
  }, []);

  const refreshSuggestions = useCallback(async () => {
    try {
      const { suggestions, coldStart: cold } = await getSuggestions("chordstudio", 8);
      setParents(suggestions.map((s) => toSettings(s.params)));
      setColdStart(cold || suggestions.length < 2);
      setOnline(true);
    } catch {
      setOnline(false);
    }
  }, [toSettings]);

  useEffect(() => {
    void isOnline().then(setOnline);
    void refreshStandings();
    void refreshSuggestions();
  }, [refreshStandings, refreshSuggestions]);

  useEffect(() => () => {
    autoStop.current = true;
  }, []);

  const variationA = useMemo(
    () => evolveSettings(parents[0] ?? baseline, options, seedA),
    [parents, baseline, options, seedA],
  );
  const variationB = useMemo(() => {
    const b = evolveSettings(parents[1] ?? parents[0] ?? baseline, options, seedB);
    // Guarantee the two takes differ even if no knob happened to roll.
    return JSON.stringify(b) === JSON.stringify(variationA)
      ? { ...b, tempo: b.tempo >= 140 ? b.tempo - 7 : b.tempo + 7 }
      : b;
  }, [parents, baseline, options, seedB, variationA]);

  const handlePlay = useCallback(
    async (side: "a" | "b") => {
      setPlayed((p) => ({ ...p, [side]: true }));
      const out = await onPreview(side === "a" ? variationA : variationB);
      if (out && typeof out === "object" && "composition" in out && "critique" in out) {
        setRendered((r) => ({
          ...r,
          [side]: { composition: out.composition, critique: out.critique },
        }));
      }
    },
    [onPreview, variationA, variationB],
  );

  const payloadFor = useCallback(
    (s: Settings, r: Rendered | null) =>
      buildVariationPayload(s, r ? { composition: r.composition, critique: r.critique } : undefined),
    [],
  );

  const handleChoose = useCallback(
    async (winner: "A" | "B") => {
      setRevealed(true);
      const elapsed = Date.now() - openedAt.current;
      const res = await recordPair({
        source: "chordstudio",
        a: {
          source: "chordstudio",
          params: payloadFor(variationA, rendered.a),
          label: describeSettings(variationA, options),
          generation: round,
          origin: "evolve",
        },
        b: {
          source: "chordstudio",
          params: payloadFor(variationB, rendered.b),
          label: describeSettings(variationB, options),
          generation: round,
          origin: "evolve",
        },
        winner,
        sessionId: `chordstudio-${openedAt.current}`,
        elapsedMs: elapsed,
        dimensions: {
          tags: [],
          note:
            rendered.a && rendered.b
              ? `critic ${rendered.a.critique.score} vs ${rendered.b.critique.score}`
              : undefined,
        },
      });
      if (!res.ok) {
        setMessage(`Not saved: ${res.error ?? "recourse unreachable"}`);
        setOnline(false);
        return;
      }
      setResult({ a: res.a ?? null, b: res.b ?? null });
      setMessage(null);
      void refreshStandings();
    },
    [variationA, variationB, options, rendered, round, refreshStandings, payloadFor],
  );

  const handleNext = useCallback(() => {
    setRound((r) => r + 1);
    setSeedA((s) => s * 2 + 1);
    setSeedB((s) => s * 3 + 7);
    setPlayed({ a: false, b: false });
    setRendered({ a: null, b: null });
    setResult(null);
    setRevealed(false);
    setMessage(null);
    openedAt.current = Date.now();
    // Pull the freshly-updated ranking so this round evolves from it.
    void refreshSuggestions();
  }, [refreshSuggestions]);

  /**
   * Automatic recursive loop. Previews both takes, lets the Critic score pick
   * the winner, and records it as origin `synthetic-critic` — a bootstrap
   * proxy, NOT human taste. Human A/B remains the source of truth; synthetic
   * rows are identifiable in the ledger by origin + the `synthetic` tag.
   */
  const handleAutoLoop = useCallback(async () => {
    if (autoRunning || !embedded) return;
    autoStop.current = false;
    setAutoRunning(true);
    setAutoLog([]);
    const log = (line: string) => setAutoLog((l) => [...l.slice(-19), line]);
    try {
      for (let i = 0; i < autoRounds; i++) {
        if (autoStop.current) {
          log("stopped by user");
          break;
        }
        // Fresh parents every round — the closure's `parents` goes stale after
        // the first record, so re-read the ranking instead of re-evolving from
        // round-1 parents for all N rounds.
        let roundParents = parents;
        try {
          const fresh = await getSuggestions("chordstudio", 8);
          if (!fresh.coldStart && fresh.suggestions.length >= 2) {
            roundParents = fresh.suggestions.map((s) => toSettings(s.params));
            setParents(roundParents);
          }
        } catch {
          /* offline — fall back to the last known parents */
        }
        const gen = round + i;
        const a = evolveSettings(roundParents[0] ?? baseline, options, seedA + i * 101);
        let b = evolveSettings(roundParents[1] ?? roundParents[0] ?? baseline, options, seedB + i * 101);
        if (JSON.stringify(b) === JSON.stringify(a)) {
          b = { ...b, tempo: b.tempo >= 140 ? b.tempo - 7 : b.tempo + 7 };
        }
        const outA = await onPreview(a);
        const outB = await onPreview(b);
        const scoreA =
          outA && typeof outA === "object" && "critique" in outA ? outA.critique.score : null;
        const scoreB =
          outB && typeof outB === "object" && "critique" in outB ? outB.critique.score : null;
        if (scoreA === null || scoreB === null) {
          log(`round ${gen}: no Critic score — skipped, no fake vote`);
          continue;
        }
        if (scoreA === scoreB) {
          log(`round ${gen}: tie ${scoreA}–${scoreB} — skipped, no fake vote`);
          continue;
        }
        const winner = scoreA > scoreB ? "A" : "B";
        const res = await recordPair({
          source: "chordstudio",
          a: {
            source: "chordstudio",
            params: buildVariationPayload(
              a,
              outA && typeof outA === "object" ? { composition: outA.composition, critique: outA.critique } : undefined,
            ),
            label: describeSettings(a, options),
            generation: gen,
            origin: "synthetic-critic",
          },
          b: {
            source: "chordstudio",
            params: buildVariationPayload(
              b,
              outB && typeof outB === "object" ? { composition: outB.composition, critique: outB.critique } : undefined,
            ),
            label: describeSettings(b, options),
            generation: gen,
            origin: "synthetic-critic",
          },
          winner: winner as "A" | "B",
          confidence: 2,
          sessionId: `chordstudio-auto-${openedAt.current}`,
          dimensions: { tags: ["synthetic"], note: `critic ${scoreA} vs ${scoreB}` },
        });
        if (!res.ok) {
          log(`round ${gen}: not saved (${res.error ?? "offline"}) — stopping`);
          setOnline(false);
          break;
        }
        log(`round ${gen}: critic ${scoreA} vs ${scoreB} → ${winner} saved`);
        await refreshSuggestions();
      }
      void refreshStandings();
      handleNext();
    } finally {
      setAutoRunning(false);
    }
  }, [
    autoRunning,
    autoRounds,
    embedded,
    parents,
    baseline,
    options,
    seedA,
    seedB,
    round,
    onPreview,
    refreshSuggestions,
    refreshStandings,
    handleNext,
    toSettings,
  ]);

const handleClose = useCallback(() => {
    autoStop.current = true;
    onRestore();
    onClose();
  }, [onRestore, onClose]);

  // Dismissing the panel (backdrop click or Escape) throws away the audited takes
  // and regenerates the baseline arrangement. That restore is necessary -- the
  // audition really did change the mix -- but it is not something an easy stray
  // click should do silently. Every other destructive path in the app confirms
  // first (handleClear, handleLoadProject), so this one does too.
  const requestClose = useCallback(() => {
    if (!window.confirm("Close without choosing a take? Your current mix is restored.")) return;
    handleClose();
  }, [handleClose]);

  // Adopting keeps the chosen take: apply it and close WITHOUT restoring the
  // baseline (every normal close path restores, which silently undid Adopt).
  const adopt = useCallback((settings: Settings) => {
    autoStop.current = true;
    onApply(settings);
    onClose();
  }, [onApply, onClose]);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.key === "Escape") requestClose();
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [requestClose]);

  const canChoose = embedded && played.a && played.b;

  const take = (side: "a" | "b") => {
    const s = side === "a" ? variationA : variationB;
    const standing = side === "a" ? result?.a : result?.b;
    const r = side === "a" ? rendered.a : rendered.b;
    const symbols = r ? r.composition.flat.slice(0, 8).map((c) => c.symbol).join(" – ") : null;
    return (
      <Module
        title={`Take ${side.toUpperCase()}`}
        chip={side === "a" ? system.mod : system.colour}
        style={{ flex: 1, minWidth: 260 }}
        headerExtra={
          <Key onClick={() => void handlePlay(side)} >
            {played[side] ? "Play again" : "Play"}
          </Key>
        }
      >
        <div style={{ display: "flex", flexDirection: "column", gap: 6, padding: 12 }}>
          <Readout size={12} style={{ color: color.text, minHeight: 40, whiteSpace: "normal", lineHeight: 1.4 }}>
            {revealed ? describeSettings(s, options) : "Blind — hidden until you choose."}
          </Readout>
          {r ? (
            <Readout size={11} style={{ color: color.mod }}>
              Critic {r.critique.score} · {r.composition.flat.length} chords
            </Readout>
          ) : null}
          {symbols ? (
            <Readout
              size={11}
              style={{ color: color.muted, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}
            >
              {symbols}
            </Readout>
          ) : null}
          {standing ? (
            <Readout size={11} style={{ color: color.value }}>
              Elo {standing.elo.toFixed(0)} · {standing.wins}W/{standing.losses}L · {standing.matches} played
            </Readout>
          ) : null}
          {revealed && embedded ? (
            <Key onClick={() => adopt(s)} style={{ alignSelf: "flex-start" }}>
              Adopt Take {side.toUpperCase()}
            </Key>
          ) : null}
        </div>
      </Module>
    );
  };

  return (
    <div
      style={{
        position: "fixed",
        inset: 0,
        zIndex: 40,
        display: "flex",
        alignItems: "center",
        justifyContent: "center",
        padding: 16,
        background: "rgba(0,0,0,.7)",
      }}
onClick={requestClose}
    >
      <div
        role="dialog"
        aria-modal="true"
        aria-label="Recourse A/B rating"
        onClick={(e) => e.stopPropagation()}
        style={panelStyle}
      >
        <Module
          title={`Recourse A/B rating · round ${round}`}
          chip={system.mod}
          style={{ maxHeight: "92vh", borderRadius: 14 }}
          headerExtra={
            <Row gap={8} align="center" justify="flex-end">
              <Led
                state={online === null ? "mod" : online ? "on" : "off"}
                pulse={online === null}
              />
              <Readout
                size={11}
                style={{
                  color: online === null ? color.muted : online ? color.meterLow : color.danger,
                }}
              >
                {online === null ? "checking" : online ? "recourse online" : "recourse offline"}
              </Readout>
              <Key onClick={requestClose}>Close</Key>
            </Row>
          }
        >
          <div
            style={{
              display: "flex",
              flexDirection: "column",
              gap: 12,
              padding: 12,
              overflowY: "auto",
              minHeight: 0,
              flex: 1,
            }}
          >
            {!embedded ? (
              <Lcd style={{ minHeight: 34, whiteSpace: "normal", lineHeight: 1.4 }}>
                <Readout size={11} style={{ color: color.value }}>
                  Dev preview: the desktop engine is not attached, so audio cannot be rendered and
                  choices are disabled. Run the ChordStudio app to rate.
                </Readout>
              </Lcd>
            ) : null}

            <Readout size={11} style={{ color: color.muted, whiteSpace: "normal" }}>
              {coldStart
                ? "Cold start: no ranked parents yet, exploring from your current settings."
                : `Evolving the next generation from ${parents.length} ranked parent${parents.length === 1 ? "" : "s"}.`}
            </Readout>

            {message ? (
              <div
                style={{
                  borderRadius: 8,
                  padding: "8px 12px",
                  background: "rgba(255,90,74,.1)",
                  border: "1px solid rgba(255,90,74,.25)",
                }}
              >
                <Readout size={11} style={{ color: color.danger }}>{message}</Readout>
              </div>
            ) : null}

            <Row gap={12} align="stretch" justify="space-between" style={{ flexWrap: "wrap" }}>
              {take("a")}
              {take("b")}
            </Row>

            <Row gap={8} align="center" justify="flex-start" style={{ flexWrap: "wrap" }}>
              <Key onClick={() => void handleChoose("A")} disabled={!canChoose}>
                A better
              </Key>
              <Key onClick={() => void handleChoose("B")} disabled={!canChoose}>
                B better
              </Key>
              <Key onClick={handleNext}>New pair</Key>
              {parents[0] ? (
                <Key onClick={() => adopt(parents[0])}>Adopt top-rated</Key>
              ) : null}
              {!canChoose && embedded ? (
                <Readout size={11} style={{ color: color.muted }}>
                  Play both takes to unlock the choice.
                </Readout>
              ) : null}
            </Row>

            <Module title="Recursive loop · Critic-proxy bootstrap" chip={system.env}>
              <div style={{ display: "flex", flexDirection: "column", gap: 8, padding: 12 }}>
                <Readout size={11} style={{ color: color.muted, whiteSpace: "normal", lineHeight: 1.4 }}>
                  Auto-runs N rounds: renders both takes, lets the Critic score pick the winner,
                  records it as <span style={{ fontFamily: "var(--cs-font-mono)" }}>synthetic-critic</span>.
                  Bootstrap only — human A/B stays the source of truth.
                </Readout>
                <Row gap={8} align="center" justify="flex-start" style={{ flexWrap: "wrap" }}>
                  <label
                    style={{
                      display: "flex",
                      alignItems: "center",
                      gap: 6,
                      fontSize: 11,
                      color: color.muted,
                    }}
                  >
                    Rounds
                    <input
                      type="number"
                      min={1}
                      max={50}
                      value={autoRounds}
                      disabled={autoRunning || !embedded}
                      onChange={(e) =>
                        setAutoRounds(Math.min(50, Math.max(1, Number(e.target.value) || 1)))
                      }
                      aria-label="Rounds"
                      className="cs-lcd"
                      style={{ width: 64, height: 28, padding: "0 6px", fontSize: 12, outline: "none" }}
                    />
                  </label>
                  <Key onClick={() => void handleAutoLoop()} disabled={autoRunning || !embedded}>
                    {autoRunning ? "Running…" : "Start auto-loop"}
                  </Key>
                  {autoRunning ? (
                    <Key onClick={() => { autoStop.current = true; }}>Stop</Key>
                  ) : null}
                </Row>
                {autoLog.length ? (
                  <div
                    style={{
                      display: "flex",
                      flexDirection: "column",
                      gap: 2,
                      maxHeight: 112,
                      overflowY: "auto",
                    }}
                  >
                    {autoLog.map((line, i) => (
                      <Readout key={i} size={11} style={{ color: color.muted, whiteSpace: "normal" }}>
                        {line}
                      </Readout>
                    ))}
                  </div>
                ) : null}
              </div>
            </Module>

            <Module title="ChordStudio standings (Elo, pairwise)" chip={system.colour}>
              <div style={{ padding: 12 }}>
                {standings.length === 0 ? (
                  <Readout size={11} style={{ color: color.muted }}>
                    {online === false
                      ? "Recourse is offline — no shared standings to show."
                      : "No rated variations yet."}
                  </Readout>
                ) : (
                  <table style={{ width: "100%", borderCollapse: "collapse", fontFamily: "var(--cs-font-mono)", fontSize: 11 }}>
                    <thead>
                      <tr style={{ color: color.muted, textAlign: "left" }}>
                        <th style={th}>#</th>
                        <th style={th}>variation</th>
                        <th style={{ ...th, textAlign: "right" }}>elo</th>
                        <th style={{ ...th, textAlign: "right" }}>w/l</th>
                        <th style={{ ...th, textAlign: "right" }}>win%</th>
                      </tr>
                    </thead>
                    <tbody>
                      {standings.slice(0, 8).map((s, i) => (
                        <tr key={s.paramHash} style={{ borderTop: "1px solid rgba(255,255,255,.06)", color: color.text }}>
                          <td style={td}>{i + 1}</td>
                          <td
                            style={{
                              ...td,
                              maxWidth: 360,
                              overflow: "hidden",
                              textOverflow: "ellipsis",
                              whiteSpace: "nowrap",
                            }}
                          >
                            {s.label ?? s.paramHash}
                          </td>
                          <td style={{ ...td, textAlign: "right", color: color.value }}>{s.elo.toFixed(0)}</td>
                          <td style={{ ...td, textAlign: "right" }}>
                            {s.wins}/{s.losses}
                          </td>
                          <td style={{ ...td, textAlign: "right" }}>{(s.winRate * 100).toFixed(0)}%</td>
                        </tr>
                      ))}
                    </tbody>
                  </table>
                )}
              </div>
            </Module>
          </div>
        </Module>
      </div>
    </div>
  );
}
