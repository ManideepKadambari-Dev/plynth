import bmesh

from . import Step, clean_faces, count, materials, report, slot_name
from . import bevel as bevel_step
from .. import meshes, sweep_mesh, trim_slivers
from ..registry import BUILD_STEPS

ORDER = 90


# Builds every trim entry of every floor as one mesh object from its sweeps: skirting, cornices, casings, sills,
# railings and guards. A sweep that cannot be skinned gives trim_failed and the build goes on. With the project's
# own bevel width, sills get rounded edges. Then the faces with more than four corners, such as the profile at each
# open end, are split into triangles chosen for their shape. The objects then get their materials, since the
# materials step ran before them.
def run(ctx):
    width, segments, own = bevel_step.bevel_settings(ctx)
    made_objects = []
    for floor in ctx.params["floors"]:
        for entry in floor.get("trim", []):
            try:
                made = make_trim(ctx, floor, entry)
            except Exception as error:
                report(ctx, "trim_failed", "warning", "The %s %s could not be built: %s" % (
                    entry.get("kind", "trim"), entry.get("object", ""), error), floor["id"], entry.get("plan_id"))
                continue
            if made is not None:
                if own and width > 0 and entry.get("kind") == "sill":
                    bevel_step.bevel(ctx, floor["id"], made, width, segments,
                                     message="The edges of %s could not be rounded, so they stay sharp." % made.name,
                                     plan_id=entry.get("plan_id"), own_width=True, fallback=False)
                split_big_faces(made)
                made_objects.append(made)
                count(ctx, "trim", floor=floor["id"])
    materials.finish_late_objects(ctx, made_objects)


# Makes the object of one trim entry, named as the job says. Each sweep's mesh first loses the slivers it can lose
# (trim_slivers.tidy): close points made one and points added on the end faces. Returns None when it has no sweep
# left.
def make_trim(ctx, floor, entry):
    bm = bmesh.new()
    try:
        uv = meshes.uv_layer(bm)
        faces = 0
        for sweep in entry["sweeps"]:
            mesh = trim_slivers.tidy(sweep_mesh.sweep_mesh(sweep["sections"], bool(sweep["closed"])))
            verts = [bm.verts.new(p) for p in mesh["vertices"]]
            for face, corners in zip(mesh["faces"], mesh["uvs"]):
                made = bm.faces.new([verts[i] for i in face])
                made.material_index = 0
                for loop, (u, v) in zip(made.loops, corners):
                    loop[uv].uv = (u, v)
                faces += 1
        if faces == 0:
            bm.free()
            return None
        collection = ctx.state["collections"][floor["id"]]
        obj = meshes.make_object(entry["object"], bm, collection, entry["plan_id"], entry["plynth_kind"])
    except Exception:
        if bm.is_valid:
            bm.free()
        raise
    meshes.add_slots(obj, [slot_name(ctx, entry["slot"])])
    obj["plynth_trim"] = entry["kind"]
    return obj


# Splits the faces of an object with more than four corners into triangles chosen for their shape.
def split_big_faces(obj):
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    big = [face for face in bm.faces if len(face.verts) > clean_faces.MAX_SIDES]
    if big:
        clean_faces.triangulate_fair(bm, big)
        bm.to_mesh(obj.data)
        obj.data.update()
    bm.free()


BUILD_STEPS.register("trim", Step(ORDER, "Adding trim", run))
