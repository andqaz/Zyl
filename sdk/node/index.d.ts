// TypeScript surface of the Node.js SDK. All offsets and sizes are bytes.
import type { Buffer } from "node:buffer";
/** Leave level unset for 5. Dense requires compression. */
export interface CreateOptions {
  level?: number;
  dense?: boolean;
  /** Snapshot 12 with a single reference block per eight frames. */
  solid?: boolean;
  /** Snapshot 13 with a 64 MiB dictionary. Requires the new Rust engine. */
  solid64?: boolean;
  /** Enable executable filters with solid or solid64 and level 9. */
  binary?: boolean;
  verify?: boolean;
  volumeBytes?: number;
  recovery?: boolean;
  resume?: boolean;
}
/** Paths use / separators. Modified is an RFC 3339 string. */
export interface Entry {
  path: string;
  size: number;
  directory: boolean;
  modified: string;
  encrypted: boolean;
  special?: string;
}
/** Target denotes a member for rename/copy or an absolute input for add/replace/merge. */
export interface Change {
  op:
    | "rename"
    | "copy"
    | "delete"
    | "file"
    | "folder"
    | "add"
    | "replace"
    | "merge";
  name: string;
  target?: string;
}
/** Archive errors are distinct from failures to launch the executable. */
export class ArchiveError extends Error {
  readonly code: string;
}
/** One local archive. Promise methods reject on failure; Sync methods throw. */
export class Archive {
  constructor(archive: string, config: { engine: string; password?: string });
  /** Create a new archive outside source. Level 0 stores data. Volume sizes are bytes. Rejects on archive or I/O failure. */
  create(source: string, options?: CreateOptions): Promise<void>;
  /** Create a new archive outside source. Level 0 stores data. Volume sizes are bytes. Blocks until complete. */
  createSync(source: string, options?: CreateOptions): void;
  /** Verify the full stream and index. Throws on corruption or authentication failure. Rejects on archive or I/O failure. */
  verify(): Promise<void>;
  /** Verify the full stream and index. Throws on corruption or authentication failure. Blocks until complete. */
  verifySync(): void;
  /** Return verified entries in archive order. This materializes the entire catalog. Rejects on archive or I/O failure. */
  list(): Promise<Entry[]>;
  /** Return verified entries in archive order. This materializes the entire catalog. Blocks until complete. */
  listSync(): Entry[];
  /** Read exactly length bytes from offset, up to 64 MiB. Other frames are not verified. Rejects on archive or I/O failure. */
  readRange(member: string, offset: number, length: number): Promise<Buffer>;
  /** Read exactly length bytes from offset, up to 64 MiB. Other frames are not verified. Blocks until complete. */
  readRangeSync(member: string, offset: number, length: number): Buffer;
  /** Extract into a new directory. Empty selection means all. Folder selection includes descendants. Rejects on archive or I/O failure. */
  extract(target: string, names?: readonly string[]): Promise<void>;
  /** Extract into a new directory. Empty selection means all. Folder selection includes descendants. Blocks until complete. */
  extractSync(target: string, names?: readonly string[]): void;
  /** Generate a .rec sidecar after verification. Use 1 to 4 parity stripes per group. Rejects on archive or I/O failure. */
  protect(target: string, parity?: number): Promise<void>;
  /** Generate a .rec sidecar after verification. Use 1 to 4 parity stripes per group. Blocks until complete. */
  protectSync(target: string, parity?: number): void;
  /** Recover into a new archive using the adjacent .rec file. Fails if damage exceeds parity. Rejects on archive or I/O failure. */
  repair(target: string): Promise<void>;
  /** Recover into a new archive using the adjacent .rec file. Fails if damage exceeds parity. Blocks until complete. */
  repairSync(target: string): void;
  /** Apply ordered changes to a new single-volume archive. Local add and replace paths must be absolute. Rejects on archive or I/O failure. */
  edit(target: string, changes: readonly Change[]): Promise<void>;
  /** Apply ordered changes to a new single-volume archive. Local add and replace paths must be absolute. Blocks until complete. */
  editSync(target: string, changes: readonly Change[]): void;
  /** Write a new verified archive using the same password. Rejects on failure. */
  convert(target: string, level?: number): Promise<void>;
  /** Convert synchronously. Throws on failure or existing output. */
  convertSync(target: string, level?: number): void;
  /** Export an unencrypted single snapshot to a new file for older ZYL snapshot readers. Rejects on archive or I/O failure. */
  classic(target: string): Promise<void>;
  /** Export an unencrypted single snapshot to a new file for older ZYL snapshot readers. Blocks until complete. */
  classicSync(target: string): void;
}
