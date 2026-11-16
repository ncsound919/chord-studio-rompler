// Screenshots of every panel as its plugin maps it (overlay-fx: real host maps),
// with real fonts. node scripts/shoot-host.mjs <outDir> [base-url]
import { chromium } from "playwright";
import { hostKeys } from "./host-maps.mjs";
const [out, base = "http://localhost:5188"] = process.argv.slice(2);
const d = hostKeys("overlay_delay").join(","), l = hostKeys("overlay_retro_color").join(","), m = hostKeys("overlay_modulator").join(","), ms = hostKeys("overlay_master").join(",");
const shots = {
  "delay-host": `?p=delay&only=${d}&live=1`, "delay-rhythm-host": `?p=delay&only=${d}&set=topology:1,rhythmTaps:0.4286,feedback:0.5`,
  "lofi-host": `?p=lofi&only=${l}&live=1`, reverb: "?p=reverb", vibebox: "?p=vibebox", "master-host": `?p=master&only=${ms}&live=1&refs=1`, "master-max": `?p=master&only=${ms}&live=1&module=max`, strip: "?p=strip",
  "modulator-host": `?p=modulator&only=${m}&live=1`, "modulator-classic": `?p=modulator&only=${m}&page=classic`, "sampler-chop": "?p=sampler&mode=chop",
};
const b = await chromium.launch({ executablePath: process.env.PW_CHROMIUM });
const page = await b.newPage({ viewport: { width: 1480, height: 960 } });
for (const [name, q] of Object.entries(shots)) {
  await page.goto(base + "/" + q, { waitUntil: "networkidle" });
  await page.evaluate(() => document.fonts.ready); await page.waitForTimeout(900);
  const ok = await page.evaluate(() => document.fonts.check('12px "Share Tech Mono"') && document.fonts.check('12px "Archivo Variable"'));
  if (!ok) { console.error(`fonts not loaded for ${name}`); process.exitCode = 1; }
  await (await page.$("#root")).screenshot({ path: `${out}/${name}.png` });
  console.log("shot", name);
}
await b.close();
