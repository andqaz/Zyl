"""Сравнение декодеров на холодных копиях ранее измеренных потоков.
Проверяет хеш исходника, эталонного потока и каждого результата распаковки."""

import argparse
import json
import tempfile
from pathlib import Path

import benchmark as bench
from cold_io import cold_copy


def main():
    """Проводит восемь чередующихся измерений каждого участника на обоих входах."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--previous", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--rounds", type=int, default=8)
    parser.add_argument(
        "--formats",
        nargs="+",
        choices=("zst", "lz4", "xz"),
        default=("zst", "lz4", "xz"),
    )
    parser.add_argument(
        "--cases",
        nargs="+",
        choices=["log.zst", "dll.lz4"],
        help="ограничить сравнение указанными парами файл/формат",
    )
    args = parser.parse_args()
    current = bench.zyl
    rows = []
    for dataset, source in [
        ("log", bench.base / "server.log"),
        ("dll", current.parent / "zyl-core.dll"),
    ]:
        reference = json.loads(
            Path(__file__).with_name(dataset + "-results.json").read_text()
        )
        assert bench.digest(source) == reference["sha256"]
        with tempfile.TemporaryDirectory(dir=bench.base) as directory:
            wd = Path(directory)
            for ext in args.formats:
                if args.cases and f"{dataset}.{ext}" not in args.cases:
                    continue
                codec = bench.tools[ext].stem
                archive = wd / ("reference." + ext)
                bench.run(codec, ext, True, source, archive)
                assert bench.digest(archive) == reference["reference_sha256"][ext]
                participants = ["previous", "Zyl", codec] + (
                    ["7-Zip"] if ext != "lz4" else []
                )
                for i in range(args.rounds):
                    order = (
                        participants[i % len(participants) :]
                        + participants[: i % len(participants)]
                    )
                    if (i // len(participants)) % 2:
                        order.reverse()
                    for tool in order:
                        with tempfile.TemporaryDirectory(dir=wd) as trial:
                            inp = Path(trial) / ("stream." + ext)
                            out = Path(trial) / "decoded"
                            cold_copy(archive, inp)
                            bench.zyl = args.previous if tool == "previous" else current
                            elapsed, commit, resident = bench.run(
                                "Zyl" if tool == "previous" else tool,
                                ext,
                                False,
                                inp,
                                out,
                            )
                            digest = bench.digest(out)
                            assert digest == reference["sha256"]
                            rows.append(
                                {
                                    "dataset": dataset,
                                    "format": ext,
                                    "tool": tool,
                                    "round": i + 1,
                                    "seconds": elapsed,
                                    "peak_commit_bytes": commit,
                                    "peak_working_set_bytes": resident,
                                    "sha256": digest,
                                }
                            )
                print(dataset, ext, flush=True)
    args.results.write_text(json.dumps(rows, indent=2), encoding="utf8")


if __name__ == "__main__":
    main()
