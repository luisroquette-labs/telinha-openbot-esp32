// stdin: {"specs":[{style,shape,color,expression}], "size":N}
// stdout: raw RGBA, N*N*4 bytes per spec, in order.
// Renders with bloub's own browser build (web/dist/entry.js) in headless Chrome:
// plush (webp + blend modes) or flat.
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { dirname, join } from "node:path";
import puppeteer from "puppeteer-core";
import { PNG } from "pngjs";

const CHROME = process.env.CHROME_PATH ?? "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome";
const here = dirname(fileURLToPath(import.meta.url));
const { specs, size } = JSON.parse(readFileSync(0, "utf8"));

const browser = await puppeteer.launch({
  executablePath: CHROME,
  headless: true,
  args: ["--allow-file-access-from-files", "--disable-gpu", "--force-color-profile=srgb",
         ...(process.platform === "linux" ? ["--no-sandbox"] : [])], // service user on the server has no user namespaces
});
try {
  const page = await browser.newPage();
  await page.setViewport({ width: size, height: size, deviceScaleFactor: 1 });
  await page.goto("file://" + join(here, "web", "index.html"));
  await page.waitForFunction(() => typeof window.renderMascot === "function");
  for (const spec of specs) {
    await page.evaluate((p) => window.renderMascot(p), { ...spec, size });
    let png;
    for (let attempt = 0; attempt < 4; attempt++) { // a slow machine can capture before the art decodes
      png = PNG.sync.read(
        await page.screenshot({ omitBackground: true, clip: { x: 0, y: 0, width: size, height: size } }),
      );
      if (png.data.some((v, i) => i % 4 === 3 && v > 0)) break;
      await new Promise((r) => setTimeout(r, 250 * (attempt + 1)));
    }
    if (png.width !== size || png.height !== size) throw new Error(`got ${png.width}x${png.height}`);
    process.stdout.write(png.data);
  }
} finally {
  await browser.close();
}
