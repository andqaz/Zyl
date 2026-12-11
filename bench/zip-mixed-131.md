# ZIP and Windows SFX on 100,000 independent files

Windows x64, Intel Core Ultra 9 285K, external SanDisk Extreme 55DD USB SSD. The mixed input contained 903,410,966 bytes in 100,000 independent files and 1,052 directories. ZIP creation used Deflate level 5 and automatic thread selection. Each program ran separately. Creation times are medians of six timed runs after warm-up. Extraction times are medians of three runs per program into fresh directories, all reading the same Zyl ZIP.

| Operation | Earlier development build | Zyl 1.3.1 release code | 7-Zip 26.06 |
| --- | ---: | ---: | ---: |
| Create ZIP (s) | 4.701 | 3.937 | 4.781 |
| Extract same ZIP (s) | 40.481 | 33.991 | 80.286 |
| ZIP size (bytes) | 524,872,774 | 524,872,774 | 530,984,856 |

Zyl overlaps reading and compressing independent entries using a bounded queue. Windows extraction groups small files by destination directory and adjusts parallelism to the workload. All 100,000 file SHA-256 hashes and the directory tree were verified. The shared input ZIP for extraction had SHA-256 `17a0b935c428dfcd51201744452ce00373597ea086eef24cf780e9500eab9b98`.

Windows SFX was measured separately with the same files and no password. In one run per build with background activity, creation took 8.89 s (previously 33.09 s) and extraction 72.17 s (previously 182.73 s). All file hashes matched. These single observations are separate from the ZIP medians.
