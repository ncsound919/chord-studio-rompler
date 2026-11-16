import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import type { DragEvent as ReactDragEvent, PointerEvent as ReactPointerEvent } from "react";
import type { TimelineAudioPeaks, TimelineState, TransportState } from "../types";
import { backend, uploadTimelineAudio } from "../lib/bridge";
import { describeError } from "../lib/errors";
import { Key, Lcd, Seg } from "../console-ui/Surface";
import { alpha, color } from "../console-ui/tokens";

/**
 * Song timeline: one lane per mixer channel plus a drum lane, all on the
 * transport's beat clock. MIDI clips (recorded takes, drawn notes) and drum
 * clips (a pattern placed over a beat range) can be created, moved, resized,
 * muted, duplicated, split and deleted; MIDI clips open in a piano roll. Audio
 * clips (a file on a channel lane, playing at its own speed through that
 * channel's inserts) can also be trimmed from the left, faded and gained. The
 * chord engine's own notes show read-only beneath. Dragging the Loop strip sets
 * the loop range. Every edit goes to the engine, which republishes the song, so
 * playback follows immediately.
 */

const LANES = 16;
const DRUM_LANE = 16;
const ALL_LANES = LANES + 1;
const LANE_H = 38;
const LABEL_W = 110;
const SNAPS = [{ id: "4", label: "Bar" }, { id: "1", label: "Beat" }, { id: "0.25", label: "1/16" }];
const ROLL_LOW = 36;
const ROLL_HIGH = 96;
const ROLL_ROW = 9;

interface Block {
  id: number;
  kind: "midi" | "drum" | "audio";
  lane: number;
  start: number;
  length: number;
  muted: boolean;
  label: string;
  notes: [number, number, number, number][];
  pattern: number;
  audio?: AudioInfo;
}

interface AudioInfo {
  path: string; offset: number; gainDb: number; fadeIn: number; fadeOut: number; missing: boolean;
  /** 0 off, 1 repitch, 2 stretch. */
  warp: number;
  sourceBpm: number;
}

const WARPS = [{ id: "0", label: "Off" }, { id: "1", label: "Repitch" }, { id: "2", label: "Stretch" }];
const INPUTS = [
  ...[0, 2, 4, 6].map((i) => ({ value: `s${i}`, label: `In ${i + 1}/${i + 2}` })),
  ...[0, 1, 2, 3, 4, 5, 6, 7].map((i) => ({ value: `m${i}`, label: `In ${i + 1} (mono)` })),
];

type DragMode = "move" | "resize" | "trim";
interface Drag { id: number; mode: DragMode; originX: number; origin: number; moved: boolean }
interface Preview { id: number; start: number; length: number }

export function TimelineView({ transport, embedded, revision, selectedTrack, drumPattern, onSelectTrack, onError }: {
  transport: TransportState;
  embedded: boolean;
  /** Changes whenever the song changes elsewhere (regenerate, record); reloads the clips. */
  revision: string;
  /** Mixer channel that live MIDI (and so a recording take) goes to. */
  selectedTrack: number;
  /** Drum pattern a new drum clip starts with. */
  drumPattern: number;
  onSelectTrack: (index: number) => void;
  onError: (message: string) => void;
}) {
  const [tl, setTl] = useState<TimelineState | null>(null);
  const [selected, setSelected] = useState<number | null>(null);
  const [noteSel, setNoteSel] = useState<number | null>(null);
  const [pxPerBeat, setPxPerBeat] = useState(24);
  const [snap, setSnap] = useState("1");
  const [live, setLive] = useState<Partial<TransportState> | null>(null);
  const [drag, setDrag] = useState<Drag | null>(null);
  const [preview, setPreview] = useState<Preview | null>(null);
  const [loopDrag, setLoopDrag] = useState<{ from: number; to: number } | null>(null);
  const previewRef = useRef(preview);
  previewRef.current = preview;
  const loopRef = useRef(loopDrag);
  loopRef.current = loopDrag;

  const apply = useCallback((promise: Promise<TimelineState>) => {
    promise.then(setTl).catch((error) => onError(describeError(error)));
  }, [onError]);

  const fail = useCallback((promise: Promise<unknown>) => {
    promise.catch((error) => onError(describeError(error)));
  }, [onError]);

  useEffect(() => {
    if (!embedded) return;
    apply(backend.getTimeline());
  }, [embedded, revision, apply]);

  useEffect(() => backend.onTransportTick(setLive), []);
  useEffect(() => setLive(null), [transport]);

  const view: TransportState = { ...transport, ...(live ?? {}) };
  const bpb = Math.max(1, tl?.beatsPerBar ?? 4);
  const snapBeats = Number(snap) === 4 ? bpb : Number(snap);
  const quant = (beats: number) => Math.max(0, Math.round(beats / snapBeats) * snapBeats);

  const blocks = useMemo<Block[]>(() => {
    const out: Block[] = (tl?.clips ?? []).map((c) => ({
      id: c.id, kind: "midi", lane: c.channel, start: c.start, length: c.length, muted: c.muted,
      label: c.name, notes: c.notes, pattern: 0,
    }));
    for (const [id, pattern, start, length, muted] of tl?.drumClips ?? []) {
      out.push({ id, kind: "drum", lane: DRUM_LANE, start, length, muted, label: `Pattern ${pattern + 1}`, notes: [], pattern });
    }
    for (const [id, channel, start, length, muted, path, offset, gainDb, fadeIn, fadeOut, missing, warp, sourceBpm] of tl?.audioClips ?? []) {
      const file = path.split(/[\\/]/).pop() ?? path;
      out.push({
        id, kind: "audio", lane: channel, start, length, muted, label: missing ? `${file} (missing)` : file, notes: [], pattern: 0,
        audio: { path, offset, gainDb, fadeIn, fadeOut, missing, warp: warp ?? 0, sourceBpm: sourceBpm ?? 0 },
      });
    }
    return out;
  }, [tl?.clips, tl?.drumClips, tl?.audioClips]);

  const lastEnd = blocks.reduce((m, b) => Math.max(m, b.start + b.length), 0);
  const songBeats = Math.max((tl?.totalBars ?? 0) * bpb, lastEnd, bpb * 8) + bpb * 2;
  const width = songBeats * pxPerBeat;
  const playhead = view.ppq;
  const names = tl?.trackNames ?? [];
  const sel = blocks.find((b) => b.id === selected) ?? null;
  const selClip = sel?.kind === "midi" ? tl?.clips.find((c) => c.id === sel.id) ?? null : null;
  const secondsPerBeat = 60 / Math.max(20, tl?.tempo ?? 120);
  // Source seconds per song beat for an audio clip: its own tempo when warped.
  const clipSecondsPerBeat = (b: Block) =>
    b.audio && b.audio.warp !== 0 && b.audio.sourceBpm > 0 ? 60 / b.audio.sourceBpm : secondsPerBeat;
  const [dropLane, setDropLane] = useState<number | null>(null);
  const [uploading, setUploading] = useState<string | null>(null);
  const audioLane = Math.max(0, Math.min(LANES - 1, selectedTrack));

  const generatedByLane = useMemo(() => {
    const lanes: [number, number, number][][] = Array.from({ length: LANES }, () => []);
    for (const [ch, start, dur, midi] of tl?.generated ?? []) {
      if (ch >= 0 && ch < LANES) lanes[ch].push([start, dur, midi]);
    }
    return lanes;
  }, [tl?.generated]);

  const select = (id: number | null) => {
    setSelected(id);
    setNoteSel(null);
  };

  // ---- ruler / loop strip ------------------------------------------------
  const locate = (event: ReactPointerEvent<HTMLElement>) => {
    if (!embedded) return;
    const rect = event.currentTarget.getBoundingClientRect();
    fail(backend.transportLocate(quant(Math.max(0, (event.clientX - rect.left) / pxPerBeat))));
  };

  const beatAt = (event: ReactPointerEvent<HTMLElement>) => {
    const rect = event.currentTarget.getBoundingClientRect();
    return quant(Math.max(0, (event.clientX - rect.left) / pxPerBeat));
  };

  const loopDown = (event: ReactPointerEvent<HTMLElement>) => {
    if (!embedded) return;
    event.currentTarget.setPointerCapture?.(event.pointerId);
    const b = beatAt(event);
    setLoopDrag({ from: b, to: b });
  };
  const loopMove = (event: ReactPointerEvent<HTMLElement>) => {
    if (loopRef.current) setLoopDrag({ from: loopRef.current.from, to: beatAt(event) });
  };
  const loopUp = () => {
    const d = loopRef.current;
    setLoopDrag(null);
    if (!d) return;
    const start = Math.min(d.from, d.to);
    const end = Math.max(d.from, d.to);
    // A drag sets the range and turns looping on; a plain click clears it.
    if (end - start >= snapBeats) fail(backend.transportSetLoop(true, start, end));
    else fail(backend.transportSetLoop(false));
  };

  const loopStart = loopDrag ? Math.min(loopDrag.from, loopDrag.to) : view.loopStartBeats;
  const loopEndRaw = loopDrag ? Math.max(loopDrag.from, loopDrag.to) : view.loopEndBeats;
  const loopEnd = loopEndRaw > loopStart ? loopEndRaw : songBeats - bpb * 2;
  const showLoop = loopDrag != null || view.looping;

  // ---- clip dragging -----------------------------------------------------
  const startDrag = (event: ReactPointerEvent<HTMLElement>, block: Block, mode: DragMode) => {
    event.stopPropagation();
    event.currentTarget.setPointerCapture?.(event.pointerId);
    select(block.id);
    setDrag({ id: block.id, mode, originX: event.clientX, origin: mode === "resize" ? block.length : block.start, moved: false });
    setPreview({ id: block.id, start: block.start, length: block.length });
  };

  const moveDrag = (event: ReactPointerEvent<HTMLElement>, block: Block) => {
    if (!drag || drag.id !== block.id) return;
    const delta = (event.clientX - drag.originX) / pxPerBeat;
    if (Math.abs(event.clientX - drag.originX) > 2 && !drag.moved) setDrag({ ...drag, moved: true });
    if (drag.mode === "move") setPreview({ id: block.id, start: quant(drag.origin + delta), length: block.length });
    else if (drag.mode === "trim") {
      // The left edge moves; the audio stays put, so it cannot go before the
      // file start (offset) or past the clip end.
      const earliest = block.start - (block.audio?.offset ?? 0) / clipSecondsPerBeat(block);
      const start = Math.min(block.start + block.length - snapBeats, Math.max(earliest, quant(drag.origin + delta)));
      setPreview({ id: block.id, start, length: block.start + block.length - start });
    } else setPreview({ id: block.id, start: block.start, length: Math.max(snapBeats, quant(drag.origin + delta)) });
  };

  const endDrag = (block: Block) => {
    if (!drag || drag.id !== block.id) return;
    const p = previewRef.current;
    setDrag(null);
    setPreview(null);
    if (!drag.moved || !p) return;
    if (drag.mode === "move" && p.start !== block.start) apply(backend.moveTimelineClip(block.id, p.start));
    if (drag.mode === "resize" && p.length !== block.length) apply(backend.resizeTimelineClip(block.id, p.length));
    if (drag.mode === "trim" && p.start !== block.start) apply(backend.trimTimelineAudioStart(block.id, p.start));
  };

  const newClip = (event: ReactPointerEvent<HTMLElement>, lane: number) => {
    if (!embedded || event.detail < 2) return;
    const rect = event.currentTarget.getBoundingClientRect();
    const start = Math.floor(Math.max(0, (event.clientX - rect.left) / pxPerBeat) / bpb) * bpb;
    if (lane === DRUM_LANE) apply(backend.addTimelineDrumClip(drumPattern, start, bpb));
    else apply(backend.addTimelineClip(lane, start, bpb));
  };

  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (selected == null || (event.key !== "Delete" && event.key !== "Backspace")) return;
      const target = event.target as HTMLElement | null;
      if (target && /^(INPUT|TEXTAREA|SELECT)$/.test(target.tagName)) return;
      if (noteSel != null) apply(backend.removeTimelineNote(selected, noteSel));
      else apply(backend.deleteTimelineClip(selected));
      setNoteSel(null);
      if (noteSel == null) setSelected(null);
    };
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [selected, noteSel, apply]);

  // Files dropped on a channel lane are copied into the project and placed
  // at the drop point (snapped).
  const dropFiles = (event: ReactDragEvent<HTMLElement>, lane: number) => {
    event.preventDefault();
    setDropLane(null);
    if (!embedded || lane >= LANES) return;
    const rect = event.currentTarget.getBoundingClientRect();
    const x = Number.isFinite(event.clientX) ? event.clientX - rect.left : 0;
    let beat = quant(Math.max(0, x / pxPerBeat));
    const files = Array.from(event.dataTransfer.files ?? []);
    void (async () => {
      for (const file of files) {
        setUploading(file.name);
        try {
          const next = await uploadTimelineAudio(file, lane, beat);
          setTl(next);
          const placed = next.audioClips?.[next.audioClips.length - 1];
          if (placed) beat = placed[2] + placed[3];   // several files land end to end
        } catch (error) {
          onError(describeError(error));
        }
      }
      setUploading(null);
    })();
  };

  const armValue = `${tl?.audioStereo === false ? "m" : "s"}${tl?.audioInput ?? 0}`;
  const setArm = (armed: boolean, value = armValue) =>
    apply(backend.setTimelineAudioArm(armed, Number(value.slice(1)), value.startsWith("s")));

  const bars = Array.from({ length: Math.ceil(songBeats / bpb) }, (_, i) => i);
  const canSplit = !!sel && playhead > sel.start && playhead < sel.start + sel.length;

  return (
    <div className="flex min-h-0 flex-1 flex-col gap-3 overflow-hidden">
      <div style={{ display: "flex", alignItems: "center", gap: 10, flexWrap: "wrap" }}>
        <Key onClick={() => apply(backend.undoTimeline())} disabled={!embedded || !tl?.canUndo} style={{ minHeight: 32 }}>Undo</Key>
        <Key onClick={() => apply(backend.redoTimeline())} disabled={!embedded || !tl?.canRedo} style={{ minHeight: 32 }}>Redo</Key>
        <span className="cs-sub">Snap</span>
        <Seg label="Snap" value={snap} onChange={setSnap} options={SNAPS} />
        <Key onClick={() => setPxPerBeat((p) => Math.max(6, Math.round(p / 1.5)))} style={{ minHeight: 32 }}>Zoom −</Key>
        <Key onClick={() => setPxPerBeat((p) => Math.min(120, Math.round(p * 1.5)))} style={{ minHeight: 32 }}>Zoom +</Key>
        <Key onClick={() => apply(backend.addTimelineAudioClip(audioLane, quant(playhead)))} disabled={!embedded} style={{ minHeight: 32 }}>
          {`Add audio → ${names[audioLane] ?? `Ch ${audioLane + 1}`}`}
        </Key>
        <Key pressed={!!tl?.audioArmed} onClick={() => setArm(!tl?.audioArmed)} disabled={!embedded} style={{ minHeight: 32 }}>
          Rec audio
        </Key>
        <select aria-label="Audio record input" value={armValue} disabled={!embedded}
          onChange={(e) => setArm(!!tl?.audioArmed, e.target.value)}>
          {INPUTS.map((o) => <option key={o.value} value={o.value}>{o.label}</option>)}
        </select>
        <Lcd style={{ height: 32, minWidth: 300, fontSize: 12 }}>
          {!embedded ? "DEMO — ENGINE NOT CONNECTED"
            : uploading ? `COPYING ${uploading.toUpperCase()}…`
            : tl?.stretchPending ? "STRETCHING AUDIO TO TEMPO… (REPITCHED UNTIL DONE)"
            : tl?.audioArmed ? `REC ARMS AUDIO → ${(names[audioLane] ?? `CH ${audioLane + 1}`).toUpperCase()}`
            : "DOUBLE-CLICK A LANE: NEW CLIP · DROP AUDIO FILES ON A LANE"}
        </Lcd>
      </div>

      <div style={{ overflow: "auto", border: `1px solid ${color.edge}`, background: color.well, flex: "1 1 0", minHeight: 160 }}>
        <div style={{ display: "grid", gridTemplateColumns: `${LABEL_W}px ${width}px`, width: LABEL_W + width, position: "relative" }}>
          <div style={{ position: "sticky", left: 0, zIndex: 3, background: color.panelLo, height: 22 }} />
          <div role="presentation" onPointerDown={locate} aria-label="Ruler"
            style={{ position: "sticky", top: 0, zIndex: 2, height: 22, background: color.panelLo, cursor: embedded ? "pointer" : "default", borderBottom: `1px solid ${color.edge}` }}>
            {bars.map((b) => (
              <span key={b} className="cs-sub" style={{ position: "absolute", left: b * bpb * pxPerBeat + 4, top: 3, fontSize: 11, color: color.label }}>{b + 1}</span>
            ))}
          </div>

          <div className="cs-sub" style={{ position: "sticky", left: 0, zIndex: 3, background: color.panelLo, height: 14, padding: "0 6px", fontSize: 10 }}>Loop</div>
          <div role="group" aria-label="Loop strip" onPointerDown={loopDown} onPointerMove={loopMove} onPointerUp={loopUp} onPointerCancel={loopUp}
            style={{ position: "relative", height: 14, background: color.panelLo, borderBottom: `1px solid ${color.edge}`, cursor: embedded ? "col-resize" : "default", touchAction: "none" }}>
            {showLoop ? (
              <div aria-label="Loop range" style={{ position: "absolute", left: loopStart * pxPerBeat, width: Math.max(2, (loopEnd - loopStart) * pxPerBeat), top: 2, bottom: 2, background: alpha(color.mod, 0.5), border: `1px solid ${color.mod}`, borderRadius: 2 }} />
            ) : null}
          </div>

          {Array.from({ length: ALL_LANES }, (_, lane) => (
            <LaneRow key={lane} lane={lane}
              name={lane === DRUM_LANE ? "Drums" : names[lane] ?? `Ch ${lane + 1}`}
              armed={lane < LANES && lane === selectedTrack}
              recording={view.recording}
              width={width} pxPerBeat={pxPerBeat} bpb={bpb}
              generated={lane < LANES ? generatedByLane[lane] : []}
              blocks={blocks.filter((b) => b.lane === lane)} selected={selected}
              preview={preview} secondsPerBeatOf={clipSecondsPerBeat} embedded={embedded}
              dropping={dropLane === lane}
              onDragOver={(e) => { if (lane < LANES && embedded) { e.preventDefault(); setDropLane(lane); } }}
              onDragLeave={() => setDropLane((l) => (l === lane ? null : l))}
              onDrop={(e) => dropFiles(e, lane)}
              onArm={() => lane < LANES && onSelectTrack(lane)}
              onLaneDown={(e) => newClip(e, lane)} onStart={startDrag} onMove={moveDrag} onEnd={endDrag} />
          ))}

          {showLoop ? (
            <>
              <div aria-hidden="true" style={{ position: "absolute", left: LABEL_W + loopStart * pxPerBeat, top: 0, bottom: 0, width: 1, background: alpha(color.mod, 0.6), pointerEvents: "none", zIndex: 1 }} />
              <div aria-hidden="true" style={{ position: "absolute", left: LABEL_W + loopEnd * pxPerBeat, top: 0, bottom: 0, width: 1, background: alpha(color.mod, 0.6), pointerEvents: "none", zIndex: 1 }} />
            </>
          ) : null}
          <div aria-label="Playhead" style={{ position: "absolute", left: LABEL_W + playhead * pxPerBeat, top: 0, bottom: 0, width: 2, background: color.value, pointerEvents: "none", zIndex: 4 }} />
        </div>
      </div>

      {sel ? (
        <div style={{ display: "flex", gap: 10, alignItems: "center", flexWrap: "wrap" }}>
          <Lcd style={{ height: 32, minWidth: 260, fontSize: 12 }}>
            {`${sel.kind === "drum" ? "DRUM CLIP" : sel.kind === "audio" ? "AUDIO" : "CLIP"} ${sel.label || sel.id} · BEAT ${+sel.start.toFixed(3)} · ${+sel.length.toFixed(3)} BEATS`}
          </Lcd>
          {sel.kind === "drum" ? (
            <label className="cs-sub">Pattern{" "}
              <select aria-label="Drum clip pattern" value={sel.pattern} onChange={(e) => apply(backend.setTimelineDrumPattern(sel.id, Number(e.target.value)))}>
                {Array.from({ length: 16 }, (_, i) => <option key={i} value={i}>{i + 1}</option>)}
              </select>
            </label>
          ) : (
            <label className="cs-sub">Channel{" "}
              <select aria-label="Clip channel" value={sel.lane} onChange={(e) => apply(backend.setTimelineClipChannel(sel.id, Number(e.target.value)))}>
                {Array.from({ length: LANES }, (_, i) => <option key={i} value={i}>{names[i] ?? `Ch ${i + 1}`}</option>)}
              </select>
            </label>
          )}
          {sel.audio ? (
            <AudioControls key={sel.id} id={sel.id} info={sel.audio} length={sel.length} songTempo={tl?.tempo ?? 120}
              onChange={(gainDb, fadeIn, fadeOut) => apply(backend.setTimelineAudioClip(sel.id, gainDb, fadeIn, fadeOut))}
              onWarp={(warp, bpm) => apply(backend.setTimelineAudioWarp(sel.id, warp, bpm))} />
          ) : null}
          <Key pressed={sel.muted} onClick={() => apply(backend.setTimelineClipMuted(sel.id, !sel.muted))} style={{ minHeight: 32 }}>Mute</Key>
          <Key onClick={() => apply(backend.duplicateTimelineClip(sel.id))} style={{ minHeight: 32 }}>Duplicate</Key>
          <Key onClick={() => apply(backend.splitTimelineClip(sel.id, playhead))} disabled={!canSplit} style={{ minHeight: 32 }}>Split at playhead</Key>
          <Key onClick={() => { apply(backend.deleteTimelineClip(sel.id)); select(null); }} style={{ minHeight: 32 }}>Delete clip</Key>
        </div>
      ) : (
        <div className="cs-sub" style={{ padding: "4px 2px" }}>
          Select a clip to edit it. Clips come from live recording (arm a lane by clicking its name, then Rec on the transport) or double-clicking a lane; the faint notes are the chord engine's own. A drum clip plays its pattern from the clip start; with any drum clip on the timeline the drums follow the timeline, not the Drums tab.
        </div>
      )}

      {selClip ? (
        <PianoRoll key={selClip.id} clip={selClip} noteSel={noteSel} pxPerBeat={Math.max(pxPerBeat, 16)} snapBeats={snapBeats} embedded={embedded}
          onSelectNote={setNoteSel}
          onAdd={(start, dur, midi) => apply(backend.addTimelineNote(selClip.id, start, dur, midi, 100))}
          onUpdate={(index, start, dur, midi, vel) => { setNoteSel(null); apply(backend.updateTimelineNote(selClip.id, index, start, dur, midi, vel)); }}
          onRemove={(index) => { setNoteSel(null); apply(backend.removeTimelineNote(selClip.id, index)); }} />
      ) : null}
    </div>
  );
}

function LaneRow({ lane, name, armed, recording, width, pxPerBeat, bpb, generated, blocks, selected, preview, secondsPerBeatOf, embedded, dropping, onDragOver, onDragLeave, onDrop, onArm, onLaneDown, onStart, onMove, onEnd }: {
  lane: number; name: string; armed: boolean; recording: boolean; width: number; pxPerBeat: number; bpb: number;
  generated: [number, number, number][]; blocks: Block[]; selected: number | null; preview: Preview | null;
  secondsPerBeatOf: (b: Block) => number; embedded: boolean; dropping: boolean;
  onDragOver: (e: ReactDragEvent<HTMLElement>) => void;
  onDragLeave: () => void;
  onDrop: (e: ReactDragEvent<HTMLElement>) => void;
  onArm: () => void;
  onLaneDown: (e: ReactPointerEvent<HTMLElement>) => void;
  onStart: (e: ReactPointerEvent<HTMLElement>, b: Block, mode: DragMode) => void;
  onMove: (e: ReactPointerEvent<HTMLElement>, b: Block) => void;
  onEnd: (b: Block) => void;
}) {
  const y = (midi: number) => Math.max(0, Math.min(LANE_H - 3, ((96 - midi) / 72) * (LANE_H - 4)));
  const drumLane = lane === DRUM_LANE;
  return (
    <>
      <button type="button" className="cs-sub" aria-label={drumLane ? "Drums lane" : `Arm ${name}`} aria-pressed={armed} onClick={onArm} disabled={drumLane}
        title={drumLane ? "Drum clips" : "Click to send live MIDI (and a recording take) to this channel"}
        style={{ position: "sticky", left: 0, zIndex: 2, background: armed ? alpha(color.value, 0.18) : color.panelLo, height: LANE_H, padding: "0 6px",
          display: "flex", alignItems: "center", gap: 6, borderBottom: `1px solid ${color.edge}`, fontSize: 12, border: 0, textAlign: "left", cursor: drumLane ? "default" : "pointer", color: color.text }}>
        <span style={{ color: armed ? (recording ? color.danger : color.value) : alpha(color.label, 0.4) }}>●</span>{name}
      </button>
      <div role="group" aria-label={`Lane ${lane + 1} ${name}`} onPointerDown={onLaneDown}
        onDragOver={onDragOver} onDragLeave={onDragLeave} onDrop={onDrop}
        style={{ position: "relative", height: LANE_H, width, borderBottom: `1px solid ${color.edge}`,
          outline: dropping ? `2px dashed ${color.value}` : undefined, outlineOffset: -2,
          backgroundImage: `repeating-linear-gradient(90deg, ${alpha(color.label, 0.12)} 0, ${alpha(color.label, 0.12)} 1px, transparent 1px, transparent ${bpb * pxPerBeat}px)` }}>
        {generated.map(([start, dur, midi], i) => (
          <div key={i} style={{ position: "absolute", left: start * pxPerBeat, top: y(midi), width: Math.max(1, dur * pxPerBeat), height: 2, background: alpha(color.label, 0.35) }} />
        ))}
        {blocks.map((b) => {
          const p = preview && preview.id === b.id ? preview : null;
          const start = p ? p.start : b.start;
          const length = p ? p.length : b.length;
          const on = selected === b.id;
          const hue = b.kind === "drum" ? color.mod : b.kind === "audio" ? color.text : color.value;
          // A left trim previews a later file offset for the waveform.
          const spb = secondsPerBeatOf(b);
          const offset = b.audio ? b.audio.offset + (start - b.start) * spb : 0;
          return (
            <div key={b.id} role="button" aria-label={`Clip ${b.label || b.id}`} aria-pressed={on}
              onPointerDown={(e) => onStart(e, b, "move")} onPointerMove={(e) => onMove(e, b)}
              onPointerUp={() => onEnd(b)} onPointerCancel={() => onEnd(b)}
              style={{ position: "absolute", left: start * pxPerBeat, top: 2, width: Math.max(6, length * pxPerBeat), height: LANE_H - 5, overflow: "hidden",
                background: alpha(hue, b.muted ? 0.07 : 0.22), border: `1px solid ${on ? color.valueHot : alpha(hue, 0.6)}`, borderRadius: 3,
                opacity: b.muted ? 0.55 : 1, cursor: "grab", touchAction: "none" }}>
              {b.audio && !b.audio.missing ? (
                <AudioWave id={b.id} path={b.audio.path} offset={offset} seconds={length * spb}
                  width={Math.max(6, length * pxPerBeat)} height={LANE_H - 7} embedded={embedded} />
              ) : null}
              {b.audio ? (
                <div aria-label="Trim clip start" onPointerDown={(e) => onStart(e, b, "trim")}
                  style={{ position: "absolute", left: 0, top: 0, bottom: 0, width: 6, cursor: "ew-resize", zIndex: 1 }} />
              ) : null}
              {b.notes.map(([ns, nd, midi], i) => (
                <div key={i} style={{ position: "absolute", left: ns * pxPerBeat, top: y(midi), width: Math.max(1, nd * pxPerBeat), height: 2, background: color.valueHot }} />
              ))}
              <div className="cs-sub" title={b.audio?.path} style={{ position: "absolute", left: 3, top: 0, fontSize: 10, pointerEvents: "none", color: b.audio?.missing ? color.danger : undefined }}>{b.label}</div>
              <div aria-label="Resize clip" onPointerDown={(e) => onStart(e, b, "resize")}
                style={{ position: "absolute", right: 0, top: 0, bottom: 0, width: 6, cursor: "ew-resize" }} />
            </div>
          );
        })}
      </div>
    </>
  );
}

// Waveform peaks are per file; every clip of that file shares one fetch.
const peakCache = new Map<string, Promise<TimelineAudioPeaks>>();

function AudioWave({ id, path, offset, seconds, width, height, embedded }: {
  id: number; path: string; offset: number; seconds: number; width: number; height: number; embedded: boolean;
}) {
  const [peaks, setPeaks] = useState<TimelineAudioPeaks | null>(null);
  useEffect(() => {
    if (!embedded) return;
    let live = true;
    let request = peakCache.get(path);
    if (!request) {
      request = backend.getTimelineAudioPeaks(id, 2048);
      peakCache.set(path, request);
      request.catch(() => peakCache.delete(path));
    }
    request.then((p) => { if (live) setPeaks(p); }).catch(() => undefined);
    return () => { live = false; };
  }, [id, path, embedded]);

  const data = peaks?.peaks ?? [];
  const total = peaks?.seconds ?? 0;
  if (data.length === 0 || total <= 0 || width <= 0) return null;
  const columns = Math.max(1, Math.min(Math.round(width), 1200));
  const mid = height / 2;
  let d = "";
  for (let x = 0; x < columns; x += 1) {
    const t = offset + (x / columns) * seconds;
    if (t >= total) break;
    const v = data[Math.min(data.length - 1, Math.floor((t / total) * data.length))] ?? 0;
    const h = Math.max(0.5, Math.min(1, v) * mid);
    d += `M${((x / columns) * width).toFixed(1)} ${(mid - h).toFixed(1)}V${(mid + h).toFixed(1)}`;
  }
  return (
    <svg aria-hidden="true" width={width} height={height} style={{ position: "absolute", left: 0, top: 3, pointerEvents: "none" }}>
      <path d={d} stroke={alpha(color.text, 0.55)} strokeWidth={1} />
    </svg>
  );
}

function AudioControls({ info, length, songTempo, onChange, onWarp }: {
  id: number; info: AudioInfo; length: number; songTempo: number;
  onChange: (gainDb: number, fadeIn: number, fadeOut: number) => void;
  onWarp: (warp: number, sourceBpm: number) => void;
}) {
  const [gain, setGain] = useState(info.gainDb);
  const bpm = info.sourceBpm > 0 ? info.sourceBpm : songTempo;
  const commit = (g: number, fi: number, fo: number) => onChange(g, Math.max(0, Math.min(length, fi)), Math.max(0, Math.min(length, fo)));
  return (
    <>
      <label className="cs-sub">Gain{" "}
        <input type="range" aria-label="Audio clip gain" min={-60} max={12} step={0.5} value={gain}
          onChange={(e) => setGain(Number(e.target.value))}
          onPointerUp={() => gain !== info.gainDb && commit(gain, info.fadeIn, info.fadeOut)}
          onKeyUp={() => gain !== info.gainDb && commit(gain, info.fadeIn, info.fadeOut)} />
        {" "}{gain.toFixed(1)} dB
      </label>
      <label className="cs-sub">Fade in{" "}
        <input type="number" aria-label="Fade in beats" min={0} max={length} step={0.25} defaultValue={info.fadeIn} style={{ width: 56 }}
          onBlur={(e) => Number(e.target.value) !== info.fadeIn && commit(info.gainDb, Number(e.target.value) || 0, info.fadeOut)} /> beats
      </label>
      <label className="cs-sub">Fade out{" "}
        <input type="number" aria-label="Fade out beats" min={0} max={length} step={0.25} defaultValue={info.fadeOut} style={{ width: 56 }}
          onBlur={(e) => Number(e.target.value) !== info.fadeOut && commit(info.gainDb, info.fadeIn, Number(e.target.value) || 0)} /> beats
      </label>
      <span className="cs-sub">Warp</span>
      <Seg label="Warp" value={String(info.warp)} onChange={(v) => onWarp(Number(v), bpm)} options={WARPS} />
      {info.warp !== 0 ? (
        <label className="cs-sub">Source BPM{" "}
          <input type="number" aria-label="Source tempo" min={20} max={400} step={0.01} defaultValue={+bpm.toFixed(2)} style={{ width: 70 }}
            onBlur={(e) => { const v = Number(e.target.value); if (v >= 20 && v <= 400 && v !== info.sourceBpm) onWarp(info.warp, v); }} />
        </label>
      ) : null}
      {info.missing ? <span className="cs-sub" style={{ color: color.danger }} title={info.path}>File missing — clip is silent</span> : null}
    </>
  );
}

interface NoteDrag { index: number; mode: "move" | "resize"; x: number; y: number; start: number; dur: number; midi: number; moved: boolean }

function PianoRoll({ clip, noteSel, pxPerBeat, snapBeats, embedded, onSelectNote, onAdd, onUpdate, onRemove }: {
  clip: { id: number; length: number; notes: [number, number, number, number][] };
  noteSel: number | null; pxPerBeat: number; snapBeats: number; embedded: boolean;
  onSelectNote: (index: number | null) => void;
  onAdd: (start: number, dur: number, midi: number) => void;
  onUpdate: (index: number, start: number, dur: number, midi: number, velocity: number) => void;
  onRemove: (index: number) => void;
}) {
  const rows = ROLL_HIGH - ROLL_LOW + 1;
  const width = clip.length * pxPerBeat;
  const [nd, setNd] = useState<NoteDrag | null>(null);
  const [ghost, setGhost] = useState<{ index: number; start: number; dur: number; midi: number } | null>(null);
  const ghostRef = useRef(ghost);
  ghostRef.current = ghost;
  const [vel, setVel] = useState<number | null>(null);
  const selNote = noteSel != null ? clip.notes[noteSel] : undefined;

  const grid = (v: number) => Math.round(v / snapBeats) * snapBeats;

  const add = (event: ReactPointerEvent<HTMLElement>) => {
    if (!embedded || event.target !== event.currentTarget) return;
    const rect = event.currentTarget.getBoundingClientRect();
    const start = Math.floor(((event.clientX - rect.left) / pxPerBeat) / snapBeats) * snapBeats;
    const midi = ROLL_HIGH - Math.floor((event.clientY - rect.top) / ROLL_ROW);
    onSelectNote(null);
    onAdd(Math.max(0, start), Math.max(0.25, snapBeats), Math.max(0, Math.min(127, midi)));
  };

  const down = (event: ReactPointerEvent<HTMLElement>, index: number, mode: NoteDrag["mode"]) => {
    event.stopPropagation();
    const n = clip.notes[index];
    event.currentTarget.setPointerCapture?.(event.pointerId);
    onSelectNote(index);
    setVel(null);
    setNd({ index, mode, x: event.clientX, y: event.clientY, start: n[0], dur: n[1], midi: n[2], moved: false });
    setGhost({ index, start: n[0], dur: n[1], midi: n[2] });
  };

  const move = (event: ReactPointerEvent<HTMLElement>, index: number) => {
    if (!nd || nd.index !== index) return;
    const dx = (event.clientX - nd.x) / pxPerBeat;
    const dy = Math.round((event.clientY - nd.y) / ROLL_ROW);
    if ((Math.abs(event.clientX - nd.x) > 2 || Math.abs(event.clientY - nd.y) > 2) && !nd.moved) setNd({ ...nd, moved: true });
    if (nd.mode === "move") {
      setGhost({ index, start: Math.max(0, grid(nd.start + dx)), dur: nd.dur, midi: Math.max(0, Math.min(127, nd.midi - dy)) });
    } else {
      setGhost({ index, start: nd.start, dur: Math.max(snapBeats, grid(nd.dur + dx)), midi: nd.midi });
    }
  };

  const up = (index: number) => {
    if (!nd || nd.index !== index) return;
    const g = ghostRef.current;
    setNd(null);
    setGhost(null);
    if (!nd.moved || !g) return;
    const n = clip.notes[index];
    if (g.start !== n[0] || g.dur !== n[1] || g.midi !== n[2]) onUpdate(index, g.start, g.dur, g.midi, n[3]);
  };

  return (
    <div style={{ display: "flex", flexDirection: "column", gap: 8, flex: "0 0 auto" }}>
      <div style={{ display: "flex", gap: 10, alignItems: "center", flexWrap: "wrap" }}>
        <span className="cs-sub">Click the grid to add a note · drag a note to move it, its right edge to resize · Delete removes the selected note.</span>
        {selNote ? (
          <>
            <label className="cs-sub">Velocity{" "}
              <input type="range" aria-label="Note velocity" min={1} max={127} value={vel ?? selNote[3]}
                onChange={(e) => setVel(Number(e.target.value))}
                onPointerUp={() => { if (vel != null && noteSel != null) { onUpdate(noteSel, selNote[0], selNote[1], selNote[2], vel); setVel(null); } }}
                onKeyUp={() => { if (vel != null && noteSel != null) { onUpdate(noteSel, selNote[0], selNote[1], selNote[2], vel); setVel(null); } }} />
              {" "}{vel ?? selNote[3]}
            </label>
            <Key onClick={() => noteSel != null && onRemove(noteSel)} style={{ minHeight: 28 }}>Delete note</Key>
          </>
        ) : null}
      </div>
      <div style={{ overflow: "auto", maxHeight: 220, border: `1px solid ${color.edge}`, background: color.well }}>
        <div role="group" aria-label="Piano roll" onPointerDown={add}
          style={{ position: "relative", width, height: rows * ROLL_ROW,
            backgroundImage: `repeating-linear-gradient(0deg, ${alpha(color.label, 0.1)} 0, ${alpha(color.label, 0.1)} 1px, transparent 1px, transparent ${ROLL_ROW}px), repeating-linear-gradient(90deg, ${alpha(color.label, 0.14)} 0, ${alpha(color.label, 0.14)} 1px, transparent 1px, transparent ${pxPerBeat}px)` }}>
          {clip.notes.map(([start, dur, midi, velocity], i) => {
            const g = ghost && ghost.index === i ? ghost : null;
            const s = g ? g.start : start;
            const d = g ? g.dur : dur;
            const m = g ? g.midi : midi;
            const on = noteSel === i;
            return (
              <div key={i} role="button" aria-label={`Note ${midi}`} aria-pressed={on}
                onPointerDown={(e) => { if (embedded) down(e, i, "move"); else e.stopPropagation(); }}
                onPointerMove={(e) => move(e, i)} onPointerUp={() => up(i)} onPointerCancel={() => up(i)}
                style={{ position: "absolute", left: s * pxPerBeat, top: (ROLL_HIGH - m) * ROLL_ROW, width: Math.max(4, d * pxPerBeat - 1), height: ROLL_ROW - 1,
                  background: alpha(color.value, 0.4 + 0.6 * (velocity / 127)), border: `1px solid ${on ? color.text : color.valueHot}`, borderRadius: 2, cursor: "grab", touchAction: "none" }}>
                <div aria-label="Resize note" onPointerDown={(e) => { if (embedded) down(e, i, "resize"); else e.stopPropagation(); }}
                  style={{ position: "absolute", right: 0, top: 0, bottom: 0, width: 4, cursor: "ew-resize" }} />
              </div>
            );
          })}
        </div>
      </div>
    </div>
  );
}
