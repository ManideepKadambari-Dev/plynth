import bpy

from . import Step, room_rules
from ..registry import EXPORT_STEPS

# The rooms are found before the far version is baked (far_proxy, 28) and before the shell's objects are joined, while
# each room's floor is still its own object.
FIND_ORDER = 27.5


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


# Finds the rooms while their floors are their own objects (table).
def find(ctx):
    table(ctx)


EXPORT_STEPS.register("find_rooms", Step(FIND_ORDER, "Finding the rooms the windows light", find))
