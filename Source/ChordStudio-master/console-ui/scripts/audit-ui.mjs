// Cramped-UI audit: node scripts/audit-ui.mjs <url> [<url>...]
// A state reached by clicking: "<url>@@click:<button name>[@@click:...]" (or @@tab:<tab name>).
// Fails (exit 1) on: hit targets below minimum, clipped/overflowing text,
// overlapping controls, controls outside the plugin frame, SVG text cut off
// at its drawing's edge, buttons packed
// tighter than the minimum gap. Thresholds live in RULES.
import { chromium } from "playwright";

const RULES = { minH: 34, minW: 44, minFont: 11, minGap: 8, overlapPx: 4, gridMinH: 22, gridMinW: 14 };
const urls = process.argv.slice(2);
const browser = await chromium.launch({ executablePath: process.env.PW_CHROMIUM });
const page = await browser.newPage({ viewport: { width: 1480, height: 960 } });
// Canvas text is invisible to the DOM checks: record every fillText size.
await page.addInitScript(() => {
  const orig = CanvasRenderingContext2D.prototype.fillText;
  window.__canvasText = [];
  CanvasRenderingContext2D.prototype.fillText = function (text, ...rest) {
    const px = parseFloat(/(\d+(?:\.\d+)?)px/.exec(this.font)?.[1] ?? "0");
    if (window.__canvasText.length < 5000) window.__canvasText.push([String(text), px]);
    return orig.call(this, text, ...rest);
  };
});
let total = 0;
for (const spec of urls) {
  const [url, ...steps] = spec.split("@@");
  await page.goto(url, { waitUntil: "networkidle" });
  await page.evaluate(() => document.fonts.ready); await page.waitForTimeout(600);
  for (const step of steps) {
    const [kind, name] = [step.slice(0, step.indexOf(":")), step.slice(step.indexOf(":") + 1)];
    if (kind === "click" || kind === "tab") { await page.getByRole(kind === "tab" ? "tab" : "button", { name, exact: true }).first().click(); await page.waitForTimeout(300); }
  }
  const issues = await page.evaluate((R) => {
    const out = [];
    // Real fonts, not fallbacks: every size/overflow check depends on them.
    for (const fam of ['12px "Share Tech Mono"', '12px "Archivo Variable"'])
      if (!document.fonts.check(fam)) out.push(`font not loaded: ${fam} (fallback font in use; results unreliable)`);
    for (const [text, px] of window.__canvasText ?? [])
      if (px > 0 && px < R.minFont - 0.01) out.push(`tiny canvas text (${px}px): ${text.slice(0, 24)}`);
    const name = (el) => (el.getAttribute("aria-label") || el.textContent || el.tagName).trim().replace(/\s+/g, " ").slice(0, 32);
    const frame = document.querySelector("[data-frame]") || document.querySelector(".cs-root") || document.querySelector("#root > *");
    const fr = frame.getBoundingClientRect();
    const ctrls = [...document.querySelectorAll("button, [role=slider], select, input")].filter((el) => el.getClientRects().length);
    // Scrolling lists (a sample browser) clip their rows: measure what is on
    // screen, and skip rows scrolled out of view (reachable by scrolling, not
    // overlapping anything).
    const visible = (el) => {
      let r = el.getBoundingClientRect(), l = r.left, t = r.top, rr = r.right, b = r.bottom;
      for (let a = el.parentElement; a; a = a.parentElement) {
        const cs = getComputedStyle(a);
        // Only scroll containers make off-screen controls legitimate; a
        // control cut off by overflow:hidden is a real layout bug.
        const scrolls = (o) => o === "auto" || o === "scroll";
        if (!scrolls(cs.overflowX) && !scrolls(cs.overflowY)) continue;
        const c = a.getBoundingClientRect();
        l = Math.max(l, c.left); t = Math.max(t, c.top); rr = Math.min(rr, c.right); b = Math.min(b, c.bottom);
      }
      return rr - l < 1 || b - t < 1 ? null : { left: l, top: t, right: rr, bottom: b, width: rr - l, height: b - t, clipped: rr - l < r.width - 1 || b - t < r.height - 1 };
    };
    // Controls under a modal (or any covering layer) can't be hit: skip them.
    const onTop = (el, v) => {
      const hit = document.elementFromPoint((v.left + v.right) / 2, (v.top + v.bottom) / 2);
      return hit === null || hit === el || el.contains(hit) || hit.contains(el) || getComputedStyle(hit).pointerEvents === "none";
    };
    const boxes = ctrls.map((el) => ({ el, r: el.getBoundingClientRect(), v: visible(el) })).filter((x) => x.v && onTop(x.el, x.v));
    for (const { el, r, v } of boxes) {
      const isKnob = el.getAttribute("role") === "slider" && !el.closest(".cs-slider");
      const grid = el.hasAttribute("data-grid-cell");
      const squareIcon = r.width >= 40 && r.height >= 40;
      if (el.tagName === "BUTTON" && grid && (r.height < R.gridMinH || r.width < R.gridMinW)) out.push(`grid cell ${Math.round(r.width)}x${Math.round(r.height)}: ${name(el)}`);
      if (el.tagName === "BUTTON" && !grid && !squareIcon && (r.height < R.minH || r.width < R.minW)) out.push(`small ${Math.round(r.width)}x${Math.round(r.height)}: ${name(el)}`);
      if (el.tagName === "BUTTON" && !grid && parseFloat(getComputedStyle(el).fontSize) < R.minFont) out.push(`tiny text: ${name(el)}`);
      if (el.tagName === "BUTTON" && (el.scrollWidth > el.clientWidth + 1 || el.scrollHeight > el.clientHeight + 1)) out.push(`text overflows: ${name(el)}`);
      if (v.bottom > fr.bottom + 1 || v.right > fr.right + 1) out.push(`outside frame: ${name(el)}`);
      void isKnob;
    }
    for (let i = 0; i < boxes.length; i++) for (let j = i + 1; j < boxes.length; j++) {
      const a = boxes[i].v, b = boxes[j].v;
      if (boxes[i].el.contains(boxes[j].el) || boxes[j].el.contains(boxes[i].el)) continue;
      const w = Math.min(a.right, b.right) - Math.max(a.left, b.left);
      const h = Math.min(a.bottom, b.bottom) - Math.max(a.top, b.top);
      if (w > 0 && h > 0 && w * h > R.overlapPx) { out.push(`overlap: ${name(boxes[i].el)} × ${name(boxes[j].el)}`); continue; }
      const sameRow = h > Math.min(a.height, b.height) * 0.5;
      const gap = Math.max(b.left - a.right, a.left - b.right);
      const inSeg = (boxes[i].el.closest(".cs-seg") && boxes[i].el.closest(".cs-seg") === boxes[j].el.closest(".cs-seg")) || (boxes[i].el.hasAttribute("data-grid-cell") && boxes[j].el.hasAttribute("data-grid-cell"));
      if (!inSeg && sameRow && gap >= 0 && gap < R.minGap && boxes[i].el.tagName === "BUTTON" && boxes[j].el.tagName === "BUTTON") out.push(`packed (${Math.round(gap)}px): ${name(boxes[i].el)} | ${name(boxes[j].el)}`);
    }
    // Any visible text below the type floor (labels, readouts, captions).
    {
      const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
      const seen = new Set();
      for (let n = walker.nextNode(); n; n = walker.nextNode()) {
        const el = n.parentElement;
        if (!el || seen.has(el) || !n.textContent.trim()) continue;
        seen.add(el);
        if (!el.getClientRects().length || el.closest("option, select, [aria-hidden=true]")) continue;
        const cs = getComputedStyle(el);
        if (cs.visibility === "hidden" || parseFloat(cs.opacity) === 0) continue;
        if (parseFloat(cs.fontSize) < R.minFont - 0.01) out.push(`tiny text (${cs.fontSize}): ${n.textContent.trim().slice(0, 32)}`);
      }
    }
    // SVG text that runs past the edge of its own drawing (it gets cut off).
    for (const t of document.querySelectorAll("svg text")) {
      const svg = t.ownerSVGElement;
      if (!svg || !t.textContent.trim() || !t.getClientRects().length) continue;
      const a = t.getBoundingClientRect(), b = svg.getBoundingClientRect();
      if (a.left < b.left - 1 || a.right > b.right + 1 || a.top < b.top - 1 || a.bottom > b.bottom + 1) out.push(`svg text cut off: ${t.textContent.trim().slice(0, 32)}`);
    }
    // labels / readouts that are clipped or wrap into 2+ lines
    for (const el of document.querySelectorAll(".cs-readout, .cs-sub, .cs-gl, .cs-knob, .cs-slider span")) {
      if (el.scrollWidth > el.clientWidth + 2 && getComputedStyle(el).overflow !== "visible") out.push(`clipped label: ${name(el)}`);
    }
    return [...new Set(out)];
  }, RULES);
  total += issues.length;
  console.log(`\n${spec}  —  ${issues.length} issue(s)`);
  for (const i of issues) console.log("  · " + i);
}
await browser.close();
process.exitCode = total ? 1 : 0;
