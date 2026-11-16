import type { ParamDef } from "../types";

export const HISTORY_LIMIT = 120;
export const PUSH_GAP_MS = 400;

export interface History {
  past: ParamDef[][];
  future: ParamDef[][];
  lastPush: number;
}

export function emptyHistory(): History {
  return { past: [], future: [], lastPush: 0 };
}

export function record(h: History, params: ParamDef[], now: number): History {
  if (now - h.lastPush <= PUSH_GAP_MS) return { ...h, lastPush: now };
  const past = [...h.past, params];
  if (past.length > HISTORY_LIMIT) past.shift();
  return { past, future: [], lastPush: now };
}

export function undo(h: History, current: ParamDef[]): { history: History; params: ParamDef[] } | null {
  if (!h.past.length) return null;
  const past = h.past.slice();
  const params = past.pop();
  if (!params) return null;
  return { history: { ...h, past, future: [...h.future, current] }, params };
}

export function redo(h: History, current: ParamDef[]): { history: History; params: ParamDef[] } | null {
  if (!h.future.length) return null;
  const future = h.future.slice();
  const params = future.pop();
  if (!params) return null;
  return { history: { ...h, past: [...h.past, current], future }, params };
}

export type AB = "A" | "B";

export interface Banks {
  A: ParamDef[] | null;
  B: ParamDef[] | null;
}

export function switchBank(
  banks: Banks, from: AB, to: AB, current: ParamDef[],
): { banks: Banks; params: ParamDef[] | null } {
  const next: Banks = { ...banks, [from]: current };
  const target = next[to];
  return { banks: next, params: target ? target.map((p) => ({ ...p })) : null };
}

export function copyBank(banks: Banks, from: AB, current: ParamDef[]): Banks {
  const other: AB = from === "A" ? "B" : "A";
  return { ...banks, [other]: current.map((p) => ({ ...p })) };
}
