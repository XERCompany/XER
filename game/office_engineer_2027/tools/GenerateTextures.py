#!/usr/bin/env python3
"""Generate the first procedural PNG texture set for Office Engineer 2027."""

from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

SIZE = 128


def chunk(tag: bytes, payload: bytes) -> bytes:
    return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)


def write_png(path: Path, pixels: list[list[tuple[int, int, int]]]) -> None:
    raw = bytearray()
    for row in pixels:
        raw.append(0)
        for r, g, b in row:
            raw.extend((r, g, b))
    payload = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", payload) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def make_wall() -> list[list[tuple[int, int, int]]]:
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            seam = x % 32 in (0, 1) or y % 32 in (0, 1)
            rivet = (x % 32 in (5, 26)) and (y % 32 in (5, 26))
            base = 64 if seam else 96 + ((x * 7 + y * 3) % 12)
            if rivet:
                base = 135
            row.append((base, base + 3, base + 8))
        rows.append(row)
    return rows


def make_floor() -> list[list[tuple[int, int, int]]]:
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            grate = x % 12 < 2 or y % 12 < 2
            base = 24 if grate else 45 + ((x + y) % 8)
            row.append((base, base + 2, base + 4))
        rows.append(row)
    return rows


def make_cable() -> list[list[tuple[int, int, int]]]:
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            stripe = 18 + (x % 9)
            highlight = 35 if (x + y) % 17 == 0 else 0
            row.append((stripe // 2, 75 + highlight, 170 + highlight))
        rows.append(row)
    return rows


def make_hazard() -> list[list[tuple[int, int, int]]]:
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            yellow = ((x + y) // 14) % 2 == 0
            row.append((210, 164, 20) if yellow else (18, 18, 20))
        rows.append(row)
    return rows


def make_screen() -> list[list[tuple[int, int, int]]]:
    rows = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            scan = 30 if y % 4 == 0 else 0
            border = x < 3 or y < 3 or x >= SIZE - 3 or y >= SIZE - 3
            if border:
                row.append((12, 18, 22))
            else:
                row.append((5, 54 + scan, 44 + scan // 2))
        rows.append(row)
    return rows


def main(argv: list[str]) -> int:
    out = Path(argv[1]) if len(argv) > 1 else Path(__file__).parent.parent / "assets" / "textures"
    generators = {
        "wall_metal.png": make_wall,
        "floor_grate.png": make_floor,
        "cable_blue.png": make_cable,
        "hazard_stripes.png": make_hazard,
        "screen_ui.png": make_screen,
    }
    for name, generator in generators.items():
        write_png(out / name, generator())
        print(out / name)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
