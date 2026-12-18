# ZYL 0.17 dense and 7z Solid on Windows

This comparison uses the full create-and-extract runs from the ZYL 0.17 development tests. It compares two different archive formats, both through the Zyl command-line interface. The public 1.8.1 downloads do not include this experimental format.

## What was measured

- Windows x64, Intel Core Ultra 9 285K, internal SSD, NTFS. Both profiles used the same PC with CPU affinity and GOMAXPROCS limited to 2 or 24 logical processors.
- 100,000 files in 100 folders, 102,235,925 bytes in total. File sizes ranged from 0 to 2,048 bytes. Every third file contained pseudorandom bytes. The others contained repeated text with a file-specific prefix. This workload favors formats that can group similar records.
- ZYL used dense mode at level 5. The 7-Zip 26.06 backend used 7z, LZMA2, solid mode and level 5. Equal level numbers do not imply identical compression settings.
- Each row represents one complete run, including CLI startup. The chart uses the archive size, peak memory and elapsed times from that same run. No median from a separate packing-only series is mixed in.
- Peak memory is the larger of the parent process peak working set and the sampled sum of working sets for the parent and its children. The sampler paused 25 ms between polls. Short peaks in child processes can be missed and shared pages may be counted more than once.
- File names, file count, total bytes and SHA-256 of file contents were verified after extraction. Verification and cleanup were outside the timed intervals. The check does not compare every filesystem attribute.

## Results

| CPU | Format | Archive bytes | Create (s) | Peak create (MiB) | Extract (s) | Peak extract (MiB) |
|---:|:---|---:|---:|---:|---:|---:|
| 24 | ZYL 0.17 | 35,501,645 | 1.5815 | 37.03 | 27.6577 | 24.36 |
| 24 | 7z Solid | 35,714,912 | 5.8010 | 436.08 | 28.9866 | 124.77 |
| 2 | ZYL 0.17 | 35,466,205 | 3.7984 | 27.75 | 26.3937 | 21.29 |
| 2 | 7z Solid | 35,714,912 | 5.9855 | 429.80 | 27.5548 | 117.63 |

On the 24-processor profile, ZYL took about 73% less time to create the archive and used about 92% less peak working memory. Extraction took about 5% less time. The size difference was only 213,267 bytes. Small differences can vary between runs, especially with filesystem metadata and caching. These measurements do not predict results for large videos or other workloads.

## Commands and verification

```text
zyl pack -level 5 -dense mixed result.zyl
zyl extract result.zyl restored-zyl
zyl pack -level 5 -solid mixed result.7z
zyl extract result.7z restored-7z
```

The input tree digest was computed by walking each directory in sorted order, hashing each relative path with forward slashes followed by a zero byte and, for files, the binary SHA-256 digest of its contents. All four restored trees matched.

| Artifact | SHA-256 |
|:---|:---|
| Input and restored trees | `9e0ec598382a80241063f4c654303b900420544c23d185654f61626adb3b6042` |
| ZYL, 24 CPUs | `dcbe5231e518988e61eb10d76b4225572b8a0a29ad72153aa8d1ed29b080dfa7` |
| ZYL, 2 CPUs | `4de0a4f7531892fb789cb24ff7ab75ab3099a21e64c04a946e34fd6c0cee8edd` |
| 7z, both profiles | `332d831ae2ddf68bcff035e2a3f8e93dae30e05a390a096994d69c44cf0674cc` |
