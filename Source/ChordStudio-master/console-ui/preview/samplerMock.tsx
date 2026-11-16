import { useMemo, useState } from "react";
import { createMemoryStore } from "../src/store";
import { previewBinding } from "../src/panels/controls";
import { SamplerPanel, samplerProgramSchema, type ChopSettings, type SamplerHost, type SamplerMode, type SamplerState } from "../src/panels/SamplerPanel";
import type { SliceRegion } from "../src/renderers";

const NAMES = ["Kick", "Snare", "Cl Hat", "Op Hat", "Clap", "Rim", "Tom Lo", "Tom Hi", "Perc", "Shaker", "Ride", "Crash", "808", "Snap", "Vox Chop", "Riser"];

function chopDemo(c: ChopSettings, seconds: number): SliceRegion[] {
  let cuts: number[];
  if (c.mode === "regions") cuts = Array.from({ length: c.regions }, (_, i) => i / c.regions);
  else if (c.mode === "bpm") { const len = (60 / c.bpm) * c.sliceBeats / seconds; cuts = []; for (let u = 0; u < 1 - 1e-6; u += len) cuts.push(u); }
  else if (c.mode === "manual") cuts = [0, 0.25, 0.5, 0.75];
  else { const all = [0, 0.125, 0.25, 0.3125, 0.375, 0.5, 0.625, 0.6875, 0.75, 0.875, 0.9375]; const loud = [1, 0.7, 0.9, 0.5, 0.8, 1, 0.7, 0.45, 0.9, 0.7, 0.4]; cuts = all.filter((_, i) => loud[i] >= c.threshold); }
  return cuts.map((st, i) => ({ start: st, end: cuts[i + 1] ?? 1 }));
}

// PREVIEW MOCK: fixed demo data for screenshots and the ui-audit; never shipped.
const LIB = { folders: ["C:/Samples/Drums", "C:/Samples/Dusty Soul Chops"], files: Array.from({ length: 36 }, (_, i) => ({ name: `${["kick", "snare", "hat", "perc", "chop"][i % 5]}_${String(i + 1).padStart(2, "0")}.wav`, path: `C:/Samples/Drums/f${i}.wav`, folder: i % 2 })) };
const SCALES = [{ id: "major", name: "Major" }, { id: "minor", name: "Natural minor" }, { id: "dorian", name: "Dorian" }, { id: "harmonicMinor", name: "Harmonic minor" }];
const CHROMATIC = ["Major", "Minor", "Dominant7", "Major7", "Minor7", "Sus2", "Sus4", "Diminished", "Augmented", "Major6", "Minor6", "Major9", "Minor9", "Dominant9"];

export function SamplerPreview({ mode, withInput, page, performMode }: { mode: SamplerMode; withInput: boolean; page?: "sound" | "map"; performMode?: number }) {
  const [st, setSt] = useState<SamplerState>(() => {
    const chop: ChopSettings = { mode: "threshold", threshold: 0.42, regions: 16, bpm: 92, sliceBeats: 0.5, minLengthMs: 30, snapToZero: true };
    const pads = Array.from({ length: 128 }, (_, i) => i < 16 ? { index: i, name: NAMES[i], hasSample: i < 14 } : i >= 16 && i < 26 ? { index: i, name: `Chop ${String(i - 15).padStart(2, "0")}`, hasSample: true, slice: i - 16 } : { index: i, name: "", hasSample: false });
    const pattern = Array.from({ length: 128 }, (_, pp) => Array.from({ length: 32 }, (_, s) => { const p = pp >= 16 && pp < 32 ? pp - 16 : pp >= 32 ? -1 : pp + 100;
      if (p === 0) return s % 8 === 0 || s === 10 ? 1 : 0; if (p === 1) return s % 8 === 4 ? 0.9 : 0; if (p === 2) return s % 2 === 0 ? 0.35 + (s % 4 === 0 ? 0.3 : 0) : 0;
      if (p === 4) return s % 16 === 12 ? 0.7 : 0; if (p === 5) return s === 6 || s === 14 || s === 27 ? 0.6 : 0; if (p === 7) return s === 20 ? 0.9 : 0; if (p === 9) return s % 8 === 3 ? 0.5 : 0; return 0; }));
    return { kitName: "DUSTY SOUL · CHOPS", bpm: 92, pads, bank: 1, selected: 19, sample: { name: "soul_loop_92.wav", seconds: 5.22, sampleRate: 44100 }, slices: chopDemo(chop, 5.22), chop,
      trim: { start: 0.04, end: 0.93, fadeInMs: 4, fadeOutMs: 40, gainDb: 0, stretchRatio: 1 }, layer: 0,
      layers: [{ hasSample: true, name: "soul_loop_92.wav", velStart: 0, velEnd: 127 }, { hasSample: false, name: "", velStart: 0, velEnd: 127 }, { hasSample: false, name: "", velStart: 0, velEnd: 127 }, { hasSample: false, name: "", velStart: 0, velEnd: 127 }],
      pattern, patternLength: 32, patternIndex: 0, patternCount: 8, step: 9, playing: true, recording: false, swing: 0.24, grid: 4, chainMode: false,
      chain: [0, 0, 1, 2], stepVelocity: 0.85, recordQuantize: 1, canUndo: true };
  });
  const set = (p: Partial<SamplerState>) => setSt((s) => ({ ...s, ...p }));
  const [inp, setInp] = useState({ armed: true, recording: false, source: 0, threshold: 0.45, monitor: true });
  const [perf, setPerf] = useState({ on: true, mode: performMode ?? 2, chordType: 1, octave: 0, scale: "", basePc: -1, chromaticChord: "Minor7", constrain: true, bankBehaviour: 0, velocity: 100 });
  const [progIdx, setProgIdx] = useState(0);
  const host: SamplerHost = {
    trigger: () => {}, selectPad: (i) => set({ selected: i }), selectBank: (b) => set({ bank: b }),
    setChop: (p) => setSt((s) => { const chop = { ...s.chop, ...p }; return { ...s, chop, slices: chopDemo(chop, s.sample?.seconds ?? 1) }; }),
    assignSlices: () => {}, setTrim: (p) => setSt((s) => ({ ...s, trim: { ...s.trim, ...p } })), applyTrim: () => {}, trimOp: () => {}, undo: () => {},
    selectLayer: (l) => set({ layer: l }),
    toggleStep: (pad, step) => setSt((s) => { const pattern = s.pattern.map((r) => r.slice()); pattern[pad][step] = pattern[pad][step] ? 0 : 0.8; return { ...s, pattern }; }),
    transport: (c) => set(c === "play" ? { playing: true } : c === "stop" ? { playing: false, recording: false } : { recording: !st.recording }),
    setSwing: (v) => set({ swing: v }), setGrid: (g) => set({ grid: g }), setPatternLength: (l) => set({ patternLength: l }), selectPattern: (i) => set({ patternIndex: i }), loadSample: () => {}, clearPattern: () => {}, setChainMode: (c) => set({ chainMode: c }), auditionSlice: () => {},
    noteRepeat: () => {},
    placeMarker: () => {}, clearMarkers: () => {}, dropFiles: () => {}, clearPad: () => {},
    setStepVelocity: (v) => set({ stepVelocity: v }), setRecordQuantize: (q) => set({ recordQuantize: q }), setChain: (c) => set({ chain: c }),
    library: { ...LIB, load: () => {}, addFolder: () => {}, removeFolder: () => {}, refresh: () => {} },
    fileActions: [
      { title: "Kit", actions: [{ label: "Load kit", run: () => {} }, { label: "Save kit", run: () => {} }, { label: "Find missing", run: () => {} }] },
      { title: "MPC program (.xpm)", actions: [{ label: "Import", run: () => {} }, { label: "Export", run: () => {} }] },
      { title: "Drum MIDI", actions: [{ label: "Import", run: () => {} }, { label: "Export", run: () => {} }] },
    ],
    perform: { settings: perf, scales: SCALES, chromaticChords: CHROMATIC, progressionIndex: progIdx,
      progressions: [{ name: "Neo soul turnaround", chords: ["Fmaj9", "Em7", "Dm9", "G13"] }, { name: "Minor ii-V", chords: ["Bm7b5", "E7b9", "Am9"] }],
      set: (p) => setPerf({ ...perf, ...p }), save: () => {}, selectProgression: setProgIdx, importProgression: () => {}, progressionFromMidi: () => {}, exportProgression: () => {} },
    input: withInput ? { ...inp, sources: ["In 1-2", "In 3-4", "Resample"], enabled: true, target: "B04 · L1", seconds: 2.4, maxSeconds: 60, level: () => { const t = performance.now() / 1000; return [0.45 + 0.3 * Math.abs(Math.sin(t * 3)), 0.4 + 0.3 * Math.abs(Math.sin(t * 2.6))]; },
      setSource: (i) => setInp({ ...inp, source: i }), setThreshold: (v) => setInp({ ...inp, threshold: v }), setMonitor: (m) => setInp({ ...inp, monitor: m }), arm: (a) => setInp({ ...inp, armed: a }), stop: () => setInp({ ...inp, armed: false, recording: false }) } : undefined,
  };
  const program = useMemo(() => { const b = previewBinding(samplerProgramSchema, { pitchEnvAmount: 0.42, pitchDecayMs: 0.4, lfoRate: 0.45, lfoCutoff: 0.25, filterShape: 0.4, filterCutoff: 0.72, filterResonance: 0.25, ampDecayMs: 0.5, ampReleaseMs: 0.35, velocityToFilter: 0.3 }); return { store: createMemoryStore(b.values), map: b.map }; }, []);
  const t0 = performance.now();
  return <SamplerPanel state={st} host={host} program={program} initialMode={mode} initialProgramPage={page} playhead={() => { const sl = st.slices[3]; return sl ? sl.start + (((performance.now() - t0) / 1000) % 0.6) / 0.6 * (sl.end - sl.start) : undefined; }} />;
}
