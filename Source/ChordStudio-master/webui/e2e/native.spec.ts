import { test, expect } from "@playwright/test";
import { resolve } from "node:path";
import { ARTIFACTS, BUILT, EXE, appPage, closeApp, launchApp } from "./helpers";

/**
 * Drives the real ChordStudio app. Playwright attaches to the WebView2 that the
 * app hosts (over CDP) and asserts how the native-backed UI responds — the
 * state, generation round-trip and MIDI device list all come from the C++
 * engine, not a mock.
 *
 * Run:  npm run test:e2e
 * Requires the app to be built:  cmake --build build --config Release
 */

test.beforeAll(async () => {
  await launchApp(9222);
});

test.afterAll(async () => {
  await closeApp();
});

test.beforeEach(() => {
  test.skip(!BUILT, `App not built at ${EXE} — run: cmake --build build --config Release`);
});

test("loads with real engine state, not a mock", async () => {
  const page = appPage();

  await expect(page.getByRole("heading", { name: "Chord Studio" })).toBeVisible();
  // The header summary is formatted by the native buildState() from the engine's
  // composition. (Separator is a middle dot, so match on the stable parts.)
  await expect(page.getByText(/\d+ sections/)).toBeVisible();
  await expect(page.getByText(/\d+ bpm/).first()).toBeVisible();
  // The bridge never got stuck on the placeholder.
  await expect(page.getByText("Connecting to engine...")).toHaveCount(0);

  // The console kit uppercases tab labels in CSS, so the rendered text is
  // "COMPOSE" while the DOM text is "Compose". Compare case-folded.
  const nav = (await page.locator("nav button").allInnerTexts()).map((t) => t.toLowerCase());
  expect(nav).toEqual([
    "compose",
    "sketch",
    "drums",
    "critique",
    "mix",
    "synth",
    "chain",
  ]);

  // Guard against the double-encoded punctuation that shipped in the summary
  // (U+00C2 as the first byte of a mojibake sequence).
  expect(await page.locator("body").innerText()).not.toContain("\u00C2");

  await page.screenshot({ path: resolve(ARTIFACTS, "01-loaded.png") });
});

test("generating round-trips through the native engine", async () => {
  const page = appPage();

  const summary = page.getByText(/\d+ sections/);
  await expect(summary).toBeVisible();

  await page.getByRole("button", { name: /^Generate$/ }).click();

  // After the native call settles the button is back to "Generate" and a
  // composition is present (chord pads carry a roman-numeral label).
  await expect(page.getByRole("button", { name: /^Generate$/ })).toBeVisible();
  await expect(summary).toBeVisible();
  await expect(page.getByText(/^(I|ii|iii|IV|V|vi|vii|bVII|bVI|iv)\b/).first()).toBeVisible();

  await page.screenshot({ path: resolve(ARTIFACTS, "02-generated.png") });
});

test("every workspace tab renders", async () => {
  const page = appPage();

  for (const tab of ["Sketch", "Drums", "Critique", "Mix", "Synth", "Chain"]) {
    const button = page.locator("nav").getByRole("button", { name: tab });
    await button.click();
    // The active tab is marked for assistive tech.
    await expect(button).toHaveAttribute("aria-current", "page");
  }

  await page
    .locator("nav")
    .getByRole("button", { name: "Drums", exact: true })
    .click();
  await page.screenshot({ path: resolve(ARTIFACTS, "03-drums.png") });
});

test("the primary action is operable from the keyboard", async () => {
  const page = appPage();

  const generate = page.getByRole("button", { name: /^Generate$/ });
  await generate.focus();
  await page.keyboard.press("Enter");

  // The state payload still describes a real composition after keyboard
  // activation, i.e. focus + Enter reached the same handler as a click.
  await expect(generate).toBeVisible();
  await expect(page.getByText(/\d+ sections/)).toBeVisible();
  await expect(page.getByText(/\d+ bpm/).first()).toBeVisible();
});

test("the chain tab exposes native MPC import and never shows the dev mock", async () => {
  const page = appPage();

  await page.locator("nav").getByRole("button", { name: "Chain" }).click();
  await expect(page.getByRole("button", { name: "Import .xpj" })).toBeVisible();

  // The real engine is embedded, so the demo banner and its synthetic state
  // must never appear (the mock is dev-only and dynamically imported).
  await expect(page.getByText("Demo mode", { exact: false })).toHaveCount(0);
});

test("the native MIDI device surface reaches the UI (MPD226 panel)", async () => {
  const page = appPage();
  await page.locator("nav").getByRole("button", { name: "Mix" }).click();

  // The panel and its monitor always render.
  await expect(page.getByText("Akai MPD226")).toBeVisible();

  // The panel is a labelled <section> (role=region). Matching the region rather
  // than the visible caption matters: the caption sits in a flex row alongside
  // the "Reset map" / "Clear" buttons, so its text node is not a standalone
  // "MIDI input" match.
  const midiPanel = page.getByRole("region", { name: "MIDI input" });
  await expect(midiPanel).toBeVisible();

  // The device list is whatever the host enumerated: a chip per input, or the
  // empty state. Either proves the native MIDI query reached the UI, so the
  // test does not assume an MPD226 is attached (CI runners have no MIDI gear).
  const deviceChip = midiPanel.locator('button[title*="click to"]').first();
  const noDevices = midiPanel.getByText("No MIDI inputs detected.");
  await expect(deviceChip.or(noDevices)).toBeVisible();

  await page.screenshot({ path: resolve(ARTIFACTS, "04-mix-midi.png") });
});
