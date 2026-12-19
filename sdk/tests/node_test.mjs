// Exercise Node promises, synchronous binary reads and non-destructive editing.
import { Archive } from "../node/index.js";
import assert from "node:assert/strict";
import { mkdtempSync, writeFileSync, rmSync } from "node:fs";
import { join } from "node:path";
import { tmpdir } from "node:os";
const root = mkdtempSync(join(tmpdir(), "zyl-node-"));
const config = { engine: process.argv[2] };
try {
  const source = join(root, "a.bin");
  writeFileSync(source, Buffer.from([0, 1, 255, 0]));
  const a = new Archive(source + ".zyl", config);
  const wide = new Archive(source + ".wide.zyl", config);
  await wide.create(source, { level: 9, solid64: true, binary: true });
  wide.verifySync();
  assert.deepEqual(wide.readRangeSync("a.bin", 1, 2), Buffer.from([1, 255]));
  a.createSync(source, { dense: true });
  await a.convert(join(root, "export.zip"));
  a.convertSync(join(root, "export.7z"));
  await Promise.all([a.verify(), a.verify()]);
  assert.deepEqual(await a.list(), a.listSync());
  assert.deepEqual(await a.readRange("a.bin", 1, 2), Buffer.from([1, 255]));
  const target = join(root, "edited.zyl");
  await a.edit(target, [{ op: "rename", name: "a.bin", target: "b.bin" }]);
  const b = new Archive(target, config);
  assert.deepEqual(b.readRangeSync("b.bin", 0, 4), Buffer.from([0, 1, 255, 0]));
  await b.extract(join(root, "out"));
  await assert.rejects(b.extract(join(root, "out")));
  await assert.rejects(b.readRange("b.bin", 0, 5));
  b.protectSync(target + ".rec");
} finally {
  rmSync(root, { recursive: true, force: true });
}
