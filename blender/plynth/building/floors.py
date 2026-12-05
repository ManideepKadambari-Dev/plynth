import bmesh

from . import Step, clean_faces, count, slot_name
from .. import meshes
from ..registry import BUILD_STEPS

ORDER = 30


# Lays a floor and a ceiling in every room that closes, one object each, from the room's floor and ceiling
# polygons (which have the stair holes cut out).
def run(ctx):
    for floor in ctx.params["floors"]:
        collection = ctx.state["collections"][floor["id"]]
        for room in floor["rooms"]:
            make_surface(ctx, room, floor, collection, "Floor", room["floor_z"], True)
            make_surface(ctx, room, floor, collection, "Ceiling", room["ceiling_z"], False)
            count(ctx, "rooms", floor=floor["id"])


# Makes the floor or the ceiling object of one room: world UVs, mirrored in Y for ceilings. Nothing is made when a
# stair shaft takes the whole surface.
def make_surface(ctx, room, floor, collection, kind, z, up):
    polygons = room["polygons"] if up else room["ceiling_polygons"]
    if not polygons:
        return None
    bm = bmesh.new()
    name = slot_name(ctx, room["%s_slot" % kind.lower()])
    for polygon in polygons:
        faces = meshes.add_flat(bm, polygon["outline"], polygon["holes"], z, up)
        meshes.world_uvs(bm, faces, flip_y=not up)
    obj = meshes.make_object("%s_%s_%s" % (floor["id"], room["id"], kind), bm, collection, room["id"],
                             kind.lower())
    meshes.add_slots(obj, [name])
    clean_faces.clean_object(obj)
    return obj


BUILD_STEPS.register("floors", Step(ORDER, "Laying floors and ceilings", run))
