"""Проверяет выбор нескольких источников для новой упаковки и добавление каталога."""

import json
import tempfile
from pathlib import Path


def check_inputs(core, run):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        folder = root / "материалы"
        folder.mkdir()
        (folder / "empty").mkdir()
        (folder / "子.txt").write_bytes(b"test")
        file = root / "документ.txt"
        file.write_bytes(b"content")
        plan = root / "plan"
        project = root / "one.posobie.kz"
        link = Path("node_modules/.bin/autoprefixer")
        target = "../autoprefixer/bin/autoprefixer"
        tool = project / "node_modules/autoprefixer/bin/autoprefixer"
        tool.parent.mkdir(parents=True)
        tool.write_bytes(b"npm fixture")
        tool.chmod(0o755)
        (project / link).parent.mkdir()
        (project / link).symlink_to(target)
        for fmt in ("zip", "7z"):
            payload = root / ("project." + fmt)
            plan.write_text(json.dumps([{"name": p.name, "target": str(p)} for p in [project, file]]))
            run("pack-list", plan, payload)
            dest = root / ("project-out-" + fmt)
            run("extract", payload, dest)
            restored = dest / project.name / link
            assert str(restored.readlink()) == target and restored.read_bytes() == tool.read_bytes()
            archive = root / ("packed." + fmt)
            plan.write_text(
                json.dumps([{"name": p.name, "target": str(p)} for p in [folder, file]])
            )
            run("pack-list", plan, archive, password="test")
            plan.write_text(
                json.dumps([{"op": "add", "name": "копия", "target": str(folder)}])
            )
            run("batch", archive, plan, password="test")
            overlay = root / ("overlay-" + fmt)
            overlay.mkdir()
            (overlay / "子.txt").write_bytes(b"merged")
            plan.write_text(
                json.dumps([{"op": "merge", "name": "копия", "target": str(overlay)}])
            )
            run("batch", archive, plan, password="test")
            dest = root / ("extracted-" + fmt)
            run("extract", archive, dest, password="test")
            assert (dest / "копия/empty").is_dir()
            assert (dest / "копия/子.txt").read_bytes() == b"merged"
            assert (dest / "материалы/子.txt").read_bytes() == b"test"
            assert (dest / file.name).read_bytes() == b"content"
