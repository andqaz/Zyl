# Zyl 2.0.0 desktop benchmarks

Each row reports wall-clock seconds including process startup and file I/O. Lower is better. Each workload contains 2,000 files. SHA-256 comparisons of the extracted trees and cleanup ran outside the timed regions. These are local measurements on synthetic mixed data. Results can change with the data, machine, cache state and storage.

| System and format | Program | Create (s) | Extract (s) | Bytes |
|---|---|---:|---:|---:|
| Windows ZIP | Zyl | 0.09095 | 0.53480 | 33,560,736 |
| Windows ZIP | 7-Zip 26.06 | 0.22540 | 1.40420 | 33,575,517 |
| Windows ZIP | Windows tar | 0.97690 | 0.93340 | 33,654,385 |
| Windows ZYL | Zyl | 0.25921 | 0.72106 | 33,386,193 |
| Windows 7z | 7-Zip 26.06 | 1.25542 | 1.00459 | 33,156,363 |
| macOS ZIP | Zyl | 0.08239 | 0.12889 | 33,793,287 |
| macOS ZIP | ditto | 0.83086 | 0.55331 | 33,821,561 |
| Linux ZYL | Zyl | 0.21802 | 0.11802 | 33,249,726 |
| Linux 7z | 7-Zip 26.00 | 1.87166 | 0.21546 | 33,159,262 |

Zyl had the lowest median times in each series. Solid 7z produced the smaller archive on both Windows and Linux in the cross-format comparison. The two ZIP datasets use different generators. Compare within a series only.

## Reproduction

- Windows 11 x64 build 26300, Intel Core Ultra 9 285K, 24 logical processors, system SSD. The [ZIP series](windows-zip.json) uses the [seed 160 generator](../release_160.py), CLI defaults, one warm-up and six timed runs in rotating order. Raw times are milliseconds. All three tools extract one common reference ZIP.
- [Windows ZYL](windows-zyl.json) and [Ubuntu 26.04.1 x64](linux-zyl.json) use the [seed 190 generator](../release_190.py), level 5 ZYL versus solid LZMA2 level 5, three alternating runs, each tool extracting its own output. Ubuntu ran under VMware with two virtual CPUs.
- [MacBook Pro M1 Pro, macOS 27.3](macos-zip.json) uses the same seed 190 procedure with ZIP and the system ditto utility. Native-series raw times are seconds. The Mac CLI came from the release DMG and the Linux CLI from the DEB.

The Windows ZIP workflow checks each created ZIP independently before it measures extraction. No synthetic time estimates or throughput projections are included.
