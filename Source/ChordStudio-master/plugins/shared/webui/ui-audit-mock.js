/* Visual-audit host. This page is not part of the VST3 bundle. */
(function () {
  const plugin = new URLSearchParams(location.search).get("plugin") || "temporal";

  const f = (id, name, min, max, def, step = 0.01) => ({
    id, name, min, max, def, step, type: "float",
  });
  const b = (id, name, def = 0) => ({
    id, name, min: 0, max: 1, def, step: 1, type: "bool",
  });
  const c = (id, name, choices, def = 0) => ({
    id, name, min: 0, max: choices.length - 1, def, step: 1, type: "choice", choices,
  });

  const schemas = {
    temporal: [
      f("time", "Time", 1, 2000, 375, 1),
      b("sync", "Tempo Sync", 0),
      c("div", "Division", ["1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/4", "1/2", "1/1"], 6),
      f("feedback", "Feedback", 0, 95, 46, 0.1),
      f("diffusion", "Diffusion", 0, 100, 32, 0.1),
      f("pingpong", "Ping Pong", 0, 100, 18, 0.1),
      f("lowcut", "Low Cut", 20, 2000, 90, 1),
      f("highcut", "High Cut", 500, 20000, 9000, 1),
      f("drive", "Tape Drive", 0, 100, 22, 0.1),
      f("wow", "Wow", 0, 100, 16, 0.1),
      f("flutter", "Flutter", 0, 100, 9, 0.1),
      f("width", "Width", 0, 200, 118, 0.1),
      f("ducking", "Ducking", 0, 100, 14, 0.1),
      f("duckspeed", "Duck Speed", 10, 500, 120, 1),
      f("mix", "Mix", 0, 100, 34, 0.1),
      f("output", "Output", -12, 12, -1, 0.1),
    ],
    nexus: [
      c("mode", "Space", ["Room", "Hall", "Plate", "Cathedral"], 1),
      f("size", "Size", 0, 100, 78, 0.1),
      f("decay", "Decay", 0.2, 20, 5.6, 0.1),
      f("damping", "Damping", 0, 100, 52, 0.1),
      f("predelay", "Pre-Delay", 0, 250, 28, 0.1),
      f("diffusion", "Diffusion", 0, 100, 82, 0.1),
      f("early", "Early Refl.", 0, 100, 46, 0.1),
      f("moddepth", "Mod Depth", 0, 100, 26, 0.1),
      f("modrate", "Mod Rate", 0.05, 8, 0.42, 0.01),
      f("stereo", "Stereo Offset", 0, 25, 18, 0.1),
      f("width", "Width", 0, 200, 112, 0.1),
      f("eqlow", "EQ Low", -12, 12, 1.2, 0.1),
      f("eqmid", "EQ Mid", -12, 12, -0.8, 0.1),
      f("eqhigh", "EQ High", -12, 12, 2.1, 0.1),
      f("lowcut", "Low Cut", 20, 1000, 42, 1),
      f("highcut", "High Cut", 1000, 20000, 12000, 1),
      f("mix", "Mix", 0, 100, 38, 0.1),
      f("output", "Output", -12, 12, -2, 0.1),
      b("freeze", "Freeze", 0),
    ],
    aero: [
      f("gain", "Gain", 0, 100, 64, 0.1),
      f("bass", "Bass", 0, 100, 58, 0.1),
      f("mid", "Mid", 0, 100, 43, 0.1),
      f("treble", "Treble", 0, 100, 60, 0.1),
      f("presence", "Presence", 0, 100, 55, 0.1),
      f("master", "Master", -24, 12, -3, 0.1),
      f("sag", "Sag", 0, 100, 38, 0.1),
      c("model", "Model", ["B15 Bass", "SVT Bass", "Tweed 5F6", "Plexi 1959", "JCM 800", "Twin Reverb", "AC30", "Mark IIC+", "Dual Rectifier"], 3),
      c("cab", "Cab", ["B15 1x15", "SVT 8x10", "Tweed 4x10", "1960 4x12", "Twin 2x12", "Bypass"], 3),
      b("ts_enable", "TS Enable", 1),
      f("ts_drive", "TS Drive", 0, 100, 62, 0.1),
      f("ts_tone", "TS Tone", 0, 100, 48, 0.1),
      f("ts_level", "TS Level", 0, 100, 64, 0.1),
      f("mix", "Mix", 0, 100, 100, 0.1),
      b("bypass", "Bypass", 0),
    ],
    percussion: [
      f("tune", "Tune", -24, 24, -2, 1),
      f("decay", "Decay", 0.1, 4, 1.45, 0.01),
      f("tone", "Tone", 0, 100, 54, 0.1),
      f("snap", "Snap", 0, 100, 64, 0.1),
      f("drive", "Drive", 0, 100, 18, 0.1),
      f("level", "Level", 0, 1.5, 0.9, 0.01),
      c("wave", "Kick Wave", ["Sine", "Triangle", "Fat Sub", "Analog Square"], 2),
      f("pitchdrop", "Pitch Drop", 0, 36, 14, 0.1),
      f("pitchdecay", "Drop Decay", 5, 200, 42, 1),
      f("submix", "Sub Mix", 0, 1, 0.54, 0.01),
      f("cutoff", "Cutoff", 200, 20000, 12000, 1),
      f("resonance", "Resonance", 0, 1, 0.18, 0.01),
      b("glide", "808 Glide", 1),
      f("glidetime", "Glide Time", 5, 500, 110, 1),
    ],
  };

  const overrides = {
    temporal: { sync: 1, div: 4, feedback: 46, mix: 34, output: -1 },
    nexus: { mode: 1, size: 78, decay: 5.6, freeze: 0 },
    aero: { model: 3, cab: 3, ts_enable: 1, mix: 100, master: -3 },
    percussion: { wave: 2, glide: 1, pitchdrop: 14, tone: 54, snap: 64 },
  };

  const schemasChop = [
    f("pitch", "Pitch", -24, 24, -2, 1),
    f("fine", "Fine", -100, 100, 0, 1),
    f("gain", "Gain", 0, 2, 1, 0.01),
    f("pan", "Pan", -1, 1, -0.12, 0.01),
    b("reverse", "Reverse", 0),
    f("attack", "Attack", 0.0005, 2, 0.002, 0.001),
    f("decay", "Decay", 0.001, 4, 0.42, 0.01),
    f("sustain", "Sustain", 0, 1, 0.82, 0.01),
    f("release", "Release", 0.005, 4, 0.14, 0.01),
    f("choke", "Choke Group", 0, 4, 1, 1),
    c("filtertype", "Filter", ["None", "Low Pass", "High Pass", "Band Pass"], 1),
    f("cutoff", "Cutoff", 20, 20000, 8600, 1),
    f("resonance", "Resonance", 0.1, 20, 1.7, 0.01),
    f("drive", "Drive", 0, 1, 0.16, 0.01),
    f("bits", "Bit Depth", 4, 16, 14, 0.1),
    f("stretch", "Time Stretch", 0.5, 2, 1, 0.01),
    b("lofi", "Lo-Fi", 1),
    f("lofibits", "Lo-Fi Bits", 4, 16, 11, 0.1),
    f("lofirate", "Lo-Fi Rate", 1, 16, 3, 1),
    f("delaymix", "Delay Mix", 0, 1, 0.18, 0.01),
    f("delaytime", "Delay Time", 0.01, 2, 0.25, 0.01),
    f("delayfb", "Delay Feedback", 0, 0.95, 0.32, 0.01),
    f("reverbmix", "Reverb Mix", 0, 1, 0.12, 0.01),
    f("mastergain", "Master", 0, 2, 0.86, 0.01),
    f("bpm", "Sequencer BPM", 40, 240, 124, 0.1),
    b("seqplay", "Sequencer Play", 1),
    f("sensitivity", "Slice Sensitivity", 0, 1, 0.5, 0.01),
    f("slices", "Max Slices", 1, 32, 16, 1),
  ];

  const schemasOrchestra = [
    f("master", "Master", 0, 1.5, 0.9, 0.01),
    f("attack", "Attack", 0.001, 2, 0.02, 0.001),
    f("release", "Release", 0.01, 4, 0.7, 0.01),
    f("reverb", "Reverb", 0, 1, 0.25, 0.01),
    f("tempo", "Tempo", 40, 240, 110, 0.1),
    f("transpose", "Transpose", -24, 24, 0, 1),
    b("seqon", "Sequencer Play", 1),
    b("octavedouble", "Octave Double", 0),
    c("rate", "Step Rate", ["1/8", "1/16"], 1),
    c("root", "Root", ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"], 9),
    c("chord", "Chord Stack", ["Major", "Minor", "Dominant 7", "Sus 4", "Octave Stack"], 1),
    ...Array.from({ length: 16 }, (_, i) => b(`s${i + 1}`, `Step ${i + 1}`, i % 4 === 0 ? 1 : 0)),
    b("accon", "FOLLOW Accompaniment", 1),
    b("accsync", "Host Sync", 1),
    c("acctarget", "Accompaniment Target", ["AUTO", "STRINGS", "BRASS", "WOODWINDS", "PERCUSSION", "FULL"], 5),
    f("accdensity", "Density", 0, 100, 60, 1),
    f("accoctave", "Accompaniment Octave", -2, 2, 0, 1),
    c("accharmony", "Harmony", ["SINGLE", "OCTAVE", "FIFTH", "OCT+FIFTH"], 1),
    f("accvelocity", "Accompaniment Velocity", 0.1, 1.2, 0.7, 0.01),
    f("accgate", "Accompaniment Gate", 0.25, 4, 1, 0.01),
    f("acchumanize", "Humanize", 0, 100, 10, 1),
  ];

  function build(plugin, schema, extra = {}) {
    const meta = schema;
    const params = {};
    for (const m of meta) params[m.id] = m.def;
    Object.assign(params, overrides[plugin] || {});
    return { plugin, params, meta, ...extra };
  }

  function orchestraState() {
    const layers = [
      ["Violins I", "Strings", 1, 18, 34, 0.82, -0.18, 0],
      ["Violins II", "Strings", 1, 16, 30, 0.76, 0.16, 0],
      ["Violas", "Strings", 1, 12, 28, 0.72, -0.28, 0],
      ["Cellos", "Strings", 1, 10, 25, 0.8, 0.22, 0],
      ["Basses", "Strings", 1, 8, 20, 0.7, 0, -12],
      ["Horns", "Brass", 2, 9, 18, 0.68, -0.24, 0],
      ["Trumpets", "Brass", 2, 7, 14, 0.62, 0.2, 0],
      ["Trombones", "Brass", 2, 6, 12, 0.63, -0.12, 0],
      ["Tuba", "Brass", 2, 4, 9, 0.58, 0.1, -12],
      ["Flutes", "Woodwinds", 4, 8, 15, 0.64, -0.26, 12],
      ["Oboes", "Woodwinds", 4, 5, 10, 0.61, 0.18, 12],
      ["Clarinets", "Woodwinds", 4, 6, 13, 0.66, -0.1, 0],
      ["Bassoons", "Woodwinds", 4, 5, 11, 0.6, 0.24, -12],
      ["Timpani", "Percussion", 8, 4, 8, 0.72, -0.3, 0],
      ["Cymbals", "Percussion", 8, 3, 6, 0.52, 0.3, 0],
      ["Harp", "Other", 16, 3, 9, 0.54, 0, 0],
      ["Celesta", "Other", 16, 2, 7, 0.48, 0.2, 12],
    ].map(([name, section, sectionMask, sampleCount, zoneCount, gain, pan, tune]) => ({
      name, section, sectionMask, sampleCount, zoneCount, gain, pan, tune,
      enabled: true, lowKey: 36, highKey: 96, lowVel: 1, highVel: 127,
    }));

    const activity = layers.map((_, i) => (i % 4 === 0 || i === 5 || i === 9 ? 2 : 0));
    const notes = Array.from({ length: 56 }, (_, i) => ({
      startBeats: (i * 0.5) % 16,
      lengthBeats: 0.36,
      note: 48 + ((i * 7) % 25),
      velocity: 54 + ((i * 13) % 66),
      sectionMask: [1, 1, 2, 4, 8, 16][i % 6],
      track: i % 6,
    }));

    return build("orchestra", schemasOrchestra, {
      layers,
      activity,
      notes,
      phase: 0.38,
      running: true,
      hostPlaying: true,
      hostBpm: 124,
      activeVoices: 42,
      hasBank: true,
      status: "Alpine Orchestra / 17 layers loaded",
      midiStatus: "Nocturne.mid / 56 notes imported",
      patternName: "Nocturne in A",
      patternLength: 16,
      savedFolder: "D:\\Samples\\Alpine Orchestra",
    });
  }

  function chopState() {
    const waveform = Array.from({ length: 480 }, (_, i) => {
      const a = Math.abs(Math.sin(i / 13.7) * Math.cos(i / 37.1));
      const b = 0.5 + 0.5 * Math.sin(i / 61);
      return Math.min(1, a * (0.35 + b * 0.9));
    });
    const slices = Array.from({ length: 13 }, (_, i) => 0.06 + i * 0.071);
    const steps = Array.from({ length: 16 }, (_, i) => i % 4 === 0 || i === 6 || i === 10 || i === 14);
    return build("chop", schemasChop, {
      sampleName: "Neon_Drums_124.wav",
      sliceCount: 13,
      waveform,
      slices,
      steps,
      seqPlaying: true,
    });
  }

  function aeroState() {
    return build("aero", schemas.aero, {
      meter: { inL: 0.34, inR: 0.28, outL: 0.62, outR: 0.54 },
    });
  }

  function percussionState() {
    const padActivity = Array.from({ length: 24 }, (_, i) => {
      if (i === 0) return 0.82;
      if (i === 4) return 0.64;
      if (i === 6) return 0.48;
      if (i === 12) return 0.7;
      if (i === 15) return 0.3;
      return 0;
    });
    return build("percussion", schemas.percussion, { padActivity, activeVoices: 5 });
  }

  const state = plugin === "orchestra"
    ? orchestraState()
    : plugin === "chop"
      ? chopState()
      : plugin === "percussion"
        ? percussionState()
        : plugin === "aero"
          ? aeroState()
          : plugin === "nexus"
            ? build("nexus", schemas.nexus, {})
            : build(plugin, schemas[plugin], {});

  let nextToken = 0;
  const listeners = new Map();

  function fire(name, payload) {
    const bucket = listeners.get(name);
    if (!bucket) return;
    bucket.forEach((fn) => {
      try { fn(payload); } catch (e) { console.error(e); }
    });
  }

  const backend = {
    addEventListener(name, fn) {
      const token = ++nextToken;
      if (!listeners.has(name)) listeners.set(name, new Map());
      listeners.get(name).set(token, fn);
      return token;
    },
    removeEventListener(token) {
      listeners.forEach((bucket) => bucket.delete(token));
    },
    emitEvent(name, payload) {
      if (name !== "__juce__invoke") return;
      const { name: method, params = [], resultId } = payload;
      let result = null;

      if (method === "getState") result = state;
      else if (method === "setParam") {
        state.params[params[0]] = params[1];
        result = true;
        setTimeout(() => fire("stateUpdate", state), 0);
      } else {
        result = true;
      }

      setTimeout(() => fire("__juce__complete", { promiseId: resultId, result }), 0);
    },
  };

  const hostMode = new URLSearchParams(location.search).get("host") || "live";

  if (hostMode !== "0") {
    window.__JUCE__ = { backend };

    if (hostMode !== "stale") {
      window.setInterval(() => fire("stateUpdate", state), 500);
    }
  }
})();
