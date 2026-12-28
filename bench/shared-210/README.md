# Zyl 2.1.0 benchmark results

We timed ZIP and 7z creation and extraction on **2,000 files in 40 folders** (130,841,926 bytes). Zyl 2.1.0 had the lowest median time in **11 of 12 comparisons**. Creating a ZIP took **72 ms on Windows** and **50 ms on macOS**. On Ubuntu, 7-Zip created a 7z archive about 1% faster.

Times in milliseconds include startup and file I/O. Lower is better. Windows and macOS show medians of three runs. Ubuntu shows nine runs because the initial 7z creation times were close. All tools extracted identical copies of the same two archives.

### ZIP

| System | Operation | Zyl 2.1.0 | 7-Zip 26.06 | Platform tool | Time relative to Zyl¹ |
|---|---|---:|---:|---:|---:|
| Windows | Extract | **554.251** | 960.156 | Windows tar · 677.157 | 1.22× |
| Windows | Create | **72.192** | 178.133 | Windows tar · 863.722 | 11.96× |
| macOS | Extract | **123.539** | 264.618 | ditto · 534.349 | 4.33× |
| macOS | Create | **49.956** | 290.960 | ditto · 782.654 | 15.67× |
| Ubuntu | Extract | **68.167** | 305.197 | Info-ZIP · 470.965 | 6.91× |
| Ubuntu | Create | **96.397** | 1,519.092 | Info-ZIP · 1,018.672 | 10.57× |

### 7z

| System | Operation | Zyl 2.1.0 | 7-Zip 26.06 | Time relative to Zyl¹ |
|---|---|---:|---:|---:|
| Windows | Extract | **539.933** | 950.587 | 1.76× |
| Windows | Create | **729.436** | 1,161.798 | 1.59× |
| macOS | Extract | **124.266** | 270.247 | 2.17× |
| macOS | Create | **481.599** | 2,048.339 | 4.25× |
| Ubuntu | Extract | **225.286** | 457.409 | 2.03× |
| Ubuntu | Create | 1,966.556 | **1,947.721** | 0.99× |

¹ Platform tool time divided by Zyl time for ZIP, 7-Zip time divided by Zyl time for 7z. Values above 1 favor Zyl. These synthetic results depend on the data and hardware.

## Sizes of the created archives in bytes

| System | Format | Zyl | 7-Zip | Platform tool |
|---|---|---:|---:|---:|
| Windows | ZIP | 33,793,653 | 33,807,206 | 33,886,977 |
| Windows | 7z | 33,279,325 | 33,158,343 | — |
| macOS | ZIP | 33,793,653 | 33,807,206 | 33,821,561 |
| macOS | 7z | 33,279,462 | 33,158,381 | — |
| Ubuntu | ZIP | 33,793,653 | 33,807,206 | 33,832,956 |
| Ubuntu | 7z | 33,279,741 | 33,159,757 | — |

Zyl produced the smallest ZIP in this test. 7-Zip produced slightly smaller 7z files. Both used level 5 with their default grouping settings (Zyl non-solid, 7-Zip solid). The measurements compare elapsed time at these settings, not speed at an identical output size.

## Method

The [generator](../release_190.py) uses seed 190. Every fourth file contains pseudo-random data. Other files repeat a file-specific 64-byte pattern. The same two reference archives were copied to each machine. The ZIP uses Python Deflate level 6. The 7z uses 7-Zip 26.06 level 5.

The [runner](run.py) takes the packaged Zyl CLI and 7-Zip executable as arguments. Run from a temporary build directory containing shared.zip and shared.7z. Tool order rotated. Each four-run series excluded the first run. Ubuntu used three series on the same VM, excluding an earlier pilot during concurrent Windows compilation. SHA-256 and relative paths were checked for every extraction and for each warm-up archive via 7-Zip outside the timer. [Raw data](runs.json) includes the warm-ups (trial 0), elapsed milliseconds, peak working set or RSS in bytes, output sizes and hashes.

- Windows 11 x64, Core Ultra 9 285K, internal NTFS SSD. Unpackaged Zyl 2.1.0 CLI with its DLL, Windows tar 3.8.9, all launched with DETACHED_PROCESS.
- macOS 27.3.1, Apple M1 Pro, native arm64 CLI from Zyl.app and ditto.
- Ubuntu 26.04.1 LTS under VMware, 8 vCPUs, packaged amd64 CLI and Info-ZIP zip/unzip. Results are specific to this VM. The previous 2.0.3 comparison used File Roller with GUI startup, so its Ubuntu platform column is not directly comparable.

## Reference archive hashes

- shared.zip, 33,728,521 bytes, SHA-256 `48a1d65a8e516b869358ef8a6b6cc228680eccfb58d627b7d9146aedbc8024ef`

- shared.7z, 33,158,341 bytes, SHA-256 `e573b858f3eb8c8b0f0be34b371e840d75bfc75e6a9baa70ed5323a05dfdacd6`
