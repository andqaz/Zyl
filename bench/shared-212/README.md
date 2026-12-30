# Zyl 2.1.2 benchmark results

We timed ZIP and 7z creation and extraction on **2,000 files in 40 folders** (130,841,926 bytes). Zyl 2.1.2 recorded the shortest median time in **12 of 12 comparisons** on this synthetic workload.

Times in milliseconds include startup and file I/O. Lower is better. Windows and macOS show medians of three timed runs, Ubuntu nine. Each tool extracted the same reference archive for each format.

### ZIP

| System | Operation | Zyl 2.1.2 | 7-Zip 26.06 | Platform tool | Time relative to Zyl¹ |
|---|---|---:|---:|---:|---:|
| Windows | Extract | **539.423** | 1,462.717 | Windows tar · 836.450 | 1.55× |
| Windows | Create | **68.719** | 194.417 | Windows tar · 970.555 | 14.12× |
| macOS | Extract | **118.041** | 257.924 | ditto · 527.275 | 4.47× |
| macOS | Create | **48.257** | 293.406 | ditto · 786.436 | 16.30× |
| Ubuntu | Extract | **18.414** | 117.123 | Info-ZIP · 314.074 | 17.06× |
| Ubuntu | Create | **56.867** | 592.915 | Info-ZIP · 812.140 | 14.28× |

### 7z

| System | Operation | Zyl 2.1.2 | 7-Zip 26.06 | Time relative to Zyl¹ |
|---|---|---:|---:|---:|
| Windows | Extract | **547.955** | 1,002.868 | 1.83× |
| Windows | Create | **304.037** | 1,107.814 | 3.64× |
| macOS | Extract | **124.896** | 265.785 | 2.13× |
| macOS | Create | **116.557** | 2,044.840 | 17.54× |
| Ubuntu | Extract | **122.363** | 214.514 | 1.75× |
| Ubuntu | Create | **133.826** | 1,894.769 | 14.16× |

¹ Platform tool time divided by Zyl time for ZIP, 7-Zip time divided by Zyl time for 7z. Values above 1 favor Zyl. These synthetic results depend on the data and hardware.

## Sizes of the created archives in bytes

| System | Format | Zyl | 7-Zip | Platform tool |
|---|---|---:|---:|---:|
| Windows | ZIP | 33,793,653 | 33,807,206 | 33,886,977 |
| Windows | 7z | 33,278,399 | 33,157,317 | — |
| macOS | ZIP | 33,793,653 | 33,807,206 | 33,821,561 |
| macOS | 7z | 33,279,465 | 33,159,745 | — |
| Ubuntu | ZIP | 33,793,653 | 33,807,206 | 33,832,956 |
| Ubuntu | 7z | 33,279,491 | 33,159,757 | — |

Zyl and 7-Zip used level 5 with their default grouping settings (Zyl non-solid, 7-Zip solid). The measurements compare elapsed time at these settings. Output sizes differ.

## Method

The [generator](../release_190.py) uses seed 190. Every fourth file contains pseudo-random data. Other files repeat a file-specific 64-byte pattern. The same two reference archives were copied to each machine. The ZIP uses Python Deflate level 6. The 7z uses 7-Zip 26.06 level 5.

The [runner](run.py) takes the packaged Zyl CLI and 7-Zip executable as arguments. Run from a temporary build directory containing shared.zip and shared.7z. Tool order rotated. Each four-run series excluded the first run. Ubuntu used three series on the same VM. SHA-256 and relative paths were checked for every extraction and for each warm-up archive via 7-Zip outside the timer. [Raw data](runs.json) includes the warm-ups (trial 0), elapsed milliseconds, peak working set or RSS in bytes, output sizes and hashes.

- Windows 11 x64, Core Ultra 9 285K, internal NTFS SSD. Unpackaged Zyl 2.1.2 CLI with its DLL, Windows tar 3.8.9, all launched with DETACHED_PROCESS.
- macOS 27.3.1, Apple M1 Pro, native arm64 CLI from Zyl.app and ditto.
- Ubuntu 26.04.1 LTS under VMware, 8 vCPUs, packaged amd64 CLI and Info-ZIP zip/unzip. Results are specific to this VM. The previous 2.0.3 comparison used File Roller with GUI startup, so its Ubuntu platform column is not directly comparable.

## Reference archive hashes

- shared.zip, 33,728,521 bytes, SHA-256 `48a1d65a8e516b869358ef8a6b6cc228680eccfb58d627b7d9146aedbc8024ef`

- shared.7z, 33,158,341 bytes, SHA-256 `e573b858f3eb8c8b0f0be34b371e840d75bfc75e6a9baa70ed5323a05dfdacd6`
