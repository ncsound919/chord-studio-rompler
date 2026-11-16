import { describe, expect, it } from "vitest";
import { classifyByFeatures, classifyByName, classifyTrack } from "../analysis/classify.js";
import { extractFeatures } from "../analysis/features.js";
import { bass808, hatsLike, kickLike, noise } from "./synth.js";

const FS = 22050;

describe("classifier", () => {
  it("name hints win", () => {
    expect(classifyByName("Lead Vox")?.role).toBe("leadVocal");
    expect(classifyByName("808 Sub")?.role).toBe("808");
    expect(classifyByName("Kick In")?.role).toBe("kick");
    expect(classifyByName("Hats")?.role).toBe("hats");
    expect(classifyByName("Warm Pad")?.role).toBe("pad");
    expect(classifyByName("Loop - beat")?.role).toBe("sample");
    expect(classifyByName("mystery stem 7")).toBeNull();
  });

  it("name hints do not fire on substrings", () => {
    expect(classifyByName("Monkey Business")).toBeNull();
    expect(classifyByName("Equivocal Feelings")).toBeNull();
    expect(classifyByName("Tomorrow Never Comes")).toBeNull();
    expect(classifyByName("Supercluster")).toBeNull();
  });

  it("user override beats everything", () => {
    const f = extractFeatures("x", [kickLike(120, 2, FS)], FS);
    expect(classifyTrack("Kick", "pad", f).role).toBe("pad");
    expect(classifyTrack("Kick", "pad", f).confidence).toBe(1);
  });

  it("silent tracks are other with high confidence", () => {
    const f = extractFeatures("x", [new Float32Array(FS)], FS);
    const c = classifyTrack("Kick", undefined, f);
    expect(c.role).toBe("other");
    expect(c.confidence).toBeGreaterThan(0.8);
  });

  it("feature fallback separates kick, 808 and hats", () => {
    expect(classifyByFeatures(extractFeatures("k", [kickLike(120, 3, FS)], FS)).role).toBe("kick");
    expect(classifyByFeatures(extractFeatures("b", [bass808(120, 3, FS)], FS)).role).toBe("808");
    expect(classifyByFeatures(extractFeatures("h", [hatsLike(120, 3, FS)], FS)).role).toBe("hats");
    expect(classifyByFeatures(extractFeatures("n", [noise(3, FS)], FS)).confidence).toBeLessThanOrEqual(0.6);
  });
});
