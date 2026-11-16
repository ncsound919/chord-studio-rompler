export type ParamType = "float" | "bool" | "choice";

export interface ParamDef {
  id: string;
  name: string;
  group: string;
  type: ParamType;
  min: number;
  max: number;
  value: number;
  default?: number;
  /** JUCE NormalisableRange skew (floats). Absent from older hosts: treat as 1. */
  skew?: number;
  unit?: string;
  choices?: string[];
  description?: string;
}

export type VizKind = "spectrum" | "scope" | "sample" | "master" | "color" | "ir" | "delay";

export interface ReferenceInfo {
  name: string;
  lufs: number;
}

export interface MacroDef {
  id: string;
  label: string;
}

export interface PresetInfo {
  name: string;
  category: string;
  tags: string[];
  notes?: string;
  favorite?: boolean;
}

export interface PluginState {
  plugin: string;
  title: string;
  subtitle: string;
  viz: VizKind;
  params: ParamDef[];
  macros?: MacroDef[];
  presets?: PresetInfo[];
  presetIndex?: number;
  sampleName?: string;
  references?: ReferenceInfo[];
  refIndex?: number;
  refMonitor?: boolean;
  refMatch?: boolean;
  // Processing order of the UI groups ("modules") for plugins whose effects can
  // be reordered. Entries are group names from `params`. Absent = natural order.
  chainOrder?: string[];
  // Console B faceplate. When `panel` names an entry of the console-ui `panels`
  // registry the page mounts it instead of the generic module UI. `panelMap`
  // is panel key -> native param id (unlisted keys are hidden); `panelActions`
  // are the one-shot actions the plugin can actually run.
  panel?: string;
  panelMap?: Record<string, string>;
  panelActions?: string[];
  // Plugin data that is not a parameter (Modulator: { curves: { volume: "CV1|..." } }).
  // Written back through backend.setExtra(key, value).
  extra?: Record<string, unknown>;
}

export interface VizState {
  spectrum?: number[];
  scope?: number[];
  sample?: number[];
  // Loaded sample, absolute peak per bucket (0..1), for waveform overviews.
  samplePeaks?: number[];
  // Host sample rate / 2, so linear FFT bins map to the right frequencies.
  nyquist?: number;
  // Delay: echo train from the current settings, flattened [ms, level, ms, level...].
  echoL?: number[];
  echoR?: number[];
  // Delay: current duck gain on the echoes (1 = not ducking).
  duckGain?: number;
  // Loaded convolution IR amplitude envelope (0..1, fixed point count).
  ir?: number[];
  // Delay mode: echo tap times in ms (L/R) and the feedback decay envelope.
  taps?: number[];
  tapsR?: number[];
  envelope?: number[];
  meters?: { in: number; outL: number; outR: number; gr: number };
  lufs?: { momentary: number; shortTerm: number; integrated?: number; lra?: number; inputShortTerm?: number };
  // Maximizer true-peak read-out (dBTP) from the oversampled limiter.
  truePeakDb?: number;
  // 0..1 input activity envelope (with decay). The UI uses this to hold the
  // visualiser still when nothing is playing instead of animating on silence.
  activity?: number;
  // Modulator shapers, index order volume, filter, pan, width, crush, drive:
  // cycle phase 0..1, current (smoothed) curve value 0..1, and the input peak per
  // phase bin over each shaper's last cycle (flattened, shaperLevelBins per shaper).
  shaperPhase?: number[];
  shaperValue?: number[];
  shaperLevel?: number[];
  shaperLevelBins?: number;
  // Master: per-band dynamics GR (dB), dynamic-EQ gain now (dB), output
  // correlation, vectorscope points, 48-band tonal balance of the master (dB,
  // normalised), compare match gain (dB), total latency (samples).
  dynGr?: number[];
  deqGain?: number[];
  correlation?: number;
  scopeL?: number[];
  scopeR?: number[];
  tonal?: number[];
  compareMatchDb?: number;
  latency?: number;
}
