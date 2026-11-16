import React, { createContext, useContext, useMemo, useRef, useState } from "react";
import type { ParamMeta, PluginState } from "./types";
import { beginGesture, endGesture, setParam } from "./bridge";

/* ------------------------------------------------------------------ *
 * Per-plugin units. The same parameter id can mean different things
 * in different plugins (gain is a percent in Aero, a factor in Chop).
 * ------------------------------------------------------------------ */

interface UnitHint {
  unit: string;
  decimals?: number;
}

const HINTS: Record<string, Record<string, UnitHint>> = {
  temporal: {
    time: { unit: "ms", decimals: 0 },
    feedback: { unit: "%", decimals: 0 },
    diffusion: { unit: "%", decimals: 0 },
    pingpong: { unit: "%", decimals: 0 },
    lowcut: { unit: "Hz", decimals: 0 },
    highcut: { unit: "Hz", decimals: 0 },
    drive: { unit: "%", decimals: 0 },
    wow: { unit: "%", decimals: 0 },
    flutter: { unit: "%", decimals: 0 },
    width: { unit: "%", decimals: 0 },
    ducking: { unit: "%", decimals: 0 },
    duckspeed: { unit: "ms", decimals: 0 },
    mix: { unit: "%", decimals: 0 },
    output: { unit: "dB", decimals: 1 },
  },
  nexus: {
    size: { unit: "%", decimals: 0 },
    decay: { unit: "s", decimals: 1 },
    damping: { unit: "%", decimals: 0 },
    predelay: { unit: "ms", decimals: 0 },
    diffusion: { unit: "%", decimals: 0 },
    early: { unit: "%", decimals: 0 },
    moddepth: { unit: "%", decimals: 0 },
    modrate: { unit: "Hz", decimals: 2 },
    stereo: { unit: "ms", decimals: 0 },
    width: { unit: "%", decimals: 0 },
    eqlow: { unit: "dB", decimals: 1 },
    eqmid: { unit: "dB", decimals: 1 },
    eqhigh: { unit: "dB", decimals: 1 },
    lowcut: { unit: "Hz", decimals: 0 },
    highcut: { unit: "Hz", decimals: 0 },
    mix: { unit: "%", decimals: 0 },
    output: { unit: "dB", decimals: 1 },
  },
  aero: {
    gain: { unit: "%", decimals: 0 },
    bass: { unit: "%", decimals: 0 },
    mid: { unit: "%", decimals: 0 },
    treble: { unit: "%", decimals: 0 },
    presence: { unit: "%", decimals: 0 },
    sag: { unit: "%", decimals: 0 },
    master: { unit: "dB", decimals: 1 },
    ts_drive: { unit: "%", decimals: 0 },
    ts_tone: { unit: "%", decimals: 0 },
    ts_level: { unit: "%", decimals: 0 },
    mix: { unit: "%", decimals: 0 },
  },
  percussion: {
    tune: { unit: "st", decimals: 0 },
    decay: { unit: "s", decimals: 2 },
    tone: { unit: "%", decimals: 0 },
    snap: { unit: "%", decimals: 0 },
    drive: { unit: "%", decimals: 0 },
    level: { unit: "", decimals: 2 },
    pitchdrop: { unit: "st", decimals: 0 },
    pitchdecay: { unit: "ms", decimals: 0 },
    submix: { unit: "", decimals: 2 },
    cutoff: { unit: "Hz", decimals: 0 },
    resonance: { unit: "Q", decimals: 2 },
    glidetime: { unit: "ms", decimals: 0 },
  },
  chop: {
    pitch: { unit: "st", decimals: 0 },
    fine: { unit: "ct", decimals: 0 },
    gain: { unit: "×", decimals: 2 },
    attack: { unit: "s", decimals: 3 },
    decay: { unit: "s", decimals: 2 },
    sustain: { unit: "", decimals: 2 },
    release: { unit: "s", decimals: 2 },
    choke: { unit: "grp", decimals: 0 },
    cutoff: { unit: "Hz", decimals: 0 },
    resonance: { unit: "Q", decimals: 2 },
    drive: { unit: "", decimals: 2 },
    bits: { unit: "bit", decimals: 0 },
    stretch: { unit: "×", decimals: 2 },
    lofibits: { unit: "bit", decimals: 0 },
    lofirate: { unit: "×", decimals: 0 },
    delaymix: { unit: "%", decimals: 0 },
    delaytime: { unit: "s", decimals: 2 },
    delayfb: { unit: "%", decimals: 0 },
    reverbmix: { unit: "%", decimals: 0 },
    mastergain: { unit: "×", decimals: 2 },
    bpm: { unit: "BPM", decimals: 1 },
    sensitivity: { unit: "%", decimals: 0 },
    slices: { unit: "", decimals: 0 },
  },
  orchestra: {
    master: { unit: "", decimals: 2 },
    attack: { unit: "s", decimals: 3 },
    release: { unit: "s", decimals: 2 },
    reverb: { unit: "%", decimals: 0 },
    tempo: { unit: "BPM", decimals: 0 },
    transpose: { unit: "st", decimals: 0 },
    accdensity: { unit: "%", decimals: 0 },
    accoctave: { unit: "oct", decimals: 0 },
    accvelocity: { unit: "", decimals: 2 },
    accgate: { unit: "×", decimals: 2 },
    acchumanize: { unit: "%", decimals: 0 },
  },
};

export interface ValueParts {
  value: string;
  unit: string;
}

function trimZeros(text: string): string {
  return text.includes(".") ? text.replace(/\.?0+$/, "") : text;
}

export function formatParts(meta: ParamMeta, value: number, plugin = ""): ValueParts {
  if (meta.type === "bool") return { value: value > 0.5 ? "ON" : "OFF", unit: "" };
  if (meta.type === "choice") {
    return { value: meta.choices?.[Math.round(value)] ?? String(Math.round(value)), unit: "" };
  }

  if (plugin === "chop" && meta.id === "pan") {
    const amount = Math.round(Math.abs(value) * 100);
    if (amount < 1) return { value: "C", unit: "" };
    return { value: String(amount), unit: value < 0 ? "L" : "R" };
  }

  const hint = HINTS[plugin]?.[meta.id];
  const unit = hint?.unit ?? "";
  const step = meta.step > 0 ? meta.step : 0.01;

  let decimals = hint?.decimals;
  if (decimals === undefined) decimals = step >= 1 ? 0 : step >= 0.1 ? 1 : 2;

  if (unit === "s" && Math.abs(value) < 1 && value !== 0) {
    return { value: trimZeros((value * 1000).toFixed(value < 0.01 ? 1 : 0)), unit: "ms" };
  }
  if (unit === "Hz" && Math.abs(value) >= 1000) {
    return { value: trimZeros((value / 1000).toFixed(1)), unit: "kHz" };
  }

  const text = Math.abs(value) < 1e-9 ? "0" : value.toFixed(decimals);
  return { value: trimZeros(text), unit };
}

export function formatValue(meta: ParamMeta, value: number, plugin = ""): string {
  const { value: text, unit } = formatParts(meta, value, plugin);
  return unit ? `${text} ${unit}` : text;
}

/* ------------------------------------------------------------------ */

const PluginContext = createContext<string>("");

export function PluginProvider({ plugin, children }: { plugin: string; children: React.ReactNode }) {
  return <PluginContext.Provider value={plugin}>{children}</PluginContext.Provider>;
}

export function usePlugin(): string {
  return useContext(PluginContext);
}

export function useParams(state: PluginState) {
  return useMemo(
    () => Object.fromEntries(state.meta.map((m) => [m.id, m])) as Record<string, ParamMeta>,
    [state.meta],
  );
}

export function setValue(id: string, value: number): void {
  setParam(id, value);
}

const ARC_LENGTH = 2 * Math.PI * 31 * 0.75;

interface KnobProps {
  meta: ParamMeta;
  value: number;
  onSet(id: string, value: number): void;
}

export function Knob({ meta, value, onSet }: KnobProps) {
  const plugin = usePlugin();
  const drag = useRef<{ y: number; value: number } | null>(null);
  const [dragging, setDragging] = useState(false);

  const ratio = Math.max(0, Math.min(1, (value - meta.min) / (meta.max - meta.min || 1)));
  const angle = -135 + ratio * 270;
  const radians = (angle - 90) * (Math.PI / 180);
  const cx = 40;
  const cy = 40;
  const radius = 31;

  const round = (v: number) => {
    const step = meta.step > 0 ? meta.step : 0.001;
    return Math.max(meta.min, Math.min(meta.max, Math.round(v / step) * step));
  };
  const stepSize = meta.step > 0 ? meta.step : (meta.max - meta.min) / 100;

  const parts = formatParts(meta, value, plugin);
  const nudge = (delta: number) => onSet(meta.id, round(value + delta));

  return (
    <div className={"knob" + (dragging ? " dragging" : "")} title={`${meta.name} — drag or use arrow keys, hold Shift for fine, double-click to reset`}>
      <span className="knob-name">{meta.name}</span>
      <svg
        viewBox="0 0 80 80"
        tabIndex={0}
        role="slider"
        aria-label={meta.name}
        aria-valuemin={meta.min}
        aria-valuemax={meta.max}
        aria-valuenow={Number(value.toFixed(4))}
        aria-valuetext={formatValue(meta, value, plugin)}
        onKeyDown={(e) => {
          if (e.key === "ArrowUp" || e.key === "ArrowRight") { e.preventDefault(); nudge(stepSize); }
          else if (e.key === "ArrowDown" || e.key === "ArrowLeft") { e.preventDefault(); nudge(-stepSize); }
          else if (e.key === "PageUp") { e.preventDefault(); nudge(stepSize * 10); }
          else if (e.key === "PageDown") { e.preventDefault(); nudge(-stepSize * 10); }
          else if (e.key === "Home") { e.preventDefault(); onSet(meta.id, meta.min); }
          else if (e.key === "End") { e.preventDefault(); onSet(meta.id, meta.max); }
        }}
        onPointerDown={(e) => {
          e.currentTarget.setPointerCapture(e.pointerId);
          drag.current = { y: e.clientY, value };
          setDragging(true);
          beginGesture(meta.id);
        }}
        onPointerMove={(e) => {
          if (!drag.current) return;
          const span = (meta.max - meta.min) * (e.shiftKey ? 0.12 : 0.65);
          onSet(meta.id, round(drag.current.value + ((drag.current.y - e.clientY) / 160) * span));
        }}
        onPointerUp={(e) => {
          if (!drag.current) return;
          e.currentTarget.releasePointerCapture(e.pointerId);
          drag.current = null;
          setDragging(false);
          endGesture(meta.id);
        }}
        onPointerCancel={() => {
          if (!drag.current) return;
          drag.current = null;
          setDragging(false);
          endGesture(meta.id);
        }}
        onDoubleClick={() => onSet(meta.id, meta.def)}
      >
        {Array.from({ length: 11 }, (_, i) => {
          const tick = ((-135 + i * 27) - 90) * (Math.PI / 180);
          const lit = i / 10 <= ratio;
          return (
            <line
              key={i}
              x1={cx + Math.cos(tick) * 34}
              y1={cy + Math.sin(tick) * 34}
              x2={cx + Math.cos(tick) * 36}
              y2={cy + Math.sin(tick) * 36}
              className="knob-tick"
              opacity={lit ? 0.9 : 0.35}
            />
          );
        })}
        <circle cx={cx} cy={cy} r={radius} className="knob-track" />
        <circle
          cx={cx}
          cy={cy}
          r={radius}
          className="knob-arc"
          stroke="var(--accent)"
          strokeDasharray={`${ratio * ARC_LENGTH} 999`}
          transform={`rotate(135 ${cx} ${cy})`}
          opacity={ratio > 0.001 ? 1 : 0}
        />
        <circle cx={cx} cy={cy} r={24} className="knob-face" />
        <circle cx={cx} cy={cy} r={18.5} className="knob-inner" />
        <line
          x1={cx + Math.cos(radians) * 7}
          y1={cy + Math.sin(radians) * 7}
          x2={cx + Math.cos(radians) * 21}
          y2={cy + Math.sin(radians) * 21}
          className="knob-pointer"
          stroke="var(--accent)"
        />
        <circle cx={cx + Math.cos(radians) * 21} cy={cy + Math.sin(radians) * 21} r={1.6} className="knob-cap" />
      </svg>
      <span className="knob-value">
        {parts.value}
        {parts.unit && <em>{parts.unit}</em>}
      </span>
    </div>
  );
}

export function Toggle({ meta, value, onSet }: { meta: ParamMeta; value: number; onSet(id: string, value: number): void }) {
  const on = value > 0.5;
  return (
    <button
      type="button"
      className={"toggle" + (on ? " on" : "")}
      aria-pressed={on}
      onClick={() => onSet(meta.id, on ? 0 : 1)}
      title={meta.name}
    >
      <span className="toggle-led" />
      {meta.name}
    </button>
  );
}

export function Select({ meta, value, onSet }: { meta: ParamMeta; value: number; onSet(id: string, value: number): void }) {
  return (
    <label className="select-control">
      <span className="select-label">{meta.name}</span>
      <span className="select-wrap">
        <select value={Math.round(value)} onChange={(e) => onSet(meta.id, Number(e.target.value))}>
          {(meta.choices ?? []).map((choice, index) => (
            <option key={choice} value={index}>{choice}</option>
          ))}
        </select>
        <svg viewBox="0 0 10 10" aria-hidden="true">
          <path d="M2 3.6 5 6.6 8 3.6" fill="none" stroke="currentColor" strokeWidth="1.2" strokeLinecap="round" />
        </svg>
      </span>
    </label>
  );
}

export function Segmented({ meta, value, onSet }: { meta: ParamMeta; value: number; onSet(id: string, value: number): void }) {
  const current = Math.round(value);
  return (
    <div className="segmented" role="group" aria-label={meta.name}>
      {(meta.choices ?? []).map((choice, index) => (
        <button
          key={choice}
          type="button"
          className={index === current ? "on" : ""}
          aria-pressed={index === current}
          onClick={() => onSet(meta.id, index)}
        >
          {choice}
        </button>
      ))}
    </div>
  );
}

export function Param({ state, meta, label }: { state: PluginState; meta: ParamMeta; label?: string }) {
  const value = state.params[meta.id] ?? meta.def;
  const onSet = (id: string, v: number) => setParam(id, v);
  const display = label ? { ...meta, name: label } : meta;

  if (display.type === "bool") return <Toggle meta={display} value={value} onSet={onSet} />;
  if (display.type === "choice") return <Select meta={display} value={value} onSet={onSet} />;
  return <Knob meta={display} value={value} onSet={onSet} />;
}

export function ParamGrid({
  state,
  ids,
  columns = 3,
  labels,
  center = false,
}: {
  state: PluginState;
  ids: string[];
  columns?: number;
  labels?: Record<string, string>;
  center?: boolean;
}) {
  const meta = useParams(state);
  const remainder = ids.length % columns;
  const lastRowStart = remainder > 0 ? 1 + (columns - remainder) : 1;

  return (
    <div
      className={"param-grid" + (center ? " center" : "")}
      style={{ gridTemplateColumns: `repeat(${center ? columns * 2 : columns}, minmax(0, 1fr))` }}
    >
      {ids.map((id, index) => {
        const m = meta[id];
        if (!m) return null;
        const display = labels?.[id] ? { ...m, name: labels[id] } : m;
        const content = display.type === "float" ? (
          <Param state={state} meta={display} />
        ) : (
          <div className="non-knob">
            <Param state={state} meta={display} />
          </div>
        );
        if (!center) return <React.Fragment key={id}>{content}</React.Fragment>;
        return (
          <div
            className="param-cell"
            key={id}
            style={{
              gridColumn: remainder > 0 && index === ids.length - remainder
                ? `${lastRowStart} / span 2`
                : "span 2",
            }}
          >
            {content}
          </div>
        );
      })}
    </div>
  );
}

export function Panel({
  title,
  children,
  right,
  className = "",
}: {
  title?: string;
  children: React.ReactNode;
  right?: React.ReactNode;
  className?: string;
}) {
  return (
    <section className={"panel " + className}>
      {(title || right) && (
        <div className="panel-head">
          <h2>{title}</h2>
          {right}
        </div>
      )}
      {children}
    </section>
  );
}

export function AppShell({
  plugin,
  title,
  subtitle,
  accent = "#e2a45f",
  status,
  children,
}: {
  plugin: string;
  title: string;
  subtitle: string;
  accent?: string;
  status?: React.ReactNode;
  children: React.ReactNode;
}) {
  return (
    <div
      className="shell"
      data-plugin={plugin}
      style={{ "--accent": accent } as React.CSSProperties}
    >
      <header className="topbar">
        <div className="brand">
          <span className="brand-mark">CS</span>
          <div className="brand-text">
            <h1>{title}</h1>
            <p>{subtitle}</p>
          </div>
        </div>
        <div className="top-right">{status}</div>
      </header>
      <main className="main">{children}</main>
    </div>
  );
}

export function Badge({ children, tone = "teal" }: { children: React.ReactNode; tone?: string }) {
  return <span className={`badge ${tone}`}>{children}</span>;
}
