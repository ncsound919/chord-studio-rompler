export interface OptionItem {
  id: string;
  name: string;
  /** Facet effect caption for the integration diagram (personas/archetypes). */
  effect?: string;
  /** Seed loop romans for archetype catalog entries. */
  loop?: string;
}

export interface ComplexityOption {
  value: number;
  label: string;
}

export interface RoleControl {
  id: string;
  label: string;
  type: "select" | "range";
  value: number;
  min?: number;
  max?: number;
  step?: number;
  options?: { value: number; label: string }[];
}

export interface RoleInfo {
  index: number;
  roleId: string;
  roleName: string;
  blurb: string;
  controls: RoleControl[];
}

export interface OptionCatalog {
  keys: string[];
  scales: OptionItem[];
  styles: OptionItem[];
  writers: OptionItem[];
  archetypes: OptionItem[];
  keysPersonas: OptionItem[];
  bassPersonas: OptionItem[];
  guitarPersonas: OptionItem[];
  excludeOptions: OptionItem[];
  voicingStyles: OptionItem[];
  complexities: ComplexityOption[];
  reharm: ComplexityOption[];
  roles: RoleInfo[];
  numTracks: number;
}

export type WeightMap = Record<string, number>;

export interface GrooveSettings {
  density: number;
  sustain: number;
  strum: number;
  swing: number;
  humanize: number;
}

export interface Settings {
  keyPc: number;
  scale: string;
  styleId: string;
  writerId: string;
  archetypeId: string;
  keysPersonaId: string;
  bassPersonaId: string;
  guitarPersonaId: string;
  excludePatterns: string[];
  styleWeights: WeightMap;
  writerWeights: WeightMap;
  voicingWeights: WeightMap;
  groove: GrooveSettings;
  complexity: number;
  reharm: number;
  sections: number;
  barsPerSection: number;
  tempo: number;
}

export interface GenChord {
  bar: number;
  beat: number;
  roman: string;
  symbol: string;
  voicing: number[];
  bassMidi: number;
  sectionIndex: number;
  sectionName: string;
  role: string;
  roleLabel: string;
}

export interface GenSection {
  id: string;
  name: string;
  role: string;
  roleLabel: string;
  lengthBars: number;
  beatsPerBar: number;
  chordsPerBar: number;
  keyShift: number;
  chords: GenChord[];
}

export interface Composition {
  sections: GenSection[];
  flat: GenChord[];
  summary: {
    sectionCount: number;
    chordCount: number;
    tempo: number;
    keyName: string;
    scaleName: string;
  };
}

export interface PitchState {
  transpose: number;
  pitchCents: number;
  tuningHz: number;
}

export interface TrackInfo {
  index: number;
  label: string;
  role: string;
  roleName: string;
  blurb: string;
  enabled: boolean;
  plugin: string;
  loaded: boolean;
  gain: number;
  pan: number;
  /** Mixer strip mute/solo (engine state, saved with the project). */
  mute?: boolean;
  solo?: boolean;
  transpose?: number;
  pitchCents?: number;
  tuningHz?: number;
  instrument?: { name: string; bypass: boolean; transpose?: number; pitchCents?: number; tuningHz?: number } | null;
  inserts?: { name: string; bypass: boolean }[];
  /** Sidechain ducking (engine state, saved with the project). Absent on older hosts. */
  duck?: TrackDuck;
}

/**
 * Per-track sidechain ducking, as published by the host (Track::duckSettings)
 * and accepted back through setTrackMix. keyDrumChannel names a drum-machine
 * output channel, keyTrack a mixer track; -1 = none, and when both are set
 * the track key wins. All numbers are denormalised (dB, ms).
 */
export interface TrackDuck {
  keyDrumChannel: number;
  keyTrack: number;
  depthDb: number;
  thresholdDb: number;
  attackMs: number;
  releaseMs: number;
}

export type SlotScope = "instrument" | "insert" | "master" | "submix";

export interface PluginCatalogEntry {
  id: string;
  name: string;
  vendor: string;
  category: string;
  isInstrument: boolean;
  format: string;
  file: string;
}

export interface PluginCatalog {
  scanning: boolean;
  count: number;
  plugins: PluginCatalogEntry[];
}

export interface ChainSlot {
  name: string;
  identifier?: string;
  bypass: boolean;
  latency?: number;
}

export interface TrackChain {
  index: number;
  instrument: ChainSlot | null;
  inserts: ChainSlot[];
  sourceChannel: number;
  sourceBus: number;
  outputBus: number;
}

export interface SubmixChain {
  index: number;
  gain: number;
  pan: number;
  inserts: ChainSlot[];
}

export interface ChainState {
  tracks: TrackChain[];
  master: ChainSlot[];
  submixes: SubmixChain[];
  masterLatency: number;
}

export interface SynthOperator {
  index: number;
  carrier: boolean;
  inputFrom: number;
  feedback: boolean;
  wave: number;
  rate1: number; rate2: number; rate3: number; rate4: number;
  level1: number; level2: number; level3: number; level4: number;
  breakPoint: number; leftDepth: number; rightDepth: number;
  leftCurve: number; rightCurve: number; rateScale: number;
  ampModSens: number; keyVelSens: number; outputLevel: number;
  oscMode: number; coarse: number; fine: number; detune: number;
}

export interface SynthLfo {
  speed: number; delay: number; pitchDepth: number; ampDepth: number;
  sync: number; wave: number;
}

export interface SynthPitchEnv {
  rate1: number; rate2: number; rate3: number; rate4: number;
  level1: number; level2: number; level3: number; level4: number;
}

export interface AnalogState {
  model: number;
  osc1Wave: number; osc2Wave: number; osc3Wave: number;
  osc1Level: number; osc2Level: number; osc3Level: number;
  osc2Detune: number; osc3Detune: number;
  pulseWidth: number; pwmDepth: number; subLevel: number; noiseLevel: number;
  cutoff: number; resonance: number; filterEnvAmount: number; filterKeyTrack: number;
  fAttack: number; fDecay: number; fSustain: number; fRelease: number;
  aAttack: number; aDecay: number; aSustain: number; aRelease: number;
  lfoRate: number; lfoWave: number; lfoPitch: number; lfoFilter: number; lfoAmp: number;
  drive: number; chorus: number; glide: number; volume: number;
}

export interface SynthState {
  trackIndex: number;
  name: string;
  engine: number;
  algorithm: number;
  feedback: number;
  oscKeySync: number;
  transpose: number;
  pitchModSens: number;
  // Voice block (optional: older hosts do not send it).
  volume?: number;
  unison?: number;
  unisonDetune?: number;
  spread?: number;
  glide?: number;
  lfo: SynthLfo;
  pitchEnv: SynthPitchEnv;
  operators: SynthOperator[];
  analog: AnalogState;
  hasInstrument: boolean;
  modConfig: ModConfig;
  canUndo: boolean;
  canRedo: boolean;
  error?: string;
}

export interface ModLfoConfig {
  wave: number;
  rateHz: number;
  depth: number;
  delay: number;
  fade: number;
  sync: boolean;
}

export interface ModEnvConfig {
  attack: number;
  decay: number;
  sustain: number;
  release: number;
}

export interface ModSlot {
  source: number;
  dest: number;
  amount: number;
}

export interface ModConfig {
  macros: number[];
  lfos: ModLfoConfig[];
  envs: ModEnvConfig[];
  slots: ModSlot[];
}

export const MOD_SOURCES = [
  { id: 0, label: "None" },
  { id: 1, label: "Macro 1" },
  { id: 2, label: "Macro 2" },
  { id: 3, label: "Macro 3" },
  { id: 4, label: "Macro 4" },
  { id: 5, label: "LFO 1" },
  { id: 6, label: "LFO 2" },
  { id: 7, label: "Env 1" },
  { id: 8, label: "Env 2" },
  { id: 9, label: "Velocity" },
  { id: 10, label: "Mod Wheel" },
  { id: 11, label: "Aftertouch" },
  { id: 12, label: "Key Track" },
  { id: 13, label: "Random" },
] as const;

export const opLevelDest = (op: number) => 3 + op;
export const opRatioDest = (op: number) => 9 + op;
export const modSourceLabel = (id: number) =>
  MOD_SOURCES.find((s) => s.id === id)?.label ?? "?";

export interface PatchLibraryCategory {
  name: string;
  count: number;
}

export interface PatchLibraryEntry {
  index: number;
  name: string;
  category: string;
  source: string;
  engine: number;
}

export interface PatchLibrary {
  categories: PatchLibraryCategory[];
  patches: PatchLibraryEntry[];
}

export interface PluginScanProgress {
  current: string;
  progress: number;
  finished: boolean;
  catalog?: PluginCatalog;
}

export interface MidiDevice {
  name: string;
  identifier: string;
  enabled: boolean;
}

export interface MidiMonitorEntry {
  t: number;
  device: string;
  text: string;
  mapped: boolean;
}

export interface MidiMonitor {
  lastDevice: string;
  count: number;
  recent: MidiMonitorEntry[];
}

export interface MidiMap {
  channel: number;
  velocityCurve: number;
  learning: boolean;
  pads: number[];
  faders: number[];
  knobs: number[];
  switches: number[];
  transport: number[];
  functions: number[];
  functionNotes: number[];
  devices: MidiDevice[];
  monitor: MidiMonitor;
  outputs: MidiDevice[];
  ledFeedback: boolean;
  output: string;
}

export type Severity = "info" | "suggestion" | "warning" | "problem";

export interface CriticFinding {
  id: string;
  severity: Severity;
  adjustedSeverity: Severity;
  category: string;
  sectionIndex: number;
  bar: number;
  message: string;
  suggestion: string;
  fixType: string;
  styleExcused: boolean;
  styleNote: string;
}

export interface Critique {
  score: number;
  summary: string;
  scoreDelta: number;
  contradictions: number;
  findings: CriticFinding[];
}

export interface SequenceSummary {
  name: string;
  tempo: number;
  beatsPerBar: number;
  totalBars: number;
  eventCount: number;
  /** Unmuted timeline audio clips (absent from older builds). */
  audioClipCount?: number;
  trackNames: string[];
}

export interface LlmStatus {
  configured: boolean;
  busy: boolean;
  running: boolean;
  model: string;
  port: number;
  error: string;
}

export interface DrumLayerState {
  index: number;
  active: boolean;
  sample: string;
  hasSample: boolean;
  sampleLength: number;
  /** The sample file's own rate (frames of sampleLength are at this rate). 0/absent = unknown. */
  sampleRate?: number;
  volume: number;
  pan: number;
  tuneCoarse: number;
  tuneFine: number;
  reverse: boolean;
  velStart: number;
  velEnd: number;
  sliceStart: number;
  sliceEnd: number;
  offset: number;
  /** Playable region in frames (sampleEnd -1 = to the end). Older hosts omit these. */
  sampleStart?: number;
  sampleEnd?: number;
  /** Layer loop: frames at the file rate, loopEnd -1 = region end, crossfade in frames. */
  loop?: boolean;
  loopMode?: number;
  loopStart?: number;
  loopEnd?: number;
  loopCrossfade?: number;
  /** Key-tracked playback: the layer transposes by (note - rootNote). */
  keyTrack?: boolean;
  rootNote?: number;
  /** Per-hit randomisation depths, 0..1. */
  pitchRandom?: number;
  volumeRandom?: number;
  panRandom?: number;
  offsetRandom?: number;
}

export interface DrumPadState {
  index: number;
  note: number;
  sample: string;
  active: boolean;
  hasSample: boolean;
  sampleLength: number;
  sampleRate?: number;
  channel: number;
  muteGroup: number;
  triggerMode: "oneshot" | "gate";
  volume: number;
  pan: number;
  pitch: number;
  mute: boolean;
  solo: boolean;
  mono: boolean;
  polyphony: number;
  filterType: number;
  filterCutoff: number;
  filterResonance: number;
  filterEnvAmount: number;
  csFilterShape: number;
  ampAttackMs: number;
  ampDecayMs: number;
  ampSustain: number;
  ampReleaseMs: number;
  audioRoute: number;
  layerVolume: number;
  layerPan: number;
  tuneCoarse: number;
  tuneFine: number;
  reverse: boolean;
  velStart: number;
  velEnd: number;
  /** All four velocity layers (layer 1 first). Absent in older payloads. */
  layers?: DrumLayerState[];
  /** Patch target: which velocity layer the other layer fields address. */
  layer?: number;

  // MPC Program Edit parameters (all rendered by the engine). Optional so
  // older payloads still type-check.
  glideMs?: number;
  send1?: number;
  send2?: number;
  pitchEnvAmount?: number;
  pitchAttackMs?: number;
  pitchDecayMs?: number;
  pitchSustain?: number;
  pitchReleaseMs?: number;
  velocitySensitivity?: number;
  velocityToPitch?: number;
  velocityToFilter?: number;
  velocityToFilterEnvelope?: number;
  velocityToVolumeAttack?: number;
  velocityToPan?: number;
  velocityToStart?: number;
  filterKeytrack?: number;
  randomizationScale?: number;
  attackRandom?: number;
  decayRandom?: number;
  cutoffRandom?: number;
  resonanceRandom?: number;
  /** 0 sine, 1 triangle, 2 saw, 3 square, 4 sample & hold. */
  lfoType?: number;
  lfoRate?: number;
  /** 0 = free (Hz); otherwise a tempo-synced division index. */
  lfoSync?: number;
  lfoReset?: boolean;
  lfoPitch?: number;
  lfoCutoff?: number;
  lfoVolume?: number;
  lfoPan?: number;
  /** 1-based pad numbers (0 = empty slot), four each. */
  simultTargets?: number[];
  muteTargets?: number[];
  /** Patch-only: layer fields forwarded to the addressed layer. */
  keyTrack?: boolean;
  rootNote?: number;
  pitchRandom?: number;
  volumeRandom?: number;
  panRandom?: number;
  offsetRandom?: number;
}

/** Sampler input (Record mode), from getInputSampler and the inputSampler event. */
export interface InputSamplerState {
  enabled: boolean;
  state: "idle" | "armed" | "recording";
  /** Input pairs, then "Resample" last. */
  sources: string[];
  source: number;
  thresholdDb: number;
  monitor: boolean;
  pad: number;
  layer: number;
  seconds: number;
  maxSeconds: number;
  /** Peak since the last event, per side (events only). */
  levels?: [number, number];
}

export interface DrumChannelState {
  index: number;
  volume: number;
  pan: number;
  mute: boolean;
  solo: boolean;
}

export interface ProgressionChordInfo {
  name: string;
  notes: number[];
}

export interface ProgressionInfo {
  name: string;
  rootNote: string;
  scale: string;
  preset: boolean;
  chords: ProgressionChordInfo[];
}

export interface RandomProgressionParams {
  keyPc?: number;
  scale?: string;
  styleId?: string;
  writerId?: string;
  complexity?: number;
  seed?: number;
}

export interface SampleLibraryFile {
  folder: number;
  name: string;
  path: string;
}

export interface SampleLibraryInfo {
  folders: string[];
  files: SampleLibraryFile[];
}

export interface DrumState {
  padCount: number;
  channelCount: number;
  assignedPads: number;
  pads: DrumPadState[];
  channels: DrumChannelState[];
  pattern: number[][];
  patternLength: number;
  patternSwing: number;
  playing: boolean;
  recording: boolean;
  step: number;
  patternIndex: number;
  patternCount: number;
  playingPattern: number;
  chainMode: boolean;
  chain: number[];
  recordQuantize: number;
  canUndo: boolean;
  /** Shift Timing: only nudged steps, as [pad, step, ticks]. */
  patternNudges?: [number, number, number][];
  /** Gate lengths that differ from one step, as [pad, step, ticks]. */
  patternGateLengths?: [number, number, number][];
  patternStepChances?: [number, number, number][];
  patternStepRatchets?: [number, number, number][];
  /** Time Correct grid: 2, 3, 4, 6, 8 or 12 steps per beat. */
  patternStepsPerBeat?: number;
  /** Swing grid: 8 (1/8) or 16 (1/16). */
  patternSwingDivision?: number;
  /** Time signature numerator (bar = grid beats; denominator is the quarter note). */
  patternBeatsPerBar?: number;
  /** Muted rows (pads): the row keeps its steps but the sequencer skips it. */
  rowMutes?: number[];
  /** Repeat count per chain entry (song mode); parallel to `chain`. */
  chainRepeats?: number[];
  /** Ticks per quarter note (960). */
  ppq?: number;
}

/** Options for the MPC-style chop modes. */export interface ChopOptions {
  mode: "threshold" | "regions" | "bpm" | "manual";
  threshold?: number;
  minLength?: number;
  regions?: number;
  bpm?: number;
  sliceBeats?: number;
  snapToZero?: boolean;
  markers?: number[];
}

/** Live song transport (mirrors JUCE's AudioPlayHead::PositionInfo: ppq = beats). */
export interface TransportState {
  playing: boolean;
  looping: boolean;
  /** True once playback reached the song end (a play then restarts from bar 1). */
  songEnded: boolean;
  /** Armed: live notes are captured into the arrangement at the playhead. */
  recording: boolean;
  /** Playhead in quarter-note beats from the song start. */
  ppq: number;
  bpm: number;
  barCount: number;
  timeSigNumerator: number;
  timeSigDenominator: number;
  loopStartBeats: number;
  loopEndBeats: number;
  /** Metronome click. */
  metronome: boolean;
  metronomeRate: number;
  metronomeGain: number;
  /** Bars of count-in before recording starts (0 = off); running during pre-roll. */
  countInBars: number;
  countInRunning: boolean;
  /** Punch in/out: record only between punchIn and punchOut. */
  punch: boolean;
  punchIn: number;
  punchOut: number;
}

/** One user MIDI clip on the timeline. Notes are [start, duration, midi, velocity], start relative to the clip. */
export interface TimelineClip {
  id: number;
  channel: number;
  start: number;
  length: number;
  muted: boolean;
  name: string;
  notes: [number, number, number, number][];
}

/** The timeline view's data: user clips, drum clips, and the generated notes (read-only). */
export interface TimelineState {
  beatsPerBar: number;
  totalBars: number;
  tempo: number;
  canUndo: boolean;
  canRedo: boolean;
  trackNames: string[];
  clips: TimelineClip[];
  /** [id, pattern, start, length, muted] */
  drumClips: [number, number, number, number, boolean][];
  /** Chord-engine notes: [channel, start, duration, midi]. */
  generated: [number, number, number, number][];
  /**
   * Audio clips: [id, channel, start, length, muted, path, offsetSeconds,
   * gainDb, fadeInBeats, fadeOutBeats, missing, warp, sourceBpm]. Absent from
   * older builds; warp/sourceBpm absent before warp existed.
   */
  audioClips?: TimelineAudioClipRow[];
  /** Audio input armed for timeline recording, its first input (0-based) and stereo. */
  audioArmed?: boolean;
  audioInput?: number;
  audioStereo?: boolean;
  /** A time-stretch render is running (stretch clips repitch until it lands). */
  stretchPending?: boolean;
}

/** 0 off (plays at its own speed), 1 repitch (follows tempo, pitch moves), 2 stretch (follows tempo, pitch kept). */
export type AudioWarp = 0 | 1 | 2;

export type TimelineAudioClipRow = [
  number, number, number, number, boolean, string, number, number, number, number, boolean, AudioWarp?, number?,
];

/** Whole-file waveform of an audio clip's source. */
export interface TimelineAudioPeaks {
  seconds?: number;
  peaks?: number[];
}

export interface AppState {
  options: OptionCatalog;
  settings: Settings;
  composition: Composition;
  sequence: SequenceSummary;
  critique: Critique;
  tracks: TrackInfo[];
  selectedTrack: number;
  knobBank: number;
  llm: LlmStatus;
  drums: DrumState;
  /** Live song transport (playhead in beats, loop, time signature). */
  transport: TransportState;
  /** True while the host is running an offline bounce. */
  exporting: boolean;
  /** Authoritative plugin-scan latch (survives hidden-window events). */
  pluginScanning?: boolean;
  /** Current output device name, or "" when none is open. */
  audioDevice?: string;
  audioSampleRate?: number;
  /** False when no output device is open; drives the no-device banner. */
  audioDeviceReady?: boolean;
  /** True until the guided first-run panel is dismissed. */
  firstRun?: boolean;
  padMode: number;
  noteRepeat: boolean;
  fullLevel: boolean;
  sixteenLevel: boolean;
  /** 16 Levels parameter: 1 velocity, 2 tune, 3 filter, 4 layer, 5 attack, 6 decay. */
  sixteenLevelsMode?: number;
  noteRepeatDivision: number;
  /** Unsaved edits since the last save or open. */
  projectDirty?: boolean;
  /** Master fader, 0..1.5 (0.85 by default). */
  masterLevel?: number;
  globalPitch?: PitchState;
  /** A crash-recovery autosave exists from a session that did not exit cleanly. */
  recoveryAvailable?: boolean;
  selectedDrumPad: number;
  padPerform: boolean;
  padPerformMode: number;
  padPerformChordType: number;
  padPerformOctave: number;
  padPerformScale: string;
  padPerformBaseNotePc: number;
  padPerformChromaticChord: string;
  padPerformConstrainToScale: boolean;
  padPerformBankBehaviour: number;
  padPerformVelocity: number;
  padPerformProgressionName: string;
  progressionIndex: number;
  progressions: ProgressionInfo[];
  sampleFolders: string[];
}

export type PartialSettings = Partial<Settings>;

export interface RandomizeLocks {
  key: boolean;
  scale: boolean;
  style: boolean;
  writer: boolean;
  complexity: boolean;
  reharm: boolean;
  tempo: boolean;
  form: boolean;
  facets: boolean;
}

/** Pinned values applied before the unlocked fields are randomised. */
export interface RandomizeOverrides {
  keyPc?: number;
  scale?: string;
  styleId?: string;
  writerId?: string;
  complexity?: number;
  reharm?: number;
  tempo?: number;
}

export interface RandomizeParams {
  locks: RandomizeLocks;
  overrides: RandomizeOverrides;
  seed?: number;
}

export interface GenreParams {
  styleId?: string;
  writerId?: string;
}

export type NormalizeMode = "off" | "peak" | "lufs";

export interface SampleKitOptions {
  sectionIndex: number; // -1 = full progression
  oneShotTrack: number;
  normalize: NormalizeMode;
  targetLufs: number;
  oneShotBeats: number;
}

/** Host-track binding for one automix session channel. Names are never used as
 *  identity; the host track index is explicit and stable across renames. */
export interface AutomixBinding {
  trackId: string;
  hostTrackIndex: number;
  hostName: string;
}

/** Outcome of applying an Overlay session. Each line is one operation's result. */
export interface AutomixResult {
  ok: boolean;
  applied: string[];
  failed: string[];
  warnings: string[];
  /** False when the host could not snapshot mixer state, so a revert is refused. */
  revertible: boolean;
}

/** One captured stem (`automixStem` event): mono 16-bit at a reduced rate,
 *  post-fader and post-master, i.e. what the user hears from that source. */
export interface AutomixStemEvent {
  index: number;
  count: number;
  /** Host track 0..15; drum stems carry an internal id (see drumChannel). */
  hostTrack: number;
  isDrums: boolean;
  /** Drum-machine output channel 0..23 for a drum stem, else -1. */
  drumChannel: number;
  name: string;
  roleHint: string;
  /** The fader the stem was made at (track gain, or drum channel volume). */
  gain: number;
  sampleRate: number;
  frames: number;
  pcm16: string;
}

/** One stem started rendering (`automixProgress` event). */
export interface AutomixProgressEvent {
  index: number;
  count: number;
  name: string;
}

/** Summary after the last `automixStem` (`automixCaptured` event). */
export interface AutomixCapturedEvent {
  ok: boolean;
  /** True when the capture stopped because automixCancelCapture was called. */
  cancelled?: boolean;
  message: string;
  count: number;
  bpm: number;
  hostSampleRate: number;
  /** Master gain baked into the stems (1: stems skip the master chain). */
  masterGain: number;
  /** The master fader when captured. */
  userMasterGain?: number;
  /** Seconds analysed: representative windows of the whole song, joined. */
  seconds: number;
  songSeconds: number;
  windows: number;
}

/** The un-normalised integrated loudness of the rendered mix (the drive loop's
 *  feedback reading). */
export interface AutomixMeasurement {
  ok: boolean;
  lufs: number;
  message: string;
}
