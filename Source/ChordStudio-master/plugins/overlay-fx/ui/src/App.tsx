import { useEffect, useMemo, useState } from "react";
import type { ParamDef } from "./types";
import { backend } from "./lib/bridge";
import { channelStripBands, masterBands } from "./lib/eq";
import { usePluginState } from "./app/usePluginState";
import { setUiScale, useUiScale } from "./app/uiScale";
import { useViz } from "./app/useViz";
import { Toolbar } from "./components/panels/Toolbar";
import { ModuleRow, type ParameterGroup } from "./components/panels/ModuleRow";
import { GraphPanel } from "./components/panels/GraphPanel";
import { ContextStrip } from "./components/panels/ContextStrip";
import { EqBandControls } from "./components/Graph/EqBandControls";
import { Footer } from "./components/panels/Footer";
import { ContextMenu } from "./components/overlays/ContextMenu";
import { PresetBrowser } from "./components/overlays/PresetBrowser";
import { HelpPanel } from "./components/overlays/HelpPanel";
import { BridgeErrorScreen } from "./components/overlays/ErrorBoundary";
import { isEqGroup } from "./lib/groups";
import { NativePanelHost } from "./app/NativePanelHost";
import { panels } from "./console-ui/panels";

export default function App() {
  const plugin = usePluginState();
  const { viz, peaks } = useViz(plugin.state?.viz);
  // UI scale lives in the shared uiScale store (same state the toolbar
  // writes, and useCanvas reads) — not a second local copy.
  const scale = useUiScale();
  const [maxed, setMaxed] = useState(false);
  const [browser, setBrowser] = useState(false);
  const [help, setHelp] = useState(false);
  const [favs, setFavs] = useState<Record<string, boolean>>({});
  const [menu, setMenu] = useState<{ p: ParamDef; x: number; y: number } | null>(null);

  const groups = useMemo<ParameterGroup[]>(() => {
    const out: ParameterGroup[] = [];
    for (const p of plugin.state?.params ?? []) {
      const g = out.find((x) => x.group === p.group);
      if (g) g.params.push(p);
      else out.push({ group: p.group, params: [p] });
    }
    return out;
  }, [plugin.state]);

  // EQ band focus is shared by the graph (node highlighting) and the band
  // controls rendered in the ModuleRow gap before the macros.
  const [eqSelected, setEqSelected] = useState<string | null>(null);
  const [eqSolo, setEqSolo] = useState<string | null>(null);
  const eqBands = useMemo(() => {
    const params = plugin.state?.params ?? [];
    if (plugin.state?.plugin === "channel_strip") return channelStripBands(params);
    if (plugin.state?.plugin === "master") return masterBands(params);
    return [];
  }, [plugin.state]);
  useEffect(() => {
    if (!eqBands.some((b) => b.id === eqSelected)) setEqSelected(eqBands[0]?.id ?? null);
  }, [eqBands, eqSelected]);

  if (plugin.status === "error") return <BridgeErrorScreen />;
  if (plugin.status === "loading" || !plugin.state) {
    return <div className="flex h-full items-center justify-center text-sm text-zinc-600">Loading…</div>;
  }

  const state = plugin.state;
  // A plugin that names a Console B faceplate gets it instead of the generic
  // module UI; unknown panel names fall through to the generic UI.
  if (state.panel && panels[state.panel]) {
    return <NativePanelHost state={state} peaks={peaks} viz={viz} onChange={plugin.onChange} onPresetIndex={plugin.setPresetIndex} onLoadSample={plugin.loadSample} />;
  }
  const presetList = state.presets ?? [];
  const presetIndex = state.presetIndex ?? 0;
  const macroParams = (state.macros ?? [])
    .map((mc) => state.params.find((p) => p.id === mc.id))
    .filter((p): p is ParamDef => !!p);
  const activeGroup = plugin.selected ?? groups[0]?.group ?? "";
  const activeParams = groups.find((g) => g.group === activeGroup)?.params ?? [];
  const notes = presetList[presetIndex]?.notes ?? "";

  return (
    <div className="h-full w-full overflow-hidden">
      <div style={{ width: `${100 / scale}%`, height: `${100 / scale}%`, transform: `scale(${scale})`, transformOrigin: "top left" }}
        className="app-bg flex flex-col gap-2.5 p-2.5">
        <Toolbar
          state={state}
          presetList={presetList}
          presetIndex={presetIndex}
          onPresetIndex={plugin.setPresetIndex}
          onOpenBrowser={() => setBrowser(true)}
          embedded={backend.embedded}
          mocks={plugin.mocks}
          devIndex={plugin.devIndex}
          onDevIndex={plugin.setDevIndex}
          onLoadSample={plugin.loadSample}
          ab={plugin.ab}
          onSwitchAB={plugin.switchAB}
          onCopyAB={plugin.copyAB}
          canUndo={plugin.canUndo}
          canRedo={plugin.canRedo}
          onUndo={plugin.undo}
          onRedo={plugin.redo}
          scale={scale}
          onScale={setUiScale}
          help={help}
          onHelp={() => setHelp(true)}
        />
        {!maxed ? (
          <ModuleRow
            groups={groups}
            activeGroup={activeGroup}
            onSelect={plugin.setSelected}
            onToggle={plugin.onChange}
            meters={viz.meters}
            macroParams={macroParams}
            onChange={plugin.onChange}
            onMenu={(p, x, y) => setMenu({ p, x, y })}
            order={state.chainOrder}
            plugin={state.plugin}
            onReorder={plugin.setChainOrder}
            centerSlot={
              isEqGroup(activeGroup) ? (
                <EqBandControls
                  bands={eqBands}
                  params={state.params}
                  selected={eqSelected}
                  onSelect={setEqSelected}
                  onChange={plugin.onChange}
                  solo={eqSolo}
                  onSolo={setEqSolo}
                  onMenu={(p, x, y) => setMenu({ p, x, y })}
                />
              ) : undefined
            }
          />
        ) : null}
        <GraphPanel
          state={state}
          viz={viz}
          group={activeGroup}
          onChange={plugin.onChange}
          meters={viz.meters}
          peaks={peaks}
          maxed={maxed}
          onToggleMaxed={() => setMaxed((v) => !v)}
          eq={{ bands: eqBands, selected: eqSelected, solo: eqSolo, onSelect: setEqSelected, onSolo: setEqSolo }}
        />
        {/* EQ is edited by the band strip inside the graph, so its ContextStrip
            would repeat every band's params. Other groups keep the strip. */}
        {!maxed && !isEqGroup(activeGroup) ? (
          <ContextStrip
            params={activeParams}
            onChange={plugin.onChange}
            onMenu={(p, x, y) => setMenu({ p, x, y })}
          />
        ) : null}
        <Footer ab={plugin.ab} unsaved={plugin.unsaved} notice={plugin.notice} />
      </div>

      {menu ? (
        <ContextMenu
          menu={menu}
          onClose={() => setMenu(null)}
          onChange={plugin.onChange}
          onSetDefault={plugin.setDefault}
        />
      ) : null}

      {browser ? (
        <PresetBrowser
          presets={presetList}
          index={presetIndex}
          notes={notes}
          favorites={favs}
          onFav={(name) => setFavs((f) => ({ ...f, [name]: !f[name] }))}
          onPick={plugin.setPresetIndex}
          onClose={() => setBrowser(false)}
        />
      ) : null}

      {help ? (
        <HelpPanel title={`${state.title} · ${activeGroup}`} params={activeParams} onClose={() => setHelp(false)} />
      ) : null}
    </div>
  );
}
