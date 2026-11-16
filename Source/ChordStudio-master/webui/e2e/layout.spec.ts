import { expect, test } from "@playwright/test";
import { appPage, BUILT, closeApp, launchApp, openTab } from "./helpers";

/**
 * Layout regression fence.
 *
 * The shell is `html,body,#root{height:100%}` + `body{overflow:hidden}`, so a
 * panel that is too tall does not scroll the page -- it silently starves its
 * siblings. That is how the Compose workspace once ended up a 24px-tall pane
 * holding 14 screens of content, with two controls pushed entirely off-screen.
 * A jsdom test cannot see any of this (there is no layout engine), so it is
 * asserted here, against the real WebView2.
 *
 * The rule this encodes: every workspace pane keeps a usable share of the
 * height, and every interactive control is reachable without a scroll gesture
 * that cannot be made.
 */

const CDP = "9444"; // unique per spec file (workers: 1 shares the process)

const TABS = ["Compose", "Sketch", "Drums", "Critique", "Mix", "Synth", "Chain"] as const;

/** Minimum usable workspace height. Below this the pane reads as broken. */
const MIN_PANE_H = 200;

test.describe("layout", () => {
  test.skip(!BUILT, "the app is not built; set CHORDSTUDIO_EXE");

  test.beforeAll(async () => {
    await launchApp(CDP);
  });

  test.afterAll(async () => {
    await closeApp();
  });

  test("the shell never starves a workspace pane", async () => {
    const page = appPage();
    const rows: string[] = [];

    for (const tab of TABS) {
      await openTab(page, tab);
      await page.waitForTimeout(250);

      const m = await page.evaluate(() => {
        const vh = window.innerHeight;
        const vw = window.innerWidth;

        // The workspace pane is the LAST child of the shell's flex column: the
        // header, transport, any callout, the (optional) controls module and the
        // tab row all precede it, and the tab content is always last. Picking
        // "the deepest scroller" instead would sometimes measure the controls
        // module, whose 26vh cap is not the workspace's height.
        const column = document.querySelector("#root")?.firstElementChild?.firstElementChild;
        const pane = column ? (column.lastElementChild as HTMLElement) : null;
        const paneH = pane ? pane.clientHeight : vh;
        const contentH = pane ? pane.scrollHeight : 0;

        // Controls that are off-screen AND have no scrollable ancestor: with
        // body{overflow:hidden} these are unreachable by any gesture.
        const reachable = (el: Element): boolean => {
          let node = el.parentElement;
          while (node && node !== document.body) {
            const s = getComputedStyle(node);
            if (/auto|scroll/.test(s.overflowY) && node.scrollHeight > node.clientHeight + 1) return true;
            if (/auto|scroll/.test(s.overflowX) && node.scrollWidth > node.clientWidth + 1) return true;
            node = node.parentElement;
          }
          return false;
        };

        const unreachable: string[] = [];
        for (const el of document.querySelectorAll(
          "button, a, input, select, textarea, [role=slider], [role=button], [role=tab]",
        )) {
          const r = el.getBoundingClientRect();
          if (r.width === 0 && r.height === 0) continue;
          const s = getComputedStyle(el);
          if (s.visibility === "hidden" || s.display === "none") continue;
          const off = r.bottom <= 0 || r.top >= vh || r.right <= 0 || r.left >= vw;
          if (off && !reachable(el)) {
            const label = el.getAttribute("aria-label") || (el.textContent ?? "").trim().slice(0, 30);
            unreachable.push(label || el.tagName.toLowerCase());
          }
        }

        return { paneH, contentH, unreachable };
      });

      rows.push(`${tab}: pane=${m.paneH}px content=${m.contentH}px unreachable=${m.unreachable.length}`);
      expect
        .soft(m.paneH, `${tab}: the workspace pane is only ${m.paneH}px tall (min ${MIN_PANE_H}).`)
        .toBeGreaterThanOrEqual(MIN_PANE_H);
      expect
        .soft(m.unreachable, `${tab}: controls off-screen with no way to scroll to them`)
        .toEqual([]);
    }

    // One line per tab so a failure says which screen is broken, not just "layout".
    console.log("layout:\n  " + rows.join("\n  "));
  });
});
