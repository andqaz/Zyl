"""Время полной распаковки одного и того же архива. Хеши проверяются после таймера."""
import argparse
import json
import shutil
import statistics
import subprocess
import tempfile
import time
from pathlib import Path

from codec_trial import hashes

def main():
    """Чередует три реализации в каждом раунде и записывает исходные измерения."""
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("archive","source","previous","current","seven","output"):
        parser.add_argument("--"+name,required=True,type=Path)
    parser.add_argument("--rounds",type=int,default=9)
    args=parser.parse_args()
    expected=hashes(args.source)
    labels=["previous","current","7zip"]
    rows={label:[] for label in labels}
    with tempfile.TemporaryDirectory(dir=Path("build").resolve()) as wd:
        dest=Path(wd)/"out"
        for trial in range(args.rounds):
            offset=trial%3
            for label in labels[offset:]+labels[:offset]:
                if label=="7zip":
                    command=[args.seven,"x","-mmt=8","-o"+str(dest),args.archive]
                else:
                    command=[getattr(args,label),"extract","-j","8",args.archive,dest]
                start=time.perf_counter()
                subprocess.run(command,check=True,stdout=subprocess.DEVNULL)
                rows[label].append(time.perf_counter()-start)
                if hashes(dest)!=expected:
                    raise ValueError(f"Ошибка проверки {label}, прогон {trial+1}")
                shutil.rmtree(dest)
    args.output.write_text(json.dumps(rows,indent=2),encoding="utf-8")
    print(args.archive, {k:round(statistics.median(v),4) for k,v in rows.items()},flush=True)

if __name__=="__main__":
    main()
