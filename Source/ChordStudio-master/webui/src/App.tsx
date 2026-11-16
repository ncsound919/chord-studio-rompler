import { lazy, Suspense, useCallback, useEffect, useMemo, useRef, useState } from "react";
import type {
  AppState,
  ChainState,
  GenreParams,
  MidiMap,
  PartialSettings,
  PluginCatalog,
  RandomizeLocks,
  RandomizeParams,
  SampleKitOptions,
  Settings,
  SlotScope,
  SynthState,
  TrackDuck,
} from "./types";
import { backend } from "./lib/bridge";
import { describeError } from "./lib/errors";
import { AppHeader as Header } from "./components/AppHeader";
import { TransportBar } from "./components/TransportBar";
import { TimelineView } from "./components/TimelineView";
import { SamplerView } from "./components/SamplerView";
import { FirstRunPanel } from "./components/FirstRunPanel";
import { BlendDialog } from "./components/BlendDialog";
import { RecipeDialog } from "./components/RecipeDialog";
import { RandomizeDialog } from "./components/RandomizeDialog";
import { SampleKitDialog } from "./components/SampleKitDialog";
import { RatingPanel } from "./components/RatingPanel";
import { SynthView } from "./components/SynthView";
import { MixView } from "./components/MixView";
// The automix engine is ~90 KB of analysis code only the Mix tab's Automix
// group uses: load it on demand, not in the startup bundle.
const AutomixPanel = lazy(() => import("./components/AutomixPanel").then((m) => ({ default: m.AutomixPanel })));
import { ChainView } from "./components/ChainView";
import { ComposeView } from "./components/ComposeView";
import { ComposeControls } from "./components/ComposeControls";
import { SketchView } from "./components/SketchView";
import { CritiqueView } from "./components/CritiqueView";
import { WorkspaceTabs } from "./components/WorkspaceTabs";
import { Toast as ToastCard } from "./components/Toast";
import { KitCallout } from "./components/KitCallout";
import { Key } from "./console-ui/Surface";
import { ErrorBoundary } from "./console-ui/ErrorBoundary";
import { Readout } from "./console-ui/panels/controls";
import { color } from "./console-ui/tokens";
import { FitScale } from "./components/FitScale";

const DEFAULT_LOCKS: RandomizeLocks = {
  key: false,
  scale: false,
  style: false,
  writer: false,
  complexity: false,
  reharm: false,
  tempo: false,
  form: false,
  facets: false,
};

const DEFAULT_MIDI_MAP: MidiMap = {
  channel: 0,
  velocityCurve: 1,
  learning: false,
  pads: Array.from({ length: 64 }, (_, i) => 36 + i),
  faders: [20, 21, 22, 23, 28, 29, 30, 31],
  knobs: [3, 9, 14, 15],
  switches: [36, 37, 38, 39],
  transport: [118, 117, 119],
  functions: Array.from({ length: 6 }, () => 0),
  functionNotes: Array.from({ length: 6 }, () => -1),
  devices: [],
  monitor: { lastDevice: "", count: 0, recent: [] },
  outputs: [],
  ledFeedback: false,
  output: "",
};

interface Toast {
  success: boolean;
  message: string;
}

type WorkspaceTab =
  | "compose"
  | "sketch"
  | "drums"
  | "critique"
  | "timeline"
  | "mix"
  | "synth"
  | "chain";

const TABS: { id: WorkspaceTab; label: string; hint: string }[] = [
  { id: "compose", label: "Compose", hint: "Describe, generate, inspect chords" },
  { id: "sketch", label: "Sketch", hint: "ChordSeqAI next-chord sketching" },
  { id: "drums", label: "Drums", hint: "MPC-style pads, one-shots and kits" },
  { id: "critique", label: "Critique", hint: "Arrangement findings and score" },
  { id: "timeline", label: "Timeline", hint: "Clips on every channel, one beat clock" },
  { id: "mix", label: "Mix", hint: "Tracks, roles and the MPD226" },
  { id: "synth", label: "Synth", hint: "Internal CS-6 FM sound design" },
  { id: "chain", label: "Chain", hint: "VST3 instruments, inserts and project" },
];

export default function App() {
  const [state, setState] = useState<AppState | null>(null);
  const [draft, setDraft] = useState<Settings | null>(null);
  const [selectedPad, setSelectedPad] = useState(0);
  const [busy, setBusy] = useState(false);
  const [exporting, setExporting] = useState(false);
  // Null until we know. Set when the first payload arrives, or when we give up.
  const [connectFailed, setConnectFailed] = useState(false);
  const [toast, setToast] = useState<Toast | null>(null);
  const [midiMap, setMidiMap] = useState<MidiMap | null>(null);
  const [flashPad, setFlashPad] = useState<number | null>(null);
  const [prompt, setPrompt] = useState("");
  const [interpreting, setInterpreting] = useState(false);
  const [locks, setLocks] = useState<RandomizeLocks>(DEFAULT_LOCKS);
  // The Controls ("Dice") module sits ABOVE the workspace in the shell's flex
  // column. Measured at 1280x744, leaving it unconstrained squeezed the Compose
  // workspace to a 24px-tall pane with 14 screens of content in it, and Sketch /
  // Critique to 77px -- the controls ate the window. It is height-capped and
  // collapsible so the workspace always wins a usable share of the height.
  const [controlsOpen, setControlsOpen] = useState(true);
  const [kitOpen, setKitOpen] = useState(false);
  const [blendOpen, setBlendOpen] = useState(false);
  const [recipesOpen, setRecipesOpen] = useState(false);
  const [randomizeOpen, setRandomizeOpen] = useState(false);
  const [tab, setTab] = useState<WorkspaceTab>("compose");
  const [ratingBaseline, setRatingBaseline] = useState<Settings | null>(null);
  const [catalog, setCatalog] = useState<PluginCatalog | null>(null);
  const [chain, setChain] = useState<ChainState | null>(null);
  const [synth, setSynth] = useState<SynthState | null>(null);
  const [synthError, setSynthError] = useState<string | null>(null);
  const [scanning, setScanning] = useState(false);
  const [scanLabel, setScanLabel] = useState("");
  const [scanProgress, setScanProgress] = useState(0);
  // Set when the WebView bridge is absent (dev server / failed injection). The
  // dev bundle loads a mock state; a production bundle shows a banner instead
  // of fake engine data.
  const [demoMode, setDemoMode] = useState(false);
  const [browserTarget, setBrowserTarget] = useState<{ scope: SlotScope; target: number } | null>(
    null,
  );
  const draftRef = useRef<Settings | null>(null);
  const toastTimer = useRef<number | null>(null);

  const applyState = useCallback((next: AppState) => {
    setState(next);
    setDraft(next.settings);
    draftRef.current = next.settings;
    // The exportBusy event is sent with emitEventIfBrowserIsVisible and is
    // dropped while the UI is hidden, so the authoritative value rides along
    // with every state payload too.
    setExporting(next.exporting === true);

    // Same for the scan latch: deriving it from state means a scan that ends
    // while the window is hidden (or a host that never scans) cannot leave the
    // button stuck on "Scanning...".
    if (typeof next.pluginScanning === "boolean") setScanning(next.pluginScanning);
  }, []);

  const showToast = useCallback((next: Toast) => {
    setToast(next);
    if (toastTimer.current) window.clearTimeout(toastTimer.current);
    toastTimer.current = window.setTimeout(() => setToast(null), 4200);
  }, []);

  // Fire-and-forget native call with a terminal handler. Bridge promises can
  // reject (timeout, backend gone); a bare `void backend.x()` would surface as
  // an unhandled rejection with no feedback to the user.
  const fire = useCallback(
    (promise: Promise<unknown>) => {
      void promise.catch((error: unknown) =>
        showToast({ success: false, message: describeError(error) }),
      );
    },
    [showToast],
  );

  // Child panels call `void backend.x()` fire-and-forget. When such a call
  // rejects, nothing handles it and the default handler only writes to a console
  // the embedded WebView does not have -- so the failure is invisible. Route any
  // unhandled rejection through the same toast path. Calls already handled by
  // `fire` never reach here, so there is no double toast.
  useEffect(() => {
    const onUnhandled = (event: PromiseRejectionEvent) => {
      showToast({ success: false, message: describeError(event.reason) });
    };

    window.addEventListener("unhandledrejection", onUnhandled);
    return () => window.removeEventListener("unhandledrejection", onUnhandled);
  }, [showToast]);

  useEffect(() => {
    if (!backend.embedded) {
      let cancelled = false;
      setDemoMode(true);

      if (import.meta.env.DEV) {
        // The mock lives in a dynamically imported chunk so it can never end
        // up in a production bundle.
        void import("./lib/mock")
          .then(({ mockState }) => {
            if (cancelled) return;
            applyState(mockState);
            setMidiMap(DEFAULT_MIDI_MAP);
          })
          .catch(() => {
            // The dev chunk failed to load: fail honestly instead of sitting on
            // "Connecting to engine..." forever.
            if (!cancelled) setConnectFailed(true);
          });

        return () => {
          cancelled = true;
        };
      }

      // Production without a host is a failure, not a demo: show the retry
      // screen rather than a fully populated fake engine.
      setConnectFailed(true);
      return () => {
        cancelled = true;
      };
    }

    // Native calls can now reject (timeout, backend gone), so every one of
    // these needs a terminal handler.
    backend
      .getState()
      .then(applyState)
      .catch((error: unknown) => showToast({ success: false, message: describeError(error) }));
    backend
      .getMidiMap()
      .then(setMidiMap)
      .catch((error: unknown) => showToast({ success: false, message: describeError(error) }));

    const offState = backend.onStateChanged(applyState);
    const offTracks = backend.onTracksChanged((next) => {
      setState((prev) => (prev ? { ...prev, ...next } : next));
    });
    const offNotify = backend.onNotify((notification) => showToast(notification));
    const offMap = backend.onMidiMapChanged(setMidiMap);
    const offLlm = backend.onLlmStatusChanged((status) => {
      setState((prev) => (prev ? { ...prev, llm: status } : prev));
    });
    const offPad = backend.onPadHit((index) => {
      setSelectedPad(index);
      setFlashPad(index);
      window.setTimeout(() => setFlashPad(null), 250);
    });
    const offDrums = backend.onDrumsChanged((drums) => {
      setState((prev) => (prev ? { ...prev, drums } : prev));
    });
    const offExport = backend.onExportBusy(setExporting);

    return () => {
      offExport();
      offState();
      offTracks();
      offNotify();
      offMap();
      offLlm();
      offPad();
      offDrums();
    };
  }, [applyState, showToast]);

  // The first getState() can fail or never answer (host still starting, bridge
  // gone). Without this the app sits on "Connecting to engine..." forever with
  // nothing to act on.
  useEffect(() => {
    if (!backend.embedded || state) return;

    const timer = window.setTimeout(() => setConnectFailed(true), 15000);
    return () => window.clearTimeout(timer);
  }, [state]);

  const retryConnect = useCallback(() => {
    setConnectFailed(false);
    backend
      .getState()
      .then(applyState)
      .catch((error: unknown) => {
        setConnectFailed(true);
        showToast({ success: false, message: describeError(error) });
      });
  }, [applyState, showToast]);

  useEffect(() => {
    if (!backend.embedded) return;

    backend
      .getPluginCatalog()
      .then(setCatalog)
      .catch((error: unknown) => {
        // An empty catalogue (rather than null) lets the browser show its
        // "Scan VST3" retry affordance instead of a permanent "Reading..." state.
        setCatalog({ scanning: false, count: 0, plugins: [] });
        showToast({ success: false, message: describeError(error) });
      });
    backend
      .getChainState()
      .then(setChain)
      .catch((error: unknown) =>
        showToast({ success: false, message: describeError(error) }),
      );

    const offScan = backend.onPluginScanProgress((p) => {
      setScanning(!p.finished);
      setScanLabel(p.current);
      setScanProgress(p.progress);
      if (p.catalog) setCatalog(p.catalog);
    });
    const offChain = backend.onChainChanged(setChain);

    return () => {
      offScan();
      offChain();
    };
  }, [showToast]);

  // The scan-progress event is dropped while the window is hidden, so while a
  // scan is latched poll the authoritative flag (getPluginCatalog reports it)
  // and clear the latch as soon as the host says it is done. Attempts are
  // capped so a dead bridge cannot poll forever.
  useEffect(() => {
    if (!scanning || !backend.embedded) return;

    let attempts = 0;

    const id = window.setInterval(() => {
      attempts += 1;

      backend
        .getPluginCatalog()
        .then((next) => {
          setCatalog(next);
          if (!next.scanning || attempts > 150) setScanning(false);
        })
        .catch(() => {
          if (attempts > 150) setScanning(false);
        });
    }, 2000);

    return () => window.clearInterval(id);
  }, [scanning]);

  useEffect(() => {
    if (!backend.embedded) return;

    backend
      .getSynthState(state?.selectedTrack ?? 0)
      .then((s) => {
        setSynth(s);
        if (s.error) setSynthError(s.error);
      })
      .catch(() => setSynthError("Could not load the synth state."));

    const offSynth = backend.onSynthChanged((s) => {
      setSynth(s);
      if (s.error) setSynthError(s.error);
    });
    return offSynth;
  }, [state?.selectedTrack]);

  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.metaKey || event.ctrlKey || event.altKey) return;
      // A focused panel that owns digits (the sampler's 1-5 workflow keys)
      // marks the event handled.
      if (event.defaultPrevented) return;

      const tag = (event.target as HTMLElement | null)?.tagName?.toLowerCase();
      if (tag === "input" || tag === "textarea" || tag === "select") return;

      const index = Number(event.key);
      if (index >= 1 && index <= TABS.length) setTab(TABS[index - 1].id);
    };

    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, []);

  const updateDraft = useCallback((patch: PartialSettings) => {
    setDraft((prev) => {
      if (!prev) return prev;
      const next = { ...prev, ...patch };
      draftRef.current = next;
      return next;
    });
  }, []);

  const handleGenerate = useCallback(async () => {
    const settings = draftRef.current;
    if (!settings) return;

    if (!backend.embedded) {
      setBusy(true);
      window.setTimeout(() => setBusy(false), 220);
      return;
    }

    setBusy(true);
    try {
      const next = await backend.generate(settings);
      applyState(next);
    } finally {
      setBusy(false);
    }
  }, [applyState]);

  const handleRandomize = useCallback(async () => {
    if (!backend.embedded) {
      showToast({ success: true, message: "Randomize (dev preview)" });
      return;
    }

    setBusy(true);
    try {
      const next = await backend.randomize(locks);
      applyState(next);
    } finally {
      setBusy(false);
    }
  }, [applyState, locks, showToast]);

  const handleToggleLock = useCallback((key: keyof RandomizeLocks) => {
    setLocks((prev) => ({ ...prev, [key]: !prev[key] }));
  }, []);

  const handleRandomizeWithParams = useCallback(
    async (params: RandomizeParams) => {
      if (!backend.embedded) {
        showToast({ success: true, message: "Randomize (dev preview)" });
        return;
      }

      setBusy(true);
      try {
        const next = await backend.randomize(params);
        applyState(next);
      } catch (cause) {
        showToast({ success: false, message: describeError(cause) });
      } finally {
        setBusy(false);
      }
    },
    [applyState, showToast],
  );

  const handleChangeGenre = useCallback(
    async (params: GenreParams) => {
      if (!backend.embedded) {
        showToast({ success: true, message: "Re-voice (dev preview)" });
        return;
      }

      setBusy(true);
      try {
        const next = await backend.changeGenre(params);
        applyState(next);
      } catch (cause) {
        showToast({ success: false, message: describeError(cause) });
      } finally {
        setBusy(false);
      }
    },
    [applyState, showToast],
  );

  const handlePlay = useCallback((index: number) => {
    if (backend.embedded) fire(backend.playPad(index));
  }, [fire]);

  const handleInterpret = useCallback(async () => {
    const text = prompt.trim();
    if (!text || interpreting) return;

    if (!backend.embedded) {
      setInterpreting(true);

      if (!import.meta.env.DEV) {
        setInterpreting(false);
        showToast({ success: false, message: "Interpret needs the desktop engine." });
        return;
      }

      void import("./lib/mock")
        .then(({ mockInterpret }) => {
          setState((prev) => (prev ? mockInterpret(text, prev) : prev));
          showToast({ success: true, message: `Interpreted "${text}" (dev preview)` });
        })
        .catch(() => {
          showToast({ success: false, message: "Could not load the dev preview engine." });
        })
        .finally(() => setInterpreting(false));
      return;
    }

    setInterpreting(true);
    try {
      const next = await backend.interpretPrompt(text);
      applyState(next);
    } finally {
      setInterpreting(false);
    }
  }, [applyState, interpreting, prompt, showToast]);

  const handleSelectTrack = useCallback(
    async (index: number) => {
      if (!backend.embedded) {
        setState((prev) => (prev ? { ...prev, selectedTrack: index } : prev));
        return;
      }
      const next = await backend.selectTrack(index);
      applyState(next);
    },
    [applyState],
  );

  const handleRoleParam = useCallback(
    async (index: number, id: string, value: number) => {
      if (!backend.embedded) return;
      const next = await backend.setRoleParam(index, id, value);
      applyState(next);
    },
    [applyState],
  );

  const handleTrackMix = useCallback(
    async (
      index: number,
      patch: { mute?: boolean; solo?: boolean; gain?: number; pan?: number; duck?: Partial<TrackDuck> },
    ) => {
      if (!backend.embedded) return;
      applyState(await backend.setTrackMix(index, patch));
    },
    [applyState],
  );

  const handleMasterLevel = useCallback(
    async (gain: number) => {
      if (!backend.embedded) {
        setState((prev) => (prev ? { ...prev, masterLevel: gain } : prev));
        return;
      }
      applyState(await backend.setMasterLevel(gain));
    },
    [applyState],
  );

  const handleGlobalPitch = useCallback(
    async (patch: Partial<{ transpose: number; pitchCents: number; tuningHz: number }>) => {
      if (!backend.embedded) return;
      applyState(await backend.setGlobalPitch(patch));
    },
    [applyState],
  );

  const handleTrackPitch = useCallback(
    async (track: number, patch: Partial<{ transpose: number; pitchCents: number; tuningHz: number }>) => {
      if (!backend.embedded) return;
      applyState(await backend.setTrackPitch(track, patch));
    },
    [applyState],
  );

  const handleInstrumentPitch = useCallback(
    async (track: number, patch: Partial<{ transpose: number; pitchCents: number; tuningHz: number }>) => {
      if (!backend.embedded) return;
      applyState(await backend.setInstrumentPitch(track, patch));
    },
    [applyState],
  );

  const handleLoad = useCallback(() => {
    if (backend.embedded) fire(backend.loadVst3());
  }, [fire]);

  const handleShowUI = useCallback(() => {
    if (backend.embedded) fire(backend.showPluginUI());
  }, [fire]);

  const handleClear = useCallback(async () => {
    if (!backend.embedded) return;

    // Destructive and not covered by the drum/synth undo stacks (see the
    // undo/redo scope decision in ROADMAP-1.0.md): confirm before wiping.
    if (!window.confirm(`Clear track ${(state?.selectedTrack ?? 0) + 1}? `
                        + "Its instrument and inserts are removed. This is not undoable."))
      return;

    const next = await backend.clearTrack(state?.selectedTrack ?? 0);
    applyState(next);
  }, [applyState, state?.selectedTrack]);

  const handleAudioSettings = useCallback(() => {
    if (backend.embedded) fire(backend.showAudioSettings());
  }, [fire]);

  const handleExport = useCallback(
    (kind: "midi" | "wav" | "mp3" | "aac" | "stems") => {
      if (!backend.embedded) {
        showToast({ success: true, message: `${kind.toUpperCase()} export (dev preview)` });
        return;
      }
      // Wrapped rather than passed by reference so these stay bound to
      // `backend` regardless of how bridge.ts is implemented later.
      const start: Record<typeof kind, () => Promise<unknown>> = {
        midi: () => backend.exportMidi(),
        wav: () => backend.renderWav(),
        mp3: () => backend.exportMp3(),
        aac: () => backend.exportAac(),
        stems: () => backend.exportStems(),
      };

      start[kind]().catch((error: unknown) => {
        showToast({ success: false, message: describeError(error) });
      });
    },
    [showToast],
  );

  const handleExportSamples = useCallback(
    (options: SampleKitOptions) => {
      setKitOpen(false);

      if (!backend.embedded) {
        showToast({ success: true, message: "Sample kit export (dev preview)" });
        return;
      }

      backend.exportSamples(options).catch((error: unknown) => {
        showToast({ success: false, message: describeError(error) });
      });
    },
    [showToast],
  );

  const handleLearn = useCallback(
    (target: string) => {
      if (!backend.embedded) {
        showToast({ success: true, message: `Learn ${target} (dev preview)` });
        return;
      }
      fire(backend.startMidiLearn(target));
      showToast({ success: true, message: `Learning ${target} \u2014 move that control on the MPD226.` });
    },
    [showToast, fire],
  );

  const handleCancelLearn = useCallback(() => {
    if (backend.embedded) fire(backend.cancelMidiLearn());
  }, [fire]);

  const handleResetMap = useCallback(
    (preset: "defaults" | "clear") => {
      if (!backend.embedded) return;
      fire(backend.resetMidiMap(preset).then(setMidiMap));
    },
    [fire],
  );

  const handleSetInputEnabled = useCallback(
    (identifier: string, enabled: boolean) => {
      if (!backend.embedded) return;
      fire(backend.setMidiInputEnabled(identifier, enabled).then(setMidiMap));
    },
    [fire],
  );

  const handleSetMapPatch = useCallback(
    (patch: Partial<MidiMap>) => {
      if (!backend.embedded) return;
      fire(backend.setMidiMap(patch).then(setMidiMap));
    },
    [fire],
  );

  const handleSetMidiOutput = useCallback(
    (identifier: string) => {
      if (!backend.embedded) return;
      fire(backend.setMidiOutput(identifier).then(setMidiMap));
    },
    [fire],
  );

  const handleSetLedFeedback = useCallback(
    (enabled: boolean) => {
      if (!backend.embedded) return;
      fire(backend.setLedFeedback(enabled).then(setMidiMap));
    },
    [fire],
  );

  const handleKnobBank = useCallback(
    async (bank: number) => {
      if (!backend.embedded) {
        setState((prev) =>
          prev ? { ...prev, knobBank: ((bank % 3) + 3) % 3 } : prev,
        );
        return;
      }
      const next = await backend.setKnobBank(bank);
      setState((prev) => (prev ? { ...prev, knobBank: next.knobBank } : next));
    },
    [],
  );

  const handleSetPadMode = useCallback(async (mode: number) => {
    if (!backend.embedded) {
      setState((prev) => (prev ? { ...prev, padMode: mode } : prev));
      return;
    }
    const next = await backend.setPadMode(mode);
    setState((prev) => (prev ? { ...prev, padMode: next.padMode } : next));
  }, []);

  const handleSetSixteenLevelsMode = useCallback(async (mode: number) => {
    if (!backend.embedded) {
      setState((prev) => (prev ? { ...prev, sixteenLevelsMode: mode } : prev));
      return;
    }
    const next = await backend.setSixteenLevelsMode(mode);
    setState((prev) => (prev ? { ...prev, sixteenLevelsMode: next.sixteenLevelsMode } : next));
  }, []);

  const handleSetNoteRepeatDivision = useCallback(async (division: number) => {
    if (!backend.embedded) {
      setState((prev) => (prev ? { ...prev, noteRepeatDivision: division } : prev));
      return;
    }
    const next = await backend.setNoteRepeatDivision(division);
    setState((prev) =>
      prev ? { ...prev, noteRepeatDivision: next.noteRepeatDivision } : next,
    );
  }, []);

  const handlePreviewVariation = useCallback(
    async (variation: Settings): Promise<AppState | void> => {
      if (!backend.embedded) {
        showToast({ success: true, message: "Preview needs the desktop engine." });
        return;
      }
      setBusy(true);
      try {
        const next = await backend.generate(variation);
        applyState(next);
        fire(backend.playPad(0));
        return next;
      } finally {
        setBusy(false);
      }
    },
    [applyState, showToast, fire],
  );

  const handleRestoreBaseline = useCallback(async () => {
    if (!ratingBaseline || !backend.embedded) return;
    const next = await backend.generate(ratingBaseline);
    applyState(next);
  }, [ratingBaseline, applyState]);

  const handleOpenRating = useCallback(() => {
    const base = draftRef.current;
    if (base) setRatingBaseline(base);
  }, []);

  const refreshChain = useCallback(async () => {
    if (!backend.embedded) return;
    try {
      setChain(await backend.getChainState());
    } catch (error) {
      // Keep the last known chain, but say why it did not refresh.
      showToast({ success: false, message: describeError(error) });
    }
  }, [showToast]);

  const handleScanPlugins = useCallback(() => {
    if (backend.embedded) {
      setScanning(true);
      fire(backend.scanPlugins());
    }
  }, [fire]);

  const handleSelectPlugin = useCallback(
    async (pluginId: string) => {
      const target = browserTarget;
      if (!target || !backend.embedded) return;
      setBrowserTarget(null);
      try {
        if (target.scope === "instrument") await backend.loadInstrument(target.target, pluginId);
        else if (target.scope === "insert") await backend.addInsert(target.target, pluginId);
        else if (target.scope === "submix") await backend.addSubmixInsert(target.target, pluginId);
        else await backend.addMasterInsert(pluginId);
      } finally {
        void refreshChain();
      }
    },
    [browserTarget, refreshChain],
  );

  const handleRouting = useCallback(
    async (track: number, sourceChannel: number, sourceBus: number, outputBus: number) => {
      if (!backend.embedded) return;
      try {
        setChain(await backend.setChannelRouting(track, sourceChannel, sourceBus, outputBus));
      } catch (error) {
        showToast({ success: false, message: describeError(error) });
      }
    },
    [showToast],
  );

  const handleSubmixLevel = useCallback(
    async (submix: number, gain: number, pan: number) => {
      if (!backend.embedded) return;
      try {
        setChain(await backend.setSubmixLevel(submix, gain, pan));
      } catch (error) {
        showToast({ success: false, message: describeError(error) });
      }
    },
    [showToast],
  );

  const handleShowSlot = useCallback((scope: SlotScope, track: number, index: number) => {
    if (backend.embedded) fire(backend.showSlotUI(scope, track, index));
  }, [fire]);

  const handleSlotBypass = useCallback(
    async (scope: SlotScope, track: number, index: number, bypass: boolean) => {
      if (!backend.embedded) return;
      try {
        setChain(await backend.setSlotBypass(scope, track, index, bypass));
      } catch (error) {
        showToast({ success: false, message: describeError(error) });
      }
    },
    [showToast],
  );

  const handleSlotRemove = useCallback(
    async (scope: SlotScope, track: number, index: number) => {
      if (!backend.embedded) return;
      try {
        setChain(await backend.removeSlot(scope, track, index));
      } catch (error) {
        showToast({ success: false, message: describeError(error) });
      }
    },
    [showToast],
  );

  const handleSlotMove = useCallback(
    async (scope: SlotScope, track: number, from: number, to: number) => {
      if (!backend.embedded) return;
      try {
        setChain(await backend.moveSlot(scope, track, from, to));
      } catch (error) {
        showToast({ success: false, message: describeError(error) });
      }
    },
    [showToast],
  );

  const handleSaveProject = useCallback(() => {
    if (backend.embedded) fire(backend.saveProject());
  }, [fire]);

  const handleLoadProject = useCallback(() => {
    if (!backend.embedded) return;

    if (!window.confirm("Open a project? Unsaved changes to the current session are lost. "
                        + "This is not undoable."))
      return;

    fire(backend.loadProject());
  }, [fire]);

  const handleRestoreAutosave = useCallback(() => {
    if (backend.embedded) fire(backend.restoreAutosave().then(applyState));
  }, [fire, applyState]);

  const handleDismissRecovery = useCallback(() => {
    if (backend.embedded) fire(backend.dismissRecovery().then(applyState));
  }, [fire, applyState]);

  const handleImportMpcProject = useCallback(() => {
    if (backend.embedded) fire(backend.importMpcProject());
    else showToast({ success: false, message: "MPC project import needs the desktop engine." });
  }, [fire, showToast]);

  const handleDismissFirstRun = useCallback(() => {
    if (backend.embedded) fire(backend.dismissFirstRun().then(applyState));
  }, [fire, applyState]);

  const handleAddSampleFolder = useCallback(() => {
    if (backend.embedded) fire(backend.addSampleFolder());
  }, [fire]);

  const handleSynthParam = useCallback(
    async (path: string, value: number | string) => {
      if (!backend.embedded) return;
      try {
        const next = await backend.setSynthParam(state?.selectedTrack ?? 0, path, value);
        setSynth(next);
        setSynthError(next.error ?? null);
      } catch {
        setSynthError(`Could not set "${path}".`);
      }
    },
    [state?.selectedTrack],
  );

  const handleSynthLoad = useCallback(() => {
    if (backend.embedded) fire(backend.loadSynthPatch(state?.selectedTrack ?? 0));
  }, [state?.selectedTrack, fire]);

  const handleSynthSave = useCallback(() => {
    if (backend.embedded) fire(backend.saveSynthPatch(state?.selectedTrack ?? 0));
  }, [state?.selectedTrack, fire]);

  const handleSynthInit = useCallback(async () => {
    if (!backend.embedded) return;
    if (!window.confirm("Reset this track's synth patch to its default? Unsaved edits are lost.")) {
      return;
    }
    try {
      setSynth(await backend.initSynthPatch(state?.selectedTrack ?? 0, synth?.engine ?? 0));
      setSynthError(null);
    } catch {
      setSynthError("Could not reset the patch.");
    }
  }, [state?.selectedTrack, synth?.engine]);

  const handleSynthUndo = useCallback(async () => {
    if (!backend.embedded) return;
    try {
      setSynth(await backend.undoSynth(state?.selectedTrack ?? 0));
      setSynthError(null);
    } catch {
      setSynthError("Could not undo.");
    }
  }, [state?.selectedTrack]);

  const handleSynthRedo = useCallback(async () => {
    if (!backend.embedded) return;
    try {
      setSynth(await backend.redoSynth(state?.selectedTrack ?? 0));
      setSynthError(null);
    } catch {
      setSynthError("Could not redo.");
    }
  }, [state?.selectedTrack]);

  useEffect(() => {
    if (tab !== "synth") return;

    const onKey = (e: KeyboardEvent) => {
      if (!(e.ctrlKey || e.metaKey) || e.key.toLowerCase() !== "z") return;
      // Text fields keep their own undo (e.g. the patch-name input).
      const tag = (e.target as HTMLElement | null)?.tagName?.toLowerCase();
      if (tag === "input" || tag === "textarea" || (e.target as HTMLElement | null)?.isContentEditable) return;
      e.preventDefault();
      if (e.shiftKey) void handleSynthRedo();
      else void handleSynthUndo();
    };

    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [tab, handleSynthUndo, handleSynthRedo]);

  const chords = useMemo(() => state?.composition.flat ?? [], [state]);

  const seedSymbols = useMemo(() => chords.map((c) => c.symbol), [chords]);

  const selectedChord = useMemo(
    () => (chords.length ? chords[selectedPad % chords.length] : undefined),
    [chords, selectedPad],
  );

  const summary = state
    ? `${state.composition.summary.keyName} ${state.composition.summary.scaleName} \u00B7 ${state.composition.summary.sectionCount} sections \u00B7 ${state.composition.summary.chordCount} chords \u00B7 ${state.composition.summary.tempo} bpm`
    : "Loading...";

  const trackLabel = state
    ? `Track ${state.selectedTrack + 1}${
        state.tracks[state.selectedTrack]?.plugin
          ? ` (${state.tracks[state.selectedTrack].plugin})`
          : ""
      }`
    : "-";

  if (!state || !draft) {
    return (
      <div style={{ display: "flex", flexDirection: "column", alignItems: "center", justifyContent: "center", gap: 12, height: "100%", padding: 24, textAlign: "center" }}>
        {connectFailed ? (
          <>
            <Readout size={13} style={{ color: color.text }}>Could not reach the audio engine.</Readout>
            <Readout size={11} style={{ color: color.muted, maxWidth: 320 }}>
              The host did not answer. It may still be starting up, or the bridge may have dropped.
            </Readout>
            <Key onClick={retryConnect}>Try again</Key>
          </>
        ) : (
          <span role="status" className="cs-readout" style={{ fontSize: 13, color: color.muted }}>
            Connecting to engine...
          </span>
        )}
      </div>
    );
  }

  return (
    <div className="flex h-full min-h-0 flex-col gap-3 overflow-hidden p-4">
      <Header
        summary={summary}
        busy={busy}
        exporting={exporting}
        onGenerate={handleGenerate}
        onAudioSettings={handleAudioSettings}
        onOpenRating={handleOpenRating}
        onExportMidi={() => handleExport("midi")}
        onExportWav={() => handleExport("wav")}
        onExportMp3={() => handleExport("mp3")}
        onExportAac={() => handleExport("aac")}
        onExportStems={() => handleExport("stems")}
        onExportSamples={() => setKitOpen(true)}
      />

      <TransportBar
        transport={state.transport}
        embedded={backend.embedded}
        onError={(message) => showToast({ success: false, message })}
      />

      {demoMode ? (
        <KitCallout tone="warning">
          Demo mode - the desktop engine is not connected. The data shown is a
          preview and edits are not saved.
        </KitCallout>
      ) : null}

      {backend.embedded && state.audioDeviceReady === false ? (
        <KitCallout
          tone="warning"
          action={
            <Key onClick={handleAudioSettings}>Audio settings</Key>
          }
        >
          No audio output device is open - nothing will be audible until one is selected.
        </KitCallout>
      ) : null}

      {backend.embedded && state.recoveryAvailable ? (
        <KitCallout
          tone="warning"
          action={
            <>
              <Key onClick={handleRestoreAutosave}>Restore</Key>
              <Key onClick={handleDismissRecovery}>Discard</Key>
            </>
          }
        >
          Chord Studio did not close cleanly last time. An autosave of that session is available.
        </KitCallout>
      ) : null}

      {backend.embedded && state.firstRun ? (
        <FirstRunPanel
          audioDevice={state.audioDevice}
          audioDeviceReady={state.audioDeviceReady}
          sampleFolderCount={state.sampleFolders?.length ?? 0}
          hasComposition={(state.composition.flat?.length ?? 0) > 0}
          onAudioSettings={handleAudioSettings}
          onAddSampleFolder={handleAddSampleFolder}
          onGenerate={handleGenerate}
          onDismiss={handleDismissFirstRun}
        />
      ) : null}

      {/* Song controls belong to the song workspaces. On Drums/Mix/Synth/Chain
          they ate most of the window and squeezed the instrument panels. On
          Compose/Sketch/Critique they still did, so they are now height-capped
          (30vh, scrolling inside) and collapsible: the workspace is where the
          work happens, the generator is a strip above it. */}
      {tab === "compose" || tab === "sketch" || tab === "critique" ? (
        <div
          className="flex flex-col gap-2"
          style={{ flex: "0 1 auto", minHeight: 0 }}
        >
          <Key
            onClick={() => setControlsOpen((o) => !o)}
            pressed={controlsOpen}
            label={controlsOpen ? "Hide the generator controls" : "Show the generator controls"}
            style={{ alignSelf: "flex-start" }}
          >
            {controlsOpen ? "Hide controls" : "Show controls"}
          </Key>
          {controlsOpen ? (
            <div
              id="compose-controls"
              style={{ maxHeight: "26vh", minHeight: 0, overflowY: "auto" }}
            >
              <ComposeControls
                options={state.options}
                settings={draft}
                onChange={updateDraft}
                locks={locks}
                onToggleLock={handleToggleLock}
                onRandomize={handleRandomize}
                onOpenRandomize={() => setRandomizeOpen(true)}
                onChangeGenre={(params) => void handleChangeGenre(params)}
                onOpenBlend={() => setBlendOpen(true)}
                onOpenRecipes={() => setRecipesOpen(true)}
              />
            </div>
          ) : null}
        </div>
      ) : null}

      <WorkspaceTabs
        tabs={TABS}
        active={tab}
        onSelect={(id) => setTab(id as WorkspaceTab)}
      />

      <ErrorBoundary label={`The ${tab} workspace`} resetKeys={[tab]}>
        {tab === "compose" ? (
          <div className="flex min-h-0 flex-1 flex-col gap-3 overflow-y-auto">
            <ComposeView
              options={state.options}
              settings={draft}
              onChange={updateDraft}
              locks={locks}
              onToggleLock={handleToggleLock}
              onRandomize={handleRandomize}
              onOpenRandomize={() => setRandomizeOpen(true)}
              onChangeGenre={(params) => void handleChangeGenre(params)}
              onOpenBlend={() => setBlendOpen(true)}
              onOpenRecipes={() => setRecipesOpen(true)}
              llm={state.llm}
              prompt={prompt}
              busy={interpreting}
              onPromptChange={setPrompt}
              onSubmit={handleInterpret}
              chords={chords}
              selectedIndex={selectedPad}
              flashIndex={flashPad}
              onSelect={setSelectedPad}
              onPlay={handlePlay}
              chord={selectedChord}
              trackLabel={trackLabel}
              sequence={state.sequence}
              onPluginUI={handleShowUI}
              showControls={false}
            />
          </div>
        ) : null}

        {tab === "sketch" ? (
          <div className="flex min-h-0 flex-1 flex-col gap-3 overflow-y-auto">
            <SketchView seedSymbols={seedSymbols} />
          </div>
        ) : null}

        {tab === "drums" ? (
          <div className="flex min-h-0 flex-1 overflow-hidden">
            <FitScale width={1320} height={780}>
            <SamplerView
              drums={state.drums}
              embedded={backend.embedded}
              tempo={state.composition.summary.tempo}
              sampleRate={state.audioSampleRate ?? 48000}
              onError={(message) => showToast({ success: false, message })}
              app={{
                padPerform: state.padPerform,
                padPerformMode: state.padPerformMode,
                padPerformChordType: state.padPerformChordType,
                padPerformOctave: state.padPerformOctave,
                padPerformScale: state.padPerformScale,
                padPerformBaseNotePc: state.padPerformBaseNotePc,
                padPerformChromaticChord: state.padPerformChromaticChord,
                padPerformConstrainToScale: state.padPerformConstrainToScale,
                padPerformBankBehaviour: state.padPerformBankBehaviour,
                padPerformVelocity: state.padPerformVelocity,
                progressions: state.progressions ?? [],
                progressionIndex: state.progressionIndex,
                sampleFolders: state.sampleFolders ?? [],
                scales: (state.options?.scales ?? []).map((o) => ({ id: o.id, name: o.name })),
              }}
              onAppState={applyState}
              onAddSampleFolder={handleAddSampleFolder}
            />
            </FitScale>
          </div>
        ) : null}

        {tab === "critique" ? (
          <div className="min-h-0 flex-1 overflow-y-auto">
            <CritiqueView critique={state.critique} />
          </div>
        ) : null}

        {tab === "mix" ? (
          <div className="flex min-h-0 flex-1 flex-col gap-3 overflow-y-auto">
            <MixView
              tracks={state.tracks}
              roles={state.options.roles}
              selectedTrack={state.selectedTrack}
              onSelect={handleSelectTrack}
              onLoad={handleLoad}
              onShowUI={handleShowUI}
              onClear={handleClear}
              onParam={handleRoleParam}
              onMix={handleTrackMix}
              masterLevel={state.masterLevel}
              onMasterLevel={handleMasterLevel}
              globalPitch={state.globalPitch}
              onGlobalPitch={handleGlobalPitch}
              onTrackPitch={handleTrackPitch}
              onInstrumentPitch={handleInstrumentPitch}
              automix={backend.embedded ? <Suspense fallback={null}><AutomixPanel host={backend} /></Suspense> : undefined}
              midiMap={midiMap}
              settings={draft}
              onChange={updateDraft}
              knobBank={state.knobBank ?? 0}
              onSelectKnobBank={handleKnobBank}
              padMode={state.padMode ?? 0}
              noteRepeat={state.noteRepeat ?? false}
              fullLevel={state.fullLevel ?? false}
              sixteenLevel={state.sixteenLevel ?? false}
              noteRepeatDivision={state.noteRepeatDivision ?? 2}
              sixteenLevelsMode={state.sixteenLevelsMode ?? 1}
              onSetSixteenLevelsMode={handleSetSixteenLevelsMode}
              onSetPadMode={handleSetPadMode}
              onSetNoteRepeatDivision={handleSetNoteRepeatDivision}
              onLearn={handleLearn}
              onCancelLearn={handleCancelLearn}
              onResetMap={handleResetMap}
              onSetInputEnabled={handleSetInputEnabled}
              onSetMapPatch={handleSetMapPatch}
              onSetMidiOutput={handleSetMidiOutput}
              onSetLedFeedback={handleSetLedFeedback}
            />
          </div>
        ) : null}

        {tab === "timeline" ? (
          <TimelineView
            transport={state.transport}
            embedded={backend.embedded}
            revision={`${state.sequence.eventCount}:${state.sequence.totalBars}:${state.transport.recording ? 1 : 0}:${state.sequence.audioClipCount ?? 0}:${state.sequence.tempo}`}
            selectedTrack={state.selectedTrack}
            drumPattern={state.drums.patternIndex}
            onSelectTrack={(index) => void handleSelectTrack(index)}
            onError={(message) => showToast({ success: false, message })}
          />
        ) : null}

        {tab === "synth" ? (
          <div className="flex min-h-0 flex-1 flex-col gap-3 overflow-hidden">
            <SynthView
              state={synth}
              error={synthError}
              onChange={handleSynthParam}
              onLoad={handleSynthLoad}
              onSave={handleSynthSave}
              onInit={handleSynthInit}
              onUndo={handleSynthUndo}
              onRedo={handleSynthRedo}
              onError={setSynthError}
            />
          </div>
        ) : null}

        {tab === "chain" ? (
          <div className="flex min-h-0 flex-1 flex-col gap-3 overflow-y-auto">
            <ChainView
              chain={chain}
              selectedTrack={state.selectedTrack}
              onShow={handleShowSlot}
              onBypass={handleSlotBypass}
              onRemove={handleSlotRemove}
              onMove={handleSlotMove}
              onBrowse={(scope, target) => setBrowserTarget({ scope, target })}
              onRouting={handleRouting}
              onSubmixLevel={handleSubmixLevel}
              onSave={handleSaveProject}
              onLoad={handleLoadProject}
              onImportMpc={handleImportMpcProject}
              exporting={exporting}
              dirty={state.projectDirty ?? false}
              catalog={catalog}
              scanning={scanning}
              scanLabel={scanLabel}
              scanProgress={scanProgress}
              onSelect={(id) => void handleSelectPlugin(id)}
              onScan={handleScanPlugins}
              browserTarget={browserTarget}
              onClose={() => setBrowserTarget(null)}
              instrumentPitch={state.tracks[state.selectedTrack]?.instrument ? {
                transpose: state.tracks[state.selectedTrack].instrument.transpose ?? 0,
                pitchCents: state.tracks[state.selectedTrack].instrument.pitchCents ?? 0,
                tuningHz: state.tracks[state.selectedTrack].instrument.tuningHz ?? 440,
              } : undefined}
              onInstrumentPitch={handleInstrumentPitch}
            />
          </div>
        ) : null}
      </ErrorBoundary>

      {blendOpen ? (
        <BlendDialog
          options={state.options}
          settings={draft}
          onChange={updateDraft}
          onGenerate={() => {
            void handleGenerate();
          }}
          onClose={() => setBlendOpen(false)}
        />
      ) : null}

      {randomizeOpen ? (
        <RandomizeDialog
          options={state.options}
          settings={draft}
          locks={locks}
          onRandomize={handleRandomizeWithParams}
          onClose={() => setRandomizeOpen(false)}
        />
      ) : null}

      {recipesOpen ? (
        <RecipeDialog
          settings={draft}
          onApply={(next) => {
            updateDraft(next);
            setRecipesOpen(false);
            void handleGenerate();
          }}
          onClose={() => setRecipesOpen(false)}
        />
      ) : null}

      {kitOpen ? (
        <SampleKitDialog
          sections={state.composition.sections}
          roles={state.options.roles}
          initialTrack={state.selectedTrack}
          onCancel={() => setKitOpen(false)}
          onExport={handleExportSamples}
        />
      ) : null}

      {ratingBaseline ? (
        <RatingPanel
          baseline={ratingBaseline}
          options={state.options}
          embedded={backend.embedded}
          onPreview={handlePreviewVariation}
          onApply={handlePreviewVariation}
          onRestore={() => {
            void handleRestoreBaseline();
          }}
          onClose={() => setRatingBaseline(null)}
        />
      ) : null}

      {toast ? <ToastCard success={toast.success} message={toast.message} /> : null}
    </div>
  );
}
