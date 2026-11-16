import React, { useState } from "react";
import type { Layer, PluginState } from "../types";
import { Param, ParamGrid, Panel, Toggle, useParams, setValue, Badge } from "../ui";
import { command } from "../bridge";

/* Locked stage palette. No gradients, no bloom, no ambient shadow. */
const PLOT = {
  ink: "#0B1018",
  navy: "#121A27",
  line: "#223041",
  grid: "#1A2432",
  chalk: "#EDEAE2",
  mute: "#8C9AA8",
  aqua: "#58C7E6",
  amber: "#F0A54B",
};

/* Section order follows the section-mask bits: strings, brass, woodwinds, percussion, other. */
const SECTION_COLORS = [PLOT.aqua, PLOT.amber, PLOT.chalk, PLOT.mute, "#9BD8E6"];

const SECTIONS = [
  { index: 0, name: "Strings", color: SECTION_COLORS[0] },
  { index: 2, name: "Woodwinds", color: SECTION_COLORS[2] },
  { index: 1, name: "Brass", color: SECTION_COLORS[1] },
  { index: 3, name: "Percussion", color: SECTION_COLORS[3] },
  { index: 4, name: "Other", color: SECTION_COLORS[4] },
];

const CENTER = { x: 560, y: 485 };

/* Front-to-back seating bands. Percussion and auxiliary sit at the back corners. */
const BANDS = [
  { section: 0, r: 190, from: 204, to: 336 },
  { section: 2, r: 280, from: 216, to: 324 },
  { section: 1, r: 370, from: 238, to: 302 },
  { section: 3, r: 370, from: 208, to: 224 },
  { section: 4, r: 370, from: 316, to: 332 },
];

function sectionIndexFor(layer: Layer): number {
  const mask = layer.sectionMask;

  if (mask === 31 || mask === 0) {
    const text = `${layer.section} ${layer.name}`.toLowerCase();
    if (text.includes("string")) return 0;
    if (text.includes("brass")) return 1;
    if (text.includes("wood") || text.includes("wind")) return 2;
    if (text.includes("perc")) return 3;
    return 4;
  }

  if (mask & 1) return 0;
  if (mask & 2) return 1;
  if (mask & 4) return 2;
  if (mask & 8) return 3;
  return 4;
}

function colorForMask(mask: number): string {
  if (mask & 1) return SECTION_COLORS[0];
  if (mask & 2) return SECTION_COLORS[1];
  if (mask & 4) return SECTION_COLORS[2];
  if (mask & 8) return SECTION_COLORS[3];
  if (mask & 16) return SECTION_COLORS[4];
  return PLOT.mute;
}

function instrumentCode(name: string): string {
  const text = name.toLowerCase();
  if (text.includes("violin")) return /(ii|2)\b/.test(text) ? "VLN II" : "VLN I";
  if (text.includes("viola")) return "VLA";
  if (text.includes("cello")) return "VC";
  if (text.includes("bassoon")) return "BSN";
  if (text.includes("clarinet")) return "CL";
  if (text.includes("trombone")) return "TBN";
  if (text.includes("trumpet")) return "TP";
  if (text.includes("horn")) return "HN";
  if (text.includes("tuba")) return "TU";
  if (text.includes("piccolo")) return "PIC";
  if (text.includes("flute")) return "FL";
  if (text.includes("oboe")) return "OB";
  if (text.includes("timpani")) return "TMP";
  if (text.includes("cymbal")) return "CYM";
  if (text.includes("harp")) return "HP";
  if (text.includes("celest")) return "CEL";
  if (text.includes("perc")) return "PERC";
  if (text.includes("sax")) return "SAX";
  if (text.includes("bass")) return "CB";
  return name.replace(/[^A-Za-z]/g, "").slice(0, 4).toUpperCase();
}

function shortName(name: string): string {
  return name.length > 13 ? `${name.slice(0, 12)}…` : name;
}

function polar(r: number, deg: number) {
  const rad = (deg * Math.PI) / 180;
  return { x: CENTER.x + r * Math.cos(rad), y: CENTER.y + r * Math.sin(rad) };
}

function arcPath(r: number, from: number, to: number): string {
  const start = polar(r, from);
  const end = polar(r, to);
  const large = to - from > 180 ? 1 : 0;
  return `M${start.x.toFixed(1)} ${start.y.toFixed(1)} A${r} ${r} 0 ${large} 1 ${end.x.toFixed(1)} ${end.y.toFixed(1)}`;
}

interface PlotNode {
  layer: Layer;
  index: number;
  section: number;
  x: number;
  y: number;
}

function placeNodes(layers: Layer[]): PlotNode[] {
  const grouped = new Map<number, number[]>();

  layers.forEach((layer, index) => {
    const section = sectionIndexFor(layer);
    const list = grouped.get(section) ?? [];
    list.push(index);
    grouped.set(section, list);
  });

  const nodes: PlotNode[] = [];

  BANDS.forEach((band) => {
    const members = grouped.get(band.section) ?? [];
    members.forEach((layerIndex, position) => {
      const t = members.length === 1 ? 0.5 : position / (members.length - 1);
      const point = polar(band.r, band.from + (band.to - band.from) * t);
      nodes.push({
        layer: layers[layerIndex],
        index: layerIndex,
        section: band.section,
        x: point.x,
        y: point.y,
      });
    });
  });

  return nodes;
}

function PlotNodeChip({ node, live, ratio }: { node: PlotNode; live: boolean; ratio: number }) {
  const color = SECTION_COLORS[node.section];
  const ink = PLOT.ink;

  return (
    <g transform={`translate(${node.x.toFixed(1)} ${node.y.toFixed(1)})`} opacity={node.layer.enabled ? 1 : 0.35}>
      <rect
        x={-29}
        y={-17}
        width={58}
        height={34}
        rx={4}
        fill={live ? color : PLOT.navy}
        stroke={live ? color : PLOT.line}
        strokeWidth={live ? 1.3 : 1}
      />
      <text x={-23} y={-3.5} className="plot-code" fill={live ? ink : PLOT.mute}>
        {instrumentCode(node.layer.name)}
      </text>
      <text x={-23} y={8.5} className="plot-name" fill={live ? ink : PLOT.chalk}>
        {shortName(node.layer.name)}
      </text>
      <rect x={18} y={-13} width={5} height={5} rx={1} fill={live ? ink : color} opacity={live ? 1 : 0.6} />
      <rect x={-29} y={14} width={58} height={2.5} rx={1.25} fill={live ? ink : PLOT.grid} opacity={live ? 0.35 : 1} />
      {ratio > 0 && (
        <rect
          x={-29}
          y={14}
          width={58 * ratio}
          height={2.5}
          rx={1.25}
          fill={live ? ink : color}
        />
      )}
    </g>
  );
}

function Stage({ state }: { state: PluginState }) {
  const layers = state.layers ?? [];
  const activity = state.activity ?? [];
  const nodes = placeNodes(layers);

  const low = layers.length ? Math.min(...layers.map((layer) => layer.lowKey)) : 0;
  const high = layers.length ? Math.max(...layers.map((layer) => layer.highKey)) : 0;
  const running = Boolean(state.running);
  const liveSections = new Set(
    nodes.filter((node) => (activity[node.index] ?? 0) > 0).map((node) => node.section),
  );
  const activeCount = nodes.filter((node) => (activity[node.index] ?? 0) > 0).length;

  return (
    <div className="stage-wrap">
      <svg viewBox="0 0 960 600" preserveAspectRatio="xMidYMid meet" className="stage-svg">
        <rect width="960" height="600" fill={PLOT.ink} />

        <text x="24" y="26" className="plot-title">STAGE PLOT</text>
        <text x="112" y="26" className="plot-meta">
          {layers.length} LAYERS · {SECTIONS.filter((section) => nodes.some((node) => node.section === section.index)).length} SECTIONS
        </text>
        <text x="936" y="26" textAnchor="end" className="plot-meta">
          {activeCount} ACTIVE · {state.activeVoices ? `${state.activeVoices} VOICES · ` : ""}
          {layers.length ? `MIDI ${low}–${high}` : "MIDI —"}
        </text>
        <line x1="24" y1="38" x2="936" y2="38" stroke={PLOT.line} strokeWidth="1" />

        {/* radial matrix */}
        {Array.from({ length: 13 }, (_, i) => 180 + i * 15).map((deg) => {
          const inner = polar(105, deg);
          const outer = polar(400, deg);
          return (
            <line
              key={deg}
              x1={inner.x.toFixed(1)}
              y1={inner.y.toFixed(1)}
              x2={outer.x.toFixed(1)}
              y2={outer.y.toFixed(1)}
              stroke={PLOT.grid}
              strokeWidth="0.8"
            />
          );
        })}

        {[105, 235, 325, 400].map((r) => (
          <path key={r} d={arcPath(r, 180, 360)} fill="none" stroke={PLOT.line} strokeWidth="1" opacity="0.85" />
        ))}

        {/* seating bands */}
        {BANDS.map((band) => {
          const color = SECTION_COLORS[band.section];
          return (
            <g key={band.section}>
              <path d={arcPath(band.r, band.from, band.to)} fill="none" stroke={color} strokeWidth="32" strokeOpacity="0.1" />
              <path d={arcPath(band.r - 16, band.from, band.to)} fill="none" stroke={color} strokeWidth="1" strokeOpacity="0.38" />
              <path d={arcPath(band.r + 16, band.from, band.to)} fill="none" stroke={color} strokeWidth="1" strokeOpacity="0.38" />
              <path d={arcPath(band.r, band.from, band.to)} fill="none" stroke={color} strokeWidth="1.2" strokeOpacity="0.85" />
            </g>
          );
        })}

        {/* layer nodes */}
        {nodes.map((node) => (
          <PlotNodeChip
            key={`${node.layer.name}-${node.index}`}
            node={node}
            live={(activity[node.index] ?? 0) > 0}
            ratio={Math.min(1, (activity[node.index] ?? 0) / 4)}
          />
        ))}

        {/* conductor */}
        <g transform={`translate(${CENTER.x} ${CENTER.y + 24})`}>
          <rect
            x="-16"
            y="-16"
            width="32"
            height="32"
            rx="4"
            fill={running ? PLOT.aqua : PLOT.navy}
            stroke={running ? PLOT.aqua : PLOT.line}
            strokeWidth="1.2"
          />
          <path d="M0 -7 L7 0 L0 7 L-7 0 Z" fill={running ? PLOT.ink : PLOT.aqua} opacity={running ? 1 : 0.55} />
          <g transform="translate(0 28)">
            <rect x="-52" y="0" width="104" height="17" rx="3" fill={PLOT.navy} stroke={PLOT.line} />
            <text y="11.5" textAnchor="middle" className="plot-pill" fill={PLOT.chalk}>
              {running ? `CONDUCTOR · ${Math.round(state.hostBpm ?? 0)} BPM` : "CONDUCTOR"}
            </text>
          </g>
        </g>

        {/* section rail */}
        <text x="24" y="404" className="plot-meta">SECTIONS</text>
        {SECTIONS.map((section, index) => {
          const count = nodes.filter((node) => node.section === section.index).length;
          const live = liveSections.has(section.index);
          const y = 416 + index * 28;

          return (
            <g key={section.name} opacity={count > 0 ? 1 : 0.45}>
              <rect
                x="24"
                y={y}
                width="148"
                height="22"
                rx="3"
                fill={PLOT.navy}
                stroke={live ? section.color : PLOT.line}
                strokeWidth="1"
              />
              <rect x="24" y={y} width="3" height="22" rx="1.5" fill={section.color} opacity={live ? 1 : 0.55} />
              <text x="38" y={y + 14.5} className="plot-section" fill={PLOT.chalk}>
                {section.name.toUpperCase()}
              </text>
              <text x="162" y={y + 14.5} textAnchor="end" className="plot-count" fill={live ? section.color : PLOT.mute}>
                {String(count).padStart(2, "0")}
              </text>
            </g>
          );
        })}

        <g>
          <rect x="24" y="578" width="8" height="8" rx="1.5" fill={PLOT.aqua} />
          <text x="38" y="585.5" className="plot-meta">LIVE</text>
          <rect x="84" y="578" width="8" height="8" rx="1.5" fill={PLOT.navy} stroke={PLOT.line} />
          <text x="98" y="585.5" className="plot-meta">IDLE</text>
          <text x="150" y="585.5" className="plot-meta">BAR = VOICE ACTIVITY</text>
        </g>

        {layers.length === 0 && (
          <text x={CENTER.x} y="420" textAnchor="middle" className="plot-empty">
            NO LAYERS LOADED
          </text>
        )}
      </svg>
    </div>
  );
}

function Score({ state }: { state: PluginState }) {
  const notes = state.notes ?? [];
  const length = Math.max(1, state.patternLength ?? 4);
  const phase = state.phase ?? 0;
  const width = 1000;
  const height = 120;
  const low = 36;
  const high = 96;
  const bars = Math.max(1, Math.ceil(length / 4));
  const beats = bars * 4;

  return (
    <svg viewBox={`0 0 ${width} ${height}`} preserveAspectRatio="none" className="notation-svg">
      <rect width={width} height={height} fill={PLOT.ink} />

      {Array.from({ length: beats + 1 }, (_, beat) => (
        <line
          key={beat}
          x1={(beat / beats) * width}
          y1="0"
          x2={(beat / beats) * width}
          y2={height}
          stroke={beat % 4 === 0 ? PLOT.line : "#151E2A"}
          strokeWidth={beat % 4 === 0 ? 1 : 0.6}
        />
      ))}

      {Array.from({ length: bars }, (_, bar) => (
        <text key={bar} x={(bar / beats) * width + 5} y="10" className="score-bar">
          {bar + 1}
        </text>
      ))}

      {[0.25, 0.5, 0.75].map((t) => (
        <line key={t} x1="0" y1={height * t} x2={width} y2={height * t} stroke="#151E2A" strokeWidth=".7" />
      ))}

      {notes.map((note, index) => {
        const x = (note.startBeats / length) * width;
        const w = Math.max(2.5, (note.lengthBeats / length) * width);
        const y = 108 - ((Math.max(low, Math.min(high, note.note)) - low) / (high - low)) * 96;
        return (
          <rect
            key={index}
            x={x}
            y={y}
            width={w}
            height="3"
            rx="1.5"
            fill={colorForMask(note.sectionMask)}
            opacity={0.4 + (note.velocity / 127) * 0.5}
          />
        );
      })}

      {phase > 0 && (
        <line
          x1={phase * width}
          y1="0"
          x2={phase * width}
          y2={height}
          stroke={PLOT.aqua}
          strokeWidth="1.2"
        />
      )}

      {notes.length === 0 && (
        <text x={width / 2} y={height / 2 + 4} textAnchor="middle" className="plot-empty">
          IMPORT MIDI TO POPULATE THE SCORE
        </text>
      )}
    </svg>
  );
}

function MixerConsole({ state }: { state: PluginState }) {
  const layers = state.layers ?? [];
  const activity = state.activity ?? [];

  return (
    <div className="console">
      <div className="console-head">
        <h3>Channel mixer</h3>
        <span>
          {layers.length} LAYERS · {new Set(layers.map((layer) => layer.section).filter(Boolean)).size} SECTIONS
        </span>
      </div>

      <div className="console-strips">
        {layers.map((layer, index) => {
          const color = SECTION_COLORS[sectionIndexFor(layer)];
          const live = (activity[index] ?? 0) > 0;

          return (
            <div className={"strip" + (live ? " live" : "")} key={`${layer.name}-${index}`}>
              <span className="strip-color" style={{ background: color }} />
              <span className="strip-index">{String(index + 1).padStart(2, "0")}</span>
              <span className="strip-name" title={layer.name}>{layer.name}</span>
              <span className="strip-samples">{layer.sampleCount} smp</span>

              <div className="fader-wrap">
                <input
                  type="range"
                  min="0"
                  max="2"
                  step="0.01"
                  value={layer.gain}
                  aria-label={`${layer.name} gain`}
                  onChange={(e) => void command("setLayer", index, "gain", Number(e.target.value))}
                />
              </div>

              <label className="strip-pan">
                <span>PAN</span>
                <input
                  type="range"
                  min="-1"
                  max="1"
                  step="0.01"
                  value={layer.pan}
                  aria-label={`${layer.name} pan`}
                  onChange={(e) => void command("setLayer", index, "pan", Number(e.target.value))}
                />
              </label>

              <div className="strip-tune">
                <button
                  aria-label={`${layer.name} tune down`}
                  onClick={() => void command("setLayer", index, "tune", Math.max(-24, layer.tune - 1))}
                >
                  −
                </button>
                <span>{layer.tune > 0 ? "+" : ""}{Math.round(layer.tune)}</span>
                <button
                  aria-label={`${layer.name} tune up`}
                  onClick={() => void command("setLayer", index, "tune", Math.min(24, layer.tune + 1))}
                >
                  +
                </button>
              </div>

              <button
                className={"strip-mute" + (layer.enabled ? " on" : "")}
                onClick={() => void command("setLayer", index, "enabled", !layer.enabled)}
              >
                {layer.enabled ? "ON" : "MUTE"}
              </button>
            </div>
          );
        })}

        {layers.length === 0 && <div className="empty-note">No channels loaded.</div>}
      </div>
    </div>
  );
}

const FOLLOW_LABELS = {
  accdensity: "Density",
  accoctave: "Octave",
  accvelocity: "Velocity",
  accgate: "Gate",
  acchumanize: "Humanize",
};

export function OrchestraView({ state }: { state: PluginState }) {
  const meta = useParams(state);
  const [showMixer, setShowMixer] = useState(false);
  const layers = state.layers ?? [];
  const hasMidi = Boolean(state.notes?.length);
  const stepIds = Array.from({ length: 16 }, (_, i) => `s${i + 1}`);
  const accompany = (state.params.accon ?? 0) > 0.5;

  return (
    <div className="orch-page">
      <div className="orch-toolbar">
        <div className="orch-title">
          <h2>{showMixer ? "Channel mixer" : layers.length ? `${layers.length} players on stage` : "The hall is empty"}</h2>
          <span>{showMixer ? "LAYER MIX · GAIN · PAN · TUNE" : "ORCHESTRA · STAGE PLOT"}</span>
        </div>

        <div className="orch-toolbar-right">
          <div className="orch-status">
            <span className={"led" + (state.hasBank ? " on" : "")} />
            {state.status || "No library loaded"}
          </div>
          <div className="toolbar-actions">
            <button className="action" onClick={() => void command("loadLibrary")}>Load library</button>
            <button className="action" onClick={() => void command("importMidi")}>
              {hasMidi ? "Replace MIDI" : "Import MIDI"}
            </button>
            <button className="action" disabled={!hasMidi} onClick={() => void command("clearMidi")}>Clear</button>
            <button className={"action" + (showMixer ? " primary" : "")} onClick={() => setShowMixer(!showMixer)}>
              {showMixer ? "Stage" : "Mixer"}
            </button>
          </div>
        </div>
      </div>

      <div className="orch-main">
        <div className={"orch-left" + (showMixer ? " mixing" : "")}>
          {showMixer ? (
            <MixerConsole state={state} />
          ) : (
            <>
              <Stage state={state} />
              <div className="orch-lower">
                <div className="lower-head">
                  <span>{state.patternName ? `Score · ${state.patternName}` : "Score"}</span>
                  <span className="lower-meta">
                    {state.hostPlaying
                      ? `HOST ${Math.round(state.hostBpm ?? 0)} BPM`
                      : state.running
                        ? "FREE RUN"
                        : "STOPPED"}
                    {state.activeVoices ? ` / ${state.activeVoices} VOICES` : ""}
                  </span>
                </div>
                <div className="notation-wrap">
                  <Score state={state} />
                </div>
              </div>
            </>
          )}
        </div>

        <aside className="orch-side">
          <Panel title="Stack presets">
            <div className="preset-row">
              {["Full", "Strings", "Brass", "Woods"].map((name, index) => (
                <button key={name} className="preset" onClick={() => void command("applyPreset", index)}>
                  {name}
                </button>
              ))}
            </div>
            <div className="stack-summary">
              <span><b>{layers.length}</b> LAYERS</span>
              <span><b>{new Set(layers.map((layer) => layer.section).filter(Boolean)).size}</b> SECTIONS</span>
              <span><b>{layers.reduce((sum, layer) => sum + layer.sampleCount, 0)}</b> SAMPLES</span>
            </div>
          </Panel>

          <Panel title="Performance">
            <ParamGrid state={state} ids={["master", "attack", "release", "reverb", "tempo", "transpose"]} columns={3} />
          </Panel>

          <Panel title="Follow accompaniment">
            <div className="follow-switches">
              <Toggle meta={meta.accon} value={state.params.accon ?? 0} onSet={setValue} />
              <Toggle meta={meta.accsync} value={state.params.accsync ?? 0} onSet={setValue} />
            </div>

            <div className={accompany ? "follow-body" : "follow-body dim"}>
              <div className="follow-selects">
                <Param state={state} meta={meta.acctarget} label="Target" />
                <Param state={state} meta={meta.accharmony} label="Harmony" />
              </div>
              <ParamGrid
                state={state}
                ids={["accdensity", "accoctave", "accvelocity", "accgate", "acchumanize"]}
                columns={3}
                labels={FOLLOW_LABELS}
              />
            </div>
          </Panel>

          <Panel title="Chord engine">
            <div className="chord-selects">
              <Param state={state} meta={meta.chord} />
              <Param state={state} meta={meta.root} />
              <Param state={state} meta={meta.rate} />
            </div>

            <div className="chord-toggle">
              <Toggle meta={meta.seqon} value={state.params.seqon ?? 0} onSet={setValue} />
            </div>

            <div className="orch-steps">
              {stepIds.map((id, index) => {
                const param = meta[id];
                if (!param) return null;
                const on = (state.params[id] ?? 0) > 0.5;
                return (
                  <button
                    key={id}
                    className={"orch-step" + (on ? " on" : "") + (index % 4 === 0 ? " downbeat" : "")}
                    onClick={() => setValue(id, on ? 0 : 1)}
                  >
                    {index + 1}
                  </button>
                );
              })}
            </div>

            <div className="chord-footer">
              <Badge tone={state.running ? "teal" : "muted"}>{state.running ? "FOLLOW LIVE" : "FOLLOW IDLE"}</Badge>
              <span>{state.midiStatus || "No MIDI imported"}</span>
            </div>
          </Panel>
        </aside>
      </div>
    </div>
  );
}
