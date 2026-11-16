// @chordstudio/automix — deterministic automix engine (v1).
export * from "./plan/schema.js";
export * from "./profiles/index.js";
export { automix, type AutomixOptions } from "./engine/automix.js";
export {
  questsFromResult,
  TIER_THRESHOLDS,
  FADER_QUEST_THRESHOLD_DB,
  ROLE_QUEST_THRESHOLD,
  type Quest,
  type QuestKind,
  type AutonomyTier,
} from "./plan/quests.js";
export {
  maskingRound,
  excitationDb,
  spreadingDb,
  bark,
  MASK_ROUNDS,
  MASK_DAMPING,
  type MaskingInput,
  type MaskingOptions,
  type MaskingRoundResult,
} from "./analysis/masking.js";
export { renderMix, type RenderedMix } from "./render/mix.js";
export { renderChain } from "./render/chain.js";
export { referenceAdapter, type PluginAdapter, type PluginParam, type MappedChain } from "./adapters/adapter.js";
export { readWav, writeWav, encodePcm16Base64, decodePcm16Base64, type WavData } from "./io/wav.js";
export { monoAverage } from "./dsp/channels.js";
export { measureLoudness, loudnessRange, truePeakDbtp, shortTermSeries, analyzeLoudness, type LoudnessAnalysis, type LoudnessResult } from "./dsp/loudness.js";
export { extractFeatures, type TrackFeatures } from "./analysis/features.js";
export { classifyTrack, type Classification } from "./analysis/classify.js";
export {
  mapToOverlay, correctDrive, referenceReverbIr, serializeOverlaySession,
  type OverlayFileWire,
  type OverlaySession, type OverlayInstance, type OverlayChannel, type OverlaySubmix, type OverlayGap, type OverlayNote, type OverlayAdapterOptions,
} from "./adapters/overlay/overlay.js";
export {
  buildHostSession, trackIdFor,
  type HostStem, type HostCapture, type HostBinding, type HostSession, type HostSessionOptions,
} from "./adapters/overlay/host.js";
