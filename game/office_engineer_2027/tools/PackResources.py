#!/usr/bin/env python3
"""Pack Office Engineer 2027 resources into XERRES01 archives.

usage: PackResources.py <output.res> <type> <root> [file ...]

When no file list is supplied every regular file under <root> is packed.
Names inside the archive are UTF-8 relative POSIX paths.
"""

from __future__ import annotations

import os
import struct
import sys
from pathlib import Path

MAGIC = b"XERRES01"
VERSION = 1
TYPES = {
    "generic": 0,
    "script-dll": 1,
    "texture": 2,
    "shader": 3,
    "level-map": 4,
}
ENTRY_STRUCT = struct.Struct("<HIQQ")
HEADER_STRUCT = struct.Struct("<8sII")


def collect_files(root: Path, explicit: list[str]) -> list[Path]:
    if explicit:
        files = []
        for item in explicit:
            path = Path(item)
            if not path.is_absolute():
                path = root / path
            if not path.is_file():
                raise FileNotFoundError(f"resource file missing: {path}")
            files.append(path)
        return files
    return sorted(path for path in root.rglob("*") if path.is_file())


def pack(output: Path, type_name: str, root: Path, explicit: list[str]) -> None:
    if type_name not in TYPES:
        raise ValueError(f"unknown resource type '{type_name}'; expected one of {sorted(TYPES)}")
    files = collect_files(root, explicit)
    if not files:
        raise ValueError(f"no files to pack under {root}")

    records = []
    for path in files:
        try:
            name = path.relative_to(root).as_posix()
        except ValueError as exc:
            raise ValueError(f"file {path} is outside root {root}") from exc
        name_bytes = name.encode("utf-8")
        if not name_bytes or len(name_bytes) > 1024:
            raise ValueError(f"bad archive name length: {name!r}")
        data = path.read_bytes()
        records.append((name_bytes, data))

    header_size = HEADER_STRUCT.size + sum(ENTRY_STRUCT.size + len(name) for name, _ in records)
    offset = header_size
    entries = []
    for name, data in records:
        entries.append((name, TYPES[type_name], offset, len(data)))
        offset += len(data)

    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("wb") as target:
        target.write(HEADER_STRUCT.pack(MAGIC, VERSION, len(records)))
        for name, resource_type, data_offset, data_size in entries:
            target.write(ENTRY_STRUCT.pack(len(name), resource_type, data_offset, data_size))
            target.write(name)
        for _, data in records:
            target.write(data)

    print(f"{output}: packed {len(records)} file(s), {offset} bytes")


def main(argv: list[str]) -> int:
    if len(argv) < 4:
        print(__doc__.strip())
        return 2
    output = Path(argv[1])
    type_name = argv[2]
    root = Path(argv[3])
    pack(output, type_name, root, argv[4:])
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
