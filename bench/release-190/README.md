# Zyl 1.9.0 performance measurements

All tests used local command-line programs. The reported times include process launch. Verification and cleanup ran outside the timed interval. File paths and contents were checked against SHA-256 inventories. These results describe the tested data and systems only.

## Windows 11 x64 · Intel Core Ultra 9 285K

On a deterministic set of 2,000 files, each archiver extracted its own output. Three runs, median in seconds. Zyl used ZYL level 5. 7-Zip 26.06 used 7z LZMA2 level 5 with solid compression.

| Program | Create | Extract | Bytes |
|---|---:|---:|---:|
| Zyl 1.9.0 | 0.260 | 0.607 | 33,231,799 |
| 7-Zip 26.06 | 1.144 | 0.971 | 33,156,201 |

[Raw results](windows-zyl.json) · [Generator and checks](../release_190.py)

The separate ZIP series used the earlier 2,000-file generator, one warm-up and six measured runs. Each application extracted the same reference ZIP. This series used the desktop CLI defaults.

| Program | Create | Extract |
|---|---:|---:|
| Zyl 1.9.0 | 0.651 | 0.959 |
| 7-Zip 26.06 | 0.216 | 1.305 |
| Windows tar | 0.920 | 0.759 |

7-Zip created ZIP files fastest here. Windows tar extracted the reference ZIP fastest. [Raw milliseconds](windows-zip.json) · [Generator](../release_160.py)

## macOS 27.3 · MacBook Pro M1 Pro

The 2,000-file series used the same deterministic generator as the ZYL test. Both tools created ZIP files and read back their own archives. Three runs per tool. The comparison used the system ditto command with ZIP output and no resource forks.

| Program | Create | Extract | Bytes |
|---|---:|---:|---:|
| Zyl 1.9.0 | 0.465 | 0.196 | 33,814,403 |
| ditto | 0.826 | 0.554 | 33,821,561 |

[Raw results](macos-zip.json) · [Test script](../release_190.py)

## Large dictionary

[Solid64 on 1,739 application files](../solid64/README.md) shows a separate workload where 7-Zip produced a smaller file. The 64 MiB mode is available in the CLI and SDK. [Mac round trip](macos-solid64.json) · [Linux round trip](linux-solid64.json)
