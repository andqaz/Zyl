# ZYL developer reference for SDK 1.9.0

Product versions and wire versions are independent. The default stream remains snapshot 12. Solid64 writes byte 13 at offset 5 and permits codec 6. A reader must reject unknown versions before writing output.

## Solid64

A group contains up to 64 consecutive 1 MiB frames. At each group boundary clear history. Codec 6 stores compressed literals, then 12-byte records, a literal codec byte (0–3) and a little-endian uint16 count. Each record holds three little-endian uint32 values for destination offset, source offset from the start of decoded group data, and byte count. Copies require at least 64 bytes, a fully decoded source and ordered non-overlapping destinations. Decode exactly the remaining literal length and interleave the spans. Codec 4 is prohibited in this version. Verify the index and frame checksums before accepting output.

## Plain snapshot

All fixed-width numbers use little-endian order. Offsets are in bytes. A plain snapshot starts with the eight bytes `5a 59 4c 1a 00 0c 0d 0a`. Independent logical frames contain up to 1 MiB. A frame header consists of uint32 decoded length, uint32 stored length and a one-byte codec, followed by the stored payload. A nine-byte zero header ends the frame sequence.

| Codec | Representation |
|---:|---|
| 0 | Raw bytes, lengths equal |
| 1 | Zstandard |
| 2 | LZ4 block |
| 3 | Split text and binary regions |
| 4 | References to an anchor frame plus literals |
| 5 | Dense variant byte followed by transformed data |

For codec 5, variants 0 and 1 use bounded Brotli, with optional metadata differencing. Variant 2 uses a uint16 group count and eight-byte descriptors (uint32 start, uint16 width with a variable-body flag, uint16 row count) before Zstandard data. Each column stores successive differences modulo 256. Decode the exact frame size before parsing records. See the corresponding Rust decoder in the desktop source tree.

The logical stream contains file (1), directory (2), symlink (4), hard link (5), FIFO (6), socket (7), block device (8), character device (9) and hard-link primary (10) records. Single-byte up (3) and end (0) delimit the tree. A regular record header holds kind, uint64 size, signed Unix seconds, uint16 permissions, uint16 component byte length and uint32 nanoseconds. Component bytes and record-specific metadata follow. Sparse files encode extents, not the contents of holes. See the corresponding Rust decoder in the desktop source tree.

The frame index stores original headers and SHA-256 payload digests. Paths are prefix-compressed in pages of 64 entries with logical offsets. A leading zero uint32 before the ordinary index header marks dense paths, followed by uint32 uncompressed path length. Each path chunk has a raw and stored uint32 length and uses Zstandard if shorter. The final 72 bytes contain uint64 physical index length, SHA-256 of the index including its length, then SHA-256 of the entire preceding archive. These checks detect damage, not the identity of the publisher.

## Wrappers

Encrypted archives start with `5a 59 4c 1a 45 01 0d 0a`. The engine handles Argon2id key derivation and authenticated AES-GCM chunks around the inner archive. Use the supplied reader rather than guessing sizes from untrusted data. Recovery is a separate .rec stream. Volumes split the physical archive into numbered parts. Reassemble logically before decoding. Missing volumes and password failures are not interchangeable.

## Local engine protocol

Launch zyl-sdk-rs without arguments. Send one UTF-8 JSON object (maximum 8 MiB) to stdin, close stdin, and drain stdout and stderr concurrently. Each call uses a fresh process. Exit 0 means success. Nonzero means discard stdout and read the error category before the first colon on stderr. Avoid logging paths and passwords.

```json
{"operation":"create","archive":"out.zyl","source":"project","options":{"level":5,"verify":true}}
```

| operation | Additional request fields | Successful stdout |
|---|---|---|
| create | source, options with level, dense, solid, solid64, binary, verify, volumeBytes, recovery, resume | empty |
| verify | none | empty |
| list | none | JSON array of entries |
| read | member, offset, length | raw bytes |
| extract | target, optional names array | empty |
| edit | target, changes array | empty |
| protect | target, parity | empty |
| repair | target | empty |
| convert | target, options.level | empty |
| classic | target | empty |

All requests require archive and can supply password. Fail closed on unknown fields. Numeric values must be integers. Entries have path, size, directory, modified, encrypted and optional special. Use UTF-8 for text. Offsets and lengths must be nonnegative. Treat this interface as a trusted local file API, never as a network endpoint.
