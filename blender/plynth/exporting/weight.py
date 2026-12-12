import os

import bpy

from . import COLLISION_KIND, Step
from . import texture_kinds
from ..registry import EXPORT_STEPS

# After the files are written and checked, before the textures inside the files leave the Textures folder.
ORDER = 71
COUNT_KEYS = ("meshes", "objects", "stored_triangles", "slots", "textures", "texture_bytes", "texture_memory")


# Returns the channels a written picture has: a PNG's from its header, three for a JPEG, four otherwise.
def file_channels(path):
    extension = os.path.splitext(path)[1].lower()
    if extension == ".png":
        info = texture_kinds.png_info(path)
        if info is not None and info["channels"]:
            return info["channels"]
    return 3 if extension in (".jpg", ".jpeg") else 4


# Counts the triangles of a mesh.
def mesh_triangles(mesh):
    mesh.calc_loop_triangles()
    return len(mesh.loop_triangles)


# Counts what the written meshes cost an engine: the placed objects, the mesh data written (a shared mesh once),
# the triangles stored (a shared mesh once), the triangles every placement draws and the material slots over every
# placed object. Collision meshes, lights and the simpler LOD levels are left out: an engine draws one level at a time.
def mesh_counts(objects):
    meshes = {}
    placed = 0
    slots = 0
    drawn = 0
    for obj in objects:
        if obj.type != "MESH" or obj.get("plynth_kind") in (COLLISION_KIND, "lod"):
            continue
        placed += 1
        slots += len(obj.material_slots)
        key = obj.data.as_pointer()
        if key not in meshes:
            meshes[key] = mesh_triangles(obj.data)
        drawn += meshes[key]
    return {"meshes": len(meshes), "objects": placed, "stored_triangles": sum(meshes.values()), "slots": slots,
            "drawn_triangles": drawn}


# Returns the objects of every written file, each once.
def written_objects(ctx):
    found = []
    seen = set()
    for entry in ctx.state.get("written_files", []):
        for name in entry.get("objects", []):
            obj = bpy.data.objects.get(name)
            if obj is not None and name not in seen:
                seen.add(name)
                found.append(obj)
    return found


# Adds up the pictures of the export after the cuts and as they would have been without them. files are the
# texture_files entries; texture is the step's record (textures.py, ctx.state["texture_weight"]); left_out the
# files no written material shows any more, which a file holding its pictures does not hold.
def texture_counts(files, folder, texture, left_out):
    after = {"textures": 0, "texture_bytes": 0, "texture_memory": 0}
    before = {"textures": 0, "texture_bytes": 0, "texture_memory": 0}
    orm_files = 0
    for entry in files:
        path = os.path.join(folder, entry["file"])
        memory = texture_kinds.texture_memory(entry["width"], entry["height"], file_channels(path))
        entry["memory"] = int(memory)
        if entry["file"] not in left_out:
            after["textures"] += 1
            after["texture_bytes"] += int(entry["bytes"])
            after["texture_memory"] += memory
        if entry.get("packed"):
            orm_files += 1
            continue
        was = texture["before"].get(entry["file"]) if texture else None
        before["textures"] += 1
        before["texture_bytes"] += int(was["bytes"]) if was else int(entry["bytes"])
        before["texture_memory"] += int(was["memory"]) if was else memory
    for extra in (texture or {}).get("extra_before", []):
        before["textures"] += 1
        before["texture_bytes"] += int(extra["bytes"])
        before["texture_memory"] += int(extra["memory"])
    return after, before, orm_files


# Measures the weight of the written export (issue 182): what it costs an engine now and what it would have cost
# without the lossless cuts, with what each cut took. Kept in ctx.state["weight"] for the result; nothing when
# nothing was written.
def run(ctx):
    ctx.state["weight"] = None
    if not ctx.state.get("written"):
        return
    meshes = mesh_counts(written_objects(ctx))
    texture = ctx.state.get("texture_weight") or {}
    embedded = bool(ctx.params.get("embed_textures"))
    left_out = set(texture.get("unused", [])) if embedded else set()
    folder = os.path.join(ctx.params["output_folder"], ctx.params["textures_folder"])
    after_textures, before_textures, orm_files = texture_counts(ctx.state.get("texture_files", []), folder, texture,
                                                                left_out)
    cuts_mesh = ctx.state.get("lighten_cuts") or {}
    shared = int(ctx.state.get("shared_meshes", 0))
    after = {"meshes": meshes["meshes"], "objects": meshes["objects"], "stored_triangles": meshes["stored_triangles"],
             "slots": meshes["slots"]}
    after.update(after_textures)
    before = {"meshes": meshes["meshes"] + shared, "objects": meshes["objects"],
              "stored_triangles": meshes["drawn_triangles"] + int(cuts_mesh.get("duplicate_triangles", 0)),
              "slots": meshes["slots"] + int(cuts_mesh.get("merged_slots", 0))}
    before.update(before_textures)
    cuts = {"shared_meshes": shared, "merged_slots": int(cuts_mesh.get("merged_slots", 0)),
            "constant_textures": int(texture.get("constant", 0)), "grey_textures": int(texture.get("grey", 0)),
            "opaque_alpha_dropped": int(texture.get("opaque", 0)),
            "duplicate_textures": int(texture.get("duplicates", 0)),
            "duplicate_faces": int(cuts_mesh.get("duplicate_faces", 0)),
            "unused_uv_layers": int(cuts_mesh.get("unused_uv_layers", 0)),
            "unused_colour_layers": int(cuts_mesh.get("unused_colour_layers", 0)), "packed_orm": orm_files}
    ctx.state["weight"] = {"before": {key: int(before[key]) for key in COUNT_KEYS},
                           "after": {key: int(after[key]) for key in COUNT_KEYS}, "cuts": cuts}


EXPORT_STEPS.register("weight", Step(ORDER, "Measuring what the export costs an engine", run))
