import type { PluginState, VizState } from "../types";
import type { Band } from "../lib/curve";
import { CompGraph } from "./Graph/CompGraph";
import { DelayGraph } from "./Graph/DelayGraph";
import { EqGraph } from "./Graph/EqGraph";
import { GonioGraph } from "./Graph/GonioGraph";
import { IrGraph } from "./Graph/IrGraph";
import { LoudnessGraph } from "./Graph/LoudnessGraph";
import { SatGraph } from "./Graph/SatGraph";
import { ScopeGraph } from "./Graph/ScopeGraph";
import { SpectrumGraph } from "./Graph/SpectrumGraph";
import { isEqGroup } from "../lib/groups";

export interface EqBinding {
  bands: Band[];
  selected: string | null;
  solo: string | null;
  onSelect: (id: string) => void;
  onSolo: (id: string | null) => void;
}

export function Hero({
  state, viz, group, onChange, eq,
}: {
  state: PluginState;
  viz: VizState;
  group: string;
  onChange: (id: string, v: number) => void;
  eq: EqBinding;
}) {
  const params = state.params.filter((p) => p.group === group);
  const eqGraph = (
    <EqGraph
      bands={eq.bands}
      params={state.params}
      viz={viz}
      onChange={onChange}
      selected={eq.selected}
      onSelect={eq.onSelect}
      solo={eq.solo}
    />
  );

  if (state.plugin === "channel_strip") {
    if (isEqGroup(group)) return eqGraph;
    if (group === "Dynamics") return <CompGraph params={params} viz={viz} />;
    if (group === "Saturation") return <SatGraph params={params} />;
    return <GonioGraph viz={viz} />;
  }

  if (state.plugin === "master") {
    if (isEqGroup(group)) return eqGraph;
    if (group === "Dynamics" || group === "Maximizer") return <CompGraph params={params} viz={viz} />;
    if (group === "Imager") return <GonioGraph viz={viz} />;
    return <LoudnessGraph viz={viz} />;
  }

  if (state.plugin === "reverb") {
    return <IrGraph viz={viz} label={group} />;
  }

  if (state.plugin === "delay") {
    return <DelayGraph viz={viz} label={group} />;
  }

  if (state.plugin === "retro_color") {
    if (group === "Distort") return <SatGraph params={params} />;
    if (group === "Wobble" || group === "Magnetic") return <ScopeGraph viz={viz} label={group} spectrum={false} />;
    return <SpectrumGraph viz={viz} label={group} />;
  }

  return <ScopeGraph viz={viz} label={group} spectrum />;
}
