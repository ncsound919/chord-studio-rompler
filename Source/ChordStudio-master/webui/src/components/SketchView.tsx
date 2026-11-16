import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { predictNext, symbolToToken, tokenToSymbol, type NextChord } from "../lib/chordseq";
import { backend } from "../lib/bridge";
import { Scope } from "../console-ui/Scope";
import { Key, Lcd, Module, Seg } from "../console-ui/Surface";
import { keysRenderer } from "../console-ui/renderers";
import { Readout, Row } from "../console-ui/panels/controls";
import { color, system } from "../console-ui/tokens";

interface SketchChord {
  token: number;
  variant: number;
  symbol: string;
}

export interface SketchViewProps {
  seedSymbols: string[];
}

const MAX_SEED = 64;
const PAD_PREVIEW_MS = 900;

const NOTE_PC: Record<string, number> = { C: 0, D: 2, E: 4, F: 5, G: 7, A: 9, B: 11 };

function mappedCount(symbols: string[]): { token: number; symbol: string }[] {
  const out: { token: number; symbol: string }[] = [];
  for (const symbol of symbols) {
    const token = symbolToToken(symbol);
    if (token !== undefined) out.push({ token, symbol });
  }
  return out;
}

function pitchClassOf(name: string): number | null {
  const match = /^([A-G])([#b]?)/.exec(name);
  if (!match) return null;
  let pc = NOTE_PC[match[1]];
  if (match[2] === "#") pc += 1;
  else if (match[2] === "b") pc -= 1;
  return ((pc % 12) + 12) % 12;
}

/**
 * Chord tones inferred from a ChordSeqAI symbol so the Scope keyboard can show
 * the current chord. The sketch model carries symbols, not voicings, so these
 * are the chord's tones stacked from middle C rather than the generated voicing.
 */
function chordNotes(symbol: string): number[] {
  const slash = symbol.lastIndexOf("/");
  const base =
    slash > 0 && /^[A-G]/.test(symbol.slice(slash + 1)) ? symbol.slice(0, slash) : symbol;
  const root = pitchClassOf(base);
  if (root === null) return [];
  const body = base.replace(/^[A-G][#b]?/, "");

  let intervals: number[];
  if (/^(maj7|M7|Δ)/.test(body)) intervals = [0, 4, 7, 11];
  else if (/^(mmaj7|m\(maj7\)|mM7)/.test(body)) intervals = [0, 3, 7, 11];
  else if (/^(m7b5|mb5|m-5|-5|ø)/.test(body)) intervals = [0, 3, 6, 10];
  else if (/^(dim7|o7)/.test(body)) intervals = [0, 3, 6, 9];
  else if (/^(dim|o)/.test(body)) intervals = [0, 3, 6];
  else if (/^(aug|\+)/.test(body)) intervals = [0, 4, 8];
  else if (/^sus2/.test(body)) intervals = [0, 2, 7];
  else if (/^(sus4|sus)/.test(body)) intervals = [0, 5, 7];
  else if (/^(m|min|-)/.test(body)) intervals = /9|11|13/.test(body) ? [0, 3, 7, 10, 14] : /7/.test(body) ? [0, 3, 7, 10] : [0, 3, 7];
  else if (/^6/.test(body)) intervals = [0, 4, 7, 9];
  else if (/^7/.test(body)) intervals = [0, 4, 7, 10];
  else if (/^(9|11|13)/.test(body)) intervals = [0, 4, 7, 10, 14];
  else if (/^5/.test(body)) intervals = [0, 7];
  else if (/^add/.test(body)) intervals = [0, 4, 7, 14];
  else intervals = [0, 4, 7];

  const baseMidi = 60 + root;
  return intervals.map((interval) => baseMidi + interval);
}

const BEAT_OPTIONS = ["1", "2", "4", "8"] as const;

export function SketchView({ seedSymbols }: SketchViewProps) {
  const [sketch, setSketch] = useState<SketchChord[]>([]);
  const [selected, setSelected] = useState(-1);
  const [suggestions, setSuggestions] = useState<NextChord[]>([]);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState("");
  const [playing, setPlaying] = useState(false);
  const [tempo, setTempo] = useState(92);
  const [beatsPerChord, setBeatsPerChord] = useState(2);
  const timers = useRef<number[]>([]);

  const tokens = useMemo(() => sketch.map((c) => c.token), [sketch]);

  const seedable = useMemo(() => mappedCount(seedSymbols).length, [seedSymbols]);

  const stopPlayback = useCallback(() => {
    for (const id of timers.current) window.clearTimeout(id);
    timers.current = [];
    setPlaying(false);
  }, []);

  useEffect(() => () => stopPlayback(), [stopPlayback]);

  useEffect(() => {
    if (sketch.length === 0) {
      setSuggestions([]);
      return;
    }

    let cancelled = false;
    setLoading(true);
    setError("");

    const handle = window.setTimeout(() => {
      predictNext(tokens, 6)
        .then((next) => {
          if (cancelled) return;
          setSuggestions(next);
        })
        .catch((err: unknown) => {
          if (cancelled) return;
          setError(err instanceof Error ? err.message : String(err));
        })
        .finally(() => {
          if (!cancelled) setLoading(false);
        });
    }, 120);

    return () => {
      cancelled = true;
      window.clearTimeout(handle);
    };
  }, [sketch.length, tokens]);

  const useProgression = useCallback(() => {
    const mapped = mappedCount(seedSymbols).slice(-MAX_SEED);
    setSketch(mapped.map((m) => ({ token: m.token, variant: 0, symbol: m.symbol })));
    setSelected(mapped.length - 1);
    stopPlayback();
  }, [seedSymbols, stopPlayback]);

  const clear = useCallback(() => {
    setSketch([]);
    setSelected(-1);
    stopPlayback();
  }, [stopPlayback]);

  const preview = useCallback((symbol: string, durationMs: number) => {
    if (!backend.embedded) return;
    void backend.previewChord(symbol, durationMs);
  }, []);

  const applySuggestion = useCallback(
    (next: NextChord) => {
      const chord: SketchChord = {
        token: next.token,
        variant: 0,
        symbol: tokenToSymbol(next.token),
      };

      setSketch((prev) => {
        if (selected >= 0 && selected < prev.length) {
          const copy = prev.slice();
          copy[selected] = chord;
          return copy;
        }
        return [...prev, chord];
      });
      setSelected((prev) => (prev >= 0 ? prev : sketch.length));
    },
    [selected, sketch.length],
  );

  const removeAt = useCallback((index: number) => {
    setSketch((prev) => prev.filter((_, i) => i !== index));
    setSelected((prev) => (prev === index ? -1 : prev > index ? prev - 1 : prev));
  }, []);

  const selectChord = useCallback(
    (index: number, symbol: string) => {
      setSelected((prev) => (prev === index ? -1 : index));
      preview(symbol, PAD_PREVIEW_MS);
    },
    [preview],
  );

  const play = useCallback(() => {
    if (sketch.length === 0) return;

    if (!backend.embedded) {
      setError("Playback needs the embedded app (no audio in browser preview).");
      return;
    }

    stopPlayback();
    setPlaying(true);
    const stepMs = Math.round((60000 / Math.max(30, tempo)) * beatsPerChord);

    sketch.forEach((chord, index) => {
      const id = window.setTimeout(() => {
        void backend.previewChord(chord.symbol, stepMs - 20);
        if (index === sketch.length - 1) {
          const end = window.setTimeout(() => setPlaying(false), stepMs);
          timers.current.push(end);
        }
      }, index * stepMs);
      timers.current.push(id);
    });
  }, [sketch, tempo, beatsPerChord, stopPlayback]);

  const exportMidi = useCallback(() => {
    if (!backend.embedded) {
      setError("MIDI export needs the embedded app.");
      return;
    }
    if (sketch.length === 0) return;
    void backend.exportSketch(sketch.map((c) => c.symbol), tempo, beatsPerChord);
  }, [sketch, tempo, beatsPerChord]);

  const current = selected >= 0 && selected < sketch.length ? sketch[selected] : sketch[sketch.length - 1];
  const notes = current ? chordNotes(current.symbol) : [];

  return (
    <Module title="ChordSeqAI" chip={system.mod} style={{ flexShrink: 0 }}>
      <Row gap={8} justify="flex-start" style={{ flexWrap: "wrap", marginBottom: 8 }}>
        <Key onClick={useProgression} disabled={seedable === 0}>
          Use progression
        </Key>
        <Key onClick={clear} disabled={sketch.length === 0}>
          Clear
        </Key>
        <Key
          pressed={playing}
          onClick={playing ? stopPlayback : play}
          disabled={sketch.length === 0}
        >
          {playing ? "Stop" : "Play"}
        </Key>
        <Key onClick={exportMidi} disabled={sketch.length === 0}>
          Export MIDI
        </Key>

        <Readout size={11} style={{ color: system.source, alignSelf: "center" }}>
          BPM
        </Readout>
        <input
          type="number"
          min={30}
          max={300}
          aria-label="Tempo"
          value={tempo}
          onChange={(e) => setTempo(Math.min(300, Math.max(30, Number(e.target.value) || 92)))}
          className="cs-lcd"
          style={{ height: 28, width: 64, fontSize: 12, padding: "0 6px", outline: "none" }}
        />

        <Seg
          label="Beats per chord"
          value={`${beatsPerChord}` as (typeof BEAT_OPTIONS)[number]}
          options={BEAT_OPTIONS.map((id) => ({ id, label: id }))}
          onChange={(id) => setBeatsPerChord(Number(id))}
        />

        <Readout size={11} style={{ color: system.source, marginLeft: "auto" }}>
          {sketch.length === 0
            ? `${seedable} of ${seedSymbols.length} generated chords map to the model`
            : `${sketch.length} chord${sketch.length === 1 ? "" : "s"}`}
        </Readout>
      </Row>

      <div style={{ display: "flex", flexWrap: "wrap", alignItems: "center", gap: 6, minHeight: 34 }}>
        {sketch.length === 0 ? (
          <Readout size={11} style={{ color: system.source }}>
            Seed with the generated progression, then click a suggestion to append (or select a
            chord to replace it).
          </Readout>
        ) : (
          sketch.map((chord, index) => (
            <span
              key={`${chord.token}-${index}`}
              style={{ display: "inline-flex", alignItems: "center", gap: 2 }}
            >
              <Key
                pressed={selected === index}
                label={chord.symbol}
                onClick={() => selectChord(index, chord.symbol)}
                style={{ fontSize: 12 }}
              >
                {chord.symbol}
              </Key>
              <Key
                label={`Remove ${chord.symbol}`}
                onClick={() => removeAt(index)}
                style={{ fontSize: 12 }}
              >
                ×
              </Key>
            </span>
          ))
        )}
      </div>

      <Row gap={6} justify="flex-start" style={{ flexWrap: "wrap", marginTop: 8, minHeight: 28 }}>
        <Readout size={11} style={{ color: system.source, alignSelf: "center" }}>
          {loading ? "Predicting…" : "Next chord"}
        </Readout>

        {error ? (
          <Readout size={11} style={{ color: color.danger }}>
            {error}
          </Readout>
        ) : (
          suggestions.slice(0, 6).map((next) => (
            <Key
              key={next.token}
              label={`${next.symbol} ${(next.probability * 100).toFixed(0)}%`}
              onClick={() => applySuggestion(next)}
              style={{ fontSize: 12 }}
            >
              {next.symbol}
              <span style={{ color: system.source, fontSize: 11, marginLeft: 4 }}>
                {(next.probability * 100).toFixed(0)}%
              </span>
            </Key>
          ))
        )}

        {!loading && !error && sketch.length > 0 && suggestions.length === 0 ? (
          <Readout size={11} style={{ color: system.source }}>
            No suggestions.
          </Readout>
        ) : null}
      </Row>

      <Lcd style={{ marginTop: 8, minHeight: 34 }}>
        <Readout size={11}>
          {current ? `Current chord · ${current.symbol}` : "Current chord · none selected"}
        </Readout>
      </Lcd>

      <div style={{ marginTop: 8 }}>
        <Scope
          renderer={keysRenderer}
          params={{ notes, root: notes.length > 0 ? notes[0] : undefined }}
          width={520}
          height={70}
          label={current ? `Chord tones for ${current.symbol}` : "Chord tones for the current chord"}
        />
      </div>
    </Module>
  );
}
