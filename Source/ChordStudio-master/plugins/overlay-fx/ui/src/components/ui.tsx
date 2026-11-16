import type { ParamDef } from "../types";
import { Key } from "../console-ui";

/**
 * Overlay's toggle and select are now thin wrappers over the shared Console
 * kit, so plugin chrome and ChordStudio chrome cannot drift. Same `ParamDef`
 * contract as before.
 */
export function ToggleButton({
  def,
  onChange,
}: {
  def: ParamDef;
  onChange: (id: string, value: number) => void;
}) {
  const on = def.value > 0.5;
  return (
    <Key pressed={on} label={def.name} onClick={() => onChange(def.id, on ? 0 : 1)}>
      {def.name}
    </Key>
  );
}

export function SelectBox({
  def,
  onChange,
}: {
  def: ParamDef;
  onChange: (id: string, value: number) => void;
}) {
  return (
    <label style={{ display: "flex", flexDirection: "column", gap: 4 }}>
      <span className="cs-sub">{def.name}</span>
      <select
        aria-label={def.name}
        className="cs-lcd"
        value={Math.round(def.value)}
        onChange={(e) => onChange(def.id, Number(e.target.value))}
        style={{ height: 28, padding: "0 8px", fontSize: 12, outline: "none" }}
      >
        {(def.choices ?? []).map((c, i) => (
          <option key={c} value={i}>
            {c}
          </option>
        ))}
      </select>
    </label>
  );
}
