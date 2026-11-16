import { addJuceEventListener, getNativeFunction, isEmbedded } from "./juce";
import type { PluginState, VizState } from "../types";

function call<T>(name: string, ...args: unknown[]): Promise<T> {
  return getNativeFunction(name)(...args) as Promise<T>;
}

export const backend = {
  embedded: isEmbedded(),

  getState(): Promise<PluginState> {
    return call<PluginState>("getState");
  },

  setParam(id: string, value: number): Promise<void> {
    return call<void>("setParam", id, value);
  },

  /** Bracket a UI edit so the host records one automation gesture / undo step. */
  gesture(id: string, phase: "start" | "end"): Promise<void> {
    return call<void>("gesture", id, phase);
  },

  getViz(): Promise<VizState> {
    return call<VizState>("getViz");
  },

  setPreset(index: number): Promise<PluginState> {
    return call<PluginState>("setPreset", index);
  },

  loadSample(): Promise<PluginState> {
    return call<PluginState>("loadSample");
  },

  undo(): Promise<PluginState> {
    return call<PluginState>("undo");
  },

  redo(): Promise<PluginState> {
    return call<PluginState>("redo");
  },

  /** Run a registered one-shot panel action (tap tempo, dice...). */
  panelAction(name: string): Promise<PluginState> {
    return call<PluginState>("panelAction", name);
  },

  /** Write plugin data that is not a parameter (e.g. a drawn curve). */
  setExtra(key: string, value: unknown): Promise<PluginState> {
    return call<PluginState>("setExtra", key, value);
  },

  setChainOrder(order: string[]): Promise<PluginState> {
    return call<PluginState>("setChainOrder", order);
  },
};

// Push subscription for the native `paramsChanged` browser event
// (WebEditorBase::handleAsyncUpdate pushes a fresh PluginState on every
// APVTS change). Existing `backend` method names above are unchanged.
export function subscribeParamsChanged(cb: (state: PluginState) => void): () => void {
  return addJuceEventListener("paramsChanged", (data) => {
    cb(data as PluginState);
  });
}
