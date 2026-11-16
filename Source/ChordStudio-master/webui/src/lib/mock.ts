import type { AppState, GenChord, GenSection } from "../types";

const KEYS = [
  "C",
  "C#",
  "D",
  "D#",
  "E",
  "F",
  "F#",
  "G",
  "G#",
  "A",
  "A#",
  "B",
];

function chord(
  bar: number,
  beat: number,
  roman: string,
  symbol: string,
  voicing: number[],
  bassMidi: number,
  sectionIndex: number,
  sectionName: string,
  roleLabel: string,
): GenChord {
  return {
    bar,
    beat,
    roman,
    symbol,
    voicing,
    bassMidi,
    sectionIndex,
    sectionName,
    role: roleLabel.toLowerCase(),
    roleLabel,
  };
}

function section(
  id: string,
  name: string,
  roleLabel: string,
  chords: GenChord[],
): GenSection {
  return {
    id,
    name,
    role: roleLabel.toLowerCase(),
    roleLabel,
    lengthBars: 8,
    beatsPerBar: 4,
    chordsPerBar: 1,
    keyShift: 0,
    chords,
  };
}

const verse = section("verse", "Verse", "Verse", [
  chord(1, 1, "Imaj7", "Cmaj7", [60, 64, 67, 71], 36, 0, "Verse", "Verse"),
  chord(3, 1, "vi7", "Am7", [60, 64, 69, 72], 33, 0, "Verse", "Verse"),
  chord(5, 1, "ii7", "Dm7", [60, 65, 69, 72], 38, 0, "Verse", "Verse"),
  chord(7, 1, "V7", "G7", [59, 65, 67, 71], 31, 0, "Verse", "Verse"),
]);

const chorus = section("chorus", "Chorus", "Chorus", [
  chord(1, 1, "IVmaj7", "Fmaj7", [60, 65, 69, 72], 41, 1, "Chorus", "Chorus"),
  chord(3, 1, "iii7", "Em7", [59, 64, 67, 71], 40, 1, "Chorus", "Chorus"),
  chord(5, 1, "ii7", "Dm7", [60, 65, 69, 72], 38, 1, "Chorus", "Chorus"),
  chord(7, 1, "V7", "G7", [59, 65, 67, 71], 31, 1, "Chorus", "Chorus"),
]);

const flat = [...verse.chords, ...chorus.chords];

export const mockState: AppState = {
  options: {
    keys: KEYS,
    scales: [
      { id: "major", name: "Major" },
      { id: "minor", name: "Natural Minor" },
    ],
    styles: [
      { id: "velvet-ballad", name: "Velvet Ballad" },
      { id: "dusty-loop-jazz", name: "Dusty Jazz Loop" },
      { id: "sanctified-vamp-choir", name: "Sanctified Vamp Choir" },
    ],
    writers: [
      { id: "velvet-ballad-form", name: "Velvet Ballad Architect" },
      { id: "dusty-loop-form", name: "Dusty Loop Form" },
      { id: "vamp-choir-form", name: "Vamp Choir Form" },
    ],
    archetypes: [
      { id: "world-loop", name: "World Loop", loop: "vi9 · bII7 · vi9" },
      { id: "gospel-vamp", name: "Gospel Vamp", loop: "I · IV" },
    ],
    keysPersonas: [
      { id: "smoked-glass", name: "Smoked Glass Keys", effect: "rootless · laidback" },
      { id: "shout-b3", name: "Shout B3 Organ", effect: "drop2 · dense voicing" },
    ],
    bassPersonas: [
      { id: "counterpoint-pocket", name: "Counterpoint Pocket Bass", effect: "counterpoint bass" },
      { id: "running-bass-68", name: "Running 6/8 Bass", effect: "walk bass" },
    ],
    guitarPersonas: [{ id: "wah-pocket", name: "Wah Pocket Guitar" }],
    excludeOptions: [
      { id: "sub(", name: "Tritone subs" },
      { id: "bVII", name: "Flat-seven degree" },
    ],
    complexities: [
      { value: 1, label: "1 Triads" },
      { value: 2, label: "2 Sevenths" },
      { value: 3, label: "3 Extensions" },
    ],
    reharm: [
      { value: 0, label: "None" },
      { value: 1, label: "Tritone subs" },
      { value: 3, label: "Extended" },
      { value: 4, label: "Modal interchange" },
      { value: 8, label: "Backdoor" },
      { value: 9, label: "Negative harmony" },
      { value: 11, label: "Tritone sec-doms" },
    ],
    roles: [
      "Bass",
      "Piano",
      "Guitar",
      "Synth",
      "Pads",
      "Strings",
      "Lead",
      "Rhythm",
    ].map((roleName, index) => ({
      index,
      roleId: roleName.toLowerCase(),
      roleName,
      blurb: "",
      controls: [
        {
          id: "mode",
          label: "Mode",
          type: "select" as const,
          value: 1,
          options: [
            { value: 0, label: "A" },
            { value: 1, label: "B" },
          ],
        },
        {
          id: "gain",
          label: "Level",
          type: "range" as const,
          value: 1,
          min: 0,
          max: 1.5,
          step: 0.01,
        },
      ],
    })),
    numTracks: 8,
    voicingStyles: [
      { id: "close", name: "Close" },
      { id: "drop2", name: "Drop 2" },
      { id: "drop3", name: "Drop 3" },
      { id: "rootless", name: "Rootless" },
      { id: "spread", name: "Spread" },
    ],
  },
  settings: {
    keyPc: 0,
    scale: "major",
    styleId: "velvet-ballad",
    writerId: "velvet-ballad-form",
    archetypeId: "",
    keysPersonaId: "",
    bassPersonaId: "",
    guitarPersonaId: "",
    excludePatterns: [],
    styleWeights: {},
    writerWeights: {},
    voicingWeights: {},
    groove: { density: 0.5, sustain: 0.5, strum: 0, swing: -1, humanize: 0.5 },
    complexity: 2,
    reharm: 0,
    sections: 0,
    barsPerSection: 0,
    tempo: 92,
  },
  composition: {
    sections: [verse, chorus],
    flat,
    summary: {
      sectionCount: 2,
      chordCount: flat.length,
      tempo: 92,
      keyName: "C",
      scaleName: "Major",
    },
  },
  sequence: {
    name: "Untitled",
    tempo: 92,
    beatsPerBar: 4,
    totalBars: 16,
    eventCount: 96,
    trackNames: ["Comp", "Bass", "Melody"],
  },
  critique: {
    score: 86,
    summary: "Solid arrangement (86/100). 2 minor issue(s) worth a look, nothing structural.",
    scoreDelta: 2,
    contradictions: 1,
    findings: [],
  },
  tracks: Array.from({ length: 8 }, (_, i) => ({
    index: i,
    label: `${i + 1}`,
    role: ["bass", "piano", "guitar", "synth", "pads", "strings", "lead", "rhythm"][i],
    roleName: ["Bass", "Piano", "Guitar", "Synth", "Pads", "Strings", "Lead", "Rhythm"][i],
    blurb: "",
    enabled: true,
    plugin: i === 0 ? "Serum" : "",
    loaded: i === 0,
    gain: i === 0 ? 0.85 : 1,
    pan: 0.5,
    mute: false,
    solo: false,
    transpose: 0,
    pitchCents: 0,
    tuningHz: 440,
    instrument: i === 0 ? { name: "Serum", bypass: false, transpose: 0, pitchCents: 0, tuningHz: 440 } : null,
    inserts: [],
    duck: undefined,
  })),
  globalPitch: { transpose: 0, pitchCents: 0, tuningHz: 440 },
  selectedTrack: 0,
  knobBank: 0,
  exporting: false,
  padMode: 0,
  noteRepeat: false,
  fullLevel: false,
  sixteenLevel: false,
  sixteenLevelsMode: 1,
  noteRepeatDivision: 2,
  projectDirty: false,
  masterLevel: 0.75,
  recoveryAvailable: false,
  selectedDrumPad: 0,
  padPerform: false,
  padPerformMode: 0,
  padPerformChordType: 0,
  padPerformOctave: 0,
  padPerformScale: "",
  padPerformBaseNotePc: -1,
  padPerformChromaticChord: "Major",
  padPerformConstrainToScale: true,
  padPerformBankBehaviour: 0,
  padPerformVelocity: 85,
  padPerformProgressionName: "",
  progressionIndex: 0,
  progressions: [
    {
      name: "Classic-Classic Major",
      rootNote: "C",
      scale: "Major",
      preset: true,
      chords: [
        { name: "C", notes: [72, 76, 79] },
        { name: "F", notes: [72, 77, 81] },
        { name: "G", notes: [74, 79, 83] },
        { name: "Am", notes: [72, 76, 81] },
      ],
    },
  ],
  sampleFolders: [],
  audioDevice: "Mock Output",
  audioSampleRate: 48000,
  audioDeviceReady: true,
  firstRun: false,
  drums: {
    padCount: 128,
    channelCount: 24,
    assignedPads: 3,
    pads: Array.from({ length: 128 }, (_, i) => ({
      index: i,
      note: [37, 36, 42, 82, 40, 38, 46, 44][i % 8],
      sample: i < 3 ? ["Boom Kick 1", "Dave Snare 1", "Zam Hat"][i] : "",
      active: i < 3,
      hasSample: i < 3,
      sampleLength: i < 3 ? 48000 : 0,
      channel: i % 24,
      muteGroup: i === 2 ? 1 : 0,
      triggerMode: "oneshot" as const,
      volume: 0.8,
      pan: 0.5,
      pitch: 0,
      mute: false,
      solo: false,
      mono: false,
      polyphony: 1,
      filterType: 0,
      filterCutoff: 1,
      filterResonance: 0,
      filterEnvAmount: 0,
      csFilterShape: 0,
      ampAttackMs: 1.5,
      ampDecayMs: 0,
      ampSustain: 1,
      ampReleaseMs: 6,
      audioRoute: 0,
      layerVolume: 1,
      layerPan: 0.5,
      tuneCoarse: 0,
      tuneFine: 0,
      reverse: false,
      velStart: 0,
      velEnd: 127,
      layers: Array.from({ length: 4 }, (_, li) => ({
        index: li,
        active: i < 3 && li === 0,
        sample: i < 3 && li === 0 ? ["Boom Kick 1", "Dave Snare 1", "Zam Hat"][i] : "",
        hasSample: i < 3 && li === 0,
        sampleLength: i < 3 && li === 0 ? 48000 : 0,
        volume: 1,
        pan: 0.5,
        tuneCoarse: 0,
        tuneFine: 0,
        reverse: false,
        velStart: 0,
        velEnd: 127,
        sliceStart: 0,
        sliceEnd: -1,
        offset: 0,
        keyTrack: false,
        rootNote: 60,
        pitchRandom: 0,
        volumeRandom: 0,
        panRandom: 0,
        offsetRandom: 0,
      })),
      glideMs: 0,
      send1: 0,
      send2: 0,
      pitchEnvAmount: 0.5,
      pitchAttackMs: 0,
      pitchDecayMs: 0,
      pitchSustain: 1,
      pitchReleaseMs: 0,
      velocitySensitivity: 1,
      velocityToPitch: 0,
      velocityToFilter: 0,
      velocityToFilterEnvelope: 0,
      velocityToVolumeAttack: 0,
      velocityToPan: 0,
      velocityToStart: 0,
      filterKeytrack: 0,
      randomizationScale: 1,
      attackRandom: 0,
      decayRandom: 0,
      cutoffRandom: 0,
      resonanceRandom: 0,
      lfoType: 0,
      lfoRate: 1,
      lfoSync: 0,
      lfoReset: false,
      lfoPitch: 0,
      lfoCutoff: 0,
      lfoVolume: 0,
      lfoPan: 0,
      simultTargets: [0, 0, 0, 0],
      muteTargets: [0, 0, 0, 0],
    })),
    channels: Array.from({ length: 24 }, (_, i) => ({
      index: i,
      volume: 1,
      pan: 0.5,
      mute: false,
      solo: false,
    })),
    pattern: Array.from({ length: 128 }, (_, pad) =>
      Array.from({ length: 16 }, (_, step) =>
        pad < 3 && step % 4 === 0 ? 0.85 : 0,
      ),
    ),
    patternLength: 16,
    patternSwing: 0,
    playing: false,
    recording: false,
    step: 0,
    patternIndex: 0,
    patternCount: 8,
    playingPattern: 0,
    chainMode: false,
    chain: [0],
    recordQuantize: 1,
    canUndo: false,
    patternNudges: [],
    patternStepsPerBeat: 4,
    patternSwingDivision: 16,
    ppq: 960,
  },
  transport: {
    playing: false,
    looping: false,
    songEnded: false,
    recording: false,
    ppq: 0,
    bpm: 92,
    barCount: 0,
    timeSigNumerator: 4,
    timeSigDenominator: 4,
    loopStartBeats: 0,
    loopEndBeats: -1,
    metronome: false,
    metronomeRate: 4,
    metronomeGain: 0.5,
    countInBars: 0,
    countInRunning: false,
    punch: false,
    punchIn: 0,
    punchOut: 0,
  },
  llm: {
    configured: true,
    busy: false,
    running: false,
    model: "MiniCPM5-2B-Q4_K_M (dev preview)",
    port: 11434,
    error: "",
  },
};

const KEY_PCS: Record<string, number> = {
  C: 0,
  "C#": 1,
  Db: 1,
  D: 2,
  "D#": 3,
  Eb: 3,
  E: 4,
  F: 5,
  "F#": 6,
  Gb: 6,
  G: 7,
  "G#": 8,
  Ab: 8,
  A: 9,
  "A#": 10,
  Bb: 10,
  B: 11,
};

/** Browser-only stand-in for the native MiniCPM interpreter. */
export function mockInterpret(prompt: string, current: AppState): AppState {
  const text = prompt.toLowerCase();
  const patch: Partial<AppState["settings"]> = {};

  const keyMatch = prompt.match(/\b([A-G])([#b]?)\s*(?:major|minor|maj|min)?\b/i);
  if (keyMatch) {
    const pc = KEY_PCS[`${keyMatch[1].toUpperCase()}${keyMatch[2]}`];
    if (pc !== undefined) patch.keyPc = pc;
  }

  if (/\b(minor|moody|dark|sad|melancholy|soulful)\b/.test(text)) patch.scale = "minor";
  else if (/\b(major|bright|happy|uplifting)\b/.test(text)) patch.scale = "major";

  if (/\b(slow|ballad|downtempo)\b/.test(text)) patch.tempo = 72;
  else if (/\b(fast|uptempo|driving|energetic)\b/.test(text)) patch.tempo = 140;

  const bpm = text.match(/(\d{2,3})\s*bpm/);
  if (bpm) patch.tempo = Math.min(300, Math.max(30, Number(bpm[1])));

  if (/\b(simple|triads?|basic)\b/.test(text)) patch.complexity = 1;
  else if (/\b(jazz|extended|complex|rich|voicings?)\b/.test(text)) patch.complexity = 3;

  const style = current.options.styles.find((s) => text.includes(s.id) || text.includes(s.name.toLowerCase()));
  if (style) patch.styleId = style.id;

  const writer = current.options.writers.find(
    (w) => text.includes(w.id) || text.includes(w.name.toLowerCase()),
  );
  if (writer) patch.writerId = writer.id;

  const settings = { ...current.settings, ...patch };
  const keyName = current.options.keys[settings.keyPc] ?? current.options.keys[0];
  const scaleName = current.options.scales.find((s) => s.id === settings.scale)?.name ?? settings.scale;

  return {
    ...current,
    settings,
    composition: {
      ...current.composition,
      summary: { ...current.composition.summary, tempo: settings.tempo, keyName, scaleName },
    },
    llm: { ...current.llm, busy: false },
  };
}