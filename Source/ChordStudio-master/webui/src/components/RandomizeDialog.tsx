import { useEffect, useState, type ReactNode } from "react";
import type {
  OptionCatalog,
  RandomizeLocks,
  RandomizeOverrides,
  RandomizeParams,
  Settings,
} from "../types";
import { Key } from "../console-ui/Surface";
import { Slider } from "../console-ui/Slider";
import { color } from "../console-ui/tokens";
import { toValue, type ParamSpec } from "../console-ui/param";

interface RandomizeDialogProps {
  options: OptionCatalog;
  settings: Settings;
  locks: RandomizeLocks;
  onRandomize: (params: RandomizeParams) => Promise<void> | void;
  onClose: () => void;
}

type LockKey = keyof RandomizeLocks;

const TEMPO: ParamSpec = { min: 50, max: 180, decimals: 0 };
const SELECT = {
  height: 28,
  minWidth: 0,
  flex: 1,
  padding: "0 8px",
  fontSize: 11,
  outline: "none",
} as const;

/**
 * Randomize with explicit control: each field can be rolled (unlocked) or kept
 * at a value you set (locked). Anything locked is pinned before the roll, so
 * "roll everything except the key and style" is one click. An optional seed
 * makes a roll reproducible.
 */
export function RandomizeDialog({ options, settings, locks, onRandomize, onClose }: RandomizeDialogProps) {
  const [localLocks, setLocalLocks] = useState<RandomizeLocks>(locks);
  const [keyPc, setKeyPc] = useState(settings.keyPc);
  const [scale, setScale] = useState(settings.scale);
  const [styleId, setStyleId] = useState(settings.styleId);
  const [writerId, setWriterId] = useState(settings.writerId);
  const [complexity, setComplexity] = useState(settings.complexity);
  const [reharm, setReharm] = useState(settings.reharm);
  const [tempo, setTempo] = useState(settings.tempo);
  const [seed, setSeed] = useState(0);
  const [busy, setBusy] = useState(false);

  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === "Escape") onClose();
    };
    window.addEventListener("keydown", onKeyDown);
    return () => window.removeEventListener("keydown", onKeyDown);
  }, [onClose]);

  const toggle = (key: LockKey) =>
    setLocalLocks((prev) => ({ ...prev, [key]: !prev[key] }));

  const run = async (quick: boolean) => {
    setBusy(true);

    // Locked fields pin their shown value; unlocked fields roll.
    const useLocks = quick ? locks : localLocks;
    const overrides: RandomizeOverrides = {};

    if (useLocks.key) overrides.keyPc = keyPc;
    if (useLocks.scale) overrides.scale = scale;
    if (useLocks.style) overrides.styleId = styleId;
    if (useLocks.writer) overrides.writerId = writerId;
    if (useLocks.complexity) overrides.complexity = complexity;
    if (useLocks.reharm) overrides.reharm = reharm;
    if (useLocks.tempo) overrides.tempo = tempo;

    try {
      await onRandomize({ locks: useLocks, overrides, seed });
      onClose();
    } finally {
      setBusy(false);
    }
  };

  return (
    <div
      style={{
        position: "fixed",
        inset: 0,
        zIndex: 50,
        display: "flex",
        alignItems: "center",
        justifyContent: "center",
        padding: 16,
        background: "rgba(0,0,0,.7)",
      }}
    >
      <div onClick={onClose} aria-hidden="true" style={{ position: "absolute", inset: 0 }} />
      <div
        style={{
          position: "relative",
          display: "flex",
          flexDirection: "column",
          width: "100%",
          maxWidth: 480,
          maxHeight: "85vh",
          overflow: "hidden",
          borderRadius: 14,
          background: "var(--cs-panel)",
          border: "1px solid rgba(255,255,255,.1)",
        }}
      >
        <header
          style={{
            display: "flex",
            flexShrink: 0,
            alignItems: "center",
            justifyContent: "space-between",
            gap: 12,
            padding: "12px 20px",
            borderBottom: "1px solid rgba(255,255,255,.06)",
          }}
        >
          <div style={{ display: "flex", flexDirection: "column", gap: 2 }}>
            <span className="cs-mt">Randomize</span>
            <span className="cs-sub">Lock a field to keep it, leave it open to roll it.</span>
          </div>
          <Key onClick={onClose}>Close</Key>
        </header>

        <div style={{ minHeight: 0, flex: 1, overflowY: "auto", padding: "16px 20px" }}>
          <ul style={{ display: "flex", flexDirection: "column", gap: 6, listStyle: "none", margin: 0, padding: 0 }}>
            <LockRow label="Key" locked={localLocks.key} onToggle={() => toggle("key")}>
              <select
                aria-label="Key"
                className="cs-lcd"
                value={keyPc}
                disabled={!localLocks.key}
                onChange={(e) => setKeyPc(Number(e.target.value))}
                style={SELECT}
              >
                {options.keys.map((name, i) => (
                  <option key={name} value={i}>
                    {name}
                  </option>
                ))}
              </select>
            </LockRow>

            <LockRow label="Scale" locked={localLocks.scale} onToggle={() => toggle("scale")}>
              <select
                aria-label="Scale"
                className="cs-lcd"
                value={scale}
                disabled={!localLocks.scale}
                onChange={(e) => setScale(e.target.value)}
                style={SELECT}
              >
                {options.scales.map((s) => (
                  <option key={s.id} value={s.id}>
                    {s.name}
                  </option>
                ))}
              </select>
            </LockRow>

            <LockRow label="Harmony" locked={localLocks.style} onToggle={() => toggle("style")}>
              <select
                aria-label="Harmony"
                className="cs-lcd"
                value={styleId}
                disabled={!localLocks.style}
                onChange={(e) => setStyleId(e.target.value)}
                style={SELECT}
              >
                {options.styles.map((s) => (
                  <option key={s.id} value={s.id}>
                    {s.name}
                  </option>
                ))}
              </select>
            </LockRow>

            <LockRow label="Writer" locked={localLocks.writer} onToggle={() => toggle("writer")}>
              <select
                aria-label="Writer"
                className="cs-lcd"
                value={writerId}
                disabled={!localLocks.writer}
                onChange={(e) => setWriterId(e.target.value)}
                style={SELECT}
              >
                {options.writers.map((s) => (
                  <option key={s.id} value={s.id}>
                    {s.name}
                  </option>
                ))}
              </select>
            </LockRow>

            <LockRow label="Complexity" locked={localLocks.complexity} onToggle={() => toggle("complexity")}>
              <select
                aria-label="Complexity"
                className="cs-lcd"
                value={complexity}
                disabled={!localLocks.complexity}
                onChange={(e) => setComplexity(Number(e.target.value))}
                style={SELECT}
              >
                {options.complexities.map((c) => (
                  <option key={c.value} value={c.value}>
                    {c.label}
                  </option>
                ))}
              </select>
            </LockRow>

            <LockRow label="Reharm" locked={localLocks.reharm} onToggle={() => toggle("reharm")}>
              <select
                aria-label="Reharm"
                className="cs-lcd"
                value={reharm}
                disabled={!localLocks.reharm}
                onChange={(e) => setReharm(Number(e.target.value))}
                style={SELECT}
              >
                {options.reharm.map((r) => (
                  <option key={r.value} value={r.value}>
                    {r.label}
                  </option>
                ))}
              </select>
            </LockRow>

            <LockRow label="Tempo" locked={localLocks.tempo} onToggle={() => toggle("tempo")}>
              <Slider
                label="Tempo"
                value={(tempo - 50) / 130}
                defaultValue={(96 - 50) / 130}
                spec={TEMPO}
                width={120}
                off={!localLocks.tempo}
                onChange={
                  localLocks.tempo
                    ? (v) => setTempo(Math.round(toValue(v, TEMPO)))
                    : undefined
                }
              />
            </LockRow>
          </ul>

          <label style={{ display: "flex", alignItems: "center", gap: 8, marginTop: 16 }}>
            <span className="cs-sub" style={{ width: 70, flexShrink: 0 }}>
              Seed
            </span>
            <input
              type="number"
              min={0}
              value={seed}
              onChange={(e) => setSeed(Math.max(0, Number(e.target.value)))}
              aria-label="Seed"
              title="0 = a fresh roll each time; any other value reproduces the same result."
              className="cs-lcd"
              style={{ height: 28, width: 112, padding: "0 8px", fontSize: 11, outline: "none" }}
            />
            <span style={{ fontSize: 11, color: color.muted }}>0 = random</span>
          </label>
        </div>

        <footer
          style={{
            display: "flex",
            flexShrink: 0,
            alignItems: "center",
            justifyContent: "flex-end",
            gap: 8,
            padding: "12px 20px",
            borderTop: "1px solid rgba(255,255,255,.06)",
          }}
        >
          <Key onClick={() => void run(true)} disabled={busy}>
            Roll all unlocked
          </Key>
          <Key onClick={() => void run(false)} disabled={busy}>
            {busy ? "Rolling…" : "Randomize"}
          </Key>
        </footer>
      </div>
    </div>
  );
}

function LockRow({
  label,
  locked,
  onToggle,
  children,
}: {
  label: string;
  locked: boolean;
  onToggle: () => void;
  children: ReactNode;
}) {
  return (
    <li
      style={{
        display: "flex",
        alignItems: "center",
        gap: 8,
        borderRadius: 8,
        padding: "6px 8px",
        border: `1px solid ${locked ? "rgba(255,255,255,.12)" : "rgba(255,255,255,.05)"}`,
        background: locked ? "var(--cs-panel-hi)" : "transparent",
      }}
    >
      <Key
        label={locked ? "Unlock field" : "Lock field"}
        pressed={locked}
        onClick={onToggle}
        
      >
        {locked ? "Lock" : "Roll"}
      </Key>
      <span className="cs-sub" style={{ width: 70, flexShrink: 0 }}>
        {label}
      </span>
      {children}
    </li>
  );
}
