import { chromium, type Browser, type Locator, type Page } from "@playwright/test";
import { spawn, type ChildProcess } from "node:child_process";
import { existsSync, mkdirSync } from "node:fs";
import { resolve } from "node:path";

/**
 * Shared plumbing for the real-app E2E suites. The app is launched once per
 * spec file with WebView2 remote debugging on, and Playwright attaches to the
 * embedded page over CDP — there is no Playwright-managed browser.
 */

export const CDP_PORT = process.env.CHORDSTUDIO_CDP_PORT ?? "9222";

export const EXE =
  process.env.CHORDSTUDIO_EXE ??
  resolve(
    process.cwd(),
    "..",
    "build",
    "ChordStudio_artefacts",
    "Release",
    "Chord Studio.exe",
  );

export const ARTIFACTS = resolve(process.cwd(), "e2e", "artifacts");
export const BUILT = existsSync(EXE);

let app: ChildProcess | null = null;
let browser: Browser | null = null;

async function waitForCdp(cdpUrl: string, timeoutMs = 30_000): Promise<void> {
  const deadline = Date.now() + timeoutMs;

  while (Date.now() < deadline) {
    try {
      const res = await fetch(`${cdpUrl}/json/version`);
      if (res.ok) return;
    } catch {
      // endpoint not up yet
    }
    await new Promise((r) => setTimeout(r, 400));
  }

  throw new Error(`The app did not expose ${cdpUrl} within ${timeoutMs}ms`);
}

/**
 * Launch the app and attach to its WebView2. `port` must be unique per spec
 * file: spec files share a worker process with `workers: 1`, and a second app
 * on the same debug port can otherwise attach to the previous (closing) instance.
 */
export async function launchApp(port: number | string = CDP_PORT): Promise<void> {
  mkdirSync(ARTIFACTS, { recursive: true });

  if (!BUILT) return;

  const cdpUrl = `http://127.0.0.1:${port}`;

  app = spawn(EXE, [], {
    env: {
      ...process.env,
      WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS: `--remote-debugging-port=${port}`,
    },
    stdio: "ignore",
  });

  await waitForCdp(cdpUrl);
  browser = await chromium.connectOverCDP(cdpUrl);
}

export async function closeApp(): Promise<void> {
  // browser.close() would close the app's own webview, so only kill the process
  // we launched. Kill the whole tree (taskkill /T) so the WebView2 child
  // processes die too — a lingering msedgewebview2 keeps the user-data folder
  // locked, and the next suite's app then fails to start its webview. Wait for
  // exit so the next suite never overlaps this one.
  browser = null;

  const proc = app;
  app = null;

  if (proc === null || proc.exitCode !== null) return;

  await new Promise<void>((resolve) => {
    const timer = setTimeout(resolve, 8_000);
    proc.once("exit", () => {
      clearTimeout(timer);
      resolve();
    });

    if (process.platform === "win32" && proc.pid !== undefined) {
      spawn("taskkill", ["/PID", String(proc.pid), "/T", "/F"], { stdio: "ignore" });
    } else {
      proc.kill();
    }
  });
}

export function appPage(): Page {
  const context = browser!.contexts()[0];
  const pages = context.pages();
  return pages.find((p) => p.url().startsWith("https://juce.backend")) ?? pages[0];
}

/**
 * The workspace tab row.
 *
 * The console kit renders tab labels in uppercase via CSS
 * (`text-transform: uppercase` on `.cs-seg > button`), so the DOM text is
 * "COMPOSE" while `allInnerTexts()` reports "COMPOSE". Accessible-name matching
 * is case-insensitive, which is why `openTab` below can still say "Compose";
 * anything comparing rendered text has to fold case itself.
 */
export function navBar(page: Page) {
  return page.getByRole("navigation", { name: "Workspace" });
}

/** Click a workspace tab in the nav bar. */
export async function openTab(page: Page, name: string): Promise<void> {
  await navBar(page).getByRole("button", { name }).click();
}

/**
 * A short mono WAV with three clear transients and silence between them, so the
 * amplitude slicer finds exactly three slices. Synthesised here rather than
 * committed as a binary fixture.
 */
export function makeTransientWavBase64(): string {
  const sampleRate = 44100;
  const durationSec = 1.2;
  const total = Math.floor(sampleRate * durationSec);
  const data = new Float32Array(total);

  const bursts = [
    { at: 0.05, len: 0.12 },
    { at: 0.4, len: 0.12 },
    { at: 0.75, len: 0.14 },
  ];

  for (const burst of bursts) {
    const start = Math.floor(burst.at * sampleRate);
    const len = Math.floor(burst.len * sampleRate);

    for (let i = 0; i < len && start + i < total; i++) {
      const env = Math.sin((Math.PI * i) / len); // fade in/out to avoid clicks
      data[start + i] = Math.sin((2 * Math.PI * 220 * i) / sampleRate) * env;
    }
  }

  return encodeWavBase64(data, sampleRate);
}

function encodeWavBase64(samples: Float32Array, sampleRate: number): string {
  const bytesPerSample = 2;
  const dataSize = samples.length * bytesPerSample;
  const buffer = Buffer.alloc(44 + dataSize);

  buffer.write("RIFF", 0, "ascii");
  buffer.writeUInt32LE(36 + dataSize, 4);
  buffer.write("WAVE", 8, "ascii");
  buffer.write("fmt ", 12, "ascii");
  buffer.writeUInt32LE(16, 16);
  buffer.writeUInt16LE(1, 20); // PCM
  buffer.writeUInt16LE(1, 22); // mono
  buffer.writeUInt32LE(sampleRate, 24);
  buffer.writeUInt32LE(sampleRate * bytesPerSample, 28);
  buffer.writeUInt16LE(bytesPerSample, 32);
  buffer.writeUInt16LE(16, 34);
  buffer.write("data", 36, "ascii");
  buffer.writeUInt32LE(dataSize, 40);

  let offset = 44;

  for (let i = 0; i < samples.length; i++, offset += 2) {
    const clamped = Math.max(-1, Math.min(1, samples[i]));
    buffer.writeInt16LE(Math.round(clamped * 32767), offset);
  }

  return buffer.toString("base64");
}

/**
 * Drive a console-kit control (Slider / Knob) to a normalized 0..1 position.
 *
 * These are `div[role="slider"]` with pointer + keydown handlers, not
 * `input[type=range]`, so `fill()` and the native value setter both fail.
 * The drag is relative, so we first pin the value to 0 with Home, then drag
 * by `fraction * travel` pixels. That lands on the exact position regardless
 * of the engine's current value and needs no knowledge of the Hz/bpm curve.
 *
 * `travel` is the pixel span of the full range:
 *   - Slider: element width minus the 16px thumb
 *   - Knob:   200px (DRAG_TRAVEL in the component)
 */
export async function setRange(locator: Locator, fraction: number): Promise<void> {
  await locator.focus();
  await locator.press("Home");

  // Let React flush the Home commit before pointerdown reads `v` from the
  // render closure. Without this, the Slider's onThumb test sees a stale
  // value and commits a jump to ~0 before the drag even starts.
  await locator.evaluate(
    () => new Promise<void>((r) => requestAnimationFrame(() => requestAnimationFrame(() => r()))),
  );

  const box = await locator.boundingBox();
  if (!box) throw new Error("setRange: control has no bounding box");

  const isKnob = await locator.evaluate((el) => el.classList.contains("cs-knob-hit"));
  const page = locator.page();

  if (isKnob) {
    // Knob drag is vertical: dy = lastY - clientY, so up increases the value.
    // setPointerCapture keeps the move targeted even when it leaves the element.
    const cx = box.x + box.width / 2;
    const cy = box.y + box.height / 2;
    await page.mouse.move(cx, cy);
    await page.mouse.down();
    await page.mouse.move(cx, cy - fraction * 200, { steps: 5 });
    await page.mouse.up();
  } else {
    // Slider drag is horizontal: dx = clientX - lastX, so right increases.
    // Start 12px in — inside the thumb zone after Home (thumb center at 8),
    // so pointerdown takes the acc=0 branch instead of committing a jump.
    const y = box.y + box.height / 2;
    const travel = box.width - 16;
    await page.mouse.move(box.x + 12, y);
    await page.mouse.down();
    await page.mouse.move(box.x + 12 + fraction * travel, y, { steps: 5 });
    await page.mouse.up();
  }
}

/** The control's formatted real value (e.g. "112 Hz"), from aria-valuetext. */
export function controlText(locator: Locator): Promise<string> {
  return locator.evaluate((el) => el.getAttribute("aria-valuetext") ?? "");
}

/** The control's 0..1 position as a percentage integer, from aria-valuenow. */
export function controlValue(locator: Locator): Promise<number> {
  return locator.evaluate((el) => Number(el.getAttribute("aria-valuenow")));
}

/**
 * Dispatch a real HTML5 drag-and-drop of a WAV onto a pad. Exercises the same
 * onDrop -> base64 -> native upload path a user's drag would.
 *
 * The console-kit pads carry no data-testid, so the target arrives as a
 * Locator and is resolved to a DOM handle before the events are built in-page
 * (a DataTransfer cannot cross the CDP boundary).
 */
export async function dropAudio(
  target: Locator,
  fileName: string,
  base64: string,
): Promise<void> {
  const handle = await target.elementHandle();

  if (handle === null) {
    throw new Error("dropAudio: the drop target does not exist");
  }

  await target.page().evaluate(
    ({ el, fileName, base64 }: { el: HTMLElement; fileName: string; base64: string }) => {
      const binary = atob(base64);
      const bytes = new Uint8Array(binary.length);

      for (let i = 0; i < binary.length; i++) bytes[i] = binary.charCodeAt(i);

      const file = new File([bytes], fileName, { type: "audio/wav" });
      const transfer = new DataTransfer();
      transfer.items.add(file);

      for (const type of ["dragover", "drop"]) {
        el.dispatchEvent(
          new DragEvent(type, { bubbles: true, cancelable: true, dataTransfer: transfer }),
        );
      }
    },
    { el: handle, fileName, base64 },
  );
}
