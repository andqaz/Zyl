"""Exercise Python sync and asyncio bindings against the standalone engine."""

import asyncio
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "python"))
from zyl_sdk import Archive, ArchiveError


async def test(engine: str) -> None:
    """Write a protected tree, verify credentials, then extract a selection."""
    with tempfile.TemporaryDirectory() as root:
        path = Path(root)
        src = path / "input"
        src.mkdir()
        (src / "a.txt").write_bytes(b"012345")
        (src / "b").touch()
        a = Archive(path / "demo.zyl", engine, "password")
        wide = Archive(path / "wide.zyl", engine)
        await wide.create_async(src, level=9, solid64=True, binary=True)
        wide.verify()
        assert (path / "wide.zyl").read_bytes()[5] == 13
        await a.create_async(src, dense=True)
        a.verify()
        await a.convert_async(path / "export.zip")
        a.convert(path / "export.7z")
        await asyncio.gather(a.verify_async(), a.verify_async())
        assert a.list() == await a.list_async()
        assert (
            a.read_range("a.txt", 1, 2)
            == await a.read_range_async("a.txt", 1, 2)
            == b"12"
        )
        await a.extract_async(path / "out", ["a.txt"])
        assert not (path / "out/b").exists()
        assert (path / "out/a.txt").read_bytes() == b"012345"
        try:
            Archive(a.path, engine, "wrong").verify()
        except ArchiveError as error:
            assert error.code == "authentication"
        else:
            raise AssertionError("wrong password accepted")


if __name__ == "__main__":
    asyncio.run(test(sys.argv[1]))
