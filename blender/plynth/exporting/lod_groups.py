import bpy
import numpy as np
from mathutils import Matrix

from . import Step, will_write
from . import lod_group_rules as rules
from .groups import is_standalone
from .lod_rules import LOD_KIND, lod_class
from .lods import face_counts, simplified_mesh, triangle_count
from ..registry import EXPORT_STEPS

ORDER = 59.5


# Returns the numbers of the points of a mesh the decimation may merge: every point that is not on a border, a seam,
# a sharp edge or the edge of a UV island (lod_group_rules.pinned_points).
def free_points(mesh):
    points, edges, loops, faces = len(mesh.vertices), len(mesh.edges), len(mesh.loops), len(mesh.polygons)
    pairs = np.zeros(edges * 2, dtype=np.int64)
    mesh.edges.foreach_get("vertices", pairs)
    seams = np.zeros(edges, dtype=bool)
    mesh.edges.foreach_get("use_seam", seams)
    loop_edges = np.zeros(loops, dtype=np.int64)
    mesh.loops.foreach_get("edge_index", loop_edges)
    loop_points = np.zeros(loops, dtype=np.int64)
    mesh.loops.foreach_get("vertex_index", loop_points)
    sizes = np.zeros(faces, dtype=np.int64)
    mesh.polygons.foreach_get("loop_total", sizes)
    normals = np.zeros(faces * 3, dtype=np.float64)
    mesh.polygons.foreach_get("normal", normals)
    uv = None
    if len(mesh.uv_layers):
        uv = np.zeros(loops * 2, dtype=np.float64)
        mesh.uv_layers[0].uv.foreach_get("vector", uv)
        uv = uv.reshape(-1, 2)
    pinned = rules.pinned_points(points, pairs.reshape(-1, 2), loop_edges, np.repeat(np.arange(faces), sizes),
                                 loop_points, normals.reshape(-1, 3), seams, uv)
    return np.nonzero(~pinned)[0]


# Makes the simpler meshes of one object, at most one for each ratio, each from the full mesh and each only when it
# is simpler enough than the one before. Returns the meshes and the triangle counts (the full mesh's first), or
# None when the object gets none.
def simplify(obj):
    base = triangle_count(obj.data)
    ratios = rules.level_ratios(base)
    free = free_points(obj.data) if ratios else []
    if not len(free):
        return None
    meshes = []
    counts = [base]
    for ratio in ratios:
        mesh = simplified_mesh(obj, ratio, free)
        count = triangle_count(mesh)
        if not rules.worth_keeping(counts[-1], count):
            bpy.data.meshes.remove(mesh)
            break
        meshes.append(mesh)
        counts.append(count)
    return (meshes, counts) if meshes else None


# Puts the object under a new empty of its own name that is the LOD group, with the object itself as level 0 (its
# name with _LOD0) and one object for each simpler mesh as the next levels. The empty takes the object's parent and
# place, and the levels sit at its origin, so nothing moves. Returns the empty and the level objects.
def make_group(obj, meshes):
    name = obj.name
    collections = list(obj.users_collection)
    parent, inverse, basis = obj.parent, obj.matrix_parent_inverse.copy(), obj.matrix_basis.copy()
    obj.name = rules.level_name(name, 0)
    group = bpy.data.objects.new(name, None)
    for collection in collections:
        collection.objects.link(group)
    group.empty_display_type = "PLAIN_AXES"
    group.empty_display_size = 0.1
    group.parent = parent
    group.matrix_parent_inverse = inverse
    group.matrix_basis = basis
    group["fbx_type"] = rules.GROUP_TYPE
    group["plynth_kind"] = rules.GROUP_KIND
    group["plynth_id"] = obj.get("plynth_id") or ""
    obj.parent = group
    obj.matrix_parent_inverse = Matrix()
    obj.matrix_basis = Matrix()
    obj["plynth_lod_level"] = 0
    levels = []
    for level, mesh in enumerate(meshes, start=1):
        twin = bpy.data.objects.new(rules.level_name(name, level), mesh)
        for collection in collections:
            collection.objects.link(twin)
        twin.parent = group
        twin["plynth_kind"] = LOD_KIND
        twin["plynth_lod_of"] = obj.name
        twin["plynth_lod_level"] = level
        twin["plynth_id"] = obj.get("plynth_id") or ""
        twin.vertex_groups.clear()
        levels.append(twin)
    group["plynth_lod_levels"] = len(levels) + 1
    return group, levels


# Gives each exported mesh that is worth it the levels of an LOD group, when the job asks (params lod_groups, which
# only the plain export sets). Meshes of the kinds in lod_group_rules.SKIPPED_KINDS, glass, meshes with glass and solid
# faces together and meshes under MIN_TRIANGLES get none. The full mesh is never changed. Objects that share one mesh
# share its simpler meshes. ctx.state["lod_group_members"] maps the name of each full mesh object (its _LOD0 name) to
# its group empty and level objects, which the file step adds to its group's file; the counts are in the lods
# report.
def run(ctx):
    ctx.state["lod_group_members"] = {}
    if not ctx.params.get("lod_groups") or not will_write(ctx):
        return
    report = ctx.state.setdefault("lod_report", {"meshes": 0, "objects": 0, "files": [], "entries": [], "mixed": []})
    made = {}
    for obj in sorted(ctx.state["meshes"], key=lambda o: o.name):
        if obj.type != "MESH" or is_standalone(obj) or obj.parent is not None and obj.parent.type == "ARMATURE":
            continue
        faces, clear = face_counts(obj.data)
        klass = lod_class(list(obj.get("plynth_part_kinds") or []), faces, clear)
        if not rules.wants_levels(obj.get("plynth_kind"), klass):
            continue
        key = obj.data.as_pointer()
        if key not in made:
            made[key] = simplify(obj)
        if made[key] is None:
            continue
        meshes, counts = made[key]
        group, levels = make_group(obj, meshes)
        ctx.state["lod_group_members"][obj.name] = [group] + levels
        report["meshes"] += 1
        report["objects"] += len(levels)
        report["entries"].append({"mesh": group.name, "kind": "furniture" if klass == "furniture" else "solid",
                                  "triangles": counts})
    report["level_triangles"] = rules.level_totals(report["entries"])
    if not report["entries"]:
        del report["level_triangles"]


# Returns the objects of a file with the LOD group empty and the simpler levels of each full mesh added after them.
def with_levels(ctx, objects):
    members = ctx.state.get("lod_group_members") or {}
    extra = []
    for obj in objects:
        extra += members.get(obj.name, [])
    return list(objects) + extra


EXPORT_STEPS.register("lod_groups", Step(ORDER, "Making the distance versions of the meshes", run))
