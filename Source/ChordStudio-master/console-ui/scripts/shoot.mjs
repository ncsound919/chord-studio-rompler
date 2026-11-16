// Screenshot preview panels: node scripts/shoot.mjs <outDir> <id[:only-keys]> ...
import { chromium } from "playwright";
const [out, ...ids] = process.argv.slice(2);
const browser = await chromium.launch({ executablePath: process.env.PW_CHROMIUM });
const page = await browser.newPage({ viewport: { width: 1480, height: 960 }, deviceScaleFactor: 1 });
const errors = [];
page.on("pageerror", (e) => errors.push(String(e)));
page.on("console", (m) => { if (m.type() === "error") errors.push(m.text()); });
for (const spec of ids) {
  const [id, only] = spec.split(":");
  const url = `http://localhost:5188/?p=${id}${only ? `&only=${only}` : ""}`;
  await page.goto(url, { waitUntil: "networkidle" });
  await page.waitForTimeout(900);
  const el = await page.$("#root");
  const name = `${out}/${id.replace(/[&=]/g, "-")}${only ? "-subset" : ""}.png`;
  await el.screenshot({ path: name });
  console.log("shot", name);
}
if (errors.length) { console.error("PAGE ERRORS:\n" + errors.join("\n")); process.exitCode = 1; }
await browser.close();
