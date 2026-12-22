# Shared archive benchmarks

We tested **2,000 synthetic files** in 40 folders (130,841,926 bytes). Each tool compressed the same files. For extraction, all three systems used identical copies of one ZIP and one 7z archive.

Times are in **milliseconds**. Lower is better. Each value is the median of three runs after one warm-up, including process startup and file I/O.

### ZIP

| System | Operation | Zyl 2.0.3 | 7-Zip 26.06 | System tool | System time / Zyl time |
|---|---|---:|---:|---|---:|
| Windows | Extract | **579.772** | 1,020.198 | Windows tar · 717.732 | 1.24× |
| Windows | Create | **98.956** | 196.273 | Windows tar · 907.831 | 9.17× |
| macOS | Extract | **104.661** | 249.145 | ditto · 467.867 | 4.47× |
| macOS | Create | **53.581** | 297.416 | ditto · 782.076 | 14.60× |
| Ubuntu | Extract | **35.655** | 117.077 | File Roller (GUI) · 1,063.305 | 29.82× |
| Ubuntu | Create | **55.937** | 539.549 | File Roller (GUI) · 1,509.763 | 26.99× |

File Roller timings include GUI, Xvfb and D-Bus startup. For a command-line comparison on Ubuntu, use the 7-Zip column.

### 7z

| System | Operation | Zyl 2.0.3 | 7-Zip 26.06 | 7-Zip time / Zyl time |
|---|---|---:|---:|---:|
| Windows | Extract | **625.027** | 1,001.751 | 1.60× |
| Windows | Create | **764.989** | 1,173.586 | 1.53× |
| macOS | Extract | **123.653** | 259.001 | 2.09× |
| macOS | Create | **478.571** | 2,039.526 | 4.26× |
| Ubuntu | Extract | **111.630** | 205.002 | 1.84× |
| Ubuntu | Create | **745.826** | 1,671.783 | 2.24× |

## Archive sizes and timings

| System | Format | Tool | Create (ms) | Extract (ms) | Created bytes |
|---|---|---|---:|---:|---:|
| Windows | ZIP | Zyl 2.0.3 | 98.956 | 579.772 | 33,793,653 |
| Windows | ZIP | 7-Zip 26.06 | 196.273 | 1020.198 | 33,807,206 |
| Windows | ZIP | Windows tar | 907.831 | 717.732 | 33,886,977 |
| Windows | 7z | Zyl 2.0.3 | 764.989 | 625.027 | 33,277,484 |
| Windows | 7z | 7-Zip 26.06 | 1173.586 | 1001.751 | 33,156,379 |
| macOS | ZIP | Zyl 2.0.3 | 53.581 | 104.661 | 33,793,653 |
| macOS | ZIP | 7-Zip 26.06 | 297.416 | 249.145 | 33,807,206 |
| macOS | ZIP | ditto | 782.076 | 467.867 | 33,821,561 |
| macOS | 7z | Zyl 2.0.3 | 478.571 | 123.653 | 33,279,488 |
| macOS | 7z | 7-Zip 26.06 | 2039.526 | 259.001 | 33,159,851 |
| Ubuntu | ZIP | Zyl 2.0.3 | 55.937 | 35.655 | 33,793,653 |
| Ubuntu | ZIP | 7-Zip 26.06 | 539.549 | 117.077 | 33,807,206 |
| Ubuntu | ZIP | File Roller (GUI) | 1509.763 | 1063.305 | 33,832,956 |
| Ubuntu | 7z | Zyl 2.0.3 | 745.826 | 111.63 | 33,279,476 |
| Ubuntu | 7z | 7-Zip 26.06 | 1671.783 | 205.002 | 33,159,681 |

## Method

The [generator](../release_190.py) uses seed 190. Every fourth file contains pseudo-random bytes. The rest repeat a file-specific 64-byte pattern. These are deliberately compressible files.

- ZIP input, 33,728,521 bytes, Python Deflate 6, SHA-256 `69e65d78e00ac98c13ad1f983ec194d6678e87ffc618cfc5d2ff2ef942398531`.
- 7z input, 33,156,378 bytes, 7-Zip 26.06 solid level 5, SHA-256 `2e5f2de6658ac200692263b2ad1a14d6d8120e243f9c59a04cc5df9b4c23dbbb`.
- Both archives were copied byte for byte to all three machines. Each extraction used an empty destination. All relative file paths and SHA-256 hashes were checked after every extraction. Each warm-up ZIP and 7z output was also extracted with 7-Zip and verified. Verification and cleanup were outside the timer.
- Creation used the same input tree. Created sizes are separate from the fixed extraction inputs. Tool order rotated between runs.
- Zyl 2.0.3 used the packaged CLI with `pack -level 5` and `extract`. 7-Zip used `a -mx=5` and `x`. System tools used ZIP defaults.
- Windows 11, Core Ultra 9 285K, internal SSD, bsdtar 3.8.9. macOS 27.3, Apple M1 Pro, ditto. Ubuntu 26.04, VMware, 8 virtual CPUs, File Roller 44.6.

[Run data in milliseconds and SHA-256 hashes](runs.json)
