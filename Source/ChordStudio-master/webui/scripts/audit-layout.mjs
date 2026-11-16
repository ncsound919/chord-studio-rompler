#!/usr/bin/env node
// Layout audit for the ChordStudio web UI.
//
// The UI is a fixed-height shell (`html,body,#root { height:100% }`,
// `body { overflow:hidden }`), so ANY content taller than the viewport is
// clipped with no way to reach it. That is not a style opinion: it is
// measurable, and this script measures it per workspace tab.
//
// It drives the real page in Chromium (same engine as the app's WebView2) and
// reports, for every tab:
//   - page vertical overflow (scrollHeight - innerHeight)
//   - page horizontal overflow (scrollWidth - clientWidth)
//   - every element whose box extends below the viewport (clipped content)
//   - every interactive control that is off-screen or zero-sized (unreachable)
//   - console errors
//
// Usage:
//   node scripts/audit-layout.mjs --cdp http://127.0.0.1:9223 [--shots <dir>]
//   node scripts/audit-layout.mjs [url] [--shots <dir>]
// The app has no browser fallback (a plain browser gets "Could not reach the
// audio engine"), so the real audit runs against the app's own WebView2 over
// CDP. Start the app with:
//   $env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--remote-debugging-port=9223"
import { chromium } from "@playwright/test";
import { mkdirSync } from "node:fs";
import { resolve } from "node:path";

const args = process.argv.slice(2);
const cdpIdx = args.indexOf("--cdp");
const cdp = cdpIdx > -1 ? args[cdpIdx + 1] : "";
const url = !cdp && args[0]?.startsWith("http") ? args[0] : "http://localhost:4173";
const shotsIdx = args.indexOf("--shots");
const shotDir = shotsIdx > -1 ? resolve(args[shotsIdx + 1]) : "";
if (shotDir) mkdirSync(shotDir, { recursive: true });

const TABS = ["Compose", "Sketch", "Drums", "Critique", "Mix", "Synth", "Chain"];

const MEASURE = () => {
  const vw = window.innerWidth;
  const vh = window.innerHeight;
  const doc = document.documentElement;

  const label = (el) => {
    const aria = el.getAttribute("aria-label");
    const text = (el.textContent ?? "").trim().slice(0, 40);
    return aria || text || el.tagName.toLowerCase();
  };

  const all = [...document.querySelectorAll("body *")].filter((el) => {
    const r = el.getBoundingClientRect();
    if (r.width === 0 && r.height === 0) return false;
    const s = getComputedStyle(el);
    return s.visibility !== "hidden" && s.display !== "none";
  });

  const visible = (el) => {
    const r = el.getBoundingClientRect();
    return r.width > 0 || r.height > 0;
  };

  // Elements whose box extends past the viewport edge. `body{overflow:hidden}`
  // means the page cannot scroll, so whether this is a defect depends on
  // whether an ancestor can scroll them into view.
  const reachableByScroll = (el) => {
    let node = el.parentElement;
    while (node && node !== document.body) {
      const s = getComputedStyle(node);
      const canY = /auto|scroll/.test(s.overflowY) && node.scrollHeight > node.clientHeight + 1;
      const canX = /auto|scroll/.test(s.overflowX) && node.scrollWidth > node.clientWidth + 1;
      if (canY || canX) return true;
      node = node.parentElement;
    }
    return false;
  };

  const clipped = [];
  for (const el of all) {
    const r = el.getBoundingClientRect();
    const overBottom = Math.round(r.bottom - vh);
    const overRight = Math.round(r.right - vw);
    if (overBottom > 1 || overRight > 1) {
      clipped.push({
        tag: el.tagName.toLowerCase(),
        label: label(el),
        overBottom: Math.max(0, overBottom),
        overRight: Math.max(0, overRight),
      });
    }
  }
  clipped.sort((a, b) => b.overBottom + b.overRight - (a.overBottom + a.overRight));

  const interactive = [];
  for (const el of all) {
    if (!el.matches("button, a, input, select, textarea, [role=slider], [role=button], [role=tab]")) continue;
    if (!visible(el)) continue;
    const r = el.getBoundingClientRect();
    const offscreen = r.bottom <= 0 || r.top >= vh || r.right <= 0 || r.left >= vw;
    const tiny = r.width < 8 || r.height < 8;

    if (offscreen || tiny) {
      interactive.push({
        tag: el.tagName.toLowerCase(),
        label: label(el),
        offscreen,
        tiny,
        scrollable: offscreen ? reachableByScroll(el) : false,
        top: Math.round(r.top),
      });
    }
  }

  const unreachable = interactive.filter((c) => !c.scrollable);
  const needsScroll = interactive.filter((c) => c.scrollable && c.offscreen);

  return {
    viewport: { w: vw, h: vh },
    pageOverflowY: doc.scrollHeight - vh,
    pageOverflowX: doc.scrollWidth - vw,
    scrollContainers: all.filter((el) => {
      const s = getComputedStyle(el);
      return /auto|scroll/.test(s.overflowY) && el.scrollHeight > el.clientHeight + 1;
    }).length,
    clippedCount: clipped.length,
    clipped: clipped.slice(0, 4),
    unreachableCount: unreachable.length,
    unreachable: unreachable.slice(0, 8),
    needsScrollCount: needsScroll.length,
    needsScroll: needsScroll.slice(0, 4),
  };
};

const errors = [];
let browser;
let page;

if (cdp) {
  browser = await chromium.connectOverCDP(cdp);
  const ctx = browser.contexts()[0];
  page = ctx.pages().find((p) => p.url().startsWith("https://juce.backend")) ?? ctx.pages()[0];
} else {
  browser = await chromium.launch();
  page = await browser.newPage({ viewport: { width: 1600, height: 982 } });
}

page.on("console", (m) => {
  if (m.type() === "error") errors.push(m.text());
});
page.on("pageerror", (e) => errors.push(String(e)));

if (!cdp) {
  await page.goto(url, { waitUntil: "networkidle" });
}
await page.waitForTimeout(500);

const report = { url, tabs: {} };

for (const tab of TABS) {
  try {
    await page.getByRole("navigation", { name: "Workspace" }).getByRole("button", { name: tab }).click();
  } catch (e) {
    report.tabs[tab] = { error: `tab not clickable: ${String(e).split("\n")[0]}` };
    continue;
  }
  await page.waitForTimeout(400);
  report.tabs[tab] = await page.evaluate(MEASURE);
  if (shotDir) await page.screenshot({ path: resolve(shotDir, `${tab.toLowerCase()}.png`) });
}

report.consoleErrors = errors.slice(0, 10);
console.log(JSON.stringify(report, null, 2));

// connectOverCDP does not own the app's webview; do not close it.
if (!cdp) await browser.close();
else browser.close().catch(() => {});
