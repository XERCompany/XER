#!/usr/bin/env python3
"""Validate the exported Office Engineer 2027 level JSON before packing."""

from __future__ import annotations

import json
import sys
from pathlib import Path

REQUIRED_ROOMS = {"crew_cabin", "corridor", "network_room", "office"}
REQUIRED_ENTITIES = {
    "player_start",
    "lan_cable_pickup",
    "router_port",
    "switch_uplink",
    "laptop_terminal",
}


def validate(path: Path) -> list[str]:
    errors: list[str] = []
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        return [f"invalid json: {exc}"]

    if data.get("format") != "office-engineer-level-v1":
        errors.append("format must be office-engineer-level-v1")

    rooms = {room.get("name") for room in data.get("rooms", [])}
    missing_rooms = sorted(REQUIRED_ROOMS - rooms)
    if missing_rooms:
        errors.append("missing rooms: " + ", ".join(missing_rooms))

    objects = data.get("objects", [])
    names = [obj.get("name") for obj in objects]
    duplicates = sorted({name for name in names if names.count(name) > 1})
    if duplicates:
        errors.append("duplicate object names: " + ", ".join(duplicates))

    entities = {obj.get("entity") for obj in objects if obj.get("kind") == "entity"}
    missing_entities = sorted(REQUIRED_ENTITIES - entities)
    if missing_entities:
        errors.append("missing mission entities: " + ", ".join(missing_entities))

    for room in sorted(REQUIRED_ROOMS):
        if not any(obj.get("room") == room and obj.get("kind") == "light" for obj in objects):
            errors.append(f"room has no light: {room}")
    return errors


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print("usage: ValidateLevel.py <quiet_sea.json>")
        return 2
    path = Path(argv[1])
    errors = validate(path)
    if errors:
        for error in errors:
            print(f"error: {error}", file=sys.stderr)
        return 1
    print(f"{path}: level validation passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
