import React, { useEffect, useState } from "react";
import type { PluginState } from "../types";
import { Param, ParamGrid, Panel, Select, Toggle, useParams, setValue, formatValue } from "../ui";
import { command } from "../bridge";

type PadGroup = "kick" | "snare" | "hat" | "perc" | "cym" | "tom" | "fx";

const PAD_GROUPS: { id: PadGroup; label: string }[] = [
  { id: "kick", label: "KICK" },
  { id: "snare", label: "SNR" },
  { id: "hat", label: "HAT" },
  { id: "perc", label: "PERC" },
  { id: "cym", label: "CYM" },
  { id: "tom", label: "TOM" },
  { id: "fx", label: "FX" },
];

const PADS: { name: string; group: PadGroup }[] = [
  { name: "808 KICK", group: "kick" },
  { name: "909 KICK", group: "kick" },
  { name: "ACOU KICK", group: "kick" },
  { name: "TRAP SNR", group: "snare" },
  { name: "ACOU SNR", group: "snare" },
  { name: "GHOST SNR", group: "snare" },
  { name: "CLAP", group: "snare" },
  { name: "RIM", group: "snare" },
  { name: "COWBELL", group: "perc" },
  { name: "HAT CLOSED", group: "hat" },
  { name: "HAT OPEN", group: "hat" },
  { name: "HAT PEDAL", group: "hat" },
  { name: "HAT RAGE", group: "hat" },
  { name: "HAT DETROIT", group: "hat" },
  { name: "HAT DRILL", group: "hat" },
  { name: "HAT VINYL", group: "hat" },
  { name: "SHAKER", group: "perc" },
  { name: "CLAVE", group: "perc" },
  { name: "RIDE", group: "cym" },
  { name: "CRASH", group: "cym" },
  { name: "TAMB", group: "perc" },
  { name: "TOM LOW", group: "tom" },
  { name: "TOM MID", group: "tom" },
  { name: "TOM HIGH", group: "tom" },
];

function PitchEnvelope({ state }: { state: PluginState }) {
  const drop = Math.max(0, Math.min(1, (state.params.pitchdrop ?? 14) / 36));
  const decay = Math.max(0, Math.min(1, (state.params.pitchdecay ?? 42) / 200));
  const sub = Math.max(0, Math.min(1, state.params.submix ?? 0.54));

  const startY = 25 - drop * 18;
  const endY = 27;
  const knee = 10 + decay * 100;
  const path = `M2 ${startY.toFixed(1)} C ${(knee * 0.35).toFixed(1)} ${(startY + 3).toFixed(1)}, ${(knee * 0.75).toFixed(1)} ${endY}, 136 ${endY}`;

  return (
    <div className="pitch-env">
      <div className="pitch-env-head"><span>Pitch</span><b>{Math.round(state.params.pitchdrop ?? 0)} st</b></div>
      <svg viewBox="0 0 138 30" preserveAspectRatio="none">
        <line x1="2" y1={endY} x2="136" y2={endY} stroke="#2a3038" strokeDasharray="2 3" />
        <path d={`${path} L136 30 L2 30 Z`} fill="var(--accent)" opacity={0.08 + sub * 0.1} />
        <path d={path} fill="none" stroke="var(--accent)" strokeWidth="1.4" />
        <circle cx="136" cy={endY} r="1.8" fill="var(--accent)" />
      </svg>
    </div>
  );
}

export function PercussionView({ state }: { state: PluginState }) {
  const meta = useParams(state);
  const [hit, setHit] = useState<number | null>(null);

  useEffect(() => {
    if (hit === null) return;
    const id = window.setTimeout(() => setHit(null), 140);
    return () => window.clearTimeout(id);
  }, [hit]);

  const waveName = meta.wave?.choices?.[Math.round(state.params.wave ?? 0)] ?? "—";
  const padActivity = state.padActivity ?? [];
  const activeVoices = state.activeVoices ?? padActivity.filter((level) => level > 0.02).length;

  return (
    <div className="perc-page">
      <div className="bank-bar rack-head">
        <div className="bank-left">
          <i className="rack-led" />
          <strong>SYS-240</strong>
          <span className="rack-sub">PAD RACK</span>
          <span>BANK A</span>
          <span>{activeVoices} / 24 VOICES</span>
        </div>
        <div className="pad-legend">
          {PAD_GROUPS.map((group) => (
            <span key={group.id} data-group={group.id}><i />{group.label}</span>
          ))}
        </div>
        <span className="bank-hint">PATCH A · CLICK TO AUDITION</span>
      </div>

      <Panel className="pad-panel">
        <div className="pad-grid">
          {PADS.map((pad, index) => {
            const level = Math.max(0, Math.min(1, padActivity[index] ?? 0));
            const lit = hit === index || level > 0.02;
            const barPct = hit === index ? 100 : Math.round(level * 100);
            const groupLabel = PAD_GROUPS.find((group) => group.id === pad.group)?.label ?? pad.group.toUpperCase();

            return (
              <button
                key={pad.name}
                data-group={pad.group}
                className={"pad" + (lit ? " hit" : "")}
                aria-label={`Pad ${index + 1}: ${pad.name} (${pad.group})`}
                onPointerDown={() => {
                  setHit(index);
                  void command("triggerPad", index);
                }}
              >
                <span className="pad-index">MOD-{String(index + 1).padStart(2, "0")}</span>
                <span className="pad-led" aria-hidden="true" />
                <span className="pad-group">{groupLabel}</span>
                <span className="pad-name">{pad.name}</span>
                <span className="pad-note">MIDI {36 + index}</span>
                <span className="pad-bar" style={{ width: `${barPct}%` }} />
              </button>
            );
          })}
        </div>
      </Panel>

      <div className="perc-bottom">
        <Panel title="Voice engine" className="hardware-panel" right={<span className="panel-meta"><span className="module-code">MOD-01</span> · {formatValue(meta.decay, state.params.decay ?? 0, "percussion")}</span>}>
          <ParamGrid state={state} ids={["tune", "decay", "tone", "snap", "drive", "level"]} columns={3} />
          <div className="voice-meter">
            <span>AMP DECAY</span>
            <div><i style={{ width: `${Math.min(100, ((state.params.decay ?? 0) / 4) * 100)}%` }} /></div>
            <b>{formatValue(meta.decay, state.params.decay ?? 0, "percussion")}</b>
          </div>
        </Panel>

        <Panel title="Synthesis" className="hardware-panel" right={<span className="panel-meta"><span className="module-code">MOD-02</span> · {waveName}</span>}>
          <div className="synth-layout">
            <div className="synth-mode">
              <span className="synth-kicker">Oscillator</span>
              <Select meta={meta.wave} value={state.params.wave ?? 0} onSet={setValue} />
              <Toggle meta={meta.glide} value={state.params.glide ?? 0} onSet={setValue} />
              <PitchEnvelope state={state} />
            </div>
            <div className="synth-knobs">
              <Param state={state} meta={meta.pitchdrop} />
              <Param state={state} meta={meta.pitchdecay} />
              <Param state={state} meta={meta.submix} />
              <Param state={state} meta={meta.cutoff} />
              <Param state={state} meta={meta.resonance} />
              <Param state={state} meta={meta.glidetime} />
            </div>
          </div>
        </Panel>
      </div>
    </div>
  );
}

/* ------------------------------------------------------------------ */
/* Chop Station                                                        */
/* ------------------------------------------------------------------ */

function Waveform({ state }: { state: PluginState }) {
  const peaks = state.waveform ?? [];
  const slices = state.slices ?? [];
  const width = 1000;
  const height = 132;
  const mid = height / 2;

  const step = width / Math.max(1, peaks.length);
  const points = peaks.map((peak, i) => [i * step, Math.max(1, peak * height * 0.33)] as const);
  const top = points.map(([x, amp], i) => `${i ? "L" : "M"}${x.toFixed(1)} ${(mid - amp).toFixed(1)}`).join("");
  const bottom = [...points].reverse().map(([x, amp]) => `L${x.toFixed(1)} ${(mid + amp).toFixed(1)}`).join("");

  return (
    <div className="waveform-wrap">
      <svg viewBox={`0 0 ${width} ${height}`} preserveAspectRatio="none" className="waveform">
        <defs>
          <linearGradient id="chopWave" x1="0" y1="0" x2="0" y2="1">
            <stop offset="0" stopColor="var(--accent)" stopOpacity=".82" />
            <stop offset=".5" stopColor="var(--accent)" stopOpacity=".46" />
            <stop offset="1" stopColor="var(--accent)" stopOpacity=".82" />
          </linearGradient>
        </defs>

        {slices.map((slice, index) => {
          const next = slices[index + 1] ?? 1;
          return (
            <g key={index}>
              <rect
                x={slice * width}
                y="0"
                width={(next - slice) * width}
                height={height}
                fill="var(--accent)"
                opacity={index % 2 ? 0.018 : 0.034}
              />
              <line
                x1={slice * width}
                y1="0"
                x2={slice * width}
                y2={height}
                stroke="var(--accent)"
                strokeOpacity=".28"
                strokeDasharray="2 3"
              />
              <text x={slice * width + 4} y="11" className="slice-index">{index + 1}</text>
            </g>
          );
        })}

        {[0.25, 0.5, 0.75].map((position) => (
          <line
            key={position}
            x1="0"
            y1={height * position}
            x2={width}
            y2={height * position}
            className="wave-grid"
          />
        ))}

        <line x1="0" y1={mid} x2={width} y2={mid} stroke="#2a3037" strokeWidth="1" />

        {peaks.length === 0 ? (
          <text x={width / 2} y={mid + 4} textAnchor="middle" className="scope-label">
            LOAD A SAMPLE TO BEGIN
          </text>
        ) : (
          <path d={`${top}${bottom}Z`} fill="url(#chopWave)" stroke="var(--accent)" strokeOpacity=".7" strokeWidth=".8" />
        )}
      </svg>

      <div className="waveform-meta">
        <span>{state.sampleName || "NO SAMPLE"}</span>
        <span>44.1 kHz</span>
      </div>
    </div>
  );
}

export function ChopView({ state }: { state: PluginState }) {
  const meta = useParams(state);
  const steps = state.steps ?? new Array(16).fill(false);
  const playing = (state.params.seqplay ?? 0) > 0.5;
  const canPlay = Boolean(state.sampleName);
  const bpmLabel = formatValue(meta.bpm, state.params.bpm ?? 120, "chop");
  const sliceCount = state.sliceCount ?? state.slices?.length ?? 0;
  const visibleSlices = Math.min(16, sliceCount);

  return (
    <div className="chop-page">
      <div className="chop-toolbar">
        <div className="sample-id">
          <span className="sample-icon">WAV</span>
          <div>
            <div className="sample-name">{state.sampleName || "No sample loaded"}</div>
            <div className="sample-sub">SLICE DECK · {sliceCount} SLICES · {bpmLabel}</div>
          </div>
        </div>

        <div className="toolbar-actions">
          <button className="action" onClick={() => void command("loadSample")}>Load sample</button>
          <button className="action" onClick={() => void command("reslice")}>Re-slice</button>
          <button
            className={"action" + (playing ? " on" : " primary")}
            disabled={!canPlay}
            onClick={() => setValue("seqplay", playing ? 0 : 1)}
          >
            {playing ? "Stop" : "Play"}
          </button>
        </div>
      </div>

      <Panel className="wave-panel">
        <div className="screen-rail">
          <span className="screen-title"><i className="screen-led" /> Waveform</span>
          <span className="screen-meta">{sliceCount} slices</span>
        </div>
        <Waveform state={state} />
      </Panel>

      <div className="chop-strip">
        <span className="strip-label">SLICE BANK</span>
        <div className="slice-strip">
          {visibleSlices > 0
            ? Array.from({ length: visibleSlices }, (_, index) => (
                <i className="slice-tick" key={index} title={`Slice ${index + 1}`} />
              ))
            : <span className="slice-empty">NO SLICES</span>}
          {sliceCount > 16 && <span className="slice-more">+{sliceCount - 16}</span>}
        </div>
        <span className="strip-note">{canPlay ? `${sliceCount} / 32` : "LOAD A SAMPLE"}</span>
      </div>

      <div className="chop-grid">
        <Panel
          title="Step sequencer"
          className="steps-panel"
          right={<span className={"seq-state" + (playing ? " live" : "")}><i />{playing ? "Running" : "Idle"}</span>}
        >
          <div className="seq-head">
            <span>Pattern 1 · 16 steps</span>
            <span>4/4 · <b>{bpmLabel}</b></span>
          </div>

          <div className="step-grid">
            {steps.map((on, index) => (
              <button
                key={index}
                className={"step" + (on ? " on" : "") + (index % 4 === 0 ? " downbeat" : "")}
                aria-pressed={Boolean(on)}
                onClick={() => {
                  void command("toggleStep", index);
                  setValue("seqplay", 1);
                }}
              >
                <span className="step-number">{String(index + 1).padStart(2, "0")}</span>
                <span className="step-label">{`${Math.floor(index / 4) + 1}.${(index % 4) + 1}`}</span>
                <i className="step-led" aria-hidden="true" />
              </button>
            ))}
          </div>

          <div className="seq-knobs">
            <Param state={state} meta={meta.bpm} label="Tempo" />
            <Param state={state} meta={meta.sensitivity} label="Sens." />
            <Param state={state} meta={meta.slices} label="Slices" />
            <Param state={state} meta={meta.mastergain} label="Master" />
          </div>
        </Panel>

        <Panel title="Voice" className="deck-panel" right={<span className="panel-meta">PITCH · LEVEL</span>}>
          <ParamGrid state={state} ids={["pitch", "fine", "gain", "pan", "reverse"]} columns={3} center />
        </Panel>

        <Panel title="Filter" className="deck-panel" right={<span className="panel-meta">CHARACTER</span>}>
          <ParamGrid state={state} ids={["filtertype", "cutoff", "resonance", "drive", "bits"]} columns={3} center />
        </Panel>

        <Panel title="Amp envelope" className="deck-panel" right={<span className="panel-meta">ADSR</span>}>
          <ParamGrid state={state} ids={["attack", "decay", "sustain", "release", "choke"]} columns={3} center />
        </Panel>

        <Panel title="Texture" className="deck-panel" right={<span className="panel-meta">SPACE · FX</span>}>
          <ParamGrid
            state={state}
            ids={["stretch", "lofi", "lofibits", "lofirate", "delaymix", "delaytime", "delayfb", "reverbmix"]}
            columns={4}
            labels={{ lofirate: "Rate", delaymix: "Mix", delaytime: "Time", delayfb: "Feedback", reverbmix: "Reverb" }}
          />
        </Panel>
      </div>
    </div>
  );
}
