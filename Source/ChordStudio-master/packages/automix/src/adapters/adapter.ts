// Plugin adapters: map a plugin-neutral MixPlan onto real ChordStudio
// plugin parameters. Written after the plugin audit — this file defines the
// interface plus a reference adapter over generic param ids so the closed
// loop and UI session can build against something concrete.
import type { MixPlan, TrackPlan } from "../plan/schema.js";

export interface PluginParam {
  id: string;
  value: number;
  unit?: string;
}

export interface MappedChain {
  params: PluginParam[];
  /** Stage types this adapter could not express (left for manual mapping). */
  unmapped: string[];
}

export interface PluginAdapter {
  pluginId: string;
  mapTrackChain(track: TrackPlan): MappedChain;
  mapMasterChain(master: MixPlan["master"]): MappedChain;
}

/** Reference adapter: flat `stage.index.param` ids. Real adapters replace it. */
export const referenceAdapter: PluginAdapter = {
  pluginId: "reference",
  mapTrackChain(track: TrackPlan): MappedChain {
    const params: PluginParam[] = [];
    const unmapped: string[] = [];
    track.chain.forEach((s, i) => {
      const p = (name: string, value: number, unit?: string) =>
        params.push(unit === undefined ? { id: `track.${i}.${name}`, value } : { id: `track.${i}.${name}`, value, unit });
      switch (s.type) {
        case "trim": p("trimDb", s.gainDb.value, "dB"); break;
        case "filter": p("filterMode", s.mode === "highpass" ? 0 : 1); p("filterFreq", s.freq.value, "Hz"); break;
        case "eq":
          s.bands.forEach((b, j) => {
            p(`eq${j}Freq`, b.freq.value, "Hz");
            p(`eq${j}Gain`, b.gainDb.value, "dB");
            p(`eq${j}Q`, b.q.value);
          });
          break;
        case "deesser": p("deessFreq", s.freq.value, "Hz"); p("deessThr", s.thresholdDb.value, "dB"); break;
        case "dyneq":
          p("dynFreq", s.freq.value, "Hz");
          p("dynQ", s.q.value);
          p("dynThr", s.thresholdDb.value, "dB");
          p("dynRange", s.rangeDb.value, "dB");
          break;
        case "compressor":
          p("compThr", s.thresholdDb.value, "dB");
          p("compRatio", s.ratio.value);
          p("compAttack", s.attackMs.value, "ms");
          p("compRelease", s.releaseMs.value, "ms");
          break;
        case "saturation": p("satDrive", s.driveDb.value, "dB"); break;
        case "limiter": p("limitDrive", s.driveDb.value, "dB"); break;
        default: unmapped.push(s.type);
      }
    });
    params.push({ id: "faderDb", value: track.faderDb.value, unit: "dB" });
    params.push({ id: "pan", value: track.pan.value });
    for (const send of track.sends) {
      params.push({ id: `send.${send.to}`, value: send.gainDb.value, unit: "dB" });
    }
    return { params, unmapped };
  },
  mapMasterChain(master: MixPlan["master"]): MappedChain {
    const params: PluginParam[] = [];
    const unmapped: string[] = [];
    master.chain.forEach((s, i) => {
      if (s.type === "limiter") {
        params.push({ id: `master.${i}.ceiling`, value: s.ceilingDbtp.value, unit: "dBTP" });
        params.push({ id: `master.${i}.drive`, value: s.driveDb.value, unit: "dB" });
      } else if (s.type === "compressor") {
        params.push({ id: `master.${i}.compThr`, value: s.thresholdDb.value, unit: "dB" });
        params.push({ id: `master.${i}.compRatio`, value: s.ratio.value });
      } else unmapped.push(s.type);
    });
    return { params, unmapped };
  },
};
