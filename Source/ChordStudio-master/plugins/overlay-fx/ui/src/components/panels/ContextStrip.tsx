import type { ParamDef } from "../../types";
import { fmt } from "../../lib/format";
import { spacing } from "../../system/tokens";
import { Knob } from "../Knob";
import { SelectBox, ToggleButton } from "../ui";

const SLIDER = /mix|width|balance|magnitude|flux|tone|predelay|makeup/i;

export function ContextStrip({
  params, onChange, onMenu,
}: {
  params: ParamDef[];
  onChange: (id: string, value: number) => void;
  onMenu: (def: ParamDef, x: number, y: number) => void;
}) {
  return (
    <section className="surface flex shrink-0 flex-wrap items-center gap-x-4 gap-y-2 rounded-2xl px-4 py-2.5">
      {params.map((p) => {
        if (p.type === "bool") return <ToggleButton key={p.id} def={p} onChange={onChange} />;
        if (p.type === "choice") return <SelectBox key={p.id} def={p} onChange={onChange} />;
        if (SLIDER.test(p.id)) {
          const range = p.max - p.min || 1;
          return (
            <label key={p.id} style={{ minWidth: spacing.sliderLabelMin }} className="flex flex-1 items-center gap-3 text-micro text-zinc-400">
              <span className="w-20 shrink-0 uppercase tracking-wide">{p.name}</span>
              <input type="range" min={p.min} max={p.max} step={range / 200} value={p.value}
                onChange={(e) => onChange(p.id, Number(e.target.value))} className="flex-1" />
              <span className="tabular w-16 shrink-0 text-right font-mono text-zinc-300">{fmt(p)}</span>
            </label>
          );
        }
        return <Knob key={p.id} def={p} onChange={onChange} size={52} onMenu={onMenu} />;
      })}
      {!params.length ? <span className="text-chrome text-zinc-600">No parameters</span> : null}
    </section>
  );
}
