import React from "react";
import type { PluginState } from "../types";
import { Param, ParamGrid, Panel, Toggle, Select, Segmented, useParams, setValue, formatValue } from "../ui";

/* ------------------------------------------------------------------ */
/* Temporal Delay                                                      */
/* ------------------------------------------------------------------ */

function DelayScope({ state }: { state: PluginState }) {
  const feedback = Math.max(0.05, Math.min(0.95, (state.params.feedback ?? 46) / 100));
  const mix = (state.params.mix ?? 34) / 100;
  const diffusion = Math.max(0, Math.min(1, (state.params.diffusion ?? 32) / 100));
  const pingpong = Math.max(0, Math.min(1, (state.params.pingpong ?? 18) / 100));
  const width = Math.max(0, Math.min(2, (state.params.width ?? 118) / 100));
  const barWidth = 2 + width * 1.5;

  const W = 1000;
  const H = 140;
  const mid = 64;

  const taps = Array.from({ length: 8 }, (_, i) => {
    const decay = Math.pow(feedback, i);
    const height = 8 + decay * 44;
    const bias = i === 0 ? 0 : (i % 2 === 1 ? 1 : -1) * pingpong;
    return {
      x: 52 + i * 126,
      decay,
      top: height * (1 + bias * 0.34),
      bottom: height * (1 - bias * 0.34),
    };
  });

  const left = taps
    .map((tap, i) => `${i ? "L" : "M"}${tap.x.toFixed(1)} ${(mid - tap.top).toFixed(1)}`)
    .join(" ");
  const right = taps
    .map((tap, i) => `${i ? "L" : "M"}${tap.x.toFixed(1)} ${(mid + tap.bottom).toFixed(1)}`)
    .join(" ");

  const ghosts = 2 + Math.round(diffusion * 3);

  return (
    <svg viewBox={`0 0 ${W} ${H}`} preserveAspectRatio="none">
      <line x1="28" y1="18" x2={W - 28} y2="18" stroke="#1b222b" strokeWidth="1" />
      <line x1="28" y1={H - 18} x2={W - 28} y2={H - 18} stroke="#1b222b" strokeWidth="1" />
      <line x1="28" y1={mid} x2={W - 28} y2={mid} stroke="#28303a" strokeWidth="1" />

      {taps.map((tap, i) => (
        <g key={i}>
          <line x1={tap.x} y1="22" x2={tap.x} y2={H - 22} stroke="#20262e" strokeWidth="1" opacity={i === 0 ? 0.9 : 0.55} />

          {Array.from({ length: ghosts }, (_, g) => {
            const offset = (g - (ghosts - 1) / 2) * (3 + diffusion * 4);
            return (
              <line
                key={g}
                x1={tap.x + offset}
                y1={mid}
                x2={tap.x + offset}
                y2={mid - tap.top * (0.5 + tap.decay * 0.3)}
                stroke="var(--accent)"
                strokeWidth="1"
                opacity={0.05 + diffusion * 0.07}
              />
            );
          })}

          <rect
            x={tap.x - barWidth / 2}
            y={mid - tap.top}
            width={barWidth}
            height={tap.top}
            rx="1"
            fill="var(--accent)"
            opacity={0.3 + tap.decay * 0.6}
          />
          <rect
            x={tap.x - barWidth / 2}
            y={mid}
            width={barWidth}
            height={tap.bottom}
            rx="1"
            fill="var(--accent)"
            opacity={0.14 + tap.decay * 0.32}
          />

          <circle cx={tap.x} cy={mid - tap.top} r={1.8 + tap.decay * 2.2} fill="var(--accent)" opacity={0.35 + tap.decay * 0.6} />
          <circle cx={tap.x} cy={mid + tap.bottom} r={1.4 + tap.decay * 1.5} fill="var(--accent)" opacity={0.2 + tap.decay * 0.4} />

          <text x={tap.x} y={H - 3} textAnchor="middle" className="scope-label">
            {i === 0 ? "IN" : `×${i}`}
          </text>
        </g>
      ))}

      <path d={left} fill="none" stroke="var(--accent)" strokeOpacity=".3" strokeWidth="1" strokeDasharray="2 5" />
      <path d={right} fill="none" stroke="var(--accent)" strokeOpacity=".18" strokeWidth="1" strokeDasharray="2 5" />
      <text x="28" y="14" className="scope-label">L</text>
      <text x="28" y={H - 4} className="scope-label">R</text>
      <text x={W - 28} y="14" textAnchor="end" className="scope-label">
        STEREO FIELD · MIX {Math.round(mix * 100)}%
      </text>
    </svg>
  );
}

export function DelayView({ state }: { state: PluginState }) {
  const meta = useParams(state);
  const sync = (state.params.sync ?? 0) > 0.5;
  const division = meta.div?.choices?.[Math.round(state.params.div ?? 0)] ?? "—";

  return (
    <div className="fx-page">
      <section className="scope-panel">
        <div className="scope-head">
          <div className="scope-title">Tape echo field</div>
          <div className="scope-stats">
            <span className="stat"><b>{formatValue(meta.time, state.params.time, "temporal")}</b><i>TIME</i></span>
            <span className="stat"><b>{formatValue(meta.feedback, state.params.feedback, "temporal")}</b><i>FEEDBACK</i></span>
            <span className="stat"><b>{sync ? division : "FREE"}</b><i>SYNC</i></span>
          </div>
        </div>
        <div className="scope-body"><DelayScope state={state} /></div>
      </section>

      <div className="fx-rack">
        <Panel title="Time" className="time-panel" right={<span className="panel-meta">{sync ? "TEMPO LOCK" : "FREE RUN"}</span>}>
          <div className="param-grid" style={{ gridTemplateColumns: "1fr" }}>
            <Param state={state} meta={meta.time} />
          </div>
          <div className="inline-controls">
            <Toggle meta={meta.sync} value={state.params.sync ?? 0} onSet={setValue} />
            <div style={{ flex: 1, opacity: sync ? 1 : 0.32, pointerEvents: sync ? "auto" : "none" }}>
              <Select meta={meta.div} value={state.params.div ?? 0} onSet={setValue} />
            </div>
          </div>
        </Panel>

        <Panel title="Repeats" right={<span className="panel-meta">{Math.round(state.params.feedback ?? 0)}% REGEN</span>}>
          <ParamGrid state={state} ids={["feedback", "diffusion", "pingpong"]} columns={2} center />
        </Panel>

        <Panel title="Tone">
          <ParamGrid state={state} ids={["lowcut", "highcut", "drive", "wow", "flutter"]} columns={3} center />
        </Panel>

        <Panel title="Image">
          <ParamGrid state={state} ids={["width", "ducking", "duckspeed", "mix", "output"]} columns={3} center />
        </Panel>
      </div>
    </div>
  );
}

/* ------------------------------------------------------------------ */
/* Nexus Reverb                                                        */
/* ------------------------------------------------------------------ */

const REVERB_MODES = [
  { label: "ROOM", nodes: 4, rings: 3, rx: 0.72, ry: 0.78 },
  { label: "HALL", nodes: 6, rings: 5, rx: 1, ry: 1.08 },
  { label: "PLATE", nodes: 5, rings: 4, rx: 1.04, ry: 0.66 },
  { label: "CATHEDRAL", nodes: 8, rings: 6, rx: 0.92, ry: 1.34 },
];

function ReverbScope({ state }: { state: PluginState }) {
  const mode = Math.max(0, Math.min(3, Math.round(state.params.mode ?? 0)));
  const shape = REVERB_MODES[mode];
  const size = Math.max(0, Math.min(1, (state.params.size ?? 50) / 100));
  const decay = Math.max(0, Math.min(1, (state.params.decay ?? 5.6) / 20));
  const early = Math.max(0, Math.min(1, (state.params.early ?? 46) / 100));
  const diffusion = Math.max(0, Math.min(1, (state.params.diffusion ?? 82) / 100));

  const W = 1000;
  const H = 150;
  const cx = 500;
  const cy = 73;
  const rx = (150 + size * 120) * shape.rx;
  const ry = (44 + size * 12) * shape.ry;

  const nodes = Array.from({ length: shape.nodes }, (_, i) => {
    const angle = -Math.PI / 2 + (i * Math.PI * 2) / shape.nodes;
    return { x: cx + Math.cos(angle) * rx, y: cy + Math.sin(angle) * ry };
  });

  const ringPoints = (scale: number) =>
    nodes.map((node) => `${(cx + (node.x - cx) * scale).toFixed(1)},${(cy + (node.y - cy) * scale).toFixed(1)}`).join(" ");

  const rings = Array.from({ length: shape.rings }, (_, i) => {
    const scale = (i + 1) / shape.rings;
    return { scale, opacity: 0.1 + scale * 0.32 };
  });

  const earlyDots = Array.from({ length: 6 + Math.round(early * 8) }, (_, i) => {
    const angle = (i / 14) * Math.PI * 2 + 0.18;
    const t = 0.38 + (i % 4) * 0.12;
    return { x: cx + Math.cos(angle) * rx * t, y: cy + Math.sin(angle) * ry * t, o: 0.24 + early * 0.5 };
  });

  const tailX0 = 790;
  const tailX1 = 960;
  const tailBase = 52;
  const tailPoints = Array.from({ length: 40 }, (_, i) => {
    const t = i / 39;
    return { x: tailX0 + t * (tailX1 - tailX0), y: tailBase - Math.exp(-t * 3.8) * (4 + decay * 22) };
  });
  const tailPath = `M${tailX0} ${tailBase} ` + tailPoints.map((point) => `L${point.x.toFixed(1)} ${point.y.toFixed(1)}`).join(" ") + ` L${tailX1} ${tailBase} Z`;
  const tailLine = "M" + tailPoints.map((point) => `${point.x.toFixed(1)} ${point.y.toFixed(1)}`).join(" L");

  return (
    <svg viewBox={`0 0 ${W} ${H}`} preserveAspectRatio="none">
      <text x="28" y="14" className="scope-label">
        {shape.label} · {shape.nodes} NODES · {Math.round(diffusion * 100)}% DIFFUSION
      </text>

      <rect x="780" y="10" width="190" height="48" rx="4" fill="#0F1621" stroke="#243040" />
      <text x="790" y="22" className="scope-label">RT60</text>
      <text x="960" y="22" textAnchor="end" className="scope-node">{(state.params.decay ?? 5.6).toFixed(1)} s</text>
      <path d={tailPath} fill="var(--accent)" opacity=".1" />
      <path d={tailLine} fill="none" stroke="var(--accent)" strokeOpacity=".85" strokeWidth="1" />

      <rect x="24" y={cy - 9} width="44" height="18" rx="4" fill="#121A27" stroke="#2a3544" />
      <text x="46" y={cy + 3} textAnchor="middle" className="scope-label">IN</text>
      <rect x={W - 68} y={cy - 9} width="44" height="18" rx="4" fill="#121A27" stroke="#2a3544" />
      <text x={W - 46} y={cy + 3} textAnchor="middle" className="scope-label">OUT</text>
      <line x1="68" y1={cy} x2={cx - rx - 25} y2={cy} stroke="var(--accent)" strokeOpacity=".28" strokeWidth="1" />
      <line x1={cx + rx + 25} y1={cy} x2={W - 68} y2={cy} stroke="var(--accent)" strokeOpacity=".28" strokeWidth="1" />

      {rings.map((ring, i) => (
        <polygon
          key={i}
          points={ringPoints(ring.scale)}
          fill="none"
          stroke="var(--accent)"
          strokeOpacity={ring.opacity}
          strokeWidth="1"
        />
      ))}
      <polygon points={ringPoints(1)} fill="none" stroke="var(--accent)" strokeOpacity=".5" strokeWidth="1" strokeDasharray="3 4" />

      {shape.nodes % 2 === 0
        ? nodes.slice(0, shape.nodes / 2).map((node, i) => {
            const opposite = nodes[i + shape.nodes / 2];
            return (
              <line
                key={`cross-${i}`}
                x1={node.x}
                y1={node.y}
                x2={opposite.x}
                y2={opposite.y}
                stroke="var(--accent)"
                strokeOpacity=".14"
                strokeWidth="1"
              />
            );
          })
        : nodes.map((node, i) => (
            <line key={`spoke-${i}`} x1={node.x} y1={node.y} x2={cx} y2={cy} stroke="var(--accent)" strokeOpacity=".1" strokeWidth="1" />
          ))}

      {earlyDots.map((dot, i) => (
        <circle key={i} cx={dot.x} cy={dot.y} r="1.7" fill="var(--accent)" opacity={dot.o * 0.7} />
      ))}

      {nodes.map((node, i) => (
        <g key={i}>
          <rect x={node.x - 23} y={node.y - 9} width="46" height="18" rx="4" fill="#121A27" stroke="var(--accent)" strokeOpacity=".65" strokeWidth="1" />
          <circle cx={node.x - 15} cy={node.y} r="1.7" fill="var(--accent)" opacity={0.55 + decay * 0.4} />
          <text x={node.x + 3} y={node.y + 3} textAnchor="middle" className="scope-node">{`D${i + 1}`}</text>
        </g>
      ))}

      <circle cx={cx} cy={cy} r="20" fill="#0F1621" stroke="var(--accent)" strokeOpacity=".45" strokeWidth="1" />
      <text x={cx} y={cy + 3} textAnchor="middle" className="scope-label">FDN</text>
    </svg>
  );
}

export function ReverbView({ state }: { state: PluginState }) {
  const meta = useParams(state);

  return (
    <div className="fx-page reverb-page">
      <section className="scope-panel">
        <div className="scope-head">
          <div className="scope-title">Feedback delay network</div>
          <Segmented meta={meta.mode} value={state.params.mode ?? 0} onSet={setValue} />
          <div className="scope-stats">
            <span className="stat"><b>{formatValue(meta.decay, state.params.decay, "nexus")}</b><i>DECAY</i></span>
            <span className="stat"><b>{formatValue(meta.predelay, state.params.predelay, "nexus")}</b><i>PRE</i></span>
            <span className="stat"><b>{formatValue(meta.mix, state.params.mix, "nexus")}</b><i>MIX</i></span>
          </div>
        </div>
        <div className="scope-body"><ReverbScope state={state} /></div>
      </section>

      <div className="fx-rack">
        <Panel title="Space">
          <ParamGrid state={state} ids={["size", "decay", "damping", "predelay"]} columns={2} />
        </Panel>

        <Panel title="Character">
          <ParamGrid state={state} ids={["diffusion", "early", "moddepth", "modrate"]} columns={2} />
        </Panel>

        <Panel title="Image & tone">
          <ParamGrid state={state} ids={["stereo", "width", "eqlow", "eqmid", "eqhigh"]} columns={3} center />
        </Panel>

        <Panel title="Output">
          <ParamGrid state={state} ids={["lowcut", "highcut", "mix", "output", "freeze"]} columns={3} center />
        </Panel>
      </div>
    </div>
  );
}

/* ------------------------------------------------------------------ */
/* Aero Amp                                                            */
/* ------------------------------------------------------------------ */

const AMP_MODELS = [
  "B15 Bass", "SVT Bass", "Tweed 5F6", "Plexi 1959", "JCM 800",
  "Twin Reverb", "AC30", "Mark IIC+", "Dual Rectifier",
];

const MODEL_SPECS = [
  { circuit: "1×15 · 30W · 6L6", era: "1962" },
  { circuit: "8×10 · 300W · 6550", era: "1969" },
  { circuit: "4×10 · 40W · 6L6", era: "1957" },
  { circuit: "4×12 · 100W · EL34", era: "1969" },
  { circuit: "4×12 · 100W · EL34", era: "1981" },
  { circuit: "2×12 · 85W · 6L6", era: "1965" },
  { circuit: "2×12 · 30W · EL84", era: "1960" },
  { circuit: "1×12 · 60W · 6L6", era: "1984" },
  { circuit: "4×12 · 150W · 6L6", era: "1992" },
];

function cabShape(name: string) {
  if (!name || /bypass/i.test(name)) return { count: 0, cols: 1 };
  const match = name.match(/(\d+)\s*[x×]\s*(\d+)/i);
  const count = match ? Math.min(8, Math.max(1, Number(match[1]))) : 4;
  const cols = count >= 8 ? 4 : count >= 6 ? 3 : count;
  return { count, cols };
}

export function AeroView({ state }: { state: PluginState }) {
  const meta = useParams(state);
  const model = Math.round(state.params.model ?? 0);
  const cabIndex = Math.round(state.params.cab ?? 0);
  const tsOn = (state.params.ts_enable ?? 0) > 0.5;
  const bypass = (state.params.bypass ?? 0) > 0.5;
  const modelName = AMP_MODELS[model] ?? "Amplifier";
  const cabName = meta.cab?.choices?.[cabIndex] ?? "Cabinet";
  const spec = MODEL_SPECS[model] ?? MODEL_SPECS[0];
  const cab = cabShape(cabName);

  const masterMin = meta.master?.min ?? -24;
  const masterMax = meta.master?.max ?? 12;
  const masterValue = state.params.master ?? -3;
  const masterPct = Math.max(0, Math.min(100, ((masterValue - masterMin) / (masterMax - masterMin)) * 100));
  const masterTicks = [-24, -18, -12, -6, 0, 6, 12].filter((value) => value >= masterMin && value <= masterMax);
  const meter = state.meter;
  const meterPct = (value: number | undefined) => {
    const peak = Math.max(0, Math.min(1, value ?? 0));
    if (peak <= 0.00001) return 0;
    const db = 20 * Math.log10(peak);
    return Math.max(0, Math.min(100, ((db + 60) / 60) * 100));
  };
  const meterRows = [
    { label: "IN", l: meter?.inL ?? 0, r: meter?.inR ?? 0 },
    { label: "OUT", l: meter?.outL ?? 0, r: meter?.outR ?? 0 },
  ];

  return (
    <div className="aero-page">
      <aside className="amp-panel">
        <div className="panel-head">
          <h2>Amplifier</h2>
          <span className="panel-meta">09 MODELS</span>
        </div>

        <div className="amp-list">
          {AMP_MODELS.map((name, index) => (
            <button
              key={name}
              className={"amp" + (index === model ? " selected" : "")}
              onClick={() => setValue("model", index)}
            >
              <span className="amp-number">{String(index + 1).padStart(2, "0")}</span>
              {name}
            </button>
          ))}
        </div>

        <div className="amp-spec">
          <span>CIRCUIT</span>
          <strong>{spec.circuit}</strong>
          <em>{spec.era}</em>
        </div>

        <div className="cab-block">
          <Select meta={meta.cab} value={cabIndex} onSet={setValue} />
          <div className={"cab-grille" + (cab.count === 0 ? " bypassed" : "")}>
            {cab.count > 0 ? (
              <div className="cab-speakers" data-count={cab.count} style={{ gridTemplateColumns: `repeat(${cab.cols}, minmax(0, 1fr))` }}>
                {Array.from({ length: cab.count }, (_, index) => (
                  <span key={index} className="cab-speaker" />
                ))}
              </div>
            ) : (
              <span className="cab-bypass">CABINET BYPASSED</span>
            )}
            <span className="cab-caption">
              {cab.count > 0 ? `${cabName} · ${cab.count} SPEAKERS` : "DIRECT OUT"}
            </span>
          </div>
        </div>
      </aside>

      <div className="amp-surface">
        <div className="signal-chain">
          <span className="chain-node">Guitar</span>
          <span className={`chain-arrow${tsOn ? " live" : ""}`}>→</span>
          <span className={"chain-node" + (tsOn ? "" : " muted")}>TS-808</span>
          <span className={`chain-arrow${tsOn ? " live" : ""}`}>→</span>
          <span className="chain-node"><b>{modelName}</b></span>
          <span className="chain-arrow">→</span>
          <span className="chain-node">{cabName}</span>
          <span className="chain-arrow">→</span>
          <span className={"chain-node" + (bypass ? " muted" : "")}>OUT</span>
        </div>

        <section className="surface-section tone">
          <div className="section-head">
            <h2>Tone stack</h2>
            <span className="panel-meta">PREAMP · EQ · SAG</span>
          </div>
          <ParamGrid state={state} ids={["gain", "bass", "mid", "treble", "presence", "sag"]} columns={6} />
        </section>

        <section className="surface-section ts">
          <div className="section-head">
            <div className="ts-head">
              <span className={"ts-led" + (tsOn ? " on" : "")} />
              <div className="ts-title">
                <h2>TS-808 circuit</h2>
                <p>Mid-forward overdrive, in front of the amp.</p>
              </div>
            </div>
            <Toggle meta={meta.ts_enable} value={state.params.ts_enable ?? 0} onSet={setValue} />
          </div>
          <div className={"ts-body" + (tsOn ? "" : " dim")}>
            <ParamGrid state={state} ids={["ts_drive", "ts_tone", "ts_level"]} columns={3} />
          </div>
        </section>

        <section className="surface-section master">
          <div className="section-head">
            <h2>Master output</h2>
            <span className="panel-meta">DUAL MONO · STEREO</span>
          </div>
          <div className="master-layout">
            <div className="master-readout">
              <span>Master gain</span>
              <strong>{formatValue(meta.master, masterValue, "aero")}</strong>
              <div className="master-scale" aria-hidden="true">
                {masterTicks.map((value) => (
                  <i key={value} style={{ left: `${((value - masterMin) / (masterMax - masterMin)) * 100}%` }} />
                ))}
                <b style={{ left: `${masterPct}%` }} />
              </div>
              <div className="master-meter" aria-label="Live input and output peak levels">
                <div className="master-meter-head"><span>LIVE</span><b>dBFS</b></div>
                {meterRows.map((row) => (
                  <div className="meter-row" key={row.label}>
                    <span>{row.label}</span>
                    <div className="meter-pair" aria-hidden="true">
                      <i><b style={{ width: `${meterPct(row.l)}%` }} /></i>
                      <i><b style={{ width: `${meterPct(row.r)}%` }} /></i>
                    </div>
                  </div>
                ))}
              </div>
            </div>
            <div className="master-knobs">
              <Param state={state} meta={meta.master} />
              <Param state={state} meta={meta.mix} />
              <Param state={state} meta={meta.bypass} />
            </div>
          </div>
        </section>
      </div>
    </div>
  );
}
