// Экспортирует векторные значки в PNG и многоразмерные ICO через локальный Edge.
// Для повторной генерации нужен playwright-core. Самому приложению Node не требуется.
const { chromium } = require("playwright-core");
const fs = require("node:fs");
const path = require("node:path");
const { icon, groups } = require("./format-art.cjs");
const assets = path.resolve(__dirname, "../Zyl.Desktop/Assets");
const catalog = fs.readFileSync(
  path.resolve(__dirname, "../../shared/formats.inc"),
  "utf8",
);
const names = new Map(
  [...catalog.matchAll(/ZYL_FORMAT\("([^"]+)", "([^"]+)"/g)].map((m) => [
    m[1].toUpperCase(),
    m[2],
  ]),
);
names.set("SFX", "Sfx");
// Промежуточные размеры Проводника при масштабе 125–200 % рисуем из SVG.
const sizes = [16, 20, 24, 32, 40, 48, 64, 80, 96, 120, 128, 144, 160, 192, 256];
/// Упаковывает кадры PNG в таблицу ICONDIR. Размер 256 кодируется нулём.
function ico(images, targets) {
  const head = Buffer.alloc(6 + 16 * images.length);
  head.writeUInt16LE(1, 2);
  head.writeUInt16LE(images.length, 4);
  let offset = head.length;
  images.forEach((png, i) => {
    const pos = 6 + 16 * i;
    head[pos] = head[pos + 1] = targets[i] % 256;
    head.writeUInt16LE(1, pos + 4);
    head.writeUInt16LE(32, pos + 6);
    head.writeUInt32LE(png.length, pos + 8);
    head.writeUInt32LE(offset, pos + 12);
    offset += png.length;
  });
  return Buffer.concat([head, ...images]);
}
(async () => {
  const browser = await chromium.launch({ channel: "msedge" });
  try {
    const page = await browser.newPage({ offline: true });
    for (const [i, [label, palette]] of groups.flat().entries()) {
      const name = names.get(label);
      if (!name) throw Error(label);
      const frames = [];
      // Не увеличиваем автономный распаковщик дополнительными кадрами.
      const targets = label === "SFX" ? [16, 20, 24, 32, 40, 48, 64, 96, 128, 256] : sizes;
      for (const size of targets) {
        const optical =
          size <= 20 ? 16 : size <= 40 ? 32 : size <= 64 ? 64 : 128;
        const svg = icon(label, palette, i, optical).replace(
          "<svg ",
          `<svg width="${size}" height="${size}" `,
        );
        const data = await page.evaluate(
          async ({ svg, size }) => {
            const image = new Image();
            image.src =
              "data:image/svg+xml;charset=utf-8," + encodeURIComponent(svg);
            await image.decode();
            const canvas = document.createElement("canvas");
            canvas.width = canvas.height = size;
            canvas.getContext("2d").drawImage(image, 0, 0);
            return canvas.toDataURL().split(",")[1];
          },
          { svg, size },
        );
        const png = Buffer.from(data, "base64");
        frames.push(png);
        if (size === 256)
          fs.writeFileSync(path.join(assets, name + ".png"), png);
      }
      fs.writeFileSync(path.join(assets, name + ".ico"), ico(frames, targets));
    }
  } finally {
    await browser.close();
  }
})();
