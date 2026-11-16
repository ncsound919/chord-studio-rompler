// Rules 8-9 + 11-12: buses, sends, master chain, section automation.
import type {
  AutomationLane,
  BusName,
  Decision,
  FxReturn,
  Send,
  Stage,
  TrackRole,
} from "../../plan/schema.js";
import type { SongSection } from "../../plan/schema.js";
import type { StyleProfile } from "../../profiles/types.js";
import { roleBus } from "../../profiles/types.js";
import { beatsToSec, db, decision, hz, ms, noteToMs, provFor } from "./common.js";

export interface RoutableTrack {
  trackId: string;
  role: TrackRole;
  silent: boolean;
}

const VOCAL_SEND_ROLES: TrackRole[] = ["leadVocal", "rapVocal", "bgVocal", "adlib"];

export function buildBuses(profile: StyleProfile): { names: BusName[] } {
  void profile;
  return { names: ["drums", "music", "vocals", "fx"] };
}

export function drumBusChain(profile: StyleProfile, bpm: number): Stage[] {
  void bpm;
  // Parallel compression flavour: rendered with mix = drumParallelMix.
  return [
    {
      type: "compressor",
      thresholdDb: db(-16, { kind: "handtuned", note: "drum parallel threshold" }),
      ratio: { value: 4, prov: { kind: "handtuned", note: "drum parallel ratio" } },
      attackMs: ms(5, { kind: "handtuned", note: "drum parallel attack" }),
      releaseMs: ms(120, { kind: "handtuned", note: "drum parallel release" }),
      kneeDb: db(6, { kind: "handtuned", note: "drum parallel knee" }),
      makeupDb: db(4, { kind: "rule", rule: "makeup 0.7 x target GR" }),
      mix: { value: profile.drumParallelMix, prov: provFor(profile, ["drums.parallelMix"], { kind: "handtuned", note: "parallel amount" }) },
      character: "vca",
    },
  ];
}

export function buildSends(
  tracks: RoutableTrack[],
  profile: StyleProfile,
  bpm: number,
): { sends: Map<string, Send[]>; fx: FxReturn[]; decisions: Decision[] } {
  const sends = new Map<string, Send[]>();
  const decisions: Decision[] = [];
  const delaySec = beatsToSec(profile.delayBeats, bpm);
  const verbPredelayMs = noteToMs(profile.verbPredelayNote, bpm);
  const fx: FxReturn[] = [
    {
      name: "vocal-delay",
      kind: "delay",
      chain: [
        {
          type: "filter",
          mode: "highpass",
          freq: hz(profile.delayReturnHpfHz, provFor(profile, ["sends.delayHpfHz", "sends.delayHpf"], { kind: "handtuned", note: "delay return HPF" })),
          slope: 12,
        },
      ],
      params: { beats: profile.delayBeats, timeSec: delaySec },
      faderDb: db(-6, { kind: "handtuned", note: "delay return level" }),
    },
    {
      name: "plate",
      kind: "reverb",
      chain: [
        {
          type: "filter",
          mode: "highpass",
          freq: hz(profile.verbReturnHpfHz, provFor(profile, ["sends.verbHpf"], { kind: "handtuned", note: "verb return HPF" })),
          slope: 12,
        },
        {
          type: "filter",
          mode: "lowpass",
          freq: hz(profile.verbReturnLpfHz, provFor(profile, ["sends.verbLpf"], { kind: "handtuned", note: "verb return LPF" })),
          slope: 12,
        },
      ],
      params: { predelayMs: verbPredelayMs },
      faderDb: db(-10, { kind: "handtuned", note: "verb return level" }),
    },
  ];

  for (const t of tracks) {
    const list: Send[] = [];
    if (t.silent) {
      sends.set(t.trackId, list);
      continue;
    }
    if (VOCAL_SEND_ROLES.includes(t.role)) {
      list.push({
        to: "vocal-delay",
        gainDb: db(-8, { kind: "handtuned", note: "vocal delay send" }),
      });
      const getsVerb = t.role !== "rapVocal" || profile.rapGetsReverb;
      if (getsVerb) {
        list.push({
          to: "plate",
          gainDb: db(-12, { kind: "handtuned", note: "vocal verb send" }),
        });
      } else {
        decisions.push(decision("sends", "no reverb on rap vocal", t.trackId));
      }
      decisions.push(decision("sends", `1/4 delay (${delaySec.toFixed(3)} s) + return HPF`, t.trackId));
    } else if (t.role === "snare") {
      list.push({
        to: "plate",
        gainDb: db(-14, { kind: "handtuned", note: "snare verb send" }),
      });
      decisions.push(
        decision(
          "sends",
          `short verb decay ${profile.snareVerbDecayMs} ms / predelay ${profile.snareVerbPredelayMs} ms`,
          t.trackId,
        ),
      );
    } else if (t.role === "808" && profile.eightOhEightDry) {
      decisions.push(decision("sends", "808 stays dry", t.trackId));
    }
    sends.set(t.trackId, list);
  }
  return { sends, fx, decisions };
}

export function masterChain(
  profile: StyleProfile,
  targetLufs: number,
  ceilingDbtp: number,
): { chain: Stage[]; decisions: Decision[] } {
  const chain: Stage[] = [];
  const decisions: Decision[] = [];
  if (profile.busComp) {
    const b = profile.busComp;
    chain.push({
      type: "compressor",
      thresholdDb: db(b.thresholdDb, provFor(profile, ["master.busComp.amount"], { kind: "handtuned", note: "bus comp threshold" })),
      ratio: { value: b.ratio, prov: provFor(profile, ["master.busComp.ratio"], { kind: "handtuned", note: "bus comp ratio" }) },
      attackMs: ms(b.attackMs, { kind: "handtuned", note: "bus comp attack" }),
      releaseMs: ms(b.releaseMs, { kind: "handtuned", note: "bus comp release" }),
      kneeDb: db(6, { kind: "handtuned", note: "bus comp knee" }),
      makeupDb: db(1, { kind: "rule", rule: "makeup 0.7 x target GR" }),
      mix: { value: 1, prov: { kind: "handtuned", note: "bus comp mix" } },
      character: "vca",
    });
    decisions.push(decision("master", "bus compression per profile"));
  } else {
    decisions.push(decision("master", "no bus compression per profile"));
  }
  chain.push({
    type: "limiter",
    ceilingDbtp: db(ceilingDbtp, { kind: "handtuned", note: "true-peak ceiling" }, "dBTP"),
    driveDb: db(0, { kind: "rule", rule: "limiter drive iterated to target" }),
    releaseMs: ms(50, { kind: "handtuned", note: "limiter release" }),
  });
  void targetLufs;
  return { chain, decisions };
}

export function sectionAutomation(
  tracks: RoutableTrack[],
  sections: SongSection[] | undefined,
  bpm: number,
): AutomationLane[] {
  if (!sections || sections.length === 0) return [];
  const lanes: AutomationLane[] = [];
  const beat = 60 / bpm;
  const choruses = sections.filter((s) => /chorus/i.test(s.name));
  if (choruses.length === 0) return [];
  const vocalIds = tracks
    .filter((t) => t.role === "leadVocal" && !t.silent)
    .map((t) => t.trackId);
  for (const id of vocalIds) {
    const verbPoints = choruses.map((c) => ({ timeSec: c.startSec, value: 2 }));
    const delayThrows = choruses.map((c) => ({
      timeSec: Math.max(0, c.startSec - beat),
      value: 0,
    }));
    lanes.push({ trackId: id, param: "send:plate", points: verbPoints });
    lanes.push({ trackId: id, param: "send:vocal-delay:throw", points: delayThrows });
  }
  void roleBus;
  return lanes;
}
