import json
import os

import bpy

from . import Step, room_rules, will_write
from .opening_pieces import FILE_PROFILES, export_stem
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

# The rooms are found before the far version is baked (far_proxy, 28) and before the shell's objects are joined, while
# each room's floor is still its own object; the file is written after the openings file.
FIND_ORDER = 27.5
WRITE_ORDER = 66.5


# Returns the building's rooms for the room switch, worked out once from the room floors the build laid: a list of
# {"id", "z", "outlines"} in world space, and the room ids in index order (room_rules.room_order).
def table(ctx):
    found = ctx.state.get("rooms_table")
    if found is not None:
        return found
    rooms = []
    for obj in bpy.data.objects:
        if obj.type != "MESH" or obj.get("plynth_kind") != "floor" or not obj.get("plynth_id"):
            continue
        matrix = obj.matrix_world
        points = [matrix @ v.co for v in obj.data.vertices]
        if not points:
            continue
        outlines = [[(points[i].x, points[i].y) for i in face.vertices] for face in obj.data.polygons]
        rooms.append({"id": str(obj["plynth_id"]), "z": min(p.z for p in points), "outlines": outlines})
    order = room_rules.room_order(room["id"] for room in rooms)
    found = (rooms, order)
    ctx.state["rooms_table"] = found
    return found


# Returns a function that gives the room index of a window from the middle of its bounds and its outward normal.
def room_finder(ctx):
    rooms, order = table(ctx)
    return lambda centre, normal: room_rules.room_index(rooms, order, centre, normal)


# Writes <name>_rooms.json beside the building for the Unreal Engine profile: the room ids in index order, so the
# engine can match each light's Room: tag to the room index the windows carry. Nothing is written without rooms.
def write(ctx):
    ctx.state["rooms_output"] = None
    if ctx.state["profile_id"] not in FILE_PROFILES or not ctx.state.get("written") or not will_write(ctx):
        return
    _, order = table(ctx)
    if not order:
        return
    name = export_stem(ctx.params) + room_rules.ROOMS_SUFFIX
    text = json.dumps({"format": room_rules.ROOMS_FORMAT, "version": room_rules.ROOMS_VERSION, "rooms": order},
                      indent=2) + "\n"
    try:
        with open(os.path.join(ctx.params["output_folder"], name), "w", encoding="utf-8", newline="\n") as handle:
            handle.write(text)
    except Exception as error:
        raise WorkerError("export_failed", "%s could not be written: %s" % (name, error))
    ctx.state["rooms_output"] = {"data": name, "rooms": len(order)}


# Finds the rooms while their floors are their own objects (table).
def find(ctx):
    table(ctx)


EXPORT_STEPS.register("find_rooms", Step(FIND_ORDER, "Finding the rooms the windows light", find))
EXPORT_STEPS.register("write_rooms", Step(WRITE_ORDER, "Writing the rooms the windows light", write))
