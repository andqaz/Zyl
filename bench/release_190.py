"""Verify each competitor's own round trip on one deterministic tree.
Run with a work directory under build, the CLI and the reference executable.
"""
import json, os, platform, random, subprocess, sys, time, hashlib, tempfile
from pathlib import Path
from statistics import median
from release_160 import hashes


def compare(base, cli, other):
    """Record sizes, SHA-256 and wall time. Verify outside timed intervals."""
    mac = sys.platform == "darwin"
    rows = []
    def timed(cmd):
        start = time.perf_counter()
        subprocess.run(cmd, check=True, timeout=180, stdout=subprocess.DEVNULL)
        return time.perf_counter()-start
    with tempfile.TemporaryDirectory(dir=base) as folder:
        src = Path(folder)/"sample"
        src.mkdir()
        rng = random.Random(190)
        for i in range(2000):
            p = src / ("project-%02d" % (i%40))
            p.mkdir(exist_ok=True)
            size = rng.randint(256,131072)
            data = rng.randbytes(size) if i%4 == 0 else (("item-%04d " % i).encode()+rng.randbytes(54))*(size//64)
            (p / ("item-%d.dat" % i)).write_bytes(data)
        expected=hashes(src)
        cwd=Path.cwd()
        try:
            os.chdir(src)
            for i in range(3):
                for j in (i%2,1-i%2):
                    with tempfile.TemporaryDirectory(dir=base) as tmp:
                        arc=Path(tmp)/("a.zip" if mac else "a.7z" if j else "a.zyl")
                        dest=Path(tmp)/"out"
                        if not j:
                            pack=[cli,"pack","-level","5",src,arc]
                            extract=[cli,"extract",arc,dest]
                        elif mac:
                            pack=[other,"-c","-k","--norsrc",src,arc]
                            extract=[other,"-x","-k",arc,dest]
                        else:
                            pack=[other,"a","-t7z","-mx=5","-ms=on",arc,"."]
                            extract=[other,"x",arc,"-o"+str(dest)]
                        row=dict(tool=Path(pack[0]).name,create=timed(pack),size=arc.stat().st_size,extract=timed(extract))
                        row.update(sha256=hashlib.sha256(arc.read_bytes()).hexdigest(),ok=hashes(dest)==expected)
                        rows.append(row)
                        if not row["ok"]:raise RuntimeError(row)
        finally:
            os.chdir(cwd)
    report=dict(system=platform.platform(),threads=os.cpu_count(),seed=190,files=len(expected),rows=rows)
    for tool in {r["tool"] for r in rows}:
        report[tool]={key:median(r[key] for r in rows if r["tool"]==tool) for key in ("create","extract","size")}
    (base/"native-results.json").write_text(json.dumps(report,indent=2))
    print(report[rows[0]["tool"]],report[rows[1]["tool"]])


if __name__=="__main__":
    compare(*(Path(p).resolve(strict=True) for p in sys.argv[1:]))
