import type { ParamDef } from "../types";
import { Knob as KitKnob, toNorm, toValue } from "../console-ui";
import { defaultNorm, specOf } from "../lib/knobSpec";
import { backend } from "../lib/bridge";

/**
 * Overlay's knob is a thin adapter over the shared Console kit knob, so the
 * plugin and ChordStudio move identically. The wrapper keeps Overlay's
 * `ParamDef` contract (raw values, `onChange(id, value)`) and its two extra
 * affordances: double-click types an exact value, right-click opens the
 * per-parameter menu. Pointer down/up bracket a host gesture.
 */
export function Knob({
  def,
  onChange,
  size = 52,
  onMenu,
}: {
  def: ParamDef;
  onChange: (id: string, value: number) => void;
  size?: number;
  onMenu?: (def: ParamDef, x: number, y: number) => void;
}) {
  const spec = specOf(def);
  const kitSize = size >= 60 ? "xl" : size >= 46 ? "l" : "m";

  return (
    <KitKnob
      label={def.name}
      title={def.description}
      value={toNorm(def.value, spec)}
      defaultValue={defaultNorm(def, spec)}
      spec={spec}
      size={kitSize}
      editable
      onChange={(norm) => onChange(def.id, toValue(norm, spec))}
      onGesture={(phase) => {
        if (backend.embedded) void backend.gesture(def.id, phase).catch(() => {});
      }}
      onContextMenu={onMenu ? (x, y) => onMenu(def, x, y) : undefined}
    />
  );
}
