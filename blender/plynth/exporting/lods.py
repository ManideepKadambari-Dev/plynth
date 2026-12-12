import bpy
import numpy as np

from . import Step, will_write
from .glass_rules import BUILDING_MARK
from .lod_rules import LOD_KIND, lod_class, lod_name, lod_ratios, wants_versions, worth_keeping
from ..registry import EXPORT_STEPS

ORDER = 56


# Says whether a material lets light through (the build's glass and any opacity map put it in blended mode).
def is_translucent(material):
    if material is None:
        return False
    if hasattr(material, "surface_render_method"):
        return material.surface_render_method == "BLENDED"
    return getattr(material, "blend_method", "OPAQUE") in ("BLEND", "HASHED")


# Counts the faces of a mesh and how many of them show a see-through material.
def face_counts(mesh):
    total = len(mesh.polygons)
    if not total:
        return 0, 0
    indexes = np.zeros(total, dtype=np.int64)
    mesh.polygons.foreach_get("material_index", indexes)
    clear = np.array([is_translucent(m) for m in mesh.materials] + [False], dtype=bool)
    clamped = np.where(indexes < len(mesh.materials), indexes, len(mesh.materials))
    return total, int(np.count_nonzero(clear[clamped]))


# Counts the triangles of a mesh.
def triangle_count(mesh):
    mesh.calc_loop_triangles()
    return len(mesh.loop_triangles)


# Makes a simpler copy of an object's mesh that keeps ratio of its triangles, its material slots and its UVs.
# free, when given, lists the points the decimation may merge; every other point stays (the decimate modifier only
# works on the points of its vertex group). Returns the new mesh.
def simplified_mesh(obj, ratio, free=None):
    twin = obj.copy()
    twin.data = obj.data.copy()
    bpy.context.scene.collection.objects.link(twin)
    try:
        modifier = twin.modifiers.new("plynth_lod", "DECIMATE")
        modifier.decimate_type = "COLLAPSE"
        modifier.ratio = ratio
        if free is not None:
            group = twin.vertex_groups.new(name="plynth_free")
            group.add([int(i) for i in free], 1.0, "REPLACE")
            modifier.vertex_group = group.name
            modifier.vertex_group_factor = 1.0
        graph = bpy.context.evaluated_depsgraph_get()
        mesh = bpy.data.meshes.new_from_object(twin.evaluated_get(graph), preserve_all_data_layers=True,
                                               depsgraph=graph)
    finally:
        data = twin.data
        bpy.data.objects.remove(twin, do_unlink=True)
        bpy.data.meshes.remove(data)
    return mesh


# Makes the distance versions of one mesh object, nearest first, at most limit of them, and links each into the
# collections of the object. Returns the new objects and their triangle counts (the object's own count first).
def make_versions(obj, limit=None):
    base = triangle_count(obj.data)
    made = []
    counts = [base]
    for ratio in lod_ratios(base, limit):
        mesh = simplified_mesh(obj, ratio)
        count = triangle_count(mesh)
        if not worth_keeping(counts[-1], count):
            bpy.data.meshes.remove(mesh)
            break
        name = lod_name(obj.name, len(made) + 1)
        mesh.name = name
        twin = bpy.data.objects.new(name, mesh)
        twin.matrix_world = obj.matrix_world
        for collection in obj.users_collection:
            collection.objects.link(twin)
        twin["plynth_kind"] = LOD_KIND
        twin["plynth_lod_of"] = obj.name
        twin["plynth_id"] = obj.get("plynth_id") or ""
        made.append(twin)
        counts.append(count)
    return made, counts


# Writes simpler versions of each exported mesh that the engine will not draw with its own detail system:
# see-through meshes, and with shaping.nanite false (a quality target without Nanite) every mesh. Any mesh that
# holds see-through faces beside solid ones gets none. A mesh gets at most shaping.lod_count versions (3 when the
# job does not say). The building's joined glass mesh gets none, as simplifying all its panes together would break
# them. Runs only for a profile that asks for them and only when the files will be written. The
# versions are written one by one by write_lods.py as <mesh>_LOD1, _LOD2 and so on, and are left out of the
# counts of the building.
def run(ctx):
    ctx.state["lod_objects"] = []
    ctx.state["lod_report"] = {"meshes": 0, "objects": 0, "files": [], "entries": [], "mixed": []}
    if not getattr(ctx.state["profile"], "lods", False) or not will_write(ctx):
        return
    shaping = ctx.params.get("shaping") or {}
    nanite = bool(shaping.get("nanite", True))
    limit = int(shaping.get("lod_count", 3))
    report = ctx.state["lod_report"]
    for obj in sorted(ctx.state["meshes"], key=lambda o: o.name):
        if obj.type != "MESH" or obj.get("plynth_kind") == "kit" or obj.get(BUILDING_MARK):
            continue
        faces, clear = face_counts(obj.data)
        kind = lod_class(list(obj.get("plynth_part_kinds") or []), faces, clear)
        if kind == "mixed":
            report["mixed"].append(obj.name)
        if not wants_versions(kind, nanite) or limit <= 0:
            continue
        made, counts = make_versions(obj, limit)
        if not made:
            continue
        ctx.state["lod_objects"] += made
        report["meshes"] += 1
        report["objects"] += len(made)
        report["entries"].append({"mesh": obj.name, "kind": kind or "solid", "triangles": counts})


EXPORT_STEPS.register("lods", Step(ORDER, "Making the distance versions", run))
