import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { describe, expect, it } from "vitest";

/**
 * index.css applies one `:focus-visible` outline for every focusable element,
 * precisely because most controls here are bespoke rather than shared
 * primitives. A control that sets Tailwind's `outline-none` opts out of that
 * rule; unless it also draws its own focus treatment (`focus:ring-…`), keyboard
 * users get no visible focus at all.
 *
 * `ui.test.tsx` guards the shared Button/Select primitives. This guards the
 * components that hand-roll their own <select>/<input>, which is where the
 * exclusions actually crept in.
 */
describe("focus visibility", () => {
  it("every component that suppresses the default outline draws its own focus ring", () => {
    const dir = resolve(process.cwd(), "src/components");
    const offenders: string[] = [];

    for (const file of readdirSync(dir)) {
      if (!file.endsWith(".tsx") || file.includes(".test.")) continue;

      const source = readFileSync(join(dir, file), "utf8");

      // className="..." and className={`...`}
      for (const match of source.matchAll(/className=(?:"([^"]*)"|\{`([^`]*)`\})/g)) {
        const classes = match[1] ?? match[2] ?? "";
        if (/\boutline-none\b/.test(classes) && !/\bfocus:/.test(classes)) {
          offenders.push(`${file}: ${classes.trim()}`);
        }
      }
    }

    expect(offenders).toEqual([]);
  });

  it("index.css does not opt any element out of the focus ring", () => {
    // A CSS `outline: none` on an element-type selector (e.g. input[type=range])
    // outranks the global :focus-visible rule, so the JSX-only scan above cannot
    // see it. This is exactly how the range-slider focus bug shipped.
    const css = readFileSync(resolve(process.cwd(), "src/index.css"), "utf8");

    expect(css).not.toMatch(/outline:\s*(none|0)\b/);
  });
});
