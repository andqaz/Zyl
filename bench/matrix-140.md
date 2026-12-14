# Zyl 1.4.0 · Windows x64

[Raw results](matrix-140.json) · [Test script](release_matrix.py) · [Charts](charts_140.py)

Median elapsed time in milliseconds across three runs in rotating order.
Lower is better. A dash indicates no verified result, including unsupported
commands. See the raw data for individual errors. Windows tar is the system
command-line tool, distinct from File Explorer.

256 files in 16 directories, 10,973,696 bytes of text and pseudorandom data.
Single-stream formats use the concatenated bytes. Zyl uses its default CLI
profile, 7-Zip uses level 1 and Windows tar uses its defaults. Compression
ratios differ. Process startup and both 7-Zip stages for compressed TAR are
included. The OS cache was retained and Windows builds ran in the background.
Small differences may reflect system load.

Zyl verified each successful creation. Extraction used the same Zyl archive
for each tool except RAR from RAR.exe, WIM from 7-Zip and IMG from an ISO
fixture. Verification outside the timer compared paths and SHA-256 hashes
or the exact bytes of single streams. Times refer to the 1.4.0 engine before
the final file association and icon changes.

## Creation · ms

| Format | Zyl 1.4.0 | 7-Zip 26.06 | Windows tar 3.8.9 |
|---|---:|---:|---:|
| ZIP | 35.73 | 65.09 | 123.77 |
| 7Z | 58.45 | 64.18 | 942.33 |
| CAB | 93.52 | — | — |
| ISO | 32.86 | — | — |
| DMG | 55.39 | — | — |
| TAR | 43.45 | 80.88 | 55.18 |
| TAR.GZ | 37.39 | 146.09 | 100.51 |
| TAR.XZ | 76.17 | 132.71 | 959.25 |
| TAR.BZ2 | 126.44 | 180.12 | 1404.88 |
| TAR.ZST | 50.67 | — | 47.06 |
| TAR.LZ4 | 31.41 | — | — |
| GZ | 54.98 | 75.02 | 83.40 |
| XZ | 41.88 | 44.86 | 854.66 |
| BZ2 | 97.53 | 95.90 | 1123.00 |
| ZST | 23.68 | — | 28.66 |
| LZ4 | 26.06 | — | — |
| RAR | — | — | — |
| WIM | — | — | — |
| IMG | — | — | — |

## Extraction · ms

| Format | Zyl 1.4.0 | 7-Zip 26.06 | Windows tar 3.8.9 |
|---|---:|---:|---:|
| ZIP | 118.26 | 275.83 | 195.97 |
| 7Z | 168.40 | 259.23 | 339.79 |
| CAB | 189.93 | 257.00 | 642.53 |
| ISO | 232.68 | 320.09 | 236.67 |
| DMG | 174.93 | 274.15 | 255.78 |
| TAR | 130.51 | 287.90 | 249.01 |
| TAR.GZ | 141.84 | 292.52 | 249.79 |
| TAR.XZ | 161.44 | 308.61 | 359.10 |
| TAR.BZ2 | 223.69 | 387.32 | 415.20 |
| TAR.ZST | 136.07 | 321.85 | 263.33 |
| TAR.LZ4 | 135.08 | — | — |
| GZ | 45.10 | 45.78 | — |
| XZ | 39.84 | 38.20 | — |
| BZ2 | 101.12 | 103.94 | — |
| ZST | 29.98 | 35.38 | — |
| LZ4 | 45.39 | — | — |
| RAR | 123.27 | 261.27 | 241.46 |
| WIM | 121.64 | 270.80 | — |
| IMG | 234.57 | 258.58 | 249.35 |
