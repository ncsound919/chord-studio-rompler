import { useEffect, useState, type ReactNode } from "react";
import type { OptionCatalog, RandomProgressionParams } from "../types";
import { backend } from "../lib/bridge";
import { describeError } from "../lib/errors";
import { Key, Lcd } from "../console-ui/Surface";
import { color } from "../console-ui/tokens";

const KEYS = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];

const COMPLEXITY = [
  { value: 0, label: "Auto" },
  { value: 1, label: "Triads" },
  { value: 2, label: "Sevenths" },
  { value: 3, label: "Extensions" },
];

interface RandomProgressionDialogProps {
  options: OptionCatalog;
  onClose: () => void;
}

const SELECT = {
  height: 30,
  minWidth: 0,
  flex: 1,
  padding: "0 8px",
  fontSize: 11,
  outline: "none",
} as const;

/**
 * Generate a random progression through the real engine. Every parameter has an
 * "Auto" (roll) value; anything the user pins is kept fixed and the rest is
 * re-rolled, so "jazz in C with sevenths" is as easy as "surprise me".
 */
export function RandomProgressionDialog({ options, onClose }: RandomProgressionDialogProps) {
  const [keyPc, setKeyPc] = useState(-1);
  const [scale, setScale] = useState("");
  const [styleId, setStyleId] = useState("");
  const [complexity, setComplexity] = useState(0);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");

  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === "Escape") onClose();
    };
    window.addEventListener("keydown", onKeyDown);
    return () => window.removeEventListener("keydown", onKeyDown);
  }, [onClose]);

  const generate = async () => {
    setBusy(true);
    setError("");

    const params: RandomProgressionParams = { keyPc, complexity };
    if (scale) params.scale = scale;
    if (styleId) params.styleId = styleId;

    try {
      await backend.generateRandomProgression(params);
      onClose();
    } catch (cause) {
      setError(describeError(cause));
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
          maxWidth: 384,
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
            <span className="cs-mt">Random progression</span>
            <span className="cs-sub">Pin what you want; the rest is rolled by the generator.</span>
          </div>
          <Key onClick={onClose}>Close</Key>
        </header>

        <div style={{ display: "flex", flexDirection: "column", gap: 12, padding: "16px 20px" }}>
          <SelectField label="Key" value={keyPc} onChange={(value) => setKeyPc(Number(value))}>
            <option value={-1}>Auto</option>
            {KEYS.map((name, pc) => (
              <option key={name} value={pc}>
                {name}
              </option>
            ))}
          </SelectField>

          <SelectField label="Scale" value={scale} onChange={(value) => setScale(String(value))}>
            <option value="">Auto</option>
            {options.scales.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </SelectField>

          <SelectField label="Style" value={styleId} onChange={(value) => setStyleId(String(value))}>
            <option value="">Auto</option>
            {options.styles.map((s) => (
              <option key={s.id} value={s.id}>
                {s.name}
              </option>
            ))}
          </SelectField>

          <SelectField
            label="Complexity"
            value={complexity}
            onChange={(value) => setComplexity(Number(value))}
          >
            {COMPLEXITY.map((c) => (
              <option key={c.value} value={c.value}>
                {c.label}
              </option>
            ))}
          </SelectField>

          {error ? (
            <Lcd style={{ height: 28, fontSize: 11, color: color.danger }}>{error}</Lcd>
          ) : null}

          <div style={{ display: "flex", alignItems: "center", justifyContent: "flex-end", gap: 8, paddingTop: 4 }}>
            <Key onClick={onClose} disabled={busy}>
              Cancel
            </Key>
            <Key onClick={() => void generate()} disabled={busy}>
              {busy ? "Generating…" : "Generate"}
            </Key>
          </div>
        </div>
      </div>
    </div>
  );
}

function SelectField({
  label,
  value,
  onChange,
  children,
}: {
  label: string;
  value: number | string;
  onChange: (value: number | string) => void;
  children: ReactNode;
}) {
  return (
    <label style={{ display: "flex", alignItems: "center", gap: 12 }}>
      <span className="cs-sub" style={{ width: 80, flexShrink: 0 }}>
        {label}
      </span>
      <select
        aria-label={label}
        value={value}
        onChange={(event) => {
          const next = event.target.value;
          onChange(typeof value === "number" ? Number(next) : next);
        }}
        className="cs-lcd"
        style={SELECT}
      >
        {children}
      </select>
    </label>
  );
}
