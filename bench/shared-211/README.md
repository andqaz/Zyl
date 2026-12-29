# Zyl 2.1.1 benchmark results

We timed ZIP and 7z creation and extraction on **2,000 files in 40 folders** (130,841,926 bytes). Zyl 2.1.1 recorded the shortest median time in **12 of 12 comparisons** on this synthetic workload.

Times in milliseconds include startup and file I/O. Lower is better. Windows and macOS show medians of three timed runs, Ubuntu nine. Each tool extracted the same reference archive for each format.

### ZIP

| System | Operation | Zyl 2.1.1 | 7-Zip 26.06 | Platform tool | Time relative to Zyl¹ |
|---|---|---:|---:|---:|---:|
| Windows | Extract | **549.654** | 1,125.963 | Windows tar · 811.321 | 1.48× |
| Windows | Create | **80.345** | 187.017 | Windows tar · 938.790 | 11.68× |
| macOS | Extract | **115.494** | 258.222 | ditto · 529.433 | 4.58× |
| macOS | Create | **47.137** | 286.495 | ditto · 772.675 | 16.39× |
| Ubuntu | Extract | **19.627** | 116.522 | Info-ZIP · 315.147 | 16.06× |
| Ubuntu | Create | **58.258** | 549.537 | Info-ZIP · 773.715 | 13.28× |

### 7z

| System | Operation | Zyl 2.1.1 | 7-Zip 26.06 | Time relative to Zyl¹ |
|---|---|---:|---:|---:|
| Windows | Extract | **611.463** | 1,120.105 | 1.83× |
| Windows | Create | **700.415** | 1,230.014 | 1.76× |
| macOS | Extract | **121.993** | 263.848 | 2.16× |
| macOS | Create | **467.880** | 2,025.663 | 4.33× |
| Ubuntu | Extract | **114.612** | 209.579 | 1.83× |
| Ubuntu | Create | **658.876** | 1,822.762 | 2.77× |

¹ Platform tool time divided by Zyl time for ZIP, 7-Zip time divided by Zyl time for 7z. Values above 1 favor Zyl. These synthetic results depend on the data and hardware.

## Sizes of the created archives in bytes

| System | Format | Zyl | 7-Zip | Platform tool |
|---|---|---:|---:|---:|
| Windows | ZIP | 33,793,653 | 33,807,206 | 33,886,977 |
| Windows | 7z | 33,277,500 | 33,156,350 | — |
| macOS | ZIP | 33,793,653 | 33,807,206 | 33,821,561 |
| macOS | 7z | 33,279,459 | 33,158,492 | — |
| Ubuntu | ZIP | 33,793,653 | 33,807,206 | 33,832,956 |
| Ubuntu | 7z | 33,279,482 | 33,158,476 | — |

Zyl and 7-Zip used level 5 with their default grouping settings (Zyl non-solid, 7-Zip solid). The measurements compare elapsed time at these settings. Output sizes differ.

## Method

The [generator](../release_190.py) uses seed 190. Every fourth file contains pseudo-random data. Other files repeat a file-specific 64-byte pattern. The same two reference archives were copied to each machine. The ZIP uses Python Deflate level 6. The 7z uses 7-Zip 26.06 level 5.

The [runner](run.py) takes the packaged Zyl CLI and 7-Zip executable as arguments. Run from a temporary build directory containing shared.zip and shared.7z. Tool order rotated. Each four-run series excluded the first run. Ubuntu used three series on the same VM, excluding a separate pilot during concurrent Windows compilation. SHA-256 and relative paths were checked for every extraction and for each warm-up archive via 7-Zip outside the timer. [Raw data](runs.json) includes the warm-ups (trial 0), elapsed milliseconds, peak working set or RSS in bytes, output sizes and hashes.

- Windows 11 x64, Core Ultra 9 285K, internal NTFS SSD. Unpackaged Zyl 2.1.1 CLI with its DLL, Windows tar 3.8.9, all launched with DETACHED_PROCESS.
- macOS 27.3.1, Apple M1 Pro, native arm64 CLI from Zyl.app and ditto.
- Ubuntu 26.04.1 LTS under VMware, 8 vCPUs, packaged amd64 CLI and Info-ZIP zip/unzip. Results are specific to this VM. The previous 2.0.3 comparison used File Roller with GUI startup, so its Ubuntu platform column is not directly comparable.

## Reference archive hashes

- shared.zip, 33,728,521 bytes, SHA-256 `48a1d65a8e516b869358ef8a6b6cc228680eccfb58d627b7d9146aedbc8024ef`

- shared.7z, 33,158,341 bytes, SHA-256 `e573b858f3eb8c8b0f0be34b371e840d75bfc75e6a9baa70ed5323a05dfdacd6`
