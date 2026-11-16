export interface ParamMeta {
  id: string;
  name: string;
  min: number;
  max: number;
  def: number;
  step: number;
  type: "float" | "bool" | "choice";
  choices?: string[];
}

export interface Layer {
  name: string;
  section: string;
  sampleCount: number;
  zoneCount: number;
  enabled: boolean;
  gain: number;
  pan: number;
  tune: number;
  lowKey: number;
  highKey: number;
  lowVel: number;
  highVel: number;
  sectionMask: number;
}

export interface Note {
  startBeats: number;
  lengthBeats: number;
  note: number;
  velocity: number;
  sectionMask: number;
  track: number;
}

export interface MeterState {
  inL: number;
  inR: number;
  outL: number;
  outR: number;
}

export interface PluginState {
  plugin: string;
  params: Record<string, number>;
  meta: ParamMeta[];
  sampleName?: string;
  sliceCount?: number;
  slices?: number[];
  waveform?: number[];
  steps?: boolean[];
  seqPlaying?: boolean;
  status?: string;
  layers?: Layer[];
  activity?: number[];
  phase?: number;
  running?: boolean;
  hostPlaying?: boolean;
  hostBpm?: number;
  midiStatus?: string;
  patternName?: string;
  patternLength?: number;
  notes?: Note[];
  activeVoices?: number;
  padActivity?: number[];
  meter?: MeterState;
  savedFolder?: string;
  hasBank?: boolean;
}
