import { useEffect, useMemo, useRef, useState } from "react";
import { backend } from "../lib/bridge";
import { describeError } from "../lib/errors";
import type { AppState, ChopOptions, DrumLayerState, DrumPadState, DrumState, InputSamplerState, SampleLibraryInfo } from "../types";
import { padLabel } from "../console-ui/panels/Pads";
import { fileToBase64, isAudioFile } from "../lib/drums";
import {
  SamplerPanel,
  samplerProgramSchema,
  type ChopSettings,
  type FileActionGroup,
  type LayerInfo,
  type PerformHost,
  type SamplerHost,
  type SamplerState,
  type TrimOp,
  type TrimSettings,
} from "../console-ui/panels/SamplerPanel";
import type { SliceRegion } from "../console-ui/renderers";
import { createStateStore, type ParamMap } from "../console-ui/store";
import { toNorm, toValue, type ParamSpec } from "../console-ui/param";

/**
 * The unified Console `SamplerPanel` bound to the drum engine through the
 * WebView bridge. Every control maps to a bridge call the old `DrumsPanel`
 * used; nothing here is UI-only except Full level / 16 levels.
 *
 * Skill coverage (sampling-chop):
 *   slice mapping   chopDrumSampleWith / assignDrumSlicesWith (threshold,
 *                   regions, BPM, manual markers dropped on the waveform)
 *   time-stretching editDrumSample stretchRatio via the Trim deck
 *   pitch shifting  per-layer tuneCoarse/tuneFine in the Program deck
 *   velocity layers the four layers with L1–L4 tabs (same overlap rule as the
 *                   old UI: the lowest-numbered active layer wins)
 * Round-robin is absent: the engine has no such mode, so there is nothing to
 * bind. That is native work (Job A), not a UI gap.
 */

const clamp = (v: number, lo: number, hi: number): number => Math.min(hi, Math.max(lo, v));
const gainToDb = (g: number): number => 20 * Math.log10(Math.max(1e-4, g));
const dbToGain = (db: number): number => clamp(Math.pow(10, db / 20), 0, 2);
const baseName = (path: string): string => path.split(/[/\\]/).pop() || path;

type SchemaKey = keyof typeof samplerProgramSchema;
const specOf = (k: SchemaKey): ParamSpec => samplerProgramSchema[k].spec ?? {};

interface KeyBinding {
  get: (pad: DrumPadState, layer: DrumLayerState) => number;
  /** `layer` is the addressed layer's current state (for frame-based keys). */
  set: (norm: number, layerIndex: number, layer?: DrumLayerState) => Partial<DrumPadState>;
}

/** Frames in a layer's sample (0 = unknown/empty). */
const framesOf = (layer?: DrumLayerState): number => Math.max(0, layer?.sampleLength ?? 0);

/**
 * Normalised 0..1 positions for every Program-deck key, read from the native
 * snapshot units (Source/app/DrumMachineController.cpp setPad) and written
 * back through setDrumPad. Units that differ from the kit schema are converted
 * here so the panel code stays untouched:
 * - volume: native linear gain 0..2 <-> schema dB -48..+6 (exact: +6 dB = 2.0)
 * - filterCutoff: native 0..1 passes through; the kit's Hz readout is its own
 *   log interpretation of that position, matching the old 0..1 slider
 * - filterEnvAmount: native unipolar 0..1; the schema is unipolar % for the
 *   same reason the old UI used a raw 0..1 slider
 * - pitchEnvAmount: native 0..1 with 0.5 = 0 st, exactly the old UI's
 *   (v - 0.5) * 48 st formatting
 * - lfoPitch/lfoCutoff/lfoVolume: native bipolar -100..+100; the schema is
 *   bipolar % with centre detent, so positions and readouts agree
 */
/** Exported for unit tests: the norm <-> native conversions per Program key. */
export const programBindings: Record<SchemaKey, KeyBinding> = {
  volume: {
    get: (pad) => toNorm(gainToDb(pad.volume ?? 1), specOf("volume")),
    set: (norm) => ({ volume: dbToGain(toValue(norm, specOf("volume"))) }),
  },
  pan: {
    get: (pad) => toNorm((pad.pan ?? 0.5) * 100 - 50, specOf("pan")),
    set: (norm) => ({ pan: (toValue(norm, specOf("pan")) + 50) / 100 }),
  },
  tuneCoarse: {
    get: (_pad, layer) => toNorm(layer.tuneCoarse ?? 0, specOf("tuneCoarse")),
    set: (norm, layerIndex) => ({
      tuneCoarse: Math.round(clamp(toValue(norm, specOf("tuneCoarse")), -24, 24)),
      layer: layerIndex,
    }),
  },
  tuneFine: {
    get: (_pad, layer) => toNorm(layer.tuneFine ?? 0, specOf("tuneFine")),
    set: (norm, layerIndex) => ({
      tuneFine: clamp(toValue(norm, specOf("tuneFine")), -100, 100),
      layer: layerIndex,
    }),
  },
  filterShape: {
    get: (pad) => toNorm(pad.csFilterShape ?? 0, specOf("filterShape")),
    set: (norm) => ({ csFilterShape: toValue(norm, specOf("filterShape")) }),
  },
  filterCutoff: {
    get: (pad) => clamp(pad.filterCutoff ?? 1, 0, 1),
    set: (norm) => ({ filterCutoff: clamp(norm, 0, 1) }),
  },
  filterResonance: {
    get: (pad) => toNorm((pad.filterResonance ?? 0) * 100, specOf("filterResonance")),
    set: (norm) => ({ filterResonance: toValue(norm, specOf("filterResonance")) / 100 }),
  },
  filterEnvAmount: {
    get: (pad) => clamp(pad.filterEnvAmount ?? 0, 0, 1),
    set: (norm) => ({ filterEnvAmount: clamp(norm, 0, 1) }),
  },
  ampAttackMs: {
    get: (pad) => toNorm(pad.ampAttackMs ?? 0, specOf("ampAttackMs")),
    set: (norm) => ({ ampAttackMs: toValue(norm, specOf("ampAttackMs")) }),
  },
  ampDecayMs: {
    get: (pad) => toNorm(Math.max(1, pad.ampDecayMs ?? 300), specOf("ampDecayMs")),
    set: (norm) => ({ ampDecayMs: toValue(norm, specOf("ampDecayMs")) }),
  },
  ampSustain: {
    get: (pad) => toNorm((pad.ampSustain ?? 1) * 100, specOf("ampSustain")),
    set: (norm) => ({ ampSustain: toValue(norm, specOf("ampSustain")) / 100 }),
  },
  ampReleaseMs: {
    get: (pad) => toNorm(Math.max(1, pad.ampReleaseMs ?? 200), specOf("ampReleaseMs")),
    set: (norm) => ({ ampReleaseMs: toValue(norm, specOf("ampReleaseMs")) }),
  },
  velocitySensitivity: {
    get: (pad) => toNorm((pad.velocitySensitivity ?? 1) * 100, specOf("velocitySensitivity")),
    set: (norm) => ({ velocitySensitivity: toValue(norm, specOf("velocitySensitivity")) / 100 }),
  },
  velocityToFilter: {
    get: (pad) => toNorm((pad.velocityToFilter ?? 0) * 100, specOf("velocityToFilter")),
    set: (norm) => ({ velocityToFilter: toValue(norm, specOf("velocityToFilter")) / 100 }),
  },
  pitchEnvAmount: {
    get: (pad) => clamp(pad.pitchEnvAmount ?? 0.5, 0, 1),
    set: (norm) => ({ pitchEnvAmount: clamp(norm, 0, 1) }),
  },
  pitchAttackMs: {
    get: (pad) => toNorm(pad.pitchAttackMs ?? 0, specOf("pitchAttackMs")),
    set: (norm) => ({ pitchAttackMs: toValue(norm, specOf("pitchAttackMs")) }),
  },
  pitchDecayMs: {
    get: (pad) => toNorm(Math.max(1, pad.pitchDecayMs ?? 300), specOf("pitchDecayMs")),
    set: (norm) => ({ pitchDecayMs: toValue(norm, specOf("pitchDecayMs")) }),
  },
  lfoType: {
    get: (pad) => toNorm(pad.lfoType ?? 0, specOf("lfoType")),
    set: (norm) => ({ lfoType: toValue(norm, specOf("lfoType")) }),
  },
  lfoRate: {
    get: (pad) => toNorm(clamp(pad.lfoRate ?? 4, 0.05, 30), specOf("lfoRate")),
    set: (norm) => ({ lfoRate: toValue(norm, specOf("lfoRate")) }),
  },
  lfoPitch: {
    get: (pad) => clamp(((pad.lfoPitch ?? 0) + 100) / 200, 0, 1),
    set: (norm) => ({ lfoPitch: clamp(norm, 0, 1) * 200 - 100 }),
  },
  lfoCutoff: {
    get: (pad) => clamp(((pad.lfoCutoff ?? 0) + 100) / 200, 0, 1),
    set: (norm) => ({ lfoCutoff: clamp(norm, 0, 1) * 200 - 100 }),
  },
  lfoVolume: {
    get: (pad) => clamp(((pad.lfoVolume ?? 0) + 100) / 200, 0, 1),
    set: (norm) => ({ lfoVolume: clamp(norm, 0, 1) * 200 - 100 }),
  },
  triggerMode: {
    get: (pad) => (pad.triggerMode === "gate" ? 1 : 0),
    set: (norm) => ({ triggerMode: norm >= 0.5 ? "gate" : "oneshot" }),
  },
  // 17 options (Off, 1..16): option i sits at norm i/16.
  muteGroup: {
    get: (pad) => clamp(pad.muteGroup ?? 0, 0, 16) / 16,
    set: (norm) => ({ muteGroup: clamp(Math.round(norm * 16), 0, 16) }),
  },
  layerVolume: {
    get: (_pad, layer) => toNorm(gainToDb(layer.volume ?? 1), specOf("layerVolume")),
    set: (norm, layerIndex) => ({ layerVolume: dbToGain(toValue(norm, specOf("layerVolume"))), layer: layerIndex }),
  },
  layerPan: {
    get: (_pad, layer) => toNorm((layer.pan ?? 0.5) * 100 - 50, specOf("layerPan")),
    set: (norm, layerIndex) => ({ layerPan: (toValue(norm, specOf("layerPan")) + 50) / 100, layer: layerIndex }),
  },
  velStart: {
    get: (_pad, layer) => clamp(layer.velStart ?? 0, 0, 127) / 127,
    set: (norm, layerIndex) => ({ velStart: Math.round(clamp(norm, 0, 1) * 127), layer: layerIndex }),
  },
  velEnd: {
    get: (_pad, layer) => clamp(layer.velEnd ?? 127, 0, 127) / 127,
    set: (norm, layerIndex) => ({ velEnd: Math.round(clamp(norm, 0, 1) * 127), layer: layerIndex }),
  },
  layerActive: {
    get: (_pad, layer) => (layer.active === false ? 0 : 1),
    set: (norm, layerIndex) => ({ active: norm >= 0.5, layer: layerIndex }) as Partial<DrumPadState>,
  },
  reverse: {
    get: (_pad, layer) => (layer.reverse ? 1 : 0),
    set: (norm, layerIndex) => ({ reverse: norm >= 0.5, layer: layerIndex }),
  },
  loop: {
    get: (_pad, layer) => (layer.loop ? 1 : 0),
    set: (norm, layerIndex) => ({ loop: norm >= 0.5, layer: layerIndex }) as Partial<DrumPadState>,
  },
  loopMode: {
    get: (_pad, layer) => toNorm(layer.loopMode ?? 0, specOf("loopMode")),
    set: (norm, layerIndex) =>
      ({ loopMode: Math.round(toValue(norm, specOf("loopMode"))), layer: layerIndex }) as Partial<DrumPadState>,
  },
  // Loop points travel as frames at the file rate; the panel shows % of the sample.
  loopStart: {
    get: (_pad, layer) => {
      const n = framesOf(layer);
      return n > 0 ? clamp((layer.loopStart ?? 0) / n, 0, 1) : 0;
    },
    set: (norm, layerIndex, layer) =>
      ({ loopStart: Math.round(clamp(norm, 0, 1) * framesOf(layer)), layer: layerIndex }) as Partial<DrumPadState>,
  },
  loopEnd: {
    get: (_pad, layer) => {
      const n = framesOf(layer);
      const end = layer.loopEnd ?? -1;
      return n > 0 && end >= 0 ? clamp(end / n, 0, 1) : 1;
    },
    set: (norm, layerIndex, layer) => {
      const n = framesOf(layer);
      // The far end means "to the region end" (-1), so it follows later trims.
      const end = norm >= 0.999 || n <= 0 ? -1 : Math.round(clamp(norm, 0, 1) * n);
      return { loopEnd: end, layer: layerIndex } as Partial<DrumPadState>;
    },
  },
  loopCrossfade: {
    get: (_pad, layer) => {
      const rate = layer.sampleRate && layer.sampleRate > 0 ? layer.sampleRate : 48000;
      return toNorm(((layer.loopCrossfade ?? 0) * 1000) / rate, specOf("loopCrossfade"));
    },
    set: (norm, layerIndex, layer) => {
      const rate = layer?.sampleRate && layer.sampleRate > 0 ? layer.sampleRate : 48000;
      const ms = toValue(norm, specOf("loopCrossfade"));
      return { loopCrossfade: Math.round((ms * rate) / 1000), layer: layerIndex } as Partial<DrumPadState>;
    },
  },
  padNote: {
    get: (pad) => clamp(pad.note ?? 36, 0, 127) / 127,
    set: (norm) => ({ note: Math.round(clamp(norm, 0, 1) * 127) }),
  },
  outputChannel: {
    get: (pad) => clamp(pad.channel ?? 0, 0, 23) / 23,
    set: (norm) => ({ channel: Math.round(clamp(norm, 0, 1) * 23) }),
  },
  polyphony: {
    get: (pad) => clamp(pad.polyphony ?? 0, 0, 16) / 16,
    set: (norm) => ({ polyphony: Math.round(clamp(norm, 0, 1) * 16) }),
  },
  mono: { get: (pad) => (pad.mono ? 1 : 0), set: (norm) => ({ mono: norm >= 0.5 }) },
  mute: { get: (pad) => (pad.mute ? 1 : 0), set: (norm) => ({ mute: norm >= 0.5 }) },
  solo: { get: (pad) => (pad.solo ? 1 : 0), set: (norm) => ({ solo: norm >= 0.5 }) },
};

/** Chord qualities the native Chromatic chords mode accepts (old DrumsPanel list). */
export const CHROMATIC_CHORDS = [
  "Major", "Minor", "Dominant7", "Major7", "Minor7", "Sus2", "Sus4",
  "Diminished", "Augmented", "Major6", "Minor6", "Major9", "Minor9", "Dominant9",
] as const;
const NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];

/** The AppState slice the Perform and Browse modes read. */
export type SamplerAppState = Pick<AppState,
  | "padPerform" | "padPerformMode" | "padPerformChordType" | "padPerformOctave" | "padPerformScale"
  | "padPerformBaseNotePc" | "padPerformChromaticChord" | "padPerformConstrainToScale"
  | "padPerformBankBehaviour" | "padPerformVelocity" | "progressions" | "progressionIndex" | "sampleFolders"
> & { scales: { id: string; name: string }[] };

/** Every schema key is supported, so the Program deck renders in full. */
export const samplerMap: ParamMap = Object.fromEntries(
  Object.keys(samplerProgramSchema).map((k) => [k, k]),
);

/** Layer-0 fallback for payloads without a layers array (mirrors DrumsPanel). */
function layersOf(pad: DrumPadState): DrumLayerState[] {
  if (pad.layers && pad.layers.length > 0) return pad.layers;
  return [
    {
      index: 0,
      active: true,
      sample: pad.sample,
      hasSample: pad.hasSample,
      sampleLength: pad.sampleLength,
      sampleRate: pad.sampleRate,
      volume: pad.layerVolume,
      pan: pad.layerPan,
      tuneCoarse: pad.tuneCoarse,
      tuneFine: pad.tuneFine,
      reverse: pad.reverse,
      velStart: pad.velStart,
      velEnd: pad.velEnd,
      sliceStart: 0,
      sliceEnd: -1,
      offset: 0,
    },
  ];
}

export interface SamplerViewProps {
  drums: DrumState;
  embedded: boolean;
  /** Song tempo for the Sequence deck readout. */
  tempo: number;
  /** Engine sample rate; seconds are derived as samples / rate. */
  sampleRate: number;
  onError: (message: string) => void;
  /** Pad Perform + progressions + library folders; omit to hide those modes. */
  app?: SamplerAppState;
  /** Native calls that answer with a full AppState (Pad Perform) hand it back here. */
  onAppState?: (next: AppState) => void;
  onAddSampleFolder?: () => void;
}

const DEFAULT_CHOP: ChopSettings = {
  mode: "threshold",
  threshold: 0.5,
  regions: 16,
  bpm: 90,
  sliceBeats: 1,
  minLengthMs: 20,
  snapToZero: true,
};

const DEFAULT_TRIM: TrimSettings = {
  start: 0,
  end: 1,
  fadeInMs: 0,
  fadeOutMs: 0,
  gainDb: 0,
  stretchRatio: 1,
};

export function SamplerView({ drums, embedded, tempo, sampleRate, onError, app, onAppState, onAddSampleFolder }: SamplerViewProps) {
  const [selected, setSelected] = useState(0);
  const [layerIdx, setLayerIdx] = useState(0);
  const [chop, setChop] = useState<ChopSettings>({ ...DEFAULT_CHOP, bpm: Math.round(tempo) || 90 });
  const [slices, setSlices] = useState<SliceRegion[]>([]);
  const [trim, setTrim] = useState<TrimSettings>(DEFAULT_TRIM);
  const [peaks, setPeaks] = useState<number[]>([]);
  const [assignedFirst, setAssignedFirst] = useState<number | null>(null);
  // Manual chop markers, in sample frames of the primary layer.
  const [markers, setMarkers] = useState<number[]>([]);
  const [stepVelocity, setStepVelocity] = useState(0.85);
  const [library, setLibrary] = useState<SampleLibraryInfo | null>(null);
  // Sampler input (Record mode): state from native, levels kept out of React.
  const [input, setInput] = useState<InputSamplerState | null>(null);
  const levels = useRef<[number, number]>([0, 0]);
  // Note repeat mode from the panel's key (rate = the Time Correct grid).
  const repeatRef = useRef<{ on: boolean; rate: number }>({ on: false, rate: 4 });
  useEffect(() => {
    if (!embedded) return;
    let live = true;
    backend.getInputSampler().then((st) => { if (live) setInput(st); }).catch(() => undefined);
    const off = backend.onInputSampler((st) => {
      if (st.levels) levels.current = st.levels;
      setInput((prev) => (prev && prev.state === st.state && prev.source === st.source && prev.enabled === st.enabled
        && prev.monitor === st.monitor && prev.thresholdDb === st.thresholdDb && Math.abs(prev.seconds - st.seconds) < 0.05 ? prev : st));
    });
    void backend.setInputMetering(true).catch(() => undefined);
    return () => {
      live = false;
      off();
      void backend.setInputMetering(false).catch(() => undefined);
    };
  }, [embedded]);
  const chopToken = useRef(0);
  // Live playhead: the host pushes `drumStep` every tick; drumsChanged only
  // arrives after edits, so reading drums.step froze the playhead.
  const [liveStep, setLiveStep] = useState<number | null>(null);
  useEffect(() => {
    if (!embedded) return;
    return backend.onDrumStep((step) => setLiveStep(step));
  }, [embedded]);

  const pad: DrumPadState | undefined = drums.pads[selected];
  const layers = useMemo(() => (pad ? layersOf(pad) : []), [pad]);
  const layer: DrumLayerState | undefined = layers[Math.min(layerIdx, layers.length - 1)];
  // Chop/assign always address the primary layer's sample (native behaviour).
  const primaryLength = pad ? layersOf(pad)[0]?.sampleLength ?? 0 : 0;
  // Frames are at the FILE's rate. Older hosts don't send it; then durations are
  // unknown (shown as such) and time-based chop settings fall back to the device rate.
  const fileRate = (l: DrumLayerState | undefined) => (l?.sampleRate && l.sampleRate > 0 ? l.sampleRate : undefined);
  const primaryRate = pad ? fileRate(layersOf(pad)[0]) : undefined;
  const chopRate = primaryRate ?? (sampleRate > 0 ? sampleRate : 48000);
  const layerRate = fileRate(layer);

  // A trim window belongs to one pad/layer and is consumed by Apply.
  useEffect(() => {
    setTrim(DEFAULT_TRIM);
  }, [selected, layerIdx]);

  // Markers belong to one sample.
  useEffect(() => {
    setMarkers([]);
  }, [selected, primaryLength]);

  const fail = (promise: Promise<unknown>): void => {
    promise.catch((error: unknown) => onError(describeError(error)));
  };

  // Sample library: re-read when the folder list changes (Add folder is a native dialog).
  const folderKey = (app?.sampleFolders ?? []).join("|");
  const refreshLibrary = (): void => {
    if (!embedded) return;
    backend.getSampleLibrary().then(setLibrary).catch((error: unknown) => onError(`Could not read the sample library (${describeError(error)})`));
  };
  useEffect(() => {
    if (app) refreshLibrary();
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [embedded, folderKey, app !== undefined]);

  // Waveform peaks for the selected pad/layer.
  useEffect(() => {
    if (!embedded || !layer?.hasSample) {
      setPeaks([]);
      return;
    }
    let live = true;
    backend
      .getDrumPeaks(selected, 128, layer.index)
      .then((p) => {
        if (live) setPeaks(p);
      })
      .catch(() => {
        if (live) setPeaks([]);
      });
    return () => {
      live = false;
    };
  }, [embedded, selected, layer?.hasSample, layer?.index, layer?.sample]);

  const runChop = async (settings: ChopSettings, padIndex: number, length: number): Promise<void> => {
    if (!embedded || length <= 0 || (settings.mode === "manual" && markers.length === 0)) {
      setSlices([]);
      return;
    }
    const token = (chopToken.current += 1);
    const options: ChopOptions = {
      mode: settings.mode,
      threshold: settings.threshold,
      regions: settings.regions,
      bpm: settings.bpm,
      sliceBeats: settings.sliceBeats,
      snapToZero: settings.snapToZero,
      minLength: Math.max(0, Math.round((settings.minLengthMs / 1000) * chopRate)),
      ...(settings.mode === "manual" ? { markers } : {}),
    };
    try {
      const out = await backend.chopDrumSampleWith(padIndex, options);
      if (chopToken.current !== token) return;
      setSlices(out.map((s) => ({ start: s.start / length, end: s.end / length })));
    } catch (error: unknown) {
      if (chopToken.current !== token) return;
      setSlices([]);
      fail(Promise.reject(error));
    }
  };

  // Re-chop when the source, the settings, or the song tempo change.
  const chopKey = `${selected}:${primaryLength}:${chop.mode}:${chop.threshold}:${chop.regions}:${chop.bpm}:${chop.sliceBeats}:${chop.minLengthMs}:${chop.snapToZero}:${markers.join(",")}`;
  // Debounced: chopDrumSampleWith runs synchronously on the JUCE message
  // thread, so a knob drag must not fire one analysis per pointer move.
  useEffect(() => {
    const t = window.setTimeout(() => void runChop(chop, selected, primaryLength), 120);
    return () => window.clearTimeout(t);
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [chopKey]);

  // Stable store: created once, pointed at fresh data by `store.update`. The
  // write handler reads live props through a ref so its identity never changes
  // (react.dev: a changing `subscribe` makes React resubscribe every render).
  const live = useRef({ embedded, selected, fail });
  live.current = { embedded, selected, fail };

  const store = useMemo(
    () =>
      createStateStore<{ pad: DrumPadState; layer: DrumLayerState }>({
        read: ({ pad, layer }, id) => (programBindings as Record<string, KeyBinding>)[id]?.get(pad, layer),
        write: (id, value, { layer }) => {
          const binding = (programBindings as Record<string, KeyBinding>)[id];
          if (!binding) return;
          const h = live.current;
          if (h.embedded) h.fail(backend.setDrumPad(h.selected, binding.set(value, layer.index, layer)));
        },
      }),
    [],
  );

  useEffect(() => {
    const p = drums.pads[selected];
    if (!p) return;
    const ls = layersOf(p);
    store.update({ pad: p, layer: ls[Math.min(layerIdx, ls.length - 1)] });
  }, [store, drums, selected, layerIdx]);

  // Drop: first audio file onto the target pad, the rest onto the following
  // pads, all into the selected layer (old DrumsPanel behaviour). Failures are
  // reported per file instead of being swallowed.
  const dropOnPads = async (target: number, files: File[]): Promise<void> => {
    const audio = files.filter(isAudioFile);
    if (audio.length === 0) {
      onError("No audio files in that drop.");
      return;
    }
    const failed: string[] = [];
    let index = target;
    for (const file of audio) {
      if (index >= drums.padCount) break;
      try {
        await backend.uploadDrumSample(index, file.name.replace(/\.[^.]+$/, ""), await fileToBase64(file), layerIdx);
        index += 1;
      } catch (error: unknown) {
        failed.push(`${file.name} (${describeError(error)})`);
      }
    }
    if (failed.length) onError(`Could not load ${failed.join(", ")}`);
  };

  const libraryHost = {
    folders: library?.folders ?? app?.sampleFolders ?? [],
    files: library?.files ?? [],
    load: (path: string) => fail(backend.loadLibrarySample(selected, path, layerIdx).then(() => undefined)),
    addFolder: () => {
      if (onAddSampleFolder) onAddSampleFolder();
      else fail(backend.addSampleFolder());
    },
    removeFolder: (index: number) => fail(backend.removeSampleFolder(index).then(setLibrary)),
    refresh: refreshLibrary,
  };

  const fileActions: FileActionGroup[] = [
    { title: "Kit", actions: [
      { label: "Load kit", run: () => fail(backend.loadDrumKit()) },
      { label: "Save kit", run: () => fail(backend.saveDrumKit()) },
      { label: "Find missing", run: () => fail(backend.resolveKitSamples().then(() => undefined)) },
    ] },
    { title: "MPC program (.xpm)", actions: [
      { label: "Import", run: () => fail(backend.importDrumProgram()) },
      { label: "Export", run: () => fail(backend.exportDrumProgram()) },
    ] },
    { title: "Drum MIDI", actions: [
      { label: "Import", run: () => fail(backend.importDrumMidi()) },
      { label: "Export", run: () => fail(backend.exportDrumMidi()) },
    ] },
  ];

  // Pad Perform calls answer with the full AppState and do not push it, so
  // the answer is handed back to App or the panel would show stale settings.
  const perf = (promise: Promise<AppState>): void => fail(promise.then((next) => onAppState?.(next)));
  const performHost: PerformHost | undefined = app ? {
    settings: {
      on: app.padPerform,
      mode: app.padPerformMode,
      chordType: app.padPerformChordType,
      octave: app.padPerformOctave,
      scale: app.padPerformScale,
      basePc: app.padPerformBaseNotePc,
      chromaticChord: app.padPerformChromaticChord,
      constrain: app.padPerformConstrainToScale,
      bankBehaviour: app.padPerformBankBehaviour,
      velocity: app.padPerformVelocity,
    },
    scales: app.scales,
    chromaticChords: CHROMATIC_CHORDS,
    progressions: app.progressions.map((p) => ({ name: p.name, chords: p.chords.map((c) => c.name) })),
    progressionIndex: app.progressionIndex,
    set: (patch) => {
      if (patch.on !== undefined) perf(backend.setPadPerform(patch.on));
      if (patch.mode !== undefined) perf(backend.setPadPerformMode(patch.mode));
      if (patch.chordType !== undefined) perf(backend.setPadPerformChordType(patch.chordType));
      if (patch.octave !== undefined) perf(backend.setPadPerformOctave(patch.octave));
      if (patch.scale !== undefined) perf(backend.setPadPerformScale(patch.scale));
      if (patch.basePc !== undefined) perf(backend.setPadPerformBaseNote(patch.basePc < 0 ? "" : NOTE_NAMES[patch.basePc]));
      if (patch.chromaticChord !== undefined) perf(backend.setPadPerformChromaticChord(patch.chromaticChord));
      if (patch.constrain !== undefined) perf(backend.setPadPerformConstrainToScale(patch.constrain));
      if (patch.bankBehaviour !== undefined) perf(backend.setPadPerformBankBehaviour(patch.bankBehaviour));
      if (patch.velocity !== undefined) perf(backend.setPadPerformVelocity(clamp(Math.round(patch.velocity), 1, 127)));
    },
    save: () => perf(backend.savePadPerformSettings()),
    selectProgression: (index) => perf(backend.setProgression(index)),
    importProgression: () => fail(backend.importProgression()),
    progressionFromMidi: () => fail(backend.importProgressionFromMidi()),
    exportProgression: () => fail(backend.exportProgression()),
  } : undefined;

  const applyInput = (promise: Promise<InputSamplerState>): void => fail(promise.then(setInput));
  const inputHost = (st: InputSamplerState): NonNullable<SamplerHost["input"]> => ({
    armed: st.state !== "idle",
    recording: st.state === "recording",
    source: st.source,
    sources: st.sources,
    threshold: clamp((st.thresholdDb + 60) / 60, 0, 1),
    monitor: st.monitor,
    level: () => levels.current,
    setSource: (i) => applyInput(backend.setInputSampler({ source: i })),
    setThreshold: (v) => applyInput(backend.setInputSampler({ thresholdDb: clamp(v, 0, 1) * 60 - 60 })),
    setMonitor: (on) => applyInput(backend.setInputSampler({ monitor: on })),
    arm: (on) => applyInput(backend.armInputSampler(selected, layerIdx, on)),
    stop: () => applyInput(backend.stopInputSampler()),
    enabled: st.enabled,
    enable: () => applyInput(backend.setInputEnabled(true)),
    seconds: st.seconds,
    maxSeconds: st.maxSeconds,
    // While a take runs it lands where it was armed, not on the selected pad.
    target: st.state === "idle" ? `${padLabel(selected)} · L${layerIdx + 1}` : `${padLabel(st.pad)} · L${st.layer + 1}`,
  });

  const host: SamplerHost = {
    trigger: (padIndex, velocity) => {
      if (!embedded) return;
      fail(backend.triggerDrumPad(padIndex, velocity).then(() => undefined));
      // Note repeat: the press sounds once, then the pad re-fires on the grid while held.
      if (repeatRef.current.on) fail(backend.holdDrumRepeat(padIndex, velocity, repeatRef.current.rate));
    },
    release: (padIndex) => {
      if (!embedded) return;
      fail(backend.releaseDrumPad(padIndex));
      if (repeatRef.current.on) fail(backend.releaseDrumRepeat(padIndex));
    },
    noteRepeat: (on, stepsPerBeat) => {
      repeatRef.current = { on, rate: stepsPerBeat };
    },
    setSwingDivision: (division) => {
      if (embedded) fail(backend.setDrumSwingDivision(division).then(() => undefined));
    },
    setBeatsPerBar: (beats) => {
      if (embedded) fail(backend.setDrumBeatsPerBar(beats).then(() => undefined));
    },
    setRowMute: (padIndex, muted) => {
      if (embedded) fail(backend.setDrumRowMute(padIndex, muted).then(() => undefined));
    },
    setChainRepeats: (repeats) => {
      if (embedded) fail(backend.setDrumChainRepeats(repeats).then(() => undefined));
    },
    setStepNudge: (padIndex, step, ticks) => {
      if (embedded) fail(backend.setDrumStepNudge(padIndex, step, ticks).then(() => undefined));
    },
    setStepLength: (padIndex, step, ticks) => {
      if (embedded) fail(backend.setDrumStepLength(padIndex, step, ticks).then(() => undefined));
    },
    setStepProbability: (padIndex, step, percent) => {
      if (embedded) fail(backend.setDrumStepProbability(padIndex, step, percent).then(() => undefined));
    },
    setStepRatchet: (padIndex, step, count) => {
      if (embedded) fail(backend.setDrumStepRatchet(padIndex, step, count).then(() => undefined));
    },
    selectPad: (padIndex) => {
      setSelected(padIndex);
      setLayerIdx(0);
      setAssignedFirst(null);
    },
    selectBank: (bank) => {
      const slot = selected % 16;
      // The 64-pad controller follows: banks E-H move it to pads 65-128.
      if (embedded) fail(backend.setHardwarePadPage(bank >= 4 ? 1 : 0));
      setSelected(bank * 16 + slot);
      setLayerIdx(0);
      setAssignedFirst(null);
    },
    setChop: (patch) => setChop((prev) => ({ ...prev, ...patch })),
    assignSlices: (firstPad) => {
      if (!embedded || slices.length === 0) return;
      const options: ChopOptions = {
        mode: chop.mode,
        threshold: chop.threshold,
        regions: chop.regions,
        bpm: chop.bpm,
        sliceBeats: chop.sliceBeats,
        snapToZero: chop.snapToZero,
        minLength: Math.max(0, Math.round((chop.minLengthMs / 1000) * chopRate)),
        ...(chop.mode === "manual" ? { markers } : {}),
      };
      fail(
        backend.assignDrumSlicesWith(selected, firstPad, options).then(() => {
          setAssignedFirst(firstPad);
        }),
      );
    },
    setTrim: (patch) => setTrim((prev) => ({ ...prev, ...patch })),
    applyTrim: () => {
      if (!embedded || !layer) return;
      if (primaryLength <= 0 && (layersOf(pad!)[layer.index]?.sampleLength ?? 0) <= 0) {
        onError("No sample on this layer to trim.");
        return;
      }
      const length = layersOf(pad!)[layer.index]?.sampleLength ?? primaryLength;
      fail(
        backend
          .editDrumSample(selected, {
            layer: layer.index,
            startSample: Math.round(trim.start * length),
            endSample: Math.round(trim.end * length),
            fadeInMs: trim.fadeInMs,
            fadeOutMs: trim.fadeOutMs,
            gainDb: trim.gainDb,
            stretchRatio: trim.stretchRatio,
          })
          .then(() => setTrim(DEFAULT_TRIM)),
      );
    },
    trimOp: (op: TrimOp) => {
      if (!embedded || !layer) return;
      const flag: Record<string, number | boolean> =
        op === "normalize" ? { normalize: true } : op === "reverse" ? { reverse: true } : { removeDc: true };
      fail(backend.editDrumSample(selected, { layer: layer.index, ...flag }).then(() => undefined));
    },
    undo: () => {
      if (embedded) fail(backend.undoDrumEdit().then(() => undefined));
    },
    selectLayer: (index) => setLayerIdx(index),
    toggleStep: (padIndex, step) => {
      if (!embedded) return;
      const on = (drums.pattern?.[padIndex]?.[step] ?? 0) > 0;
      fail(backend.setDrumStep(padIndex, step, !on, stepVelocity).then(() => undefined));
    },
    transport: (cmd) => {
      if (!embedded) return;
      if (cmd === "play") fail(backend.drumPlay().then(() => undefined));
      else if (cmd === "stop") fail(backend.drumStop().then(() => undefined));
      else fail(backend.drumRecord(!drums.recording).then(() => undefined));
    },
    setSwing: (amount) => {
      if (embedded) fail(backend.setDrumSwing(amount / 2).then(() => undefined));
    },
    setGrid: (stepsPerBeat) => {
      if (embedded) fail(backend.setDrumPatternGrid(stepsPerBeat).then(() => undefined));
    },
    setPatternLength: (steps) => {
      if (embedded) fail(backend.setDrumPatternLength(steps).then(() => undefined));
    },
    selectPattern: (index) => {
      if (embedded) fail(backend.selectDrumPattern(index).then(() => undefined));
    },
    loadSample: () => {
      if (embedded && layer) fail(backend.loadDrumSample(selected, layer.index).then(() => undefined));
    },
    clearPattern: () => {
      if (embedded) fail(backend.clearDrumPattern().then(() => undefined));
    },
    setChainMode: (on) => {
      if (embedded) fail(backend.setDrumChainMode(on).then(() => undefined));
    },
    auditionSlice: (index) => {
      if (!embedded) return;
      // No native slice-preview call exists: slices are only playable once
      // Chop → pads made them real pads (the panel disables the keys until then).
      if (assignedFirst === null) return;
      fail(backend.triggerDrumPad(assignedFirst + index, 0.9).then(() => undefined));
    },
    placeMarker: (position) => {
      if (primaryLength <= 0) return;
      const frame = Math.round(clamp(position, 0, 1) * primaryLength);
      setMarkers((prev) => (prev.includes(frame) || prev.length >= 128 ? prev : [...prev, frame].sort((a, b) => a - b)));
    },
    clearMarkers: () => setMarkers([]),
    dropFiles: (padIndex, files) => {
      if (!embedded) return;
      void dropOnPads(padIndex, files);
    },
    clearPad: (padIndex) => {
      if (embedded) fail(backend.clearDrumPad(padIndex).then(() => undefined));
    },
    setStepVelocity,
    setRecordQuantize: (steps) => {
      if (embedded) fail(backend.setDrumQuantize(steps).then(() => undefined));
    },
    setChain: (chain) => {
      if (embedded) fail(backend.setDrumChain(chain).then(() => undefined));
    },
    ...(embedded && input ? { input: inputHost(input) } : {}),
    ...(embedded ? { fileActions } : {}),
    ...(app && embedded ? { library: libraryHost, perform: performHost } : {}),
  };

  const bank = Math.floor(selected / 16);
  const layerInfos: LayerInfo[] = layers.map((l, i) => ({
    hasSample: l.hasSample,
    name: l.sample ? baseName(l.sample) : `Layer ${i + 1}`,
    velStart: l.velStart,
    velEnd: l.velEnd,
  }));

  const state: SamplerState = {
    kitName: undefined,
    bpm: tempo > 0 ? tempo : 120,
    pads: drums.pads.map((p) => ({
      index: p.index,
      name: p.sample ? baseName(p.sample) : "",
      hasSample: p.hasSample,
    })),
    bank,
    selected,
    sample:
      layer?.hasSample
        ? {
            name: baseName(layer.sample),
            seconds: layerRate ? (layer.sampleLength || 0) / layerRate : undefined,
            sampleRate: layerRate,
            peaks: peaks.length > 0 ? peaks : undefined,
          }
        : undefined,
    slices,
    slicesOnPads: assignedFirst !== null,
    chop,
    trim,
    layer: Math.min(layerIdx, Math.max(0, layers.length - 1)),
    layers: layerInfos,
    pattern: drums.pattern ?? [],
    patternLength: drums.patternLength ?? 16,
    patternIndex: drums.patternIndex ?? 0,
    patternCount: drums.patternCount ?? 8,
    step: liveStep ?? drums.step ?? 0,
    playing: drums.playing,
    recording: drums.recording,
    swing: clamp((drums.patternSwing ?? 0) * 2, 0, 1),
    grid: drums.patternStepsPerBeat ?? 4,
    chainMode: drums.chainMode,
    chain: drums.chain ?? [],
    stepVelocity,
    recordQuantize: drums.recordQuantize ?? 1,
    swingDivision: drums.patternSwingDivision ?? 16,
    beatsPerBar: drums.patternBeatsPerBar ?? 4,
    rowMutes: drums.rowMutes ?? [],
    chainRepeats: drums.chainRepeats ?? [],
    stepNudges: Object.fromEntries((drums.patternNudges ?? []).map(([p, st, t]) => [`${p}:${st}`, t])),
    gateLengths: Object.fromEntries((drums.patternGateLengths ?? []).map(([p, st, t]) => [`${p}:${st}`, t])),
    stepChances: Object.fromEntries((drums.patternStepChances ?? []).map(([p, st, t]) => [`${p}:${st}`, t])),
    stepRatchets: Object.fromEntries((drums.patternStepRatchets ?? []).map(([p, st, t]) => [`${p}:${st}`, t])),
    canUndo: drums.canUndo,
  };

  return <SamplerPanel state={state} host={host} program={{ store, map: samplerMap }} />;
}
