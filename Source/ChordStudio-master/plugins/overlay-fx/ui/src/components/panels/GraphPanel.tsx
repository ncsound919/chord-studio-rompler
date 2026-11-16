import { Key } from "../../console-ui";
import type { MutableRefObject } from "react";
import type { PluginState, VizState } from "../../types";
import type { PeakState } from "../../app/useViz";
import { meterTint, spacing } from "../../system/tokens";
import { Hero, type EqBinding } from "../Hero";
import { SlimMeter } from "../SlimMeter";

export function GraphPanel({
  state, viz, group, onChange, meters, peaks, maxed, onToggleMaxed, eq,
}: {
  state: PluginState;
  viz: VizState;
  group: string;
  onChange: (id: string, v: number) => void;
  meters: VizState["meters"];
  peaks: MutableRefObject<PeakState>;
  maxed: boolean;
  onToggleMaxed: () => void;
  eq: EqBinding;
}) {
  return (
    <section className="surface relative flex-1 overflow-hidden rounded-2xl" style={{ minHeight: spacing.graphMinH }}>
      <Hero state={state} viz={viz} group={group} onChange={onChange} eq={eq} />
      <div className="pointer-events-none absolute right-2.5 top-2.5 bottom-2.5 flex gap-1.5">
        <SlimMeter value={meters?.in ?? 0} peak={peaks.current.in} tint={meterTint.in} />
        <SlimMeter value={meters?.outL ?? 0} peak={peaks.current.outL} tint={meterTint.out} />
        <SlimMeter value={meters?.outR ?? 0} peak={peaks.current.outR} tint={meterTint.out} />
        <SlimMeter value={(meters?.gr ?? 0) / 24} peak={peaks.current.gr} tint={meterTint.gr} fromTop />
      </div>
      <div className="absolute bottom-2 left-3 flex items-center gap-3 text-chrome uppercase tracking-[0.14em] text-zinc-600">
        <span className="text-zinc-400">{group}</span>
        <span>GR {(meters?.gr ?? 0).toFixed(1)} dB</span>
        <span>Peak {(Math.max(meters?.outL ?? 0, meters?.outR ?? 0) * 100).toFixed(1)}%</span>
      </div>
      <div className="absolute bottom-2.5" style={{ right: 64 }}>
        <Key onClick={onToggleMaxed} label={maxed ? "Show controls" : "Maximize graph"}>{maxed ? "Restore" : "Maximize"}</Key>
      </div>
    </section>
  );
}
