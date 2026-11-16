import { describe, expect, it } from "vitest";
import { mockInterpret, mockState } from "./mock";

/**
 * The mock state stands in for the native backend when the UI runs outside the
 * WebView. It has to stay a *valid* AppState, not merely a type-checking one.
 *
 * `tsc` already catches missing fields. It cannot catch a field that is the
 * right type but an impossible value: `padPerformOctave: 4` type-checks as
 * `number` while the backend clamps that field to -1..+1, so the mock would
 * describe a state the real app can never be in.
 *
 * Source of truth for every range below is the jlimit() call in
 * Source/MainComponent.cpp that clamps the field.
 */
describe("mockState stays within the backend's accepted ranges", () => {
  const inRange = (value: number, min: number, max: number) =>
    Number.isInteger(value) && value >= min && value <= max;

  it("pad performance fields match their MainComponent clamps", () => {
    // padPerformMode = PadPerformType, jlimit (0, 5, mode)
    expect(inRange(mockState.padPerformMode, 0, 5)).toBe(true);
    // padPerformChordType = jlimit (0, 2, type)   -> triad / seventh / ninth
    expect(inRange(mockState.padPerformChordType, 0, 2)).toBe(true);
    // padPerformOctave = jlimit (-2, 2, octave)   -> an offset, not an octave number
    expect(inRange(mockState.padPerformOctave, -2, 2)).toBe(true);
    // padPerformBankBehaviour = jlimit (0, 1, mode)
    expect(inRange(mockState.padPerformBankBehaviour, 0, 1)).toBe(true);
    // padPerformVelocity = jlimit (1, 127, velocity)
    expect(inRange(mockState.padPerformVelocity, 1, 127)).toBe(true);
  });

  it("transport and pad fields match their MainComponent clamps", () => {
    // padMode = jlimit (0, 1, mode)
    expect(inRange(mockState.padMode, 0, 1)).toBe(true);
    // noteRepeatDivision = jlimit (0, 5, division)
    expect(inRange(mockState.noteRepeatDivision, 0, 5)).toBe(true);
    // selectedTrack / selectedDrumPad are indices, so never negative
    expect(mockState.selectedTrack).toBeGreaterThanOrEqual(0);
    expect(mockState.selectedDrumPad).toBeGreaterThanOrEqual(0);
  });

  it("progressionIndex addresses an entry that exists", () => {
    expect(mockState.progressionIndex).toBeGreaterThanOrEqual(0);

    if (mockState.progressions.length > 0) {
      expect(mockState.progressionIndex).toBeLessThan(mockState.progressions.length);
    }
  });

  it("describes a coherent composition", () => {
    expect(mockState.composition.sections.length).toBeGreaterThan(0);

    for (const section of mockState.composition.sections) {
      expect(section.chords.length).toBeGreaterThan(0);

      for (const chord of section.chords) {
        expect(chord.bar).toBeGreaterThanOrEqual(1);
        expect(chord.beat).toBeGreaterThanOrEqual(1);
        expect(chord.voicing.length).toBeGreaterThan(0);
        // MIDI range, so a voicing that renders as silence is caught here.
        for (const note of chord.voicing) {
          expect(inRange(note, 0, 127)).toBe(true);
        }
        expect(inRange(chord.bassMidi, 0, 127)).toBe(true);
      }
    }
  });
});

/**
 * mockInterpret stands in for the local MiniCPM interpreter in the browser-only
 * build, so it is the only path a developer sees outside the WebView. It parses
 * a prompt with regexes that are easy to break silently, so each knob it claims
 * to handle gets a direct assertion.
 */
describe("mockInterpret maps a prompt onto settings", () => {
  it("reads key, mode, tempo, complexity and style together", () => {
    const next = mockInterpret(
      "F# minor, slow ballad, simple triads, velvet-ballad",
      mockState,
    );

    expect(next.settings.keyPc).toBe(6);
    expect(next.settings.scale).toBe("minor");
    expect(next.settings.tempo).toBe(72);
    expect(next.settings.complexity).toBe(1);
    expect(next.settings.styleId).toBe("velvet-ballad");
  });

  it("updates the composition summary to match the new settings", () => {
    const next = mockInterpret("F# minor", mockState);

    expect(next.composition.summary.keyName).toBe("F#");
    expect(next.composition.summary.scaleName).toBe("Natural Minor");
    expect(next.composition.summary.tempo).toBe(mockState.settings.tempo);
    expect(next.llm.busy).toBe(false);
  });

  it("lets an explicit bpm win over a mood word", () => {
    // "fast" alone picks 140; a stated bpm must override it.
    expect(mockInterpret("fast and driving", mockState).settings.tempo).toBe(140);
    expect(mockInterpret("fast and driving 120 bpm", mockState).settings.tempo).toBe(120);
  });

  it("picks the extended complexity for jazz language", () => {
    expect(mockInterpret("jazz extended voicings", mockState).settings.complexity).toBe(3);
  });

  it("matches writers by id and by name", () => {
    expect(mockInterpret("dusty-loop-form vibe", mockState).settings.writerId).toBe("dusty-loop-form");
    expect(mockInterpret("velvet ballad architect", mockState).settings.writerId).toBe("velvet-ballad-form");
  });

  it("does not mutate the state it was given", () => {
    const before = JSON.stringify(mockState);
    mockInterpret("C major 90 bpm", mockState);
    expect(JSON.stringify(mockState)).toBe(before);
  });

  it("leaves settings untouched when the prompt names nothing", () => {
    const next = mockInterpret("just make something", mockState);

    expect(next.settings).toEqual(mockState.settings);
  });
});
