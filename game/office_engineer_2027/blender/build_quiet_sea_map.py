"""Build the detailed «Тихое море» tutorial map in Blender.

Run inside Blender:

  blender --background --python build_quiet_sea_map.py -- \
      --json ../build/levels/quiet_sea.json \
      --glb ../build/levels/quiet_sea.glb

The script uses only Blender's bundled add-ons. glTF export is enabled
explicitly so downstream XER tooling has a stable interchange artifact while
vlevels.resmap remains the game-ready compiled format.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

import bpy


def parse_args() -> argparse.Namespace:
    argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    parser = argparse.ArgumentParser()
    parser.add_argument("--json", required=True)
    parser.add_argument("--glb", default="")
    return parser.parse_args(argv)


def enable_bundled_addons() -> list[str]:
    enabled = []
    for module in ("io_scene_gltf2", "add_mesh_extra_objects"):
        try:
            bpy.ops.preferences.addon_enable(module=module)
            enabled.append(module)
        except Exception:
            pass
    return enabled


def clear_scene() -> None:
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete(use_global=False)
    for datablocks in (bpy.data.meshes, bpy.data.curves):
        for block in list(datablocks):
            datablocks.remove(block)


def material(name: str, color: tuple[float, float, float, float], metallic: float = 0.0) -> object:
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = color
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = 0.58
    return mat


class MapBuilder:
    def __init__(self) -> None:
        self.records: list[dict] = []
        self.materials = {
            "wall_metal": material("wall_metal", (0.32, 0.35, 0.39, 1.0), 0.7),
            "floor_grate": material("floor_grate", (0.08, 0.09, 0.1, 1.0), 0.8),
            "ceiling": material("ceiling", (0.18, 0.2, 0.22, 1.0), 0.5),
            "hazard": material("hazard_stripes", (0.95, 0.66, 0.03, 1.0), 0.2),
            "blue_cable": material("cable_blue", (0.01, 0.22, 0.9, 1.0), 0.15),
            "screen": material("screen_ui", (0.01, 0.45, 0.22, 1.0), 0.0),
            "plastic": material("black_plastic", (0.015, 0.018, 0.02, 1.0), 0.0),
            "light": material("warm_light", (1.0, 0.86, 0.54, 1.0), 0.0),
            "red": material("status_red", (0.85, 0.04, 0.02, 1.0), 0.0),
            "green": material("status_green", (0.02, 0.8, 0.1, 1.0), 0.0),
        }

    def box(self, name: str, location: tuple[float, float, float], dimensions: tuple[float, float, float],
            mat: str, room: str, kind: str = "geometry") -> object:
        bpy.ops.mesh.primitive_cube_add(size=2.0, location=location)
        obj = bpy.context.object
        obj.name = name
        obj.dimensions = dimensions
        bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
        obj.data.materials.append(self.materials[mat])
        obj["oe2027_room"] = room
        obj["oe2027_kind"] = kind
        self.records.append({
            "name": name,
            "kind": kind,
            "room": room,
            "primitive": "box",
            "location": list(location),
            "dimensions": list(dimensions),
            "material": mat,
        })
        return obj

    def cylinder(self, name: str, location: tuple[float, float, float], radius: float, depth: float,
                 mat: str, room: str, kind: str = "prop") -> object:
        bpy.ops.mesh.primitive_cylinder_add(vertices=24, radius=radius, depth=depth, location=location)
        obj = bpy.context.object
        obj.name = name
        obj.data.materials.append(self.materials[mat])
        obj["oe2027_room"] = room
        obj["oe2027_kind"] = kind
        self.records.append({
            "name": name,
            "kind": kind,
            "room": room,
            "primitive": "cylinder",
            "location": list(location),
            "radius": radius,
            "depth": depth,
            "material": mat,
        })
        return obj

    def entity(self, name: str, location: tuple[float, float, float], entity_type: str, room: str, hint: str) -> object:
        bpy.ops.object.empty_add(type="PLAIN_AXES", radius=0.25, location=location)
        obj = bpy.context.object
        obj.name = name
        obj["oe2027_entity"] = entity_type
        obj["oe2027_hint"] = hint
        obj["oe2027_room"] = room
        self.records.append({
            "name": name,
            "kind": "entity",
            "entity": entity_type,
            "room": room,
            "location": list(location),
            "hint": hint,
        })
        return obj


def add_room_shell(builder: MapBuilder, room: str, center: tuple[float, float], size: tuple[float, float], height: float = 3.0) -> None:
    x, y = center
    sx, sy = size
    builder.box(f"{room}.floor", (x, y, 0.0), (sx, sy, 0.12), "floor_grate", room)
    builder.box(f"{room}.ceiling", (x, y, height), (sx, sy, 0.12), "ceiling", room)

    # Walls are built as separate panels so later passes can cut real door meshes.
    t = 0.14
    builder.box(f"{room}.wall.north", (x, y + sy / 2, height / 2), (sx, t, height), "wall_metal", room)
    builder.box(f"{room}.wall.south", (x, y - sy / 2, height / 2), (sx, t, height), "wall_metal", room)
    builder.box(f"{room}.wall.east", (x + sx / 2, y, height / 2), (t, sy, height), "wall_metal", room)
    builder.box(f"{room}.wall.west", (x - sx / 2, y, height / 2), (t, sy, height), "wall_metal", room)

    for ix in (-0.35, 0.35):
        builder.box(f"{room}.light.{ix:+.2f}", (x + sx * ix, y, height - 0.08),
                    (0.85, 0.22, 0.05), "light", room, "light")


def build_map(args: argparse.Namespace) -> dict:
    enabled_addons = enable_bundled_addons()
    clear_scene()
    builder = MapBuilder()

    rooms = {
        "crew_cabin": {"center": (-3.4, -5.6), "size": (4.4, 3.8)},
        "corridor": {"center": (0.0, 0.0), "size": (2.2, 13.6)},
        "network_room": {"center": (3.55, -1.8), "size": (4.9, 4.2)},
        "office": {"center": (-3.7, 3.9), "size": (5.2, 4.6)},
    }
    for room, spec in rooms.items():
        add_room_shell(builder, room, spec["center"], spec["size"])

    # Door frames and hazard guidance strips communicate direction without texturing tricks.
    builder.box("door.crew_cabin.frame", (-1.25, -4.2, 1.25), (0.22, 1.2, 2.5), "hazard", "corridor", "door")
    builder.box("door.network.frame", (1.12, -1.8, 1.25), (0.22, 1.45, 2.5), "hazard", "network_room", "door")
    builder.box("door.office.frame", (-1.15, 3.9, 1.25), (0.22, 1.45, 2.5), "hazard", "office", "door")
    for y in (-4.5, -2.5, -0.5, 1.5, 3.5, 5.5):
        builder.box(f"corridor.guideline.{y:+.1f}", (0.0, y, 0.08), (0.22, 1.1, 0.025), "hazard", "corridor", "guidance")

    # Crew cabin props.
    builder.box("crew.bed", (-4.55, -6.35, 0.38), (1.65, 2.15, 0.52), "plastic", "crew_cabin", "prop")
    builder.box("crew.task_tablet", (-2.25, -6.65, 0.95), (0.52, 0.08, 0.36), "screen", "crew_cabin", "interactive_prop")
    builder.box("crew.locker", (-5.25, -4.45, 0.95), (0.55, 0.72, 1.9), "wall_metal", "crew_cabin", "prop")

    # Server room rack, router, switch, cable cabinet and visible status lights.
    builder.box("network.rack", (4.85, -1.8, 1.35), (0.72, 2.6, 2.7), "plastic", "network_room", "prop")
    builder.box("network.router", (4.45, -2.42, 1.55), (0.7, 0.34, 0.22), "wall_metal", "network_room", "network_device")
    builder.box("network.switch", (4.45, -1.18, 1.55), (0.7, 0.34, 0.22), "wall_metal", "network_room", "network_device")
    builder.box("network.router.status", (4.06, -2.42, 1.62), (0.04, 0.08, 0.04), "red", "network_room", "status_light")
    builder.box("network.switch.status", (4.06, -1.18, 1.62), (0.04, 0.08, 0.04), "green", "network_room", "status_light")
    builder.box("network.cable_cabinet", (2.0, -3.2, 1.05), (0.9, 0.45, 2.1), "wall_metal", "network_room", "interactive_prop")
    builder.cylinder("network.lan_cable_coil", (2.0, -3.0, 1.15), 0.28, 0.1, "blue_cable", "network_room", "pickup_prop")

    # Office workstation, laptop and diagnostics monitor.
    builder.box("office.desk", (-3.65, 4.75, 0.48), (2.4, 0.85, 0.12), "wall_metal", "office", "prop")
    builder.box("office.laptop.base", (-3.65, 4.65, 0.63), (0.72, 0.48, 0.06), "plastic", "office", "interactive_prop")
    screen = builder.box("office.laptop.screen", (-3.65, 4.88, 0.98), (0.72, 0.05, 0.55), "screen", "office", "interactive_prop")
    screen.rotation_euler[0] = math.radians(-12.0)
    builder.box("office.diagnostics_monitor", (-4.85, 4.92, 1.28), (0.75, 0.07, 0.48), "screen", "office", "prop")
    builder.box("office.chair", (-3.65, 3.75, 0.5), (0.65, 0.65, 1.0), "plastic", "office", "prop")

    # Mission entities used by the tutorial objective system.
    builder.entity("player.start", (-3.4, -5.6, 0.2), "player_start", "crew_cabin", "Начальная позиция инженера")
    builder.entity("objective.lan_cable", (2.0, -3.0, 1.2), "lan_cable_pickup", "network_room", "Синий LAN-провод в открытом шкафу")
    builder.entity("objective.router_port", (4.05, -2.42, 1.55), "router_port", "network_room", "Порт роутера для кабеля")
    builder.entity("objective.switch_uplink", (4.05, -1.18, 1.55), "switch_uplink", "network_room", "Uplink-порт коммутатора")
    builder.entity("objective.laptop", (-3.65, 4.65, 0.75), "laptop_terminal", "office", "Ноутбук для проверки соединения")

    scene = {
        "format": "office-engineer-level-v1",
        "ship": "Тихое море",
        "coordinate_system": "blender-right-handed-z-up-meters",
        "enabled_bundled_addons": enabled_addons,
        "rooms": [
            {"name": name, "center": list(spec["center"]), "size": list(spec["size"]), "height": 3.0}
            for name, spec in rooms.items()
        ],
        "objects": builder.records,
    }

    json_path = Path(args.json)
    json_path.parent.mkdir(parents=True, exist_ok=True)
    json_path.write_text(json.dumps(scene, ensure_ascii=False, indent=2), encoding="utf-8")

    if args.glb:
        glb_path = Path(args.glb)
        glb_path.parent.mkdir(parents=True, exist_ok=True)
        bpy.ops.export_scene.gltf(filepath=str(glb_path), export_format="GLB", export_extras=True)

    print(f"quiet-sea map: {len(builder.records)} records -> {json_path}")
    return scene


if __name__ == "__main__":
    build_map(parse_args())
