import { describe, expect, it } from "vitest";
import type { ParamDef } from "../types";
import { copyBank, emptyHistory, record, redo, switchBank, undo } from "./history";

const p = (value: number): ParamDef[] => [
  { id: "a", name: "A", group: "G", type: "float", min: 0, max: 1, value },
];

describe("history", () => {
  it("records snapshots only outside the push gap", () => {
    let h = emptyHistory();
    h = record(h, p(0.1), 1000);
    h = record(h, p(0.2), 1200);
    expect(h.past).toHaveLength(1);
    h = record(h, p(0.3), 2000);
    expect(h.past).toHaveLength(2);
  });

  it("undoes to the previous snapshot and redoes forward", () => {
    let h = emptyHistory();
    h = record(h, p(0.1), 1000);
    h = record(h, p(0.2), 2000);
    const u = undo(h, p(0.3));
    expect(u?.params[0].value).toBe(0.2);
    const r = redo(u!.history, u!.params);
    expect(r?.params[0].value).toBe(0.3);
  });

  it("returns null when there is nothing to undo or redo", () => {
    expect(undo(emptyHistory(), p(0))).toBeNull();
    expect(redo(emptyHistory(), p(0))).toBeNull();
  });

  it("caps the history length", () => {
    let h = emptyHistory();
    for (let i = 0; i < 130; i++) h = record(h, p(i), (i + 1) * 1000);
    expect(h.past.length).toBe(120);
  });
});

describe("A/B banks", () => {
  it("stores the current bank and recalls the target bank", () => {
    const banks = { A: null, B: null };
    const sw = switchBank(banks, "A", "B", p(0.5));
    expect(sw.banks.A?.[0].value).toBe(0.5);
    expect(sw.params).toBeNull();

    const copied = copyBank(sw.banks, "A", p(0.9));
    expect(copied.B?.[0].value).toBe(0.9);

    const recalled = switchBank(copied, "A", "B", p(0.6));
    expect(recalled.params?.[0].value).toBe(0.9);
  });
});
