import vectors from "./curve-vectors.json";
import {
  CURVE_CAPACITY, DEFAULT_CURVE, addPoint, evaluateCurve, flipH, flipV, movePoint, nudgeCurve, parseCurve,
  removePoint, repeatCurve, serializeCurve, setWeight, type CurvePoint,
} from "../curve";

// curve-vectors.json is written by the C++ contract test from fx::Curve (the
// plugin's evaluator). Both suites check it, so the curve the panel draws is
// the curve the plugin plays.
describe("curve model matches fx::Curve", () => {
  it("has the generated vectors", () => {
    expect(vectors.curves.length).toBeGreaterThanOrEqual(12);
  });

  it.each(vectors.curves.map((c) => [c.text, c] as const))("%s", (_text, c) => {
    const pts = parseCurve(c.text);
    expect(serializeCurve(pts)).toBe(c.canonical);
    for (const [ph, want] of c.values as [number, number][]) expect(Math.abs(evaluateCurve(pts, ph) - want), `phase ${ph}`).toBeLessThan(1e-5);
  });
});

describe("curve edits", () => {
  const base: CurvePoint[] = [{ x: 0, y: 0, w: 0 }, { x: 0.5, y: 1, w: 2 }];

  it("adds in order and replaces a point at the same x", () => {
    const a = addPoint(base, 0.25, 0.4, 1);
    expect(a.index).toBe(1);
    expect(a.curve.map((p) => p.x)).toEqual([0, 0.25, 0.5]);
    expect(addPoint(a.curve, 0.25, 0.9).curve.length).toBe(3);
  });

  it("never drops below two points", () => {
    expect(removePoint(base, 0).length).toBe(2);
    expect(removePoint(addPoint(base, 0.7, 0.2).curve, 2).map((p) => p.x)).toEqual([0, 0.5]);
  });

  it("move keeps track of the point across a re-sort and clamps", () => {
    const m = movePoint(addPoint(base, 0.25, 0.4).curve, 1, 0.8, 1.4);
    expect(m.index).toBe(2);
    expect(m.curve[2]).toEqual({ x: 0.8, y: 1, w: 0 });
  });

  it("weights, flips, repeat and nudge behave like the C++ versions", () => {
    expect(setWeight(base, 0, 1)[0].w).toBe(1);
    expect(flipV(base).map((p) => p.y)).toEqual([1, 0]);
    expect(flipH(base).map((p) => p.x)).toEqual([0.5, 1]);
    const r = repeatCurve(base, 2);
    expect(r.map((p) => p.x)).toEqual([0, 0.25, 0.5, 0.75]);
    expect(evaluateCurve(r, 0.125)).toBeCloseTo(evaluateCurve(base, 0.25), 6);
    expect(repeatCurve(Array.from({ length: 100 }, (_, i) => ({ x: i / 100, y: 0, w: 0 as const })), 4).length).toBeLessThanOrEqual(CURVE_CAPACITY);
    const n = nudgeCurve(base, 0.75);
    expect(n.map((p) => p.x)).toEqual([0.25, 0.75]);
    expect(evaluateCurve(n, 0.85)).toBeCloseTo(evaluateCurve(base, 0.1), 6);
  });

  it("malformed text falls back to the neutral curve", () => {
    for (const t of ["", "CV2|2|0,0,0|1,1,0", "CV1|1|0,0,0", "CV1|2|0,nan,0|1,1,0", "CV1|2|0,0,3|1,1,0", "CV1|3|0,0,0|1,1,0"]) expect(parseCurve(t)).toEqual(DEFAULT_CURVE);
  });
});
