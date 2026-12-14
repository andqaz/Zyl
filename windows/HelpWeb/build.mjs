// Собирает автономные компоненты Fluent и значки для страниц file://.
// Выполняется после npm ci при обновлении интерфейса или версий пакетов.
import { build } from "esbuild";
import { readFile, writeFile } from "node:fs/promises";

const out = "../WinUIPrototype/Help";
const icons = {};
for (const id of [
  "book_open",
  "folder",
  "folder_zip",
  "arrow_download",
  "document_search",
  "lock_closed",
  "edit",
  "archive",
  "hard_drive",
  "shield_checkmark",
  "settings",
  "keyboard",
  "globe",
  "search",
  "arrow_right",
  "open",
  "desktop",
  "arrow_up",
]) {
  icons[id] = await readFile(
    `node_modules/@fluentui/svg-icons/icons/${id}_20_regular.svg`,
    "utf8",
  );
}
await build({
  entryPoints: ["fluent.js"],
  bundle: true,
  minify: true,
  format: "iife",
  outfile: out + "/fluent.min.js",
  define: { FLUENT_ICONS: JSON.stringify(icons) },
  banner: {
    js: "/* Автономная сборка Fluent UI для Zyl. Лицензии в NOTICE.txt. */",
  },
});
const read = (path) => readFile("node_modules/" + path, "utf8");
const mit = await read("@fluentui/tokens/LICENSE");
await writeFile(
  out + "/NOTICE.txt",
  [
    "Microsoft Fluent UI Web Components, Fluent UI System Icons, FAST Element, Focusgroup Polyfill",
    mit,
    "@swc/helpers",
    await read("@swc/helpers/LICENSE"),
    "tslib",
    await read("tslib/LICENSE.txt"),
  ].join("\n\n"),
);
