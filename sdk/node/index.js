// Node.js bindings for ZYL. A fresh child and separate pipes isolate each
// operation. No user path is evaluated by a shell or used as a command.
import { spawn, spawnSync } from "node:child_process";
import { resolve } from "node:path";

const maxOutput = 128 * 1024 * 1024;

/** SDK error. Use code for branching; OS details in message may be localized. */
export class ArchiveError extends Error {
  constructor(message) {
    super(message);
    this.name = "ArchiveError";
    this.code = message.split(":", 1)[0];
  }
}

function decode(operation, status, stdout, stderr) {
  if (status !== 0)
    throw new ArchiveError(
      stderr.toString("utf8").trim() || "engine: process failed",
    );
  if (operation === "list") return JSON.parse(stdout.toString("utf8"));
  if (operation === "read") return stdout;
}

/** Bind a path and an explicit trusted SDK executable. Avoid logging the
 * options object. The caller must keep input files stable until completion. */
export class Archive {
  #engine;
  #archive;
  #password;
  constructor(archive, { engine, password }) {
    if (!engine) throw new TypeError("engine must be a trusted path");
    this.#engine = resolve(engine);
    this.#archive = archive;
    this.#password = password;
  }
  #request(operation, args) {
    return JSON.stringify(
      { operation, archive: this.#archive, password: this.#password, ...args },
      (_, v) => {
        if (typeof v === "number" && !Number.isSafeInteger(v))
          throw new RangeError("Expected a safe integer");
        return v;
      },
    );
  }
  #sync(op, args) {
    const result = spawnSync(this.#engine, [], {
      input: this.#request(op, args),
      windowsHide: true,
      maxBuffer: maxOutput,
    });
    if (result.error) throw result.error;
    return decode(op, result.status, result.stdout, result.stderr);
  }
  async #run(op, args) {
    const input = this.#request(op, args);
    return new Promise((ok, fail) => {
      const proc = spawn(this.#engine, [], { windowsHide: true });
      const stdout = [],
        stderr = [];
      let length = 0;
      proc.on("error", fail);
      proc.stdin.on("error", fail);
      // Keep draining every pipe, including after the memory limit is reached.
      // Killing a writer mid-publication could leave partial output.
      for (const [stream, buffer] of [
        [proc.stdout, stdout],
        [proc.stderr, stderr],
      ]) {
        stream.on("error", fail);
        stream.on("data", (chunk) => {
          length += chunk.length;
          if (length <= maxOutput) buffer.push(chunk);
        });
      }
      proc.on("close", (status) => {
        if (length > maxOutput)
          return fail(new ArchiveError("limit: response exceeds 128 MiB"));
        try {
          ok(decode(op, status, Buffer.concat(stdout), Buffer.concat(stderr)));
        } catch (e) {
          fail(e);
        }
      });
      proc.stdin.end(input);
    });
  }
  /** Create a new archive outside source. Level 0 stores data. Volume sizes are bytes. Rejects on archive or I/O failure. */
  create(source, options = {}) {
    return this.#run("create", {
      source,
      options: { level: 5, verify: true, ...options },
    });
  }
  /** Create a new archive outside source. Level 0 stores data. Volume sizes are bytes. Blocks until complete. */
  createSync(source, options = {}) {
    return this.#sync("create", {
      source,
      options: { level: 5, verify: true, ...options },
    });
  }
  /** Verify the full stream and index. Throws on corruption or authentication failure. Rejects on archive or I/O failure. */
  verify() {
    return this.#run("verify", {});
  }
  /** Verify the full stream and index. Throws on corruption or authentication failure. Blocks until complete. */
  verifySync() {
    return this.#sync("verify", {});
  }
  /** Return verified entries in archive order. This materializes the entire catalog. Rejects on archive or I/O failure. */
  list() {
    return this.#run("list", {});
  }
  /** Return verified entries in archive order. This materializes the entire catalog. Blocks until complete. */
  listSync() {
    return this.#sync("list", {});
  }
  /** Read exactly length bytes from offset, up to 64 MiB. Other frames are not verified. Rejects on archive or I/O failure. */
  readRange(member, offset, length) {
    return this.#run("read", { member, offset, length });
  }
  /** Read exactly length bytes from offset, up to 64 MiB. Other frames are not verified. Blocks until complete. */
  readRangeSync(member, offset, length) {
    return this.#sync("read", { member, offset, length });
  }
  /** Extract into a new directory. Empty selection means all. Folder selection includes descendants. Rejects on archive or I/O failure. */
  extract(target, names = []) {
    return this.#run("extract", { target, names });
  }
  /** Extract into a new directory. Empty selection means all. Folder selection includes descendants. Blocks until complete. */
  extractSync(target, names = []) {
    return this.#sync("extract", { target, names });
  }
  /** Generate a .rec sidecar after verification. Use 1 to 4 parity stripes per group. Rejects on archive or I/O failure. */
  protect(target, parity = 2) {
    return this.#run("protect", { target, parity });
  }
  /** Generate a .rec sidecar after verification. Use 1 to 4 parity stripes per group. Blocks until complete. */
  protectSync(target, parity = 2) {
    return this.#sync("protect", { target, parity });
  }
  /** Recover into a new archive using the adjacent .rec file. Fails if damage exceeds parity. Rejects on archive or I/O failure. */
  repair(target) {
    return this.#run("repair", { target });
  }
  /** Recover into a new archive using the adjacent .rec file. Fails if damage exceeds parity. Blocks until complete. */
  repairSync(target) {
    return this.#sync("repair", { target });
  }
  /** Apply ordered changes to a new single-volume archive. Local add and replace paths must be absolute. Rejects on archive or I/O failure. */
  edit(target, changes) {
    return this.#run("edit", { target, changes });
  }
  /** Apply ordered changes to a new single-volume archive. Local add and replace paths must be absolute. Blocks until complete. */
  editSync(target, changes) {
    return this.#sync("edit", { target, changes });
  }
  /** Write and verify a new archive. Rejects if the output cannot keep the password. */
  convert(target, level = 5) {
    return this.#run("convert", { target, options: { level } });
  }
  /** Convert synchronously. Throws on failure or existing output. */
  convertSync(target, level = 5) {
    return this.#sync("convert", { target, options: { level } });
  }
  /** Export an unencrypted single snapshot to a new file for older ZYL snapshot readers. Rejects on archive or I/O failure. */
  classic(target) {
    return this.#run("classic", { target });
  }
  /** Export an unencrypted single snapshot to a new file for older ZYL snapshot readers. Blocks until complete. */
  classicSync(target) {
    return this.#sync("classic", { target });
  }
}
