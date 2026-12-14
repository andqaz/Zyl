"""Изолирует стоимость отдельных запусков декодера при выборе нескольких файлов.
Оба режима извлекают те же записи ZIP и сверяют SHA-256 записанных файлов.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import statistics
import subprocess
import tempfile
import time
import zipfile


def compare(archive, output):
    """Сравнивает восемь независимых потоков вывода с одним вызовом по списку."""
    decoder = Path(__file__).resolve().parents[1] / "build/Zyl.Native/7z.exe"
    with zipfile.ZipFile(archive) as reader:
        names = [n for n in reader.namelist() if n.startswith("internal/") and n.endswith(".go")]
        if not names or any(".." in Path(n).parts or ":" in n for n in names):
            raise ValueError("Expected project source files")
        hashes = {n: hashlib.sha256(reader.read(n)).hexdigest() for n in names}
        size = sum(reader.getinfo(n).file_size for n in names)
    samples = {"separate": [], "list": []}
    with tempfile.TemporaryDirectory() as tmp:
        lst = Path(tmp) / "members.txt"
        lst.write_text("\n".join(names) + "\n", encoding="utf-8")
        for i in range(5):
            for mode in (["separate", "list"] if i % 2 == 0 else ["list", "separate"]):
                dest = Path(tmp) / (mode + str(i))
                dest.mkdir()

                def extract_one(n):
                    path = dest / n
                    path.parent.mkdir(parents=True, exist_ok=True)
                    with path.open("wb") as stream:
                        subprocess.run([decoder, "x", "-so", "-bso0", "-bsp0", "-spd", "-ssc",
                                        "-i!" + n, "--", archive], stdout=stream, check=True)

                start = time.perf_counter()
                if mode == "separate":
                    with ThreadPoolExecutor(max_workers=8) as pool:
                        list(pool.map(extract_one, names))
                else:
                    subprocess.run([decoder, "x", "-scsUTF-8", "-spd", "-ssc", "-i@" + str(lst),
                                    "-o" + str(dest), "--", archive], stdout=subprocess.DEVNULL, check=True)
                samples[mode].append(round(time.perf_counter() - start, 4))
                actual = {p.relative_to(dest).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                          for p in dest.rglob("*") if p.is_file()}
                if actual != hashes:
                    raise ValueError("Extracted content differs")
    output.write_text(json.dumps(dict(files=len(names), bytes=size, samples=samples,
                           median_seconds={k:statistics.median(v) for k,v in samples.items()}), indent=2)+"\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a fresh report path")
    compare(args.archive.resolve(), args.output)
