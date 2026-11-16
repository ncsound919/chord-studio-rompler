import type { ParamDef } from "../../types";
import type { Band } from "../../lib/curve";
import { BAND_LABEL } from "../../lib/eq";
import { fmt } from "../../lib/format";
import { Knob } from "../Knob";

function Choice({ value, options, onSelect, title }: {
  value: number;
  options: string[];
  onSelect: (index: number) => void;
  title: string;
}) {
  return (
    <select
      title={title}
      aria-label={title}
      value={Math.round(value)}
      onChange={(e) => onSelect(Number.parseInt(e.target.value, 10))}
      className="h-9 rounded-lg bg-studio-700 px-2 text-chrome text-zinc-300 outline-none hover:text-zinc-100"
    >
      {options.map((opt, i) => (
        <option key={opt} value={i}>{opt}</option>
      ))}
    </select>
  );
}

/**
 * Controls for the highlighted EQ band, shown in the ModuleRow gap before the
 * macros. Frequency, gain and Q are knobs; the selector carries the frequency
 * readout so flipping bands stays legible.
 */
export function EqBandControls({
  bands, params, selected, onSelect, onChange, solo, onSolo, onMenu,
}: {
  bands: Band[];
  params: ParamDef[];
  selected: string | null;
  onSelect: (id: string) => void;
  onChange: (id: string, value: number) => void;
  solo: string | null;
  onSolo: (id: string | null) => void;
  onMenu?: (p: ParamDef, x: number, y: number) => void;
}) {
  const byId = new Map(params.map((p) => [p.id, p]));
  const index = Math.max(0, bands.findIndex((b) => b.id === selected));
  const active = bands[index] ?? null;

  const step = (dir: -1 | 1) => {
    if (bands.length === 0) return;
    onSelect(bands[(index + dir + bands.length) % bands.length].id);
  };

  if (!active) return null;

  const onDef = active.onId ? byId.get(active.onId) : undefined;
  // eqOn is the whole EQ, not this band: label it as such.
  const onIsGlobal = active.onId === "eqOn";
  const freqDef = byId.get(active.freqId);
  const gainDef = active.gainId ? byId.get(active.gainId) : undefined;
  const qDef = active.qId ? byId.get(active.qId) : undefined;
  const shapeDef = active.shapeId ? byId.get(active.shapeId) : undefined;
  const slopeDef = active.slopeId ? byId.get(active.slopeId) : undefined;
  const dynDef = active.dynOnId ? byId.get(active.dynOnId) : undefined;
  const dynOn = dynDef ? dynDef.value > 0.5 : false;
  const threshDef = active.dynThreshId ? byId.get(active.dynThreshId) : undefined;
  const rangeDef = active.dynRangeId ? byId.get(active.dynRangeId) : undefined;
  // Dynamic-EQ time constants are shared by every band (native EQ group).
  const anyDyn = bands.some((b) => b.dynOn);
  const atkDef = byId.get("dynAtk");
  const relDef = byId.get("dynRel");

  const key = "h-9 min-w-[44px] rounded-lg px-3 text-chrome font-bold";

  return (
    <div
      className="flex min-w-0 flex-1 flex-wrap items-center gap-x-3 gap-y-2"
      onKeyDown={(e) => {
        const t = e.target as HTMLElement;
        // Arrow keys on a focused knob/slider belong to that control.
        if (e.defaultPrevented || t.tagName === "INPUT" || t.tagName === "SELECT" || t.getAttribute("role") === "slider") return;
        if (e.key === "ArrowLeft") { e.preventDefault(); step(-1); }
        if (e.key === "ArrowRight") { e.preventDefault(); step(1); }
      }}
    >
      <div className="flex items-center gap-2" role="group" aria-label="EQ band">
        {bands.map((b, i) => (
          <button
            key={b.id}
            type="button"
            onClick={() => onSelect(b.id)}
            aria-pressed={i === index}
            title={`${BAND_LABEL[b.id]} band (Left/Right arrows step)`}
            className={`${key} ${
              i === index
                ? "bg-[var(--color-amber-glow)]/25 text-amber-100 ring-1 ring-[var(--color-amber-glow)]/60"
                : b.on ? "bg-studio-700 text-zinc-300 hover:text-zinc-100" : "bg-studio-800 text-zinc-500 hover:text-zinc-300"
            }`}
          >
            {BAND_LABEL[b.id]}
          </button>
        ))}
        {freqDef ? <span className="tabular min-w-[64px] text-chrome text-zinc-400">{fmt(freqDef)}</span> : null}
      </div>

      <span className="h-8 w-px bg-white/10" aria-hidden="true" />

      <div className="flex items-center gap-2">
        {[freqDef, gainDef, qDef].map((def) =>
          def ? <Knob key={def.id} def={def} onChange={onChange} size={40} onMenu={onMenu} /> : null,
        )}
      </div>

      {shapeDef ? (
        <Choice
          value={shapeDef.value}
          options={shapeDef.choices ?? []}
          onSelect={(i) => onChange(shapeDef.id, i)}
          title={`${BAND_LABEL[active.id]} shape`}
        />
      ) : null}
      {slopeDef ? (
        <Choice
          value={slopeDef.value}
          options={(slopeDef.choices ?? []).map((s) => `${s} dB/oct`)}
          onSelect={(i) => onChange(slopeDef.id, i)}
          title={`${BAND_LABEL[active.id]} slope`}
        />
      ) : null}

      {dynDef ? (
        <button
          type="button"
          onClick={() => onChange(dynDef.id, dynOn ? 0 : 1)}
          aria-pressed={dynOn}
          title={`${dynOn ? "Disable" : "Enable"} dynamic ${BAND_LABEL[active.id]}`}
          className={`${key} ${dynOn ? "bg-sky-400/25 text-sky-100" : "bg-studio-700 text-zinc-500 hover:text-zinc-200"}`}
        >
          Dyn
        </button>
      ) : null}
      {dynOn ? (
        <div className="flex items-center gap-2">
          {[threshDef, rangeDef].map((def) =>
            def ? <Knob key={def.id} def={def} onChange={onChange} size={40} onMenu={onMenu} /> : null,
          )}
        </div>
      ) : null}
      {anyDyn ? (
        <div className="flex items-center gap-2" aria-label="Dynamic EQ timing">
          {[atkDef, relDef].map((def) =>
            def ? <Knob key={def.id} def={def} onChange={onChange} size={40} onMenu={onMenu} /> : null,
          )}
        </div>
      ) : null}

      {onDef ? (
        <button
          type="button"
          onClick={() => onChange(onDef.id, onDef.value > 0.5 ? 0 : 1)}
          aria-pressed={onDef.value > 0.5}
          title={onIsGlobal
            ? `${onDef.value > 0.5 ? "Bypass" : "Enable"} the whole EQ (all bands)`
            : `${onDef.value > 0.5 ? "Disable" : "Enable"} ${BAND_LABEL[active.id]}`}
          className={`${key} ${
            onDef.value > 0.5
              ? "bg-[var(--color-amber-glow)]/25 text-amber-100"
              : "bg-studio-700 text-zinc-500 hover:text-zinc-200"
          }`}
        >
          {onIsGlobal ? "EQ On" : "On"}
        </button>
      ) : null}
      <button
        type="button"
        onClick={() => onSolo(solo === active.id ? null : active.id)}
        aria-pressed={solo === active.id}
        title={`Draw only the ${BAND_LABEL[active.id]} band's curve (display only; the audio is unchanged)`}
        className={`${key} ${
          solo === active.id ? "bg-[var(--color-amber-glow)]/25 text-amber-100" : "bg-studio-700 text-zinc-400 hover:text-zinc-100"
        }`}
      >
        Show only
      </button>
    </div>
  );
}
