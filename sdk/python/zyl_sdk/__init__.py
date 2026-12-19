"""Typed local bindings for ZYL. Each method runs a separate trusted SDK
executable, without shell interpretation or passwords on the command line.
Async calls use the event loop's executor and never block the event loop.
"""

from __future__ import annotations

import asyncio
import json
import os
import subprocess
import sys
from collections.abc import Sequence
from dataclasses import dataclass, field
from pathlib import Path
from typing import Optional, TypedDict, Union

PathLike = Union[str, os.PathLike[str]]


class ArchiveError(Exception):
    """An operation failed. The stable code is independent of OS error text."""

    def __init__(self, message: str):
        super().__init__(message)
        self.code = message.partition(":")[0]


class _OptionalEntry(TypedDict, total=False):
    special: str


class Entry(_OptionalEntry):
    """Metadata from a verified archive. Modified is an RFC 3339 timestamp."""

    path: str
    size: int
    directory: bool
    modified: str
    encrypted: bool


class _OptionalChange(TypedDict, total=False):
    target: str


class Change(_OptionalChange):
    """An ordered mutation. Target is a member name or an absolute source path."""

    op: str
    name: str


# macOS may provide Python 3.9, which predates dataclass slots.
@dataclass(frozen=True, **({"slots": True} if sys.version_info >= (3, 10) else {}))
class Archive:
    """Bind an archive path and an explicit path to the trusted zyl-sdk binary.
    Passwords must be nonempty if supplied. Operations raise ArchiveError on
    archive failures and OSError on process startup failures. Do not reuse
    an output path while an asynchronous operation is still running.
    """

    path: PathLike
    engine: PathLike
    password: Optional[str] = field(default=None, repr=False)

    def _call(self, operation: str, **args: object) -> bytes:
        request = dict(
            operation=operation, archive=str(self.path), password=self.password, **args
        )
        result = subprocess.run(
            [str(Path(self.engine).resolve(strict=True))],
            input=json.dumps(request, ensure_ascii=False).encode("utf-8"),
            capture_output=True,
            check=False,
        )
        if result.returncode:
            raise ArchiveError(
                result.stderr.decode("utf-8", "replace").strip()
                or "engine: process failed"
            )
        return result.stdout

    def create(
        self,
        source: PathLike,
        *,
        level: int = 5,
        dense: bool = False,
        solid: bool = False,
        solid64: bool = False,
        binary: bool = False,
        verify: bool = True,
        volume_bytes: int = 0,
        recovery: bool = False,
        resume: bool = False,
    ) -> None:
        """Create a new archive outside source. Level 0 stores data. Volume sizes are bytes."""
        self._call(
            "create",
            source=str(source),
            options={
                "level": level,
                "dense": dense,
                **({"solid": True} if solid else {}),
                **({"solid64": True} if solid64 else {}),
                **({"binary": True} if binary else {}),
                "verify": verify,
                "volumeBytes": volume_bytes,
                "recovery": recovery,
                "resume": resume,
            },
        )

    async def create_async(
        self,
        source: PathLike,
        *,
        level: int = 5,
        dense: bool = False,
        solid: bool = False,
        solid64: bool = False,
        binary: bool = False,
        verify: bool = True,
        volume_bytes: int = 0,
        recovery: bool = False,
        resume: bool = False,
    ) -> None:
        """Create a new archive outside source. Level 0 stores data. Volume sizes are bytes. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(
            self.create,
            source,
            level=level,
            dense=dense,
            solid=solid,
            solid64=solid64,
            binary=binary,
            verify=verify,
            volume_bytes=volume_bytes,
            recovery=recovery,
            resume=resume,
        )

    def verify(self) -> None:
        """Verify the full stream and index. Throws on corruption or authentication failure."""
        self._call("verify")

    async def verify_async(self) -> None:
        """Verify the full stream and index. Throws on corruption or authentication failure. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(self.verify)

    def list(self) -> list[Entry]:
        """Return verified entries in archive order. This materializes the entire catalog."""
        return json.loads(self._call("list"))

    async def list_async(self) -> list[Entry]:
        """Return verified entries in archive order. This materializes the entire catalog. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(self.list)

    def read_range(self, member: str, offset: int, length: int) -> bytes:
        """Read exactly length bytes from offset, up to 64 MiB. Other frames are not verified."""
        return self._call("read", member=member, offset=offset, length=length)

    async def read_range_async(self, member: str, offset: int, length: int) -> bytes:
        """Read exactly length bytes from offset, up to 64 MiB. Other frames are not verified. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(self.read_range, member, offset, length)

    def extract(self, target: PathLike, names: Sequence[str] = ()) -> None:
        """Extract into a new directory. Empty selection means all. Folder selection includes descendants."""
        self._call("extract", target=str(target), names=list(names))

    async def extract_async(self, target: PathLike, names: Sequence[str] = ()) -> None:
        """Extract into a new directory. Empty selection means all. Folder selection includes descendants. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(self.extract, target, names)

    def protect(self, target: PathLike, parity: int = 2) -> None:
        """Generate a .rec sidecar after verification. Use 1 to 4 parity stripes per group."""
        self._call("protect", target=str(target), parity=parity)

    async def protect_async(self, target: PathLike, parity: int = 2) -> None:
        """Generate a .rec sidecar after verification. Use 1 to 4 parity stripes per group. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(self.protect, target, parity)

    def repair(self, target: PathLike) -> None:
        """Recover into a new archive using the adjacent .rec file. Fails if damage exceeds parity."""
        self._call("repair", target=str(target))

    async def repair_async(self, target: PathLike) -> None:
        """Recover into a new archive using the adjacent .rec file. Fails if damage exceeds parity. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(self.repair, target)

    def edit(self, target: PathLike, changes: Sequence[Change]) -> None:
        """Apply ordered changes to a new single-volume archive. Local add and replace paths must be absolute."""
        self._call("edit", target=str(target), changes=list(changes))

    async def edit_async(self, target: PathLike, changes: Sequence[Change]) -> None:
        """Apply ordered changes to a new single-volume archive. Local add and replace paths must be absolute. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(self.edit, target, changes)

    def convert(self, target: PathLike, level: int = 5) -> None:
        """Write and check a new archive. Protected inputs reuse the password."""
        self._call("convert", target=str(target), options={"level": level})

    async def convert_async(self, target: PathLike, level: int = 5) -> None:
        """Run convert in a worker and propagate any archive or I/O failure."""
        await asyncio.to_thread(self.convert, target, level)

    def classic(self, target: PathLike) -> None:
        """Export an unencrypted single snapshot to a new file for older ZYL snapshot readers."""
        self._call("classic", target=str(target))

    async def classic_async(self, target: PathLike) -> None:
        """Export an unencrypted single snapshot to a new file for older ZYL snapshot readers. Cancelling the wait does not abort an active worker."""
        return await asyncio.to_thread(self.classic, target)
