import { test, expect } from "@playwright/test";
import { resolve } from "node:path";
import {
  ARTIFACTS,
  BUILT,
  EXE,
  appPage,
  closeApp,
  dropAudio,
  launchApp,
  makeTransientWavBase64,
  openTab,
  setRange,
} from "./helpers";

/**
 * Interaction coverage for the real app: press real buttons, move real knobs,
 * and drive the sample/chop path. Everything here round-trips through the C++
 * engine (the same WebView the shipping build hosts), so a broken bridge call,
 * a dead handler or a state that never updates fails here.
 */

test.beforeAll(async () => {
  await launchApp(9223);
});

test.afterAll(async () => {
  await closeApp();
});

test.beforeEach(() => {
  test.skip(!BUILT, `App not built at ${EXE} — run: cmake --build build --config Release`);
});

test.describe.serial("compose", () => {
  test("generate produces a real composition", async () => {
    const page = appPage();
    await openTab(page, "Compose");

    await page.getByRole("button", { name: /^Generate$/ }).click();

    await expect(page.getByText(/\d+ sections/)).toBeVisible();
    await expect(page.getByText(/\d+ chords/)).toBeVisible();
    await expect(page.getByText(/\d+ bpm/).first()).toBeVisible();

    await page.screenshot({ path: resolve(ARTIFACTS, "10-compose.png") });
  });

  test("randomize dialog locks a field and rolls the rest", async () => {
    const page = appPage();
    await openTab(page, "Compose");

    await page.getByRole("button", { name: "Randomize…" }).click();
    await expect(page.getByRole("heading", { name: "Randomize" })).toBeVisible();

    // Lock the first field (Key), then roll. The dialog must close and a valid
    // composition must remain.
    await page.getByRole("button", { name: "Lock field" }).first().click();
    await page.getByRole("button", { name: "Randomize", exact: true }).click();

    await expect(page.getByRole("heading", { name: "Randomize" })).toHaveCount(0);
    await expect(page.getByText(/\d+ sections/)).toBeVisible();
  });

  test("genre re-voice keeps the notes but adopts the genre tempo", async () => {
    const page = appPage();
    await openTab(page, "Compose");

    // Pin a distinctive tempo so the adoption is unambiguous.
    await setRange(page.getByLabel("Tempo"), (160 - 50) / (180 - 50));
    await page.getByRole("button", { name: /^Generate$/ }).click();

    const summary = page.getByText(/\d+ sections/).first();
    await expect(summary).toContainText("160 bpm");
    const before = await summary.innerText();

    await page.getByLabel("Genre").selectOption({ label: "Velvet Ballad Architect" });
    await page.getByRole("button", { name: "Apply genre" }).click();

    // Ballad default is 74 bpm, and the chord/section counts are unchanged.
    await expect(summary).toContainText("74 bpm");
    const after = await summary.innerText();

    expect(before.match(/(\d+) sections/)?.[1]).toBe(after.match(/(\d+) sections/)?.[1]);
    expect(before.match(/(\d+) chords/)?.[1]).toBe(after.match(/(\d+) chords/)?.[1]);
  });
});

test.describe.serial("drums", () => {
  test("banks, pad selection and pad knobs respond", async () => {
    const page = appPage();
    await openTab(page, "Drums");

    // Bank H reveals pads 113–128; A brings the first bank back.
    await page.getByRole("group", { name: "Pad bank" })
      .getByRole("button", { name: "H", exact: true }).click();
    await expect(page.getByRole("button", { name: /Pad H16/ })).toBeVisible();
    await page.getByRole("group", { name: "Pad bank" })
      .getByRole("button", { name: "A", exact: true }).click();

    // Selecting a pad shows its editor.
    await page.getByRole("button", { name: /Pad A03/ }).click();
    await expect(page.getByText("Pad 3", { exact: true })).toBeVisible();

    // A knob (filter cutoff) round-trips through the engine.
    const cutoff = page.getByLabel("Cutoff");
    await setRange(cutoff, 0.25);
    await expect(cutoff).toHaveAttribute("aria-valuetext", "112 Hz");

    // A dropdown param round-trips too.
    await page.getByLabel("Filter shape").selectOption("1");
    await expect(page.getByLabel("Filter shape")).toHaveValue("1");

    // Triggering a pad is operable and does not throw.
    await page.getByRole("button", { name: /Pad A01/ }).click();
  });

  test("steps, patterns and pattern length respond", async () => {
    const page = appPage();
    await openTab(page, "Drums");
    await page.getByRole("button", { name: /Pad A01/ }).click();

    const step = page.getByTestId("drum-step-0-0");
    const initial = await step.getAttribute("aria-pressed");

    // Clicking toggles the step; the state round-trips through the engine.
    await step.click();
    await expect(step).toHaveAttribute("aria-pressed", initial === "true" ? "false" : "true");
    await step.click();
    await expect(step).toHaveAttribute("aria-pressed", initial ?? "false");

    const pattern = page.getByTestId("drum-pattern-2");
    await pattern.click();
    await expect(pattern).toHaveAttribute("aria-pressed", "true");

    // 16 -> 32 steps adds the extra grid columns.
    await page.getByLabel("Steps").selectOption("32");
    await expect(page.getByTestId("drum-step-0-31")).toBeVisible();

    await page.getByRole("button", { name: "Play" }).click();
    await page.getByRole("button", { name: "Stop" }).click();
  });
});

test.describe.serial("sampling and chopping", () => {
  test("drop a WAV, see the waveform, chop it into pads", async () => {
    const page = appPage();
    await openTab(page, "Drums");
    await page.getByRole("button", { name: /Pad A01/ }).click();

    const wav = makeTransientWavBase64();
    await dropAudio(page.getByRole("button", { name: /Pad A01/ }), "E2EChop.wav", wav);

    // The pad now carries the sample and the empty-state copy is gone.
    await expect(page.getByRole("button", { name: /Pad A01/ })).toContainText("E2EChop");
    await expect(page.getByText("Empty layer — load or drop a one-shot")).toHaveCount(0);

    // Detect the transients, then assign them to pads.
    await page.getByRole("button", { name: "Detect", exact: true }).click();
    await expect(page.getByText(/SLICES/)).toBeVisible();

    await page.getByRole("button", { name: "Assign to pads" }).click();
    await expect(page.getByRole("button", { name: /Pad A01/ })).toContainText("E2EChop");

    await page.screenshot({ path: resolve(ARTIFACTS, "11-chop.png") });
  });

  test("sample edit applies without losing the sample", async () => {
    const page = appPage();
    await openTab(page, "Drums");
    await page.getByRole("button", { name: /Pad A01/ }).click();

    await dropAudio(page.getByRole("button", { name: /Pad A01/ }), "E2EEdit.wav", makeTransientWavBase64());
    await expect(page.getByRole("button", { name: /Pad A01/ })).toContainText("E2EEdit");

    await page.getByRole("button", { name: "Normalize" }).click();
    await page.getByRole("button", { name: "Apply trim" }).click();

    await expect(page.getByRole("button", { name: /Pad A01/ })).toContainText("E2EEdit");
  });
});

test.describe.serial("mixer", () => {
  test("track selection and role knobs respond", async () => {
    const page = appPage();
    await openTab(page, "Mix");

    const track2 = page.getByRole("group", { name: /Track 2:/ });
    await track2.getByRole("button").first().click();
    await expect(track2.getByRole("button").first()).toHaveAttribute("aria-pressed", "true");

    const level = track2.getByLabel("Level");
    await setRange(level, 0.5 / 1.5);
    await expect(level).toHaveAttribute("aria-valuenow", "33");

    await page.screenshot({ path: resolve(ARTIFACTS, "12-mix.png") });
  });
});

test.describe.serial("synth", () => {
  test("an operator knob moves", async () => {
    const page = appPage();
    await openTab(page, "Synth");

    const rate = page.getByLabel("Rate 1").first();
    await expect(rate).toBeVisible({ timeout: 20_000 });

    await setRange(rate, 50 / 99);
    await expect(rate).toHaveAttribute("aria-valuenow", "51");
  });
});
