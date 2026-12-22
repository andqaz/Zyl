# Zyl 2.0.3 measurements

The 2.0.3 engine was timed on **190 mixed files** (9,089,723 bytes). Times in milliseconds are medians of three measured runs after one warm-up. Lower is better. Compare rows within one platform and format.

| Platform | Format | Tool | Create (ms) | Extract (ms) | Archive (bytes) |
|---|---|---|---:|---:|---:|
| Windows | ZIP | Zyl 2.0.3 | 79.79 | 79.03 | 4,460,692 |
| Windows | ZIP | 7-Zip 26.06 | 408.10 | 129.00 | 4,114,486 |
| Windows | ZIP | Windows tar | 229.79 | 78.83 | 4,207,733 |
| Windows | 7z | Zyl 2.0.3 | 224.18 | 141.74 | 3,387,816 |
| Windows | 7z | 7-Zip 26.06 | 646.82 | 149.00 | 3,197,575 |
| Windows | ZYL | Zyl 2.0.3 | 72.10 | 89.07 | 3,712,674 |
| Windows | ZYL | Zyl 2.0.1 | 95.66 | 104.36 | 3,772,149 |
| macOS | ZIP | Zyl 2.0.3 | 59.51 | 24.50 | 4,460,692 |
| macOS | ZIP | 7-Zip 26.06 | 458.67 | 64.04 | 4,114,486 |
| macOS | ZIP | ditto | 288.16 | 69.16 | 4,204,001 |
| macOS | 7z | Zyl 2.0.3 | 247.81 | 99.36 | 3,387,819 |
| macOS | 7z | 7-Zip 26.06 | 829.63 | 128.93 | 3,197,600 |
| macOS | ZYL | Zyl 2.0.3 | 70.70 | 31.77 | 3,717,680 |
| macOS | ZYL | Zyl 2.0.1 | 84.16 | 34.83 | 3,778,413 |
| Ubuntu | ZIP | Zyl 2.0.3 | 43.83 | 18.59 | 4,460,692 |
| Ubuntu | ZIP | 7-Zip 26.00 | 604.13 | 40.16 | 4,114,486 |
| Ubuntu | ZIP | File Roller (GUI) | 1014.42 | 736.27 | 4,203,576 |
| Ubuntu | 7z | Zyl 2.0.3 | 233.56 | 97.61 | 3,387,819 |
| Ubuntu | 7z | 7-Zip 26.00 | 834.23 | 76.61 | 3,197,600 |
| Ubuntu | ZYL | Zyl 2.0.3 | 55.83 | 20.32 | 3,714,706 |
| Ubuntu | ZYL | Zyl 2.0.1 | 83.74 | 25.93 | 3,775,424 |

## Reproduction notes

- Windows 11 Pro, Intel Core Ultra 9 285K, 24 logical processors, internal SSD. The measured build used Rust GNU with static CRT. The packaged Windows build uses MSVC.
- macOS 27.3, Apple M1 Pro, 10 cores. Ubuntu 26.04.1 in VMware with 8 virtual CPUs. Some Windows and VM trials overlapped. Treat small differences as inconclusive.
- These are archived engine measurements, not timings of the installation packages. They include process startup and I/O. Archive validation and cleanup were outside the timers. The input manifest SHA-256 is `c8c60c36c2acfe0e762ec3b54291b6a27d3b3803f5ed083a3d6bc69da32e815c`.
- External extraction used the same ZIP (Deflate 6) or 7z (7-Zip -mx=5 -ms=on) for every tool. File Roller includes GUI startup, Xvfb and D-Bus. macOS Archive Utility produced CPGZ, so the ZIP comparison uses ditto.
- ZYL uses level 5, default profile, and each version extracts its own archive. In [run data](runs.json), i=0 is warm-up, fit is 2.0.3, before is 2.0.1 and rev is an intermediate build. Times are milliseconds and process peak memory is in bytes where available.
- Zyl created 7z faster on all three hosts, with archives about 6% larger than 7-Zip. 7-Zip extracted 7z faster on Ubuntu. ZIP extraction on Windows was effectively tied with tar.
