import { useEffect, useMemo, useRef, useState } from "react";
import type { ModConfig, PatchLibrary, SynthOperator, SynthState } from "../types";
import { MOD_SOURCES, modSourceLabel } from "../types";
import { backend } from "../lib/bridge";
import { Knob } from "../console-ui/Knob";
import { Slider } from "../console-ui/Slider";
import { toNorm, toValue, type ParamSpec } from "../console-ui/param";
import { Meter } from "../console-ui/Meter";
import { Scope } from "../console-ui/Scope";
import { Group, Key, Module, Seg, Face } from "../console-ui/Surface";
import { system, type KnobSize } from "../console-ui/tokens";
import { Row } from "../console-ui/panels/controls";
import {
  adsrRenderer,
  filterRenderer,
  lfoRenderer,
  scopeRenderer,
  type LfoShape,
} from "../console-ui/renderers";

/**
 * Phase 1 synth increment: the CS-6 FM + Analog editors rebuilt from Console
 * primitives. Same props contract as SynthPanel, same bridge calls, no new
 * native functions. Raw native units are kept (0..99 rates, 0..127 cutoff
 * ...), so sounds are untouched — only the controls move.
 *
 * Function preserved from SynthPanel: engine switch, patch name, out meter,
 * patch browser (load/audition/rescan), undo/redo/init/load/save, per-operator
 * editors, algorithm select, FM + analog LFO and pitch/filter/amp envelopes,
 * and the full mod matrix (sources, macros, matrix LFOs/envs, slot add with
 * amount, slot remove).
 */

export interface SynthViewProps {
  state: SynthState | null;
  error?: string | null;
  onChange: (path: string, value: number | string) => void;
  onLoad: () => void;
  onSave: () => void;
  onInit: () => void;
  onUndo: () => void;
  onRedo: () => void;
  onError: (message: string | null) => void;
}

const clamp = (v: number, lo: number, hi: number): number => Math.min(hi, Math.max(lo, v));
/** Native int range <-> normalised knob position. */
const nrm = (v: number, min: number, max: number): number => clamp((v - min) / (max - min), 0, 1);
const den = (n: number, min: number, max: number): number => Math.round(n * (max - min) + min);

function IK({
  label,
  path,
  value,
  min,
  max,
  size = "m",
  onChange,
  hint,
}: {
  label: string;
  path: string;
  value: number;
  min: number;
  max: number;
  size?: KnobSize;
  onChange: (path: string, value: number) => void;
  hint?: string;
}) {
  return (
    <span title={hint ?? label} style={{ display: "inline-flex" }}>
      <Knob
        label={label}
        value={nrm(value, min, max)}
        defaultValue={nrm(min, min, max)}
        onChange={(v) => onChange(path, den(v, min, max))}
        spec={{ min, max }}
        size={size}
      />
    </span>
  );
}

// Matrix LFO rate in real Hz on a log taper (0.01..40 Hz, what the engine
// accepts). The old slider was fed Hz on a centi-Hz range and read 100x off.
const LFO_RATE_SPEC = { min: 0.01, max: 40, unit: "rate", curve: "log" } as const satisfies ParamSpec;

function ISlider({
  label,
  path,
  value,
  min,
  max,
  width = 170,
  onChange,
  hint,
}: {
  label: string;
  path: string;
  value: number;
  min: number;
  max: number;
  width?: number;
  onChange: (path: string, value: number) => void;
  hint?: string;
}) {
  return (
    <span title={hint ?? label} style={{ display: "inline-flex" }}>
      <Slider
        label={label}
        value={nrm(value, min, max)}
        defaultValue={nrm(min, min, max)}
        onChange={(v) => onChange(path, den(v, min, max))}
        spec={{ min, max }}
        width={width}
      />
    </span>
  );
}

function Cycle({
  label,
  value,
  options,
  onPick,
}: {
  label: string;
  value: number;
  options: readonly string[];
  onPick: (index: number) => void;
}) {
  const cur = options[value] ?? "";
  return (
    <button
      type="button"
      className="cs-lcd"
      onClick={() => onPick((value + 1) % options.length)}
      aria-label={`${label}: ${cur}. Activate for next option of ${options.join(", ")}`}
      title={label}
      style={{ alignSelf: "stretch", minHeight: 32, fontSize: 12, cursor: "pointer", justifyContent: "center" }}
    >
      {cur} ⇅
    </button>
  );
}

/** 64 samples along the FM 4-rate/4-level envelope (higher rate = shorter). */
function fmEnvSamples(op: SynthOperator): number[] {
  const rates = [op.rate1, op.rate2, op.rate3, op.rate4];
  const levels = [op.level1, op.level2, op.level3, op.level4].map((l) => clamp(l, 0, 99) / 99);
  const weights = rates.map((r) => 100 - r + 4);
  const total = weights.reduce((a, b) => a + b, 0) || 1;
  const pts: [number, number][] = [[0, 0]];
  let x = 0;
  for (let i = 0; i < 4; i += 1) {
    x += weights[i] / total;
    pts.push([x, levels[i]]);
  }
  pts.push([1, 0]);
  const out: number[] = [];
  for (let i = 0; i < 64; i += 1) {
    const u = i / 63;
    let k = 0;
    while (k < pts.length - 2 && pts[k + 1][0] < u) k += 1;
    const [x0, y0] = pts[k];
    const [x1, y1] = pts[k + 1];
    out.push(x1 > x0 ? y0 + ((y1 - y0) * (u - x0)) / (x1 - x0) : y1);
  }
  return out;
}

const FM_LFO_SHAPES: LfoShape[] = ["sin", "tri", "saw", "saw", "sqr", "rnd"];
const ANALOG_LFO_SHAPES: LfoShape[] = ["sin", "tri", "saw", "sqr"];
const FM_WAVES = ["Sine", "Saw", "Square", "Resonant"];
const ANALOG_WAVES = ["Saw", "Square", "Pulse", "Triangle", "Sine", "Noise"];
const ANALOG_LFO_WAVES = ["Sine", "Triangle", "Saw", "Square"];

const DEST_OPTIONS: { id: number; label: string }[] = [
  { id: 1, label: "Pitch" },
  { id: 2, label: "Amp" },
  { id: 15, label: "Cutoff" },
  { id: 16, label: "Resonance" },
  { id: 17, label: "PWM" },
  ...[0, 1, 2, 3, 4, 5].flatMap((op) => [
    { id: 3 + op, label: `OP${op + 1} level` },
    { id: 9 + op, label: `OP${op + 1} ratio` },
  ]),
];
const destLabel = (id: number): string => DEST_OPTIONS.find((d) => d.id === id)?.label ?? `Dest ${id}`;
/** Arming options exclude "None" (id 0): a slot must have a real source. */
const ADD_SOURCES = MOD_SOURCES.filter((s) => s.id !== 0);

const DEFAULT_MOD: ModConfig = {
  macros: [0, 0, 0, 0],
  lfos: [
    { wave: 0, rateHz: 4, depth: 1, delay: 0, fade: 0, sync: false },
    { wave: 0, rateHz: 4, depth: 1, delay: 0, fade: 0, sync: false },
  ],
  envs: [
    { attack: 0.01, decay: 0.2, sustain: 0.7, release: 0.3 },
    { attack: 0.01, decay: 0.2, sustain: 0.7, release: 0.3 },
  ],
  slots: [],
};

export function SynthView({ state, error, onChange, onLoad, onSave, onInit, onUndo, onRedo, onError }: SynthViewProps) {
  const [selectedOp, setSelectedOp] = useState(0);
  const [nameDraft, setNameDraft] = useState("");
  const [library, setLibrary] = useState<PatchLibrary | null>(null);
  const [browserOpen, setBrowserOpen] = useState(false);
  const [armedSource, setArmedSource] = useState<number | null>(null);
  const [addSource, setAddSource] = useState(0);
  const [addDest, setAddDest] = useState(1);
  const meterRef = useRef(0);

  useEffect(() => {
    if (!backend.embedded) return;
    const t = state?.trackIndex ?? 0;
    const id = window.setInterval(() => {
      backend.getSynthMeter(t).then((v) => {
        meterRef.current = v;
      }).catch(() => {});
    }, 100);
    return () => window.clearInterval(id);
  }, [state?.trackIndex]);

  useEffect(() => {
    setNameDraft(state?.name ?? "");
  }, [state?.name]);

  useEffect(() => {
    if (!backend.embedded) return;
    backend
      .getPatchLibrary()
      .then(setLibrary)
      .catch(() => onError("Could not read the patch library."));
  }, [onError]);

  const modConfig: ModConfig = state?.modConfig ?? DEFAULT_MOD;
  const track = state?.trackIndex ?? 0;
  const failBackend = (promise: Promise<unknown>): void => {
    promise.catch(() => onError("That synth action failed."));
  };
  const commitMod = (next: ModConfig) => {
    if (backend.embedded) failBackend(backend.setSynthModConfig(track, next));
  };
  const assignMod = (dest: number, source: number) => {
    if (source <= 0) {
      onError("Pick a modulation source first.");
      return;
    }
    if (!modConfig.slots.some((s) => s.dest === dest && s.source === source)) {
      commitMod({ ...modConfig, slots: [...modConfig.slots, { source, dest, amount: 0.25 }] });
    }
    setArmedSource(null);
  };

  const op = state?.operators[selectedOp] ?? state?.operators[0];
  const isAnalog = state?.engine === 1;
  const envSamples = useMemo(() => (op && !isAnalog ? fmEnvSamples(op) : []), [op, isAnalog]);

  if (!state) {
    return (
      <div className="flex flex-1 items-center justify-center text-sm" style={{ color: "#8f8c85" }}>
        Loading synth...
      </div>
    );
  }

  const screen = isAnalog ? (
    <div style={{ display: "flex", gap: 8, width: "100%", height: "100%", alignItems: "center", justifyContent: "center" }}>
      <Scope renderer={filterRenderer} params={{ fc: nrm(state.analog.cutoff, 0, 127), q: 0.5 + nrm(state.analog.resonance, 0, 127) * 7 }} width={620} height={290} label={`Filter curve, cutoff ${state.analog.cutoff}`} />
      <Scope renderer={adsrRenderer} params={{ a: nrm(state.analog.aAttack, 0, 99), d: nrm(state.analog.aDecay, 0, 99), s: nrm(state.analog.aSustain, 0, 99), r: nrm(state.analog.aRelease, 0, 99) }} width={620} height={290} label="Amplitude envelope" />
    </div>
  ) : (
    <div style={{ display: "flex", gap: 8, width: "100%", height: "100%", alignItems: "center", justifyContent: "center" }}>
      <Scope renderer={scopeRenderer} params={{}} width={620} height={290} label={`Operator ${selectedOp + 1} envelope`} getFrame={() => ({ samples: envSamples })} />
      <Scope renderer={lfoRenderer} params={{ shape: FM_LFO_SHAPES[state.lfo.wave] ?? "sin" }} width={620} height={290} label="LFO shape" />
    </div>
  );

  return (
    <div className="flex min-h-0 flex-1 flex-col gap-3 overflow-y-auto">
      <Face>
        <div style={{ display: "flex", flexDirection: "column", gap: 12, padding: 16 }}>
          <header style={{ display: "flex", alignItems: "center", gap: 12, flexWrap: "wrap" }}>
            <div style={{ display: "flex", flexDirection: "column", gap: 1 }}>
              <div style={{ display: "flex", alignItems: "baseline", gap: 10 }}>
                <h1 className="cs-wordmark" style={{ margin: 0 }}>SYNTH</h1>
                <span className="cs-readout" style={{ fontSize: 12 }}>{isAnalog ? "ANALOG · 3 OSC" : "CS-6 FM · 6 OP"}</span>
              </div>
              <span className="cs-sub">{isAnalog ? "Subtractive voice" : "Six-operator FM voice"}</span>
            </div>
            <div style={{ flexGrow: 1 }} />
            <Seg
              label="Synth engine"
              value={isAnalog ? "analog" : "fm"}
              onChange={(id) => onChange("engine", id === "analog" ? 1 : 0)}
              options={[
                { id: "fm", label: "CS-6 FM" },
                { id: "analog", label: "Analog" },
              ]}
            />
            <input
              value={nameDraft}
              maxLength={10}
              onChange={(e) => setNameDraft(e.target.value.toUpperCase())}
              onBlur={() => onChange("name", nameDraft)}
              onKeyDown={(e) => {
                if (e.key === "Enter") onChange("name", nameDraft);
              }}
              aria-label="Patch name"
              className="cs-lcd"
              style={{ height: 40, width: 150, fontSize: 15, letterSpacing: ".2em", textTransform: "uppercase", outline: "none" }}
            />
            <Meter read={() => meterRef.current} segments={12} thickness={10} label="Synth output level" />
            <Key onClick={() => setBrowserOpen((v) => !v)} style={{ minHeight: 40 }}>Browse</Key>
            <Key onClick={onUndo} style={{ minHeight: 40 }} disabled={!state.canUndo}>Undo</Key>
            <Key onClick={onRedo} style={{ minHeight: 40 }} disabled={!state.canRedo}>Redo</Key>
            <Key onClick={onInit} style={{ minHeight: 40 }}>Init</Key>
            <Key onClick={onLoad} style={{ minHeight: 40 }}>Load</Key>
            <Key onClick={onSave} style={{ minHeight: 40 }}>Save</Key>
          </header>
          <div style={{ position: "relative", height: 300, flexShrink: 0 }}>{screen}</div>
        </div>
      </Face>
      <div style={{ display: "flex", flexDirection: "column", gap: 10, padding: "0 2px" }}>
        {error ? (
          <div role="alert" className="cs-lcd" style={{ minHeight: 38, fontSize: 12, color: "#ff5a4a" }}>{error}</div>
        ) : null}
        {state.hasInstrument ? (
          <div className="cs-lcd" style={{ minHeight: 38, fontSize: 12 }}>
            Track {state.trackIndex + 1} has a VST instrument loaded, which overrides the internal synth.
          </div>
        ) : null}

        {browserOpen ? (
          <Module title="Patch library" chip={system.source} headerExtra={<Key onClick={() => setBrowserOpen(false)} >Close</Key>}>
            <div style={{ display: "flex", flexDirection: "column", gap: 4, maxHeight: 220, overflowY: "auto", padding: 12 }}>
              {(library?.patches ?? []).map((p) => (
                <div key={p.index} style={{ display: "flex", alignItems: "center", gap: 8 }}>
                  <span className="cs-readout" style={{ flexGrow: 1, fontSize: 12 }}>{p.name} <span style={{ opacity: 0.55 }}>{p.category}</span></span>
                  <Key onClick={() => backend.embedded && failBackend(backend.loadLibraryPatch(track, p.index).then((n) => onError(n.error ?? null)))} >Load</Key>
                  <Key onClick={() => backend.embedded && failBackend(backend.auditionLibraryPatch(track, p.index))} >Play</Key>
                </div>
              ))}
              {(library?.patches.length ?? 0) === 0 ? <span className="cs-readout" style={{ fontSize: 12 }}>No patches found.</span> : null}
              <Key onClick={() => backend.embedded && failBackend(backend.rescanPatchLibrary().then((n) => { setLibrary(n); onError(null); }))} style={{ minHeight: 36, alignSelf: "flex-start" }}>Rescan</Key>
            </div>
          </Module>
        ) : null}

        {!isAnalog && op ? (
          <>
            <Module title={`Operator ${selectedOp + 1} · ${op.carrier ? "Carrier" : "Modulator"}`} chip={system.filter}
              headerExtra={
                <div style={{ display: "flex", gap: 4 }}>
                  {state.operators.map((o) => (
                    <Key key={o.index} pressed={o.index === selectedOp} onClick={() => setSelectedOp(o.index)} label={`Operator ${o.index + 1}${o.carrier ? ", carrier" : ", modulator"}`} style={{ minWidth: 44 }}>
                      OP{o.index + 1}
                    </Key>
                  ))}
                </div>
              }>
              <div style={{ display: "flex", gap: 16, padding: 12, flexWrap: "wrap" }}>
                <Group title="Envelope" chip={system.env}>
                  <Row>
                    <ISlider label="Rate 1" path={`op${op.index}.rate1`} value={op.rate1} min={0} max={99} onChange={onChange} hint="Operator envelope speed, stage 1 (higher = faster)." />
                    <ISlider label="Rate 2" path={`op${op.index}.rate2`} value={op.rate2} min={0} max={99} onChange={onChange} />
                  </Row>
                  <Row>
                    <ISlider label="Rate 3" path={`op${op.index}.rate3`} value={op.rate3} min={0} max={99} onChange={onChange} hint="Operator envelope speed, stage 3 (sustain)." />
                    <ISlider label="Rate 4" path={`op${op.index}.rate4`} value={op.rate4} min={0} max={99} onChange={onChange} hint="Operator envelope speed, stage 4 (release)." />
                  </Row>
                  <Row>
                    <ISlider label="Level 1" path={`op${op.index}.level1`} value={op.level1} min={0} max={99} onChange={onChange} />
                    <ISlider label="Level 2" path={`op${op.index}.level2`} value={op.level2} min={0} max={99} onChange={onChange} />
                  </Row>
                  <Row>
                    <ISlider label="Level 3" path={`op${op.index}.level3`} value={op.level3} min={0} max={99} onChange={onChange} hint="Operator envelope output level, stage 3 (sustain)." />
                    <ISlider label="Level 4" path={`op${op.index}.level4`} value={op.level4} min={0} max={99} onChange={onChange} hint="Operator envelope output level, stage 4 (release)." />
                  </Row>
                </Group>
                <Group title="Oscillator" chip={system.source}>
                  <Row>
                    <IK label="Output" path={`op${op.index}.outputLevel`} value={op.outputLevel} min={0} max={99} size="l" onChange={onChange} />
                    <IK label="Coarse" path={`op${op.index}.coarse`} value={op.coarse} min={0} max={31} onChange={onChange} hint="Frequency ratio, whole-number part (F-number)." />
                    <IK label="Fine" path={`op${op.index}.fine`} value={op.fine} min={0} max={99} size="m" onChange={onChange} hint="Frequency ratio, fractional part." />
                    <IK label="Detune" path={`op${op.index}.detune`} value={op.detune} min={0} max={14} size="m" onChange={onChange} />
                  </Row>
                  <Row>
                    <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Wave</span><Cycle label="Operator wave" value={op.wave} options={FM_WAVES} onPick={(i) => onChange(`op${op.index}.wave`, i)} /></div>
                    <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Mode</span><Cycle label="Oscillator mode" value={op.oscMode} options={["Ratio", "Fixed"]} onPick={(i) => onChange(`op${op.index}.oscMode`, i)} /></div>
                  </Row>
                  <Row>
                    <IK label="Amp mod" path={`op${op.index}.ampModSens`} value={op.ampModSens} min={0} max={3} size="m" onChange={onChange} hint="How strongly the amplitude envelope follows the operator." />
                    <IK label="Vel sens" path={`op${op.index}.keyVelSens`} value={op.keyVelSens} min={0} max={7} size="m" onChange={onChange} />
                    <IK label="Rate scale" path={`op${op.index}.rateScale`} value={op.rateScale} min={0} max={7} size="m" onChange={onChange} hint="How much the envelope speeds up at higher notes." />
                  </Row>
                </Group>
                <Group title="Scaling" chip={system.mod}>
                  <Row>
                    <IK label="Break" path={`op${op.index}.breakPoint`} value={op.breakPoint} min={0} max={99} size="m" onChange={onChange} hint="Keyboard point where level scaling changes direction." />
                    <IK label="Left" path={`op${op.index}.leftDepth`} value={op.leftDepth} min={0} max={99} size="m" onChange={onChange} />
                    <IK label="Right" path={`op${op.index}.rightDepth`} value={op.rightDepth} min={0} max={99} size="m" onChange={onChange} />
                  </Row>
                  <Row>
                    <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Left curve</span><Cycle label="Left curve" value={op.leftCurve} options={["−lin", "−exp", "+exp", "+lin"]} onPick={(i) => onChange(`op${op.index}.leftCurve`, i)} /></div>
                    <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Right curve</span><Cycle label="Right curve" value={op.rightCurve} options={["−lin", "−exp", "+exp", "+lin"]} onPick={(i) => onChange(`op${op.index}.rightCurve`, i)} /></div>
                  </Row>
                </Group>
              </div>
            </Module>

            <Module title="Global · LFO · Pitch env" chip={system.dynamics}>
              <div style={{ display: "flex", gap: 16, padding: 12, flexWrap: "wrap" }}>
                <Group title="Voice" chip={system.source}>
                  <Row>
                    <div style={{ display: "flex", flexDirection: "column", gap: 4 }}>
                      <span className="cs-sub">Algorithm {state.algorithm + 1} / 16</span>
                      <div style={{ display: "flex", gap: 4 }}>
                        <Key onClick={() => onChange("algorithm", (state.algorithm + 15) % 16)} label="Previous algorithm" style={{ minHeight: 36, minWidth: 44 }}>‹</Key>
                        <Key onClick={() => onChange("algorithm", (state.algorithm + 1) % 16)} label="Next algorithm" style={{ minHeight: 36, minWidth: 44 }}>›</Key>
                      </div>
                    </div>
                    <IK label="Feedback" path="feedback" value={state.feedback} min={0} max={7} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Transpose" path="transpose" value={state.transpose} min={0} max={48} size="m" onChange={(p, v) => onChange(p, v)} hint="Pitch offset in semitones." />
                    <IK label="Pitch mod" path="pitchModSens" value={state.pitchModSens} min={0} max={7} size="m" onChange={(p, v) => onChange(p, v)} />
                  </Row>
                </Group>
                <Group title="LFO" chip={system.mod}>
                  <Row>
                    <IK label="Speed" path="lfo.speed" value={state.lfo.speed} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Delay" path="lfo.delay" value={state.lfo.delay} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="Time before the LFO starts." />
                    <IK label="P depth" path="lfo.pitchDepth" value={state.lfo.pitchDepth} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="How much the LFO bends pitch." />
                    <IK label="A depth" path="lfo.ampDepth" value={state.lfo.ampDepth} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="How much the LFO modulates volume." />
                  </Row>
                  <Row>
                    <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Wave</span><Cycle label="LFO wave" value={state.lfo.wave} options={["Sine", "Triangle", "Saw down", "Saw up", "Square", "S&H"]} onPick={(i) => onChange("lfo.wave", i)} /></div>
                    <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Sync</span><Cycle label="LFO sync" value={state.lfo.sync} options={["Free", "Note"]} onPick={(i) => onChange("lfo.sync", i)} /></div>
                  </Row>
                </Group>
                <Group title="Pitch env" chip={system.env}>
                  <Row>
                    <ISlider label="Rate 1" path="pitchEnv.rate1" value={state.pitchEnv.rate1} min={0} max={99} onChange={onChange} />
                    <ISlider label="Level 1" path="pitchEnv.level1" value={state.pitchEnv.level1} min={0} max={99} onChange={onChange} />
                  </Row>
                  <Row>
                    <ISlider label="Rate 2" path="pitchEnv.rate2" value={state.pitchEnv.rate2} min={0} max={99} onChange={onChange} />
                    <ISlider label="Level 2" path="pitchEnv.level2" value={state.pitchEnv.level2} min={0} max={99} onChange={onChange} />
                  </Row>
                  <Row>
                    <ISlider label="Rate 3" path="pitchEnv.rate3" value={state.pitchEnv.rate3} min={0} max={99} onChange={onChange} />
                    <ISlider label="Level 3" path="pitchEnv.level3" value={state.pitchEnv.level3} min={0} max={99} onChange={onChange} />
                  </Row>
                  <Row>
                    <ISlider label="Rate 4" path="pitchEnv.rate4" value={state.pitchEnv.rate4} min={0} max={99} onChange={onChange} />
                    <ISlider label="Level 4" path="pitchEnv.level4" value={state.pitchEnv.level4} min={0} max={99} onChange={onChange} />
                  </Row>
                </Group>
              </div>
            </Module>
          </>
        ) : null}

        {isAnalog ? (
          <>
            <Module title="Oscillators" chip={system.source}>
              <div style={{ display: "flex", gap: 16, padding: 12, flexWrap: "wrap" }}>
                {([1, 2, 3] as const).map((n) => {
                  const wave = state.analog[n === 1 ? "osc1Wave" : n === 2 ? "osc2Wave" : "osc3Wave"];
                  const level = state.analog[n === 1 ? "osc1Level" : n === 2 ? "osc2Level" : "osc3Level"];
                  const detune =
                    n === 1 ? null : n === 2 ? { path: "analog.osc2Detune", value: state.analog.osc2Detune } : { path: "analog.osc3Detune", value: state.analog.osc3Detune };
                  return (
                    <Group key={n} title={`Osc ${n}`} chip={system.source}>
                      <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Wave</span><Cycle label={`Oscillator ${n} wave`} value={wave} options={ANALOG_WAVES} onPick={(i) => onChange(`analog.osc${n}Wave`, i)} /></div>
                      <Row>
                        <IK label="Level" path={`analog.osc${n}Level`} value={level} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                        {detune ? <IK label="Detune" path={detune.path} value={detune.value} min={0} max={100} size="m" onChange={(p, v) => onChange(p, v)} /> : null}
                      </Row>
                    </Group>
                  );
                })}
                <Group title="Mix" chip={system.out}>
                  <Row>
                    <IK label="Pulse W" path="analog.pulseWidth" value={state.analog.pulseWidth} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="PWM" path="analog.pwmDepth" value={state.analog.pwmDepth} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="Pulse-width modulation depth." />
                    <IK label="Sub" path="analog.subLevel" value={state.analog.subLevel} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Noise" path="analog.noiseLevel" value={state.analog.noiseLevel} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                  </Row>
                  <div style={{ display: "flex", flexDirection: "column", gap: 4, marginTop: 8 }}><span className="cs-sub">Model</span><Seg label="Analog model" value={state.analog.model === 1 ? "moog" : "juno"} onChange={(id) => onChange("analog.model", id === "moog" ? 1 : 0)} options={[{ id: "juno", label: "Juno" }, { id: "moog", label: "Moog" }]} /></div>
                </Group>
              </div>
            </Module>

            <Module title="Filter · Amp · LFO" chip={system.filter}>
              <div style={{ display: "flex", gap: 16, padding: 12, flexWrap: "wrap" }}>
                <Group title="Filter" chip={system.filter}>
                  <Row>
                    <IK label="Cutoff" path="analog.cutoff" value={state.analog.cutoff} min={0} max={127} size="l" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Reso" path="analog.resonance" value={state.analog.resonance} min={0} max={127} onChange={(p, v) => onChange(p, v)} />
                    <IK label="Env amt" path="analog.filterEnvAmount" value={state.analog.filterEnvAmount} min={0} max={199} size="m" onChange={(p, v) => onChange(p, v)} hint="How much the filter envelope opens the cutoff." />
                    <IK label="Key trk" path="analog.filterKeyTrack" value={state.analog.filterKeyTrack} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="How much the cutoff follows the played note." />
                  </Row>
                  <Row>
                    <ISlider label="F attack" path="analog.fAttack" value={state.analog.fAttack} min={0} max={99} onChange={onChange} />
                    <ISlider label="F decay" path="analog.fDecay" value={state.analog.fDecay} min={0} max={99} onChange={onChange} />
                  </Row>
                  <Row>
                    <ISlider label="F sustain" path="analog.fSustain" value={state.analog.fSustain} min={0} max={99} onChange={onChange} />
                    <ISlider label="F release" path="analog.fRelease" value={state.analog.fRelease} min={0} max={99} onChange={onChange} />
                  </Row>
                </Group>
                <Group title="Amp" chip={system.env}>
                  <Row>
                    <ISlider label="Attack" path="analog.aAttack" value={state.analog.aAttack} min={0} max={99} onChange={onChange} />
                    <ISlider label="Decay" path="analog.aDecay" value={state.analog.aDecay} min={0} max={99} onChange={onChange} />
                  </Row>
                  <Row>
                    <ISlider label="Sustain" path="analog.aSustain" value={state.analog.aSustain} min={0} max={99} onChange={onChange} />
                    <ISlider label="Release" path="analog.aRelease" value={state.analog.aRelease} min={0} max={99} onChange={onChange} />
                  </Row>
                  <Row>
                    <IK label="Drive" path="analog.drive" value={state.analog.drive} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Chorus" path="analog.chorus" value={state.analog.chorus} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Glide" path="analog.glide" value={state.analog.glide} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Volume" path="analog.volume" value={state.analog.volume} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                  </Row>
                </Group>
                <Group title="LFO" chip={system.mod}>
                  <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Wave</span><Cycle label="Analog LFO wave" value={state.analog.lfoWave} options={ANALOG_LFO_WAVES} onPick={(i) => onChange("analog.lfoWave", i)} /></div>
                  <Row>
                    <IK label="Rate" path="analog.lfoRate" value={state.analog.lfoRate} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Pitch" path="analog.lfoPitch" value={state.analog.lfoPitch} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Filter" path="analog.lfoFilter" value={state.analog.lfoFilter} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                    <IK label="Amp" path="analog.lfoAmp" value={state.analog.lfoAmp} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} />
                  </Row>
                  <div style={{ marginTop: 4 }}><Scope renderer={lfoRenderer} params={{ shape: ANALOG_LFO_SHAPES[state.analog.lfoWave] ?? "sin" }} width={300} height={120} label="Analog LFO shape" /></div>
                </Group>
              </div>
            </Module>
          </>
        ) : null}

        <Module title="Voice · Unison · Output" chip={system.out}>
          <div style={{ display: "flex", gap: 16, padding: 12, flexWrap: "wrap" }}>
            <Group title="Unison" chip={system.source}>
              <Row>
                <IK label="Voices" path="unison" value={state.unison ?? 1} min={1} max={4} size="m" onChange={(p, v) => onChange(p, v)} hint="Stacked voices per key (uses that many of the 32-voice pool)." />
                <IK label="Detune" path="unisonDetune" value={state.unisonDetune ?? 20} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="Stack detune, up to ±50 cents at the outer voices." />
                <IK label="Spread" path="spread" value={state.spread ?? 0} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="Stereo width: spreads the stack, or pans by key with one voice." />
              </Row>
            </Group>
            <Group title="Output" chip={system.out}>
              <Row>
                <IK label="Trim" path="volume" value={state.volume ?? 80} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="Patch level: 80 = 0 dB, 0.4 dB per step." />
                {!isAnalog ? (
                  <IK label="Glide" path="glide" value={state.glide ?? 0} min={0} max={99} size="m" onChange={(p, v) => onChange(p, v)} hint="Portamento time from the nearest recent note; 0 = off." />
                ) : null}
              </Row>
            </Group>
          </div>
        </Module>

        <Module title="Modulation" chip={system.mod}
          headerExtra={armedSource !== null ? <Key onClick={() => setArmedSource(null)} >Armed: {modSourceLabel(armedSource)} (cancel)</Key> : undefined}>
          <div style={{ display: "flex", gap: 16, padding: 12, flexWrap: "wrap" }}>
            <Group title="Sources" chip={system.mod}>
              <div style={{ display: "flex", flexWrap: "wrap", gap: 4, maxWidth: 300 }}>
                {MOD_SOURCES.filter((s) => s.id !== 0).map((s) => (
                  <Key key={s.id} pressed={armedSource === s.id} onClick={() => setArmedSource(armedSource === s.id ? null : s.id)} label={`Arm ${s.label} as modulation source`} style={{ minHeight: 34 }}>{s.label}</Key>
                ))}
              </div>
              <div style={{ display: "flex", gap: 8, marginTop: 8 }}>
                {[0, 1, 2, 3].map((i) => (
                  <ISlider key={i} label={`M${i + 1}`} path={`macro${i}`} value={Math.round((modConfig.macros[i] ?? 0) * 100)} min={0} max={100} width={120}
                    onChange={(_p, v) => commitMod({ ...modConfig, macros: modConfig.macros.map((m, k) => (k === i ? v / 100 : m)) })} />
                ))}
              </div>
            </Group>
            <Group title="Slots" chip={system.dynamics}>
              <div style={{ display: "flex", flexDirection: "column", gap: 4, minWidth: 320 }}>
                {modConfig.slots.map((s, i) => (
                  <div key={i} style={{ display: "flex", alignItems: "center", gap: 8 }}>
                    <span className="cs-readout" style={{ fontSize: 11, minWidth: 170 }}>{modSourceLabel(s.source)} → {destLabel(s.dest)}</span>
                    <Slider label={`Slot ${i + 1} amount`} value={(s.amount + 1) / 2} defaultValue={0.625} onChange={(v) => commitMod({ ...modConfig, slots: modConfig.slots.map((x, k) => (k === i ? { ...x, amount: v * 2 - 1 } : x)) })} spec={{ min: -1, max: 1 }} width={140} />
                    <Key onClick={() => commitMod({ ...modConfig, slots: modConfig.slots.filter((_, k) => k !== i) })} label={`Remove ${modSourceLabel(s.source)} to ${destLabel(s.dest)}`} >✕</Key>
                  </div>
                ))}
                {modConfig.slots.length === 0 ? <span className="cs-readout" style={{ fontSize: 11 }}>No routings. Arm a source, or add one below.</span> : null}
                <div style={{ display: "flex", gap: 4, marginTop: 4 }}>
                  <Cycle label="Source to add" value={addSource} options={ADD_SOURCES.map((s) => s.label)} onPick={setAddSource} />
                  <Cycle label="Destination to add" value={Math.max(0, DEST_OPTIONS.findIndex((d) => d.id === addDest))} options={DEST_OPTIONS.map((d) => d.label)} onPick={(i) => setAddDest(DEST_OPTIONS[i].id)} />
                  <Key onClick={() => assignMod(addDest, ADD_SOURCES[addSource]?.id ?? 0)} >Add</Key>
                  {armedSource !== null ? <Key onClick={() => assignMod(addDest, armedSource)} >Arm → dest</Key> : null}
                </div>
              </div>
            </Group>
            {modConfig.lfos.map((lfo, i) => (
              <Group key={i} title={`Matrix LFO ${i + 1}`} chip={system.mod}>
                <div style={{ display: "flex", flexDirection: "column", gap: 4 }}><span className="cs-sub">Wave</span><Cycle label={`Matrix LFO ${i + 1} wave`} value={lfo.wave} options={["Sine", "Tri", "Saw Dn", "Saw Up", "Square", "S&H"]} onPick={(w) => commitMod({ ...modConfig, lfos: modConfig.lfos.map((l, k) => (k === i ? { ...l, wave: w } : l)) })} /></div>
                <Slider label="Rate" width={150}
                  value={toNorm(clamp(lfo.rateHz, 0.01, 40), LFO_RATE_SPEC)} defaultValue={toNorm(1, LFO_RATE_SPEC)} spec={LFO_RATE_SPEC}
                  onChange={(v) => commitMod({ ...modConfig, lfos: modConfig.lfos.map((l, k) => (k === i ? { ...l, rateHz: Math.round(toValue(v, LFO_RATE_SPEC) * 100) / 100 } : l)) })} />
                <ISlider label="Depth" path={`mlfod${i}`} value={Math.round(lfo.depth * 100)} min={0} max={100} width={150}
                  onChange={(_p, v) => commitMod({ ...modConfig, lfos: modConfig.lfos.map((l, k) => (k === i ? { ...l, depth: v / 100 } : l)) })} />
                <ISlider label="Delay" path={`mlfodelay${i}`} value={Math.round(lfo.delay * 100)} min={0} max={200} width={150}
                  onChange={(_p, v) => commitMod({ ...modConfig, lfos: modConfig.lfos.map((l, k) => (k === i ? { ...l, delay: v / 100 } : l)) })} />
                <ISlider label="Fade" path={`mlfofade${i}`} value={Math.round(lfo.fade * 100)} min={0} max={400} width={150}
                  onChange={(_p, v) => commitMod({ ...modConfig, lfos: modConfig.lfos.map((l, k) => (k === i ? { ...l, fade: v / 100 } : l)) })} />
                <Key pressed={lfo.sync} onClick={() => commitMod({ ...modConfig, lfos: modConfig.lfos.map((l, k) => (k === i ? { ...l, sync: !l.sync } : l)) })} >Sync on note</Key>
              </Group>
            ))}
            {modConfig.envs.map((env, i) => (
              <Group key={i} title={`Matrix Env ${i + 1}`} chip={system.env}>
                <ISlider label="Atk" path={`menva${i}`} value={Math.round(clamp(env.attack, 0.001, 4) * 1000)} min={1} max={4000} width={150}
                  onChange={(_p, v) => commitMod({ ...modConfig, envs: modConfig.envs.map((e, k) => (k === i ? { ...e, attack: v / 1000 } : e)) })} />
                <ISlider label="Dec" path={`menvd${i}`} value={Math.round(clamp(env.decay, 0.001, 4) * 1000)} min={1} max={4000} width={150}
                  onChange={(_p, v) => commitMod({ ...modConfig, envs: modConfig.envs.map((e, k) => (k === i ? { ...e, decay: v / 1000 } : e)) })} />
                <ISlider label="Sus" path={`menvs${i}`} value={Math.round(env.sustain * 100)} min={0} max={100} width={150}
                  onChange={(_p, v) => commitMod({ ...modConfig, envs: modConfig.envs.map((e, k) => (k === i ? { ...e, sustain: v / 100 } : e)) })} />
                <ISlider label="Rel" path={`menvr${i}`} value={Math.round(clamp(env.release, 0.001, 4) * 1000)} min={1} max={4000} width={150}
                  onChange={(_p, v) => commitMod({ ...modConfig, envs: modConfig.envs.map((e, k) => (k === i ? { ...e, release: v / 1000 } : e)) })} />
              </Group>
            ))}
          </div>
        </Module>

        <span className="cs-readout" style={{ fontSize: 11, padding: "0 4px 8px" }}>
          Insert VST3 effects on this channel from the Chain tab; the internal synth feeds them.
        </span>
      </div>
    </div>
  );
}
