import {
  addBackendEventListener,
  getNativeFunction,
  isEmbedded,
} from "./juce";
import type { NativeRoute } from "./nativeRoutes.generated";
import type {
  AppState,
  AutomixBinding,
  AutomixCapturedEvent,
  AutomixMeasurement,
  AutomixProgressEvent,
  AutomixStemEvent,
  AutomixResult,
  ChainState,
  ChopOptions,
  DrumChannelState,
  DrumPadState,
  DrumState,
  InputSamplerState,
  GenreParams,
  LlmStatus,
  MidiMap,
  ModConfig,
  PartialSettings,
  PatchLibrary,
  PluginCatalog,
  PluginScanProgress,
  RandomizeLocks,
  RandomizeParams,
  RandomProgressionParams,
  TimelineState,
  TimelineAudioPeaks,
  TransportState,
  SampleKitOptions,
  SampleLibraryInfo,
  SlotScope,
  SynthState,
  TrackDuck,
} from "../types";

// `name` is typed against the routes generated from the C++ table, so a call to
// a function the host does not register is a compile error, not a runtime hang.
function call<T>(name: NativeRoute, ...args: unknown[]): Promise<T> {
  return getNativeFunction(name)(...args) as Promise<T>;
}

const isRecord = (data: unknown): data is Record<string, unknown> =>
  typeof data === "object" && data !== null && !Array.isArray(data);

const isFiniteNumber = (data: unknown): data is number =>
  typeof data === "number" && Number.isFinite(data);

const hasShape = (
  data: unknown,
  numbers: string[] = [],
  strings: string[] = [],
  booleans: string[] = [],
  arrays: string[] = [],
): data is Record<string, unknown> =>
  isRecord(data) &&
  numbers.every((key) => isFiniteNumber(data[key])) &&
  strings.every((key) => typeof data[key] === "string") &&
  booleans.every((key) => typeof data[key] === "boolean") &&
  arrays.every((key) => Array.isArray(data[key]));

const arrayOf = (data: unknown, accept: (item: unknown) => boolean) =>
  Array.isArray(data) && data.every(accept);

const isNumberArray = (data: unknown) => arrayOf(data, isFiniteNumber);
const isStringArray = (data: unknown) => arrayOf(data, (item) => typeof item === "string");
const isNumberMap = (data: unknown) =>
  isRecord(data) && Object.values(data).every(isFiniteNumber);

const isOptionItem = (data: unknown) =>
  hasShape(data, [], ["id", "name"]) &&
  (data.effect === undefined || typeof data.effect === "string") &&
  (data.loop === undefined || typeof data.loop === "string");

const isGrooveSettings = (data: unknown) =>
  hasShape(data, ["density", "sustain", "strum", "swing", "humanize"]);

const isSettings = (data: unknown) =>
  hasShape(
    data,
    ["keyPc", "complexity", "reharm", "sections", "barsPerSection", "tempo"],
    ["scale", "styleId", "writerId", "archetypeId", "keysPersonaId", "bassPersonaId", "guitarPersonaId"],
    [],
    ["excludePatterns"],
  ) &&
  isStringArray(data.excludePatterns) &&
  isNumberMap(data.styleWeights) &&
  isNumberMap(data.writerWeights) &&
  isNumberMap(data.voicingWeights) &&
  isGrooveSettings(data.groove);

const isGenChord = (data: unknown) =>
  hasShape(
    data,
    ["bar", "beat", "bassMidi", "sectionIndex"],
    ["roman", "symbol", "sectionName", "role", "roleLabel"],
    [],
    ["voicing"],
  ) && isNumberArray(data.voicing);

const isGenSection = (data: unknown) =>
  hasShape(
    data,
    ["lengthBars", "beatsPerBar", "chordsPerBar", "keyShift"],
    ["id", "name", "role", "roleLabel"],
    [],
    ["chords"],
  ) && arrayOf(data.chords, isGenChord);

const isComposition = (data: unknown) =>
  hasShape(data, [], [], [], ["sections", "flat"]) &&
  arrayOf(data.sections, isGenSection) &&
  arrayOf(data.flat, isGenChord) &&
  hasShape(data.summary, ["sectionCount", "chordCount", "tempo"], ["keyName", "scaleName"]);

const isSequenceSummary = (data: unknown) =>
  hasShape(
    data,
    ["tempo", "beatsPerBar", "totalBars", "eventCount"],
    ["name"],
    [],
    ["trackNames"],
  ) && isStringArray(data.trackNames);

const isCritique = (data: unknown) =>
  hasShape(data, ["score", "scoreDelta", "contradictions"], ["summary"], [], ["findings"]) &&
  arrayOf(data.findings, (finding) =>
    hasShape(
      finding,
      ["sectionIndex", "bar"],
      ["id", "severity", "adjustedSeverity", "category", "message", "suggestion", "fixType", "styleNote"],
      ["styleExcused"],
    ),
  );

const isTrackInfo = (data: unknown) =>
  hasShape(
    data,
    ["index", "gain", "pan"],
    ["label", "role", "roleName", "blurb", "plugin"],
    ["enabled", "loaded"],
  ) &&
  (data.mute === undefined || typeof data.mute === "boolean") &&
  (data.solo === undefined || typeof data.solo === "boolean") &&
  (data.transpose === undefined || isFiniteNumber(data.transpose)) &&
  (data.pitchCents === undefined || isFiniteNumber(data.pitchCents)) &&
  (data.tuningHz === undefined || isFiniteNumber(data.tuningHz)) &&
  (data.instrument === undefined || data.instrument === null ||
    hasShape(data.instrument, [], ["name"], ["bypass"])) &&
  (data.inserts === undefined || arrayOf(data.inserts, (slot) =>
    hasShape(slot, [], ["name"], ["bypass"]),
  )) &&
  (data.duck === undefined ||
    hasShape(data.duck, ["keyDrumChannel", "keyTrack", "depthDb", "thresholdDb", "attackMs", "releaseMs"]));

const isLlmStatus = (data: unknown) =>
  hasShape(data, ["port"], ["model", "error"], ["configured", "busy", "running"]);

const isOptionCatalog = (data: unknown) =>
  hasShape(
    data,
    ["numTracks"],
    [],
    [],
    ["keys", "scales", "styles", "writers", "archetypes", "keysPersonas", "bassPersonas", "guitarPersonas", "excludeOptions", "voicingStyles", "complexities", "reharm", "roles"],
  ) &&
  isStringArray(data.keys) &&
  ["scales", "styles", "writers", "archetypes", "keysPersonas", "bassPersonas", "guitarPersonas", "excludeOptions", "voicingStyles"].every(
    (key) => arrayOf(data[key], isOptionItem),
  ) &&
  ["complexities", "reharm"].every((key) =>
    arrayOf(data[key], (item) => hasShape(item, ["value"], ["label"])),
  ) &&
  arrayOf(data.roles, (role) =>
    hasShape(role, ["index"], ["roleId", "roleName", "blurb"], [], ["controls"]) &&
    arrayOf(role.controls, (control) =>
      hasShape(control, ["value"], ["id", "label", "type"]) &&
      (control.type === "select" || control.type === "range"),
    ),
  );

const isDrumLayer = (data: unknown) =>
  hasShape(
    data,
    ["index", "sampleLength", "volume", "pan", "tuneCoarse", "tuneFine", "velStart", "velEnd", "sliceStart", "sliceEnd", "offset"],
    ["sample"],
    ["active", "hasSample", "reverse"],
  );

const isDrumPad = (data: unknown) =>
  hasShape(
    data,
    ["index", "note", "sampleLength", "channel", "muteGroup", "volume", "pan", "pitch", "polyphony", "filterType", "filterCutoff", "filterResonance", "filterEnvAmount", "csFilterShape", "ampAttackMs", "ampDecayMs", "ampSustain", "ampReleaseMs", "audioRoute", "layerVolume", "layerPan", "tuneCoarse", "tuneFine", "velStart", "velEnd"],
    ["sample", "triggerMode"],
    ["active", "hasSample", "mute", "solo", "mono", "reverse"],
  ) &&
  (data.triggerMode === "oneshot" || data.triggerMode === "gate") &&
  (data.layers === undefined || arrayOf(data.layers, isDrumLayer));

const isDrumState = (data: unknown) =>
  hasShape(
    data,
    ["padCount", "channelCount", "assignedPads", "patternLength", "patternSwing", "step", "patternIndex", "patternCount", "playingPattern", "recordQuantize"],
    [],
    ["playing", "recording", "chainMode", "canUndo"],
    ["pads", "channels", "pattern", "chain"],
  ) &&
  arrayOf(data.pads, isDrumPad) &&
  arrayOf(data.channels, (channel) =>
    hasShape(channel, ["index", "volume", "pan"], [], ["mute", "solo"]),
  ) &&
  arrayOf(data.pattern, isNumberArray) &&
  isNumberArray(data.chain);

const isTransportState = (data: unknown) =>
  hasShape(
    data,
    ["ppq", "bpm", "barCount", "timeSigNumerator", "timeSigDenominator", "loopStartBeats", "loopEndBeats",
     "metronomeRate", "metronomeGain", "countInBars", "punchIn", "punchOut"],
    [],
    ["playing", "looping", "songEnded", "recording", "metronome", "countInRunning", "punch"],
  );

const isAppState = (data: unknown) =>
  hasShape(
    data,
    ["selectedTrack", "knobBank", "padMode", "noteRepeatDivision", "selectedDrumPad", "padPerformMode", "padPerformChordType", "padPerformOctave", "padPerformBaseNotePc", "padPerformBankBehaviour", "padPerformVelocity", "progressionIndex"],
    ["padPerformScale", "padPerformChromaticChord", "padPerformProgressionName"],
    ["exporting", "noteRepeat", "fullLevel", "sixteenLevel", "padPerform", "padPerformConstrainToScale"],
    ["tracks", "progressions", "sampleFolders"],
  ) &&
  isOptionCatalog(data.options) &&
  isSettings(data.settings) &&
  isComposition(data.composition) &&
  isSequenceSummary(data.sequence) &&
  isCritique(data.critique) &&
  arrayOf(data.tracks, isTrackInfo) &&
  isLlmStatus(data.llm) &&
  isDrumState(data.drums) &&
  isTransportState(data.transport) &&
  arrayOf(data.progressions, (progression) =>
    hasShape(progression, [], ["name", "rootNote", "scale"], ["preset"], ["chords"]) &&
    arrayOf(progression.chords, (chord) =>
      hasShape(chord, [], ["name"], [], ["notes"]) && isNumberArray(chord.notes),
    ),
  ) &&
  isStringArray(data.sampleFolders);

const isMidiMap = (data: unknown) =>
  hasShape(
    data,
    ["channel", "velocityCurve"],
    ["output"],
    ["learning", "ledFeedback"],
    ["pads", "faders", "knobs", "switches", "transport", "functions", "functionNotes", "devices", "outputs"],
  ) &&
  ["pads", "faders", "knobs", "switches", "transport", "functions", "functionNotes"].every(
    (key) => isNumberArray(data[key]),
  ) &&
  ["devices", "outputs"].every((key) =>
    arrayOf(data[key], (device) =>
      hasShape(device, [], ["name", "identifier"], ["enabled"]),
    ),
  ) &&
  hasShape(data.monitor, ["count"], ["lastDevice"], [], ["recent"]) &&
  arrayOf(data.monitor.recent, (entry) =>
    hasShape(entry, ["t"], ["device", "text"], ["mapped"]),
  );

const isInputSamplerState = (data: unknown) =>
  hasShape(
    data,
    ["source", "thresholdDb", "pad", "layer", "seconds", "maxSeconds"],
    ["state"],
    ["enabled", "monitor"],
    ["sources"],
  ) &&
  isStringArray(data.sources) &&
  typeof data.state === "string" &&
  ["idle", "armed", "recording"].includes(data.state) &&
  (data.levels === undefined ||
    (Array.isArray(data.levels) && data.levels.length === 2 && data.levels.every(isFiniteNumber)));

const isPluginCatalog = (data: unknown) =>
  hasShape(data, ["count"], [], ["scanning"], ["plugins"]) &&
  arrayOf(data.plugins, (plugin) =>
    hasShape(
      plugin,
      [],
      ["id", "name", "vendor", "category", "format", "file"],
      ["isInstrument"],
    ),
  );

const isPluginScanProgress = (data: unknown) =>
  hasShape(data, ["progress"], ["current"], ["finished"]) &&
  (data.catalog === undefined || isPluginCatalog(data.catalog));

const isChainSlot = (data: unknown) =>
  hasShape(data, [], ["name"], ["bypass"]) &&
  (data.identifier === undefined || typeof data.identifier === "string") &&
  (data.latency === undefined || isFiniteNumber(data.latency));

const isChainState = (data: unknown) =>
  hasShape(data, ["masterLatency"], [], [], ["tracks", "master", "submixes"]) &&
  arrayOf(data.master, isChainSlot) &&
  arrayOf(data.tracks, (track) =>
    hasShape(track, ["index", "sourceChannel", "sourceBus", "outputBus"], [], [], ["inserts"]) &&
    (track.instrument === null || isChainSlot(track.instrument)) &&
    arrayOf(track.inserts, isChainSlot),
  ) &&
  arrayOf(data.submixes, (submix) =>
    hasShape(submix, ["index", "gain", "pan"], [], [], ["inserts"]) &&
    arrayOf(submix.inserts, isChainSlot),
  );

const isAutomixProgress = (data: unknown) =>
  hasShape(data, ["index", "count"], ["name"]);

const isAutomixStem = (data: unknown) =>
  hasShape(
    data,
    ["index", "count", "hostTrack", "drumChannel", "gain", "sampleRate", "frames"],
    ["name", "roleHint", "pcm16"],
    ["isDrums"],
  );

const isAutomixCaptured = (data: unknown) =>
  hasShape(
    data,
    ["count", "bpm", "hostSampleRate", "masterGain", "seconds", "songSeconds", "windows"],
    ["message"],
    ["ok"],
  );

const isAutomixResult = (data: unknown) =>
  hasShape(data, [], [], ["ok", "revertible"], ["applied", "failed", "warnings"]) &&
  isStringArray(data.applied) &&
  isStringArray(data.failed) &&
  isStringArray(data.warnings);

const isAutomixMeasurement = (data: unknown) =>
  hasShape(data, ["lufs"], ["message"], ["ok"]);

const isSynthState = (data: unknown) =>
  hasShape(
    data,
    ["trackIndex", "engine", "algorithm", "feedback", "oscKeySync", "transpose", "pitchModSens"],
    ["name"],
    ["hasInstrument", "canUndo", "canRedo"],
    ["operators"],
  ) &&
  arrayOf(data.operators, (operator) =>
    isRecord(operator) &&
    [
      "index", "inputFrom", "wave", "rate1", "rate2", "rate3", "rate4",
      "level1", "level2", "level3", "level4", "breakPoint", "leftDepth",
      "rightDepth", "leftCurve", "rightCurve", "rateScale", "ampModSens",
      "keyVelSens", "outputLevel", "oscMode", "coarse", "fine", "detune",
    ].every((key) => isFiniteNumber(operator[key])) &&
    typeof operator.carrier === "boolean" &&
    typeof operator.feedback === "boolean",
  ) &&
  hasShape(data.lfo, ["speed", "delay", "pitchDepth", "ampDepth", "sync", "wave"]) &&
  hasShape(data.pitchEnv, ["rate1", "rate2", "rate3", "rate4", "level1", "level2", "level3", "level4"]) &&
  hasShape(
    data.analog,
    [
      "model", "osc1Wave", "osc2Wave", "osc3Wave", "osc1Level", "osc2Level", "osc3Level",
      "osc2Detune", "osc3Detune", "pulseWidth", "pwmDepth", "subLevel", "noiseLevel",
      "cutoff", "resonance", "filterEnvAmount", "filterKeyTrack", "fAttack", "fDecay",
      "fSustain", "fRelease", "aAttack", "aDecay", "aSustain", "aRelease", "lfoRate",
      "lfoWave", "lfoPitch", "lfoFilter", "lfoAmp", "drive", "chorus", "glide", "volume",
    ],
  ) &&
  hasShape(data.modConfig, [], [], [], ["macros", "lfos", "envs", "slots"]) &&
  isNumberArray(data.modConfig.macros) &&
  arrayOf(data.modConfig.lfos, (lfo) =>
    hasShape(lfo, ["wave", "rateHz", "depth", "delay", "fade"], [], ["sync"]),
  ) &&
  arrayOf(data.modConfig.envs, (env) =>
    hasShape(env, ["attack", "decay", "sustain", "release"]),
  ) &&
  arrayOf(data.modConfig.slots, (slot) =>
    hasShape(slot, ["source", "dest", "amount"]),
  );

const isNotification = (data: unknown): data is { success: boolean; message: string } =>
  isRecord(data) && typeof data.success === "boolean" && typeof data.message === "string";

/**
 * Subscribes to a host event, handing the callback only payloads that pass
 * `accept`. The host is native code and the payload crosses a JSON boundary, so
 * a malformed one is dropped (and logged) instead of reaching a component that
 * would throw on it.
 */
function listen<T>(
  eventId: string,
  accept: (data: unknown) => boolean,
  cb: (data: T) => void,
): () => void {
  return addBackendEventListener(eventId, (data) => {
    if (accept(data)) cb(data as T);
    else console.warn(`Ignoring malformed "${eventId}" event from the host`, data);
  });
}

export const backend = {
  embedded: isEmbedded(),

  getState(): Promise<AppState> {
    return call<AppState>("getState");
  },

  generate(settings: PartialSettings): Promise<AppState> {
    return call<AppState>("generate", settings);
  },

  playPad(index: number): Promise<void> {
    return call<void>("playPad", index);
  },

  selectTrack(index: number): Promise<AppState> {
    return call<AppState>("selectTrack", index);
  },

  setRoleParam(index: number, id: string, value: number): Promise<AppState> {
    return call<AppState>("setRoleParam", index, id, value);
  },

  interpretPrompt(prompt: string): Promise<AppState> {
    return call<AppState>("interpretPrompt", prompt);
  },

  getLlmStatus(): Promise<LlmStatus> {
    return call<LlmStatus>("getLlmStatus");
  },

  loadVst3(): Promise<void> {
    return call<void>("loadVst3");
  },

  showPluginUI(): Promise<void> {
    return call<void>("showPluginUI");
  },

  clearTrack(index: number): Promise<AppState> {
    return call<AppState>("clearTrack", index);
  },

  showAudioSettings(): Promise<void> {
    return call<void>("showAudioSettings");
  },

  exportMidi(): Promise<void> {
    return call<void>("exportMidi");
  },

  renderWav(): Promise<void> {
    return call<void>("renderWav");
  },

  exportStems(): Promise<void> {
    return call<void>("exportStems");
  },

  exportSamples(options: SampleKitOptions): Promise<void> {
    return call<void>("exportSamples", options);
  },

  randomize(options: RandomizeLocks | RandomizeParams): Promise<AppState> {
    return call<AppState>("randomize", options);
  },

  changeGenre(params: GenreParams): Promise<AppState> {
    return call<AppState>("changeGenre", params);
  },

  previewChord(symbol: string, durationMs: number): Promise<void> {
    return call<void>("previewChord", symbol, durationMs);
  },

  setKnobBank(index: number): Promise<AppState> {
    return call<AppState>("setKnobBank", index);
  },

  exportSketch(
    symbols: string[],
    tempo: number,
    beatsPerChord: number,
  ): Promise<void> {
    return call<void>("exportSketch", symbols, tempo, beatsPerChord);
  },

  exportMp3(): Promise<void> {
    return call<void>("exportMp3");
  },

  exportAac(): Promise<void> {
    return call<void>("exportAac");
  },

  // --- MPC drum program ---
  triggerDrumPad(pad: number, velocity = 1): Promise<void> {
    return call<void>("triggerDrumPad", pad, velocity);
  },

  /** Pad up: ends Gate-mode voices. */
  releaseDrumPad(pad: number): Promise<void> {
    return call<void>("releaseDrumPad", pad);
  },

  /** Note repeat: re-fire `pad` on `stepsPerBeat` while held (0 keeps the current rate). */
  holdDrumRepeat(pad: number, velocity: number, stepsPerBeat = 0): Promise<void> {
    return call<void>("holdDrumRepeat", pad, velocity, stepsPerBeat);
  },

  releaseDrumRepeat(pad: number): Promise<void> {
    return call<void>("releaseDrumRepeat", pad);
  },

  /** Hardware pad page: 0 = banks A-D, 1 = banks E-H. */
  setHardwarePadPage(page: number): Promise<void> {
    return call<void>("setHardwarePadPage", page);
  },

  loadDrumSample(pad: number, layer = 0): Promise<void> {
    return call<void>("loadDrumSample", pad, layer);
  },

  uploadDrumSample(
    pad: number,
    name: string,
    base64: string,
    layer = 0,
  ): Promise<void> {
    return call<void>("uploadDrumSample", pad, name, base64, layer);
  },

  setDrumPad(pad: number, patch: Partial<DrumPadState>): Promise<DrumState> {
    return call<DrumState>("setDrumPad", pad, patch);
  },

  setDrumChannel(
    channel: number,
    patch: Partial<DrumChannelState>,
  ): Promise<DrumState> {
    return call<DrumState>("setDrumChannel", channel, patch);
  },

  clearDrumPad(pad: number): Promise<DrumState> {
    return call<DrumState>("clearDrumPad", pad);
  },

  getDrumPeaks(pad: number, buckets = 128, layer = 0): Promise<number[]> {
    return call<number[]>("getDrumPeaks", pad, buckets, layer);
  },

  importDrumProgram(): Promise<void> {
    return call<void>("importDrumProgram");
  },

  exportDrumProgram(): Promise<void> {
    return call<void>("exportDrumProgram");
  },

  setPadMode(mode: number): Promise<AppState> {
    return call<AppState>("setPadMode", mode);
  },

  setNoteRepeatDivision(division: number): Promise<AppState> {
    return call<AppState>("setNoteRepeatDivision", division);
  },

  // --- drum step sequencer ---
  drumPlay(): Promise<DrumState> {
    return call<DrumState>("drumPlay");
  },

  drumStop(): Promise<DrumState> {
    return call<DrumState>("drumStop");
  },

  // --- live song transport ---
  /** Publish the current arrangement and start the transport from the playhead. */
  transportPlay(): Promise<AppState> {
    return call<AppState>("transportPlay");
  },

  transportStop(): Promise<AppState> {
    return call<AppState>("transportStop");
  },

  /** Locate to a beat offset from the song start (0 = bar 1 beat 1). */
  transportLocate(beat: number): Promise<AppState> {
    return call<AppState>("transportLocate", beat);
  },

  getTimeline(): Promise<TimelineState> {
    return call<TimelineState>("getTimeline");
  },
  addTimelineClip(channel: number, startBeat: number, lengthBeats: number): Promise<TimelineState> {
    return call<TimelineState>("addTimelineClip", channel, startBeat, lengthBeats);
  },
  moveTimelineClip(id: number, startBeat: number): Promise<TimelineState> {
    return call<TimelineState>("moveTimelineClip", id, startBeat);
  },
  resizeTimelineClip(id: number, lengthBeats: number): Promise<TimelineState> {
    return call<TimelineState>("resizeTimelineClip", id, lengthBeats);
  },
  setTimelineClipChannel(id: number, channel: number): Promise<TimelineState> {
    return call<TimelineState>("setTimelineClipChannel", id, channel);
  },
  setTimelineClipMuted(id: number, muted: boolean): Promise<TimelineState> {
    return call<TimelineState>("setTimelineClipMuted", id, muted);
  },
  deleteTimelineClip(id: number): Promise<TimelineState> {
    return call<TimelineState>("deleteTimelineClip", id);
  },
  addTimelineNote(clipId: number, startBeat: number, durationBeats: number, midi: number, velocity: number): Promise<TimelineState> {
    return call<TimelineState>("addTimelineNote", clipId, startBeat, durationBeats, midi, velocity);
  },
  removeTimelineNote(clipId: number, noteIndex: number): Promise<TimelineState> {
    return call<TimelineState>("removeTimelineNote", clipId, noteIndex);
  },
  updateTimelineNote(clipId: number, noteIndex: number, startBeat: number, durationBeats: number, midi: number, velocity: number): Promise<TimelineState> {
    return call<TimelineState>("updateTimelineNote", clipId, noteIndex, startBeat, durationBeats, midi, velocity);
  },
  duplicateTimelineClip(id: number): Promise<TimelineState> {
    return call<TimelineState>("duplicateTimelineClip", id);
  },
  splitTimelineClip(id: number, atBeat: number): Promise<TimelineState> {
    return call<TimelineState>("splitTimelineClip", id, atBeat);
  },
  addTimelineDrumClip(pattern: number, startBeat: number, lengthBeats: number): Promise<TimelineState> {
    return call<TimelineState>("addTimelineDrumClip", pattern, startBeat, lengthBeats);
  },
  setTimelineDrumPattern(id: number, pattern: number): Promise<TimelineState> {
    return call<TimelineState>("setTimelineDrumPattern", id, pattern);
  },
  /** Opens a file chooser; resolves when it closes (with or without a new clip). */
  addTimelineAudioClip(channel: number, startBeat: number): Promise<TimelineState> {
    return call<TimelineState>("addTimelineAudioClip", channel, startBeat);
  },
  setTimelineAudioClip(id: number, gainDb: number, fadeInBeats: number, fadeOutBeats: number): Promise<TimelineState> {
    return call<TimelineState>("setTimelineAudioClip", id, gainDb, fadeInBeats, fadeOutBeats);
  },
  trimTimelineAudioStart(id: number, startBeat: number): Promise<TimelineState> {
    return call<TimelineState>("trimTimelineAudioStart", id, startBeat);
  },
  getTimelineAudioPeaks(id: number, buckets: number): Promise<TimelineAudioPeaks> {
    return call<TimelineAudioPeaks>("getTimelineAudioPeaks", id, buckets);
  },
  /** sourceBpm 0 = the current song tempo. */
  setTimelineAudioWarp(id: number, warp: number, sourceBpm = 0): Promise<TimelineState> {
    return call<TimelineState>("setTimelineAudioWarp", id, warp, sourceBpm);
  },
  setTimelineAudioArm(armed: boolean, firstInput: number, stereo: boolean): Promise<TimelineState> {
    return call<TimelineState>("setTimelineAudioArm", armed, firstInput, stereo);
  },
  /** Drag-and-drop upload, step 1: a token, or null when the name is not audio. */
  beginTimelineAudioUpload(name: string): Promise<string | null> {
    return call<string | null>("beginTimelineAudioUpload", name);
  },
  appendTimelineAudioUpload(token: string, base64: string): Promise<boolean> {
    return call<boolean>("appendTimelineAudioUpload", token, base64);
  },
  finishTimelineAudioUpload(token: string, channel: number, startBeat: number): Promise<TimelineState> {
    return call<TimelineState>("finishTimelineAudioUpload", token, channel, startBeat);
  },
  cancelTimelineAudioUpload(token: string): Promise<void> {
    return call<void>("cancelTimelineAudioUpload", token);
  },
  undoTimeline(): Promise<TimelineState> {
    return call<TimelineState>("undoTimeline");
  },
  redoTimeline(): Promise<TimelineState> {
    return call<TimelineState>("redoTimeline");
  },

  /** Loop the whole song, or [startBeat, endBeat) beats when endBeat > start. */
  transportSetLoop(enabled: boolean, startBeat = 0, endBeat = -1): Promise<AppState> {
    return call<AppState>("transportSetLoop", enabled, startBeat, endBeat);
  },

  /** Arm/disarm arrangement recording: live notes land on the timeline. */
  transportRecord(recording: boolean): Promise<AppState> {
    return call<AppState>("transportRecord", recording);
  },

  /** Metronome click: on/off, clicks per beat, gain 0..1. */
  setMetronome(enabled: boolean, rate: number, gain = 0.5): Promise<AppState> {
    return call<AppState>("setMetronome", enabled, rate, gain);
  },

  /** Bars of count-in before recording starts (0 = off). */
  setCountIn(bars: number): Promise<AppState> {
    return call<AppState>("setCountIn", bars);
  },

  /** Punch in/out: record only between the beats. */
  setPunch(enabled: boolean, inBeat: number, outBeat: number): Promise<AppState> {
    return call<AppState>("setPunch", enabled, inBeat, outBeat);
  },

  drumRecord(recording: boolean): Promise<DrumState> {
    return call<DrumState>("drumRecord", recording);
  },

  toggleDrumStep(pad: number, step: number): Promise<DrumState> {
    return call<DrumState>("toggleDrumStep", pad, step);
  },

  clearDrumPattern(): Promise<DrumState> {
    return call<DrumState>("clearDrumPattern");
  },

  setDrumSwing(amount: number): Promise<DrumState> {
    return call<DrumState>("setDrumSwing", amount);
  },

  setDrumPatternLength(steps: number): Promise<DrumState> {
    return call<DrumState>("setDrumPatternLength", steps);
  },

  setDrumStep(
    pad: number,
    step: number,
    on: boolean,
    velocity = 0.85,
  ): Promise<DrumState> {
    return call<DrumState>("setDrumStep", pad, step, on, velocity);
  },

  selectDrumPattern(index: number): Promise<DrumState> {
    return call<DrumState>("selectDrumPattern", index);
  },

  setDrumChain(chain: number[]): Promise<DrumState> {
    return call<DrumState>("setDrumChain", chain);
  },

  setDrumChainMode(enabled: boolean): Promise<DrumState> {
    return call<DrumState>("setDrumChainMode", enabled);
  },

  setDrumQuantize(steps: number): Promise<DrumState> {
    return call<DrumState>("setDrumQuantize", steps);
  },

  editDrumSample(
    pad: number,
    options: Record<string, number | boolean>,
  ): Promise<DrumState> {
    return call<DrumState>("editDrumSample", pad, options);
  },

  undoDrumEdit(): Promise<DrumState> {
    return call<DrumState>("undoDrumEdit");
  },

  /** Slice the sample on `pad` at an amplitude threshold; returns {start,end}[] regions. */
  chopDrumSample(pad: number, threshold: number, minGap = 64): Promise<{ start: number; end: number }[]> {
    return call<{ start: number; end: number }[]>("chopDrumSample", pad, threshold, minGap);
  },

  /** Chop `sourcePad` and assign each slice to pads starting at `firstPad`. */
  assignDrumSlices(
    sourcePad: number,
    firstPad: number,
    threshold: number,
    minGap = 64,
  ): Promise<DrumState> {
    return call<DrumState>("assignDrumSlices", sourcePad, firstPad, threshold, minGap);
  },

  /** Chop with an MPC mode (threshold, regions, bpm or manual markers). */
  chopDrumSampleWith(pad: number, options: ChopOptions): Promise<{ start: number; end: number }[]> {
    return call<{ start: number; end: number }[]>("chopDrumSampleWith", pad, options);
  },

  /** Chop `sourcePad` with an MPC mode and assign the slices from `firstPad`. */
  assignDrumSlicesWith(sourcePad: number, firstPad: number, options: ChopOptions): Promise<DrumState> {
    return call<DrumState>("assignDrumSlicesWith", sourcePad, firstPad, options);
  },

  /** Time Correct grid for the current pattern: 2, 3, 4, 6, 8 or 12 steps per beat. */
  setDrumPatternGrid(stepsPerBeat: number): Promise<DrumState> {
    return call<DrumState>("setDrumPatternGrid", stepsPerBeat);
  },

  /** Swing grid: 8 (1/8) or 16 (1/16). */
  setDrumSwingDivision(division: number): Promise<DrumState> {
    return call<DrumState>("setDrumSwingDivision", division);
  },

  /** Time signature numerator for the current pattern (bar = grid beats). */
  setDrumBeatsPerBar(beats: number): Promise<DrumState> {
    return call<DrumState>("setDrumBeatsPerBar", beats);
  },

  /** Per-row mute for the current pattern. */
  setDrumRowMute(pad: number, muted: boolean): Promise<DrumState> {
    return call<DrumState>("setDrumRowMute", pad, muted);
  },

  /** Repeat count per chain entry (MPC song mode). */
  setDrumChainRepeats(repeats: number[]): Promise<DrumState> {
    return call<DrumState>("setDrumChainRepeats", repeats);
  },

  /** Shift Timing for one step, in ticks (960 per beat; clamped to half a step). */
  setDrumStepNudge(pad: number, step: number, ticks: number): Promise<DrumState> {
    return call<DrumState>("setDrumStepNudge", pad, step, ticks);
  },

  /** Gate length for one step in ticks (0 = one step); Gate-mode pads only. */
  setDrumStepLength(pad: number, step: number, ticks: number): Promise<DrumState> {
    return call<DrumState>("setDrumStepLength", pad, step, ticks);
  },
  /** Per-step chance in percent (0-100). */
  setDrumStepProbability(pad: number, step: number, percent: number): Promise<DrumState> {
    return call<DrumState>("setDrumStepProbability", pad, step, percent);
  },
  /** Per-step ratchet count (1-8). */
  setDrumStepRatchet(pad: number, step: number, count: number): Promise<DrumState> {
    return call<DrumState>("setDrumStepRatchet", pad, step, count);
  },

  addSampleFolder(): Promise<void> {
    return call<void>("addSampleFolder");
  },

  removeSampleFolder(index: number): Promise<SampleLibraryInfo> {
    return call<SampleLibraryInfo>("removeSampleFolder", index);
  },

  getSampleLibrary(): Promise<SampleLibraryInfo> {
    return call<SampleLibraryInfo>("getSampleLibrary");
  },

  loadLibrarySample(pad: number, path: string, layer = 0): Promise<DrumState> {
    return call<DrumState>("loadLibrarySample", pad, path, layer);
  },

  resolveKitSamples(): Promise<DrumState> {
    return call<DrumState>("resolveKitSamples");
  },

  saveDrumKit(): Promise<void> {
    return call<void>("saveDrumKit");
  },

  loadDrumKit(): Promise<void> {
    return call<void>("loadDrumKit");
  },

  importProgression(): Promise<void> {
    return call<void>("importProgression");
  },

  importProgressionFromMidi(): Promise<void> {
    return call<void>("importProgressionFromMidi");
  },

  exportProgression(): Promise<void> {
    return call<void>("exportProgression");
  },

  importDrumMidi(): Promise<void> {
    return call<void>("importDrumMidi");
  },

  setPadPerformMode(mode: number): Promise<AppState> {
    return call<AppState>("setPadPerformMode", mode);
  },

  setPadPerformChordType(type: number): Promise<AppState> {
    return call<AppState>("setPadPerformChordType", type);
  },

  setPadPerformOctave(octave: number): Promise<AppState> {
    return call<AppState>("setPadPerformOctave", octave);
  },

  setPadPerform(enabled: boolean): Promise<AppState> {
    return call<AppState>("setPadPerform", enabled);
  },

  setPadPerformScale(scaleId: string): Promise<AppState> {
    return call<AppState>("setPadPerformScale", scaleId);
  },

  setPadPerformBaseNote(noteName: string): Promise<AppState> {
    return call<AppState>("setPadPerformBaseNote", noteName);
  },

  setPadPerformChromaticChord(qualityName: string): Promise<AppState> {
    return call<AppState>("setPadPerformChromaticChord", qualityName);
  },

  setPadPerformConstrainToScale(on: boolean): Promise<AppState> {
    return call<AppState>("setPadPerformConstrainToScale", on);
  },

  setPadPerformBankBehaviour(mode: number): Promise<AppState> {
    return call<AppState>("setPadPerformBankBehaviour", mode);
  },

  setPadPerformVelocity(velocity: number): Promise<AppState> {
    return call<AppState>("setPadPerformVelocity", velocity);
  },

  savePadPerformSettings(): Promise<AppState> {
    return call<AppState>("savePadPerformSettings");
  },

  setProgression(index: number): Promise<AppState> {
    return call<AppState>("setProgression", index);
  },

  generateRandomProgression(params: RandomProgressionParams): Promise<AppState> {
    return call<AppState>("generateRandomProgression", params);
  },

  exportDrumMidi(): Promise<void> {
    return call<void>("exportDrumMidi");
  },

  getMidiMap(): Promise<MidiMap> {
    return call<MidiMap>("getMidiMap");
  },

  setMidiMap(patch: Partial<MidiMap>): Promise<MidiMap> {
    return call<MidiMap>("setMidiMap", patch);
  },

  startMidiLearn(target: string): Promise<MidiMap> {
    return call<MidiMap>("startMidiLearn", target);
  },

  cancelMidiLearn(): Promise<MidiMap> {
    return call<MidiMap>("cancelMidiLearn");
  },

  setMidiInputEnabled(identifier: string, enabled: boolean): Promise<MidiMap> {
    return call<MidiMap>("setMidiInputEnabled", identifier, enabled);
  },

  resetMidiMap(preset: "defaults" | "clear"): Promise<MidiMap> {
    return call<MidiMap>("resetMidiMap", preset);
  },

  setMidiOutput(identifier: string): Promise<MidiMap> {
    return call<MidiMap>("setMidiOutput", identifier);
  },

  setLedFeedback(enabled: boolean): Promise<MidiMap> {
    return call<MidiMap>("setLedFeedback", enabled);
  },

  onPadHit(cb: (index: number) => void): () => void {
    return listen("padHit", isFiniteNumber, cb);
  },

  onMidiMapChanged(cb: (map: MidiMap) => void): () => void {
    return listen("midiMapChanged", isMidiMap, cb);
  },

  onStateChanged(cb: (state: AppState) => void): () => void {
    return listen("stateChanged", isAppState, cb);
  },

  onTracksChanged(cb: (state: AppState) => void): () => void {
    return listen("tracksChanged", isAppState, cb);
  },

  onLlmStatusChanged(cb: (status: LlmStatus) => void): () => void {
    return listen("llmStatusChanged", isLlmStatus, cb);
  },

  onDrumsChanged(cb: (drums: DrumState) => void): () => void {
    return listen("drumsChanged", isDrumState, cb);
  },

  getInputSampler(): Promise<InputSamplerState> {
    return call<InputSamplerState>("getInputSampler");
  },

  setInputEnabled(enabled: boolean): Promise<InputSamplerState> {
    return call<InputSamplerState>("setInputEnabled", enabled);
  },

  armInputSampler(pad: number, layer: number, armed: boolean): Promise<InputSamplerState> {
    return call<InputSamplerState>("armInputSampler", pad, layer, armed);
  },

  stopInputSampler(): Promise<InputSamplerState> {
    return call<InputSamplerState>("stopInputSampler");
  },

  setInputSampler(options: { source?: number; thresholdDb?: number; monitor?: boolean }): Promise<InputSamplerState> {
    return call<InputSamplerState>("setInputSampler", options);
  },

  setInputMetering(on: boolean): Promise<void> {
    return call<void>("setInputMetering", on);
  },

  onInputSampler(cb: (state: InputSamplerState) => void): () => void {
    return listen("inputSampler", isInputSamplerState, cb);
  },

  onDrumStep(cb: (step: number) => void): () => void {
    return listen("drumStep", isFiniteNumber, cb);
  },

  /** ~30 Hz playhead stream while the song transport runs (a partial position). */
  onTransportTick(cb: (position: Partial<TransportState>) => void): () => void {
    return listen("transportTick", (data): data is Partial<TransportState> => isRecord(data), cb);
  },

  onNotify(
    cb: (notification: { success: boolean; message: string }) => void,
  ): () => void {
    return listen("notify", isNotification, cb);
  },

  /**
   * Fires true when an offline bounce starts and false when it finishes.
   * Exports run on a background thread in the host, so without this the UI has
   * no idea a multi-minute render is in progress.
   */
  onExportBusy(cb: (busy: boolean) => void): () => void {
    return addBackendEventListener("exportBusy", (data) => cb(data === true));
  },

  /**
   * Applies an Overlay session (the automix engine's plan, plus the host-track
   * bindings) to the host. Resolves true once the request is accepted; plugin
   * loading is asynchronous, so the outcome arrives on `onAutomixResult`.
   */
  automixApplySession(
    sessionJson: string,
    bindings: AutomixBinding[],
  ): Promise<boolean> {
    return call<boolean>("automixApplySession", sessionJson, bindings);
  },

  /**
   * Reverts any active automix pass, then renders up to `seconds` of every
   * audible track and the drum machine on the export worker. Resolves true once
   * accepted; each stem arrives on `onAutomixStem`, then `onAutomixCaptured`.
   */
  automixCaptureStems(seconds: number): Promise<boolean> {
    return call<boolean>("automixCaptureStems", seconds);
  },

  /** Stops a running stem capture; it then answers on `onAutomixCaptured` (cancelled). */
  automixCancelCapture(): Promise<boolean> {
    return call<boolean>("automixCancelCapture");
  },

  onAutomixProgress(cb: (p: AutomixProgressEvent) => void): () => void {
    return listen("automixProgress", isAutomixProgress, cb);
  },

  onAutomixStem(cb: (stem: AutomixStemEvent) => void): () => void {
    return listen("automixStem", isAutomixStem, cb);
  },

  onAutomixCaptured(cb: (summary: AutomixCapturedEvent) => void): () => void {
    return listen("automixCaptured", isAutomixCaptured, cb);
  },

  /**
   * Renders the current mix and reports its un-normalised LUFS on
   * `onAutomixMeasured`. Runs on the host's export worker.
   */
  automixMeasure(): Promise<boolean> {
    return call<boolean>("automixMeasure");
  },

  /** Restores the mixer snapshot taken before the last apply. */
  automixRevert(): Promise<boolean> {
    return call<boolean>("automixRevert");
  },

  onAutomixResult(cb: (result: AutomixResult) => void): () => void {
    return listen("automixResult", isAutomixResult, cb);
  },

  onAutomixMeasured(cb: (measurement: AutomixMeasurement) => void): () => void {
    return listen("automixMeasured", isAutomixMeasurement, cb);
  },

  getPluginCatalog(): Promise<PluginCatalog> {
    return call<PluginCatalog>("getPluginCatalog");
  },

  scanPlugins(): Promise<void> {
    return call<void>("scanPlugins");
  },

  getChainState(): Promise<ChainState> {
    return call<ChainState>("getChainState");
  },

  loadInstrument(track: number, pluginId: string): Promise<void> {
    return call<void>("loadInstrument", track, pluginId);
  },

  addInsert(track: number, pluginId: string): Promise<void> {
    return call<void>("addInsert", track, pluginId);
  },

  addMasterInsert(pluginId: string): Promise<void> {
    return call<void>("addMasterInsert", pluginId);
  },

  removeSlot(scope: SlotScope, track: number, index: number): Promise<ChainState> {
    return call<ChainState>("removeSlot", scope, track, index);
  },

  moveSlot(
    scope: SlotScope,
    track: number,
    from: number,
    to: number,
  ): Promise<ChainState> {
    return call<ChainState>("moveSlot", scope, track, from, to);
  },

  setSlotBypass(
    scope: SlotScope,
    track: number,
    index: number,
    bypass: boolean,
  ): Promise<ChainState> {
    return call<ChainState>("setSlotBypass", scope, track, index, bypass);
  },

  showSlotUI(scope: SlotScope, track: number, index: number): Promise<void> {
    return call<void>("showSlotUI", scope, track, index);
  },

  setChannelRouting(
    track: number,
    sourceChannel: number,
    sourceBus: number,
    outputBus: number,
  ): Promise<ChainState> {
    return call<ChainState>("setChannelRouting", track, sourceChannel, sourceBus, outputBus);
  },

  addSubmixInsert(submix: number, pluginId: string): Promise<void> {
    return call<void>("addSubmixInsert", submix, pluginId);
  },

  removeSubmixSlot(submix: number, index: number): Promise<ChainState> {
    return call<ChainState>("removeSubmixSlot", submix, index);
  },

  setSubmixLevel(submix: number, gain: number, pan: number): Promise<ChainState> {
    return call<ChainState>("setSubmixLevel", submix, gain, pan);
  },

  saveProject(): Promise<void> {
    return call<void>("saveProject");
  },

  loadProject(): Promise<void> {
    return call<void>("loadProject");
  },

  importMpcProject(): Promise<void> {
    return call<void>("importMpcProject");
  },

  /** Mixer strip for any channel: { mute, solo, gain, pan, duck }. */
  setTrackMix(
    track: number,
    patch: Partial<{ mute: boolean; solo: boolean; gain: number; pan: number; duck: Partial<TrackDuck> }>,
  ): Promise<AppState> {
    return call<AppState>("setTrackMix", track, patch);
  },

  /** Global pitch: { transpose, pitchCents, tuningHz }. */
  setGlobalPitch(patch: Partial<{ transpose: number; pitchCents: number; tuningHz: number }>): Promise<AppState> {
    return call<AppState>("setGlobalPitch", patch);
  },

  /** Per-track pitch: { transpose, pitchCents, tuningHz }. */
  setTrackPitch(track: number, patch: Partial<{ transpose: number; pitchCents: number; tuningHz: number }>): Promise<AppState> {
    return call<AppState>("setTrackPitch", track, patch);
  },

  /** Per-instrument pitch: { transpose, pitchCents, tuningHz }. */
  setInstrumentPitch(track: number, patch: Partial<{ transpose: number; pitchCents: number; tuningHz: number }>): Promise<AppState> {
    return call<AppState>("setInstrumentPitch", track, patch);
  },

  /** Master fader, 0..1.5. */
  setMasterLevel(gain: number): Promise<AppState> {
    return call<AppState>("setMasterLevel", gain);
  },

  /** Reopen the crash-recovery autosave. */
  restoreAutosave(): Promise<AppState> {
    return call<AppState>("restoreAutosave");
  },

  /** Discard the crash-recovery autosave. */
  dismissRecovery(): Promise<AppState> {
    return call<AppState>("dismissRecovery");
  },

  /** 16 Levels parameter: 1 velocity, 2 tune, 3 filter, 4 layer, 5 attack, 6 decay. */
  setSixteenLevelsMode(mode: number): Promise<AppState> {
    return call<AppState>("setSixteenLevelsMode", mode);
  },

  dismissFirstRun(): Promise<AppState> {
    return call<AppState>("dismissFirstRun");
  },

  onPluginScanProgress(cb: (progress: PluginScanProgress) => void): () => void {
    return listen("pluginScanProgress", isPluginScanProgress, cb);
  },

  onChainChanged(cb: (chain: ChainState) => void): () => void {
    return listen("chainChanged", isChainState, cb);
  },

  getSynthState(track: number): Promise<SynthState> {
    return call<SynthState>("getSynthState", track);
  },

  getSynthMeter(track: number): Promise<number> {
    return call<number>("getSynthMeter", track);
  },

  setSynthParam(track: number, path: string, value: number | string): Promise<SynthState> {
    return call<SynthState>("setSynthParam", track, path, value);
  },

  setSynthModConfig(track: number, config: ModConfig): Promise<SynthState> {
    return call<SynthState>("setSynthModConfig", track, config);
  },

  initSynthPatch(track: number, engine: number): Promise<SynthState> {
    return call<SynthState>("initSynthPatch", track, engine);
  },

  undoSynth(track: number): Promise<SynthState> {
    return call<SynthState>("undoSynth", track);
  },

  redoSynth(track: number): Promise<SynthState> {
    return call<SynthState>("redoSynth", track);
  },

  loadSynthPatch(track: number): Promise<void> {
    return call<void>("loadSynthPatch", track);
  },

  saveSynthPatch(track: number): Promise<void> {
    return call<void>("saveSynthPatch", track);
  },

  onSynthChanged(cb: (state: SynthState) => void): () => void {
    return listen("synthChanged", isSynthState, cb);
  },

  getPatchLibrary(): Promise<PatchLibrary> {
    return call<PatchLibrary>("getPatchLibrary");
  },

  rescanPatchLibrary(): Promise<PatchLibrary> {
    return call<PatchLibrary>("rescanPatchLibrary");
  },

  loadLibraryPatch(track: number, index: number): Promise<SynthState> {
    return call<SynthState>("loadLibraryPatch", track, index);
  },

  auditionLibraryPatch(track: number, index: number): Promise<void> {
    return call<void>("auditionLibraryPatch", track, index);
  },
};

/**
 * Streams a dropped file into the project's Audio folder in base64 chunks,
 * then places it on `channel` at `startBeat`.
 */
export async function uploadTimelineAudio(file: File, channel: number, startBeat: number): Promise<TimelineState> {
  const token = await backend.beginTimelineAudioUpload(file.name);
  if (!token) throw new Error(`${file.name} is not an audio file the timeline can take`);
  const CHUNK = 3 * 1024 * 1024;
  try {
    for (let at = 0; at < file.size; at += CHUNK) {
      const bytes = new Uint8Array(await file.slice(at, at + CHUNK).arrayBuffer());
      let binary = "";
      for (let i = 0; i < bytes.length; i += 0x8000) {
        binary += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
      }
      if (!(await backend.appendTimelineAudioUpload(token, btoa(binary)))) throw new Error(`Upload of ${file.name} failed`);
    }
  } catch (error) {
    await backend.cancelTimelineAudioUpload(token).catch(() => undefined);
    throw error;
  }
  return backend.finishTimelineAudioUpload(token, channel, startBeat);
}
