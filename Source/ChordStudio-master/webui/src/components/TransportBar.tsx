import { useEffect, useState } from "react";
import type { TransportState } from "../types";
import { backend } from "../lib/bridge";
import { describeError } from "../lib/errors";
import { Key, Lcd } from "../console-ui/Surface";

/**
 * Live song transport: play/stop, locate by bar, loop, and a playhead readout.
 * The engine streams a position tick ~30 Hz while it plays; this falls back to
 * the last full app state when idle, so a stopped transport never shows a stale
 * playhead.
 */
export function TransportBar({ transport, embedded, onError }: {
  transport: TransportState;
  embedded: boolean;
  onError: (message: string) => void;
}) {
  const [live, setLive] = useState<Partial<TransportState> | null>(null);

  useEffect(() => {
    return backend.onTransportTick(setLive);
  }, []);

  // A full state push is authoritative: drop any interpolated tick.
  useEffect(() => {
    setLive(null);
  }, [transport]);

  const view: TransportState = { ...transport, ...(live ?? {}) };
  const bpb = Math.max(1, view.timeSigNumerator);
  const bar = Math.floor(view.ppq / bpb) + 1;
  const beat = (view.ppq % bpb) + 1;

  const run = (promise: Promise<unknown>) => {
    promise.catch((error) => onError(describeError(error)));
  };

  return (
    <div
      role="group"
      aria-label="Song transport"
      style={{ display: "flex", alignItems: "center", gap: 10, flexWrap: "wrap" }}
    >
      {embedded
        ? view.playing
          ? <Key onClick={() => run(backend.transportStop())} style={{ minHeight: 32 }}>Stop</Key>
          : <Key onClick={() => run(backend.transportPlay())} style={{ minHeight: 32 }}>Play</Key>
        : null}
      <Key onClick={() => run(backend.transportLocate(Math.max(0, view.ppq - bpb)))} disabled={!embedded} style={{ minHeight: 32 }}>
        − Bar
      </Key>
      <Key onClick={() => run(backend.transportLocate(view.ppq + bpb))} disabled={!embedded} style={{ minHeight: 32 }}>
        Bar +
      </Key>
      <Key pressed={view.looping} onClick={() => run(backend.transportSetLoop(!view.looping))} disabled={!embedded} style={{ minHeight: 32 }}>
        Loop
      </Key>
      <Key pressed={view.recording} onClick={() => run(backend.transportRecord(!view.recording))} disabled={!embedded} style={{ minHeight: 32 }}>
        Rec
      </Key>
      <Key pressed={view.metronome} onClick={() => run(backend.setMetronome(!view.metronome, view.metronomeRate, view.metronomeGain))} disabled={!embedded} style={{ minHeight: 32 }}>
        Click
      </Key>
      <Key onClick={() => run(backend.setCountIn((view.countInBars + 1) % 3))} disabled={!embedded} style={{ minHeight: 32 }}>
        {`Count-in ${view.countInBars}`}
      </Key>
      <Key pressed={view.punch}
        onClick={() => run(backend.setPunch(!view.punch, view.loopStartBeats,
                                            view.loopEndBeats > view.loopStartBeats ? view.loopEndBeats : view.ppq + bpb))}
        disabled={!embedded} style={{ minHeight: 32 }}>
        Punch
      </Key>
      <Lcd style={{ height: 32, minWidth: 300, fontSize: 13 }}>
        {`${view.recording ? "● REC · " : ""}${view.countInRunning ? "COUNT-IN · " : ""}BAR ${bar} · BEAT ${beat.toFixed(2)} · ${view.bpm.toFixed(1)} BPM · ${view.timeSigNumerator}/${view.timeSigDenominator}${view.songEnded ? " · END" : ""}`}
      </Lcd>
    </div>
  );
}
