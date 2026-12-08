import os
import re

import bpy
from mathutils import Vector

from . import QualityCheck, finding, result
from .scale import bound_differences
from .. import scene
from ..registry import EXPORTERS, QUALITY_CHECKS

ORDER = 110
DATA_KINDS = ("objects", "meshes", "materials", "images", "cameras", "lights", "collections", "armatures")


# Returns the name without the number Blender adds to a repeated name.
def base_name(name):
    return re.sub(r"\.\d{3}$", "", name)


# Remembers the names of every data block of the kinds an import can add.
def snapshot():
    return {kind: set(getattr(bpy.data, kind).keys()) for kind in DATA_KINDS}


# Removes every data block that is not in the snapshot.
def restore(before):
    for kind in DATA_KINDS:
        collection = getattr(bpy.data, kind)
        for name in [n for n in collection.keys() if n not in before[kind]]:
            collection.remove(collection[name])


# Returns the classes of the property groups render engine add-ons attach to lights.
def light_setting_groups():
    names = {p.fixed_type.identifier for p in bpy.types.Light.bl_rna.properties if p.type == "POINTER"}
    return [c for c in bpy.types.PropertyGroup.__subclasses__() if c.bl_rna.identifier in names]


# Gives each light property group that lacks cast_shadow a stand in for it, because the FBX importer of Blender
# 5.2 still sets it and a file with lights could not be read back otherwise. Returns the groups it was added to.
def add_light_stand_ins():
    added = [c for c in light_setting_groups() if "cast_shadow" not in c.bl_rna.properties]
    for group in added:
        group.cast_shadow = bpy.props.BoolProperty()
    return added


# Returns the exporter id of a written file: the one the entry names, else the one whose extension the file has.
def format_of(entry):
    if entry.get("format"):
        return entry["format"]
    extension = os.path.splitext(entry["path"])[1].lower()
    for exporter_id, exporter in EXPORTERS.all():
        if exporter.extension == extension:
            return exporter_id
    return "fbx"


# Reads one written file back, next to the scene, and returns (mesh and light objects, walls bounds or None,
# bounds of every mesh by its name). The objects are the ones the import added. A GLB file goes through the glTF
# importer, every other file through the FBX importer.
def read_back(entry, walls):
    before = snapshot()
    known = set(before["objects"])
    if format_of(entry) == "glb":
        bpy.ops.import_scene.gltf(filepath=entry["path"])
    else:
        stand_ins = add_light_stand_ins()
        try:
            bpy.ops.import_scene.fbx(filepath=entry["path"])
        finally:
            for group in stand_ins:
                del group.cast_shadow
    bpy.context.view_layer.update()
    added = [o for o in bpy.data.objects if o.name not in known and o.type in ("MESH", "LIGHT")]
    found = [o for o in added if o.type == "MESH" and base_name(o.name) in walls]
    bounds = scene.world_bounds(found) if found else None
    each = {base_name(o.name): scene.world_bounds([o]) for o in added if o.type == "MESH" and len(o.data.vertices)}
    count = len(added)
    restore(before)
    return count, bounds, each


# Reads one written file through its exporter's inspect, without importing it, and returns what read_back returns,
# or None when the exporter has no inspect or it cannot read the file. The bounds are the ones the import would
# give, so the answer is the same.
def read_inspected(entry, walls):
    exporter = EXPORTERS.get(format_of(entry))
    if exporter is None or exporter.inspect is None:
        return None
    found = exporter.inspect(entry["path"])
    if found is None:
        return None
    meshes = [f for f in found if not f.get("light")]
    boxes = [(f["min"], f["max"]) for f in meshes if base_name(f["name"]) in walls]
    bounds = None
    if boxes:
        bounds = (Vector([min(b[0][axis] for b in boxes) for axis in range(3)]),
                  Vector([max(b[1][axis] for b in boxes) for axis in range(3)]))
    each = {base_name(f["name"]): (Vector(f["min"]), Vector(f["max"])) for f in meshes if f.get("points", 1)}
    return len(found), bounds, each


# Returns a sentence for each mesh of a file whose bounds read back differ from its bounds in the scene by more
# than the tolerance. A mesh the import named differently is passed over; the object count catches a lost one.
def mesh_differences(entry, each, tolerance):
    problems = []
    for name in entry["objects"]:
        obj = bpy.data.objects.get(name)
        if obj is None or obj.type != "MESH" or name not in each or not len(obj.data.vertices):
            continue
        want = scene.world_bounds([obj])
        got = each[name]
        if any(abs(g - w) > tolerance for side in (0, 1) for g, w in zip(got[side], want[side])):
            problems.append("%s reads back at another size or place than it has in the scene." % name)
    return problems


# Returns the bounds the walls had in the scene before a profile joined them into the meshes of a file, as
# (low, high), or None when no mesh of the file holds walls.
def joined_wall_bounds(ctx, entry):
    known = ctx.state.get("joined_wall_bounds", {})
    found = [known[name] for name in entry["objects"] if name in known]
    if not found:
        return None
    return ([min(b[0][axis] for b in found) for axis in range(3)],
            [max(b[1][axis] for b in found) for axis in range(3)])


# Reads every written file and fails unless the walls, taken together over all files, have
# the bounds the plan gives, every mesh reads back where it is in the scene, and the number of objects in each
# file matches what was written. Where a profile joined the walls with other meshes, a file that reads back
# like the scene counts with the bounds its walls had before joining. A file is read through its exporter's inspect
# where it can be, which needs a small part of the time and memory; otherwise it is imported next to the scene and
# what the import added is removed again.
def run(ctx):
    findings = []
    expected = ctx.params.get("expected_bounds")
    tolerance = ctx.params["limits"]["bounds_tolerance"]
    walls = {o.name for o in ctx.state["meshes"] if o.get("plynth_kind") == "walls"}
    low = [float("inf")] * 3
    high = [float("-inf")] * 3
    with_walls = []
    for entry in ctx.state["written_files"]:
        try:
            known = walls & set(entry["objects"])
            answer = read_inspected(entry, known)
            count, bounds, each = answer if answer is not None else read_back(entry, known)
        except Exception as error:
            findings.append(finding("%s could not be read back: %s" % (entry["file"], error), entry["file"]))
            continue
        if count != len(entry["objects"]):
            findings.append(finding("%s holds %d objects, %d were written." % (entry["file"], count,
                                                                              len(entry["objects"])), entry["file"]))
        differences = mesh_differences(entry, each, tolerance)
        findings += [finding("%s: %s" % (entry["file"], text), entry["file"]) for text in differences]
        if bounds is None and not differences:
            bounds = joined_wall_bounds(ctx, entry)
        if bounds is not None:
            with_walls.append(entry["file"])
            low = [min(a, b) for a, b in zip(low, bounds[0])]
            high = [max(a, b) for a, b in zip(high, bounds[1])]
    if expected is not None and with_walls:
        label = ", ".join(with_walls)
        findings += [finding("%s: %s" % (label, text), with_walls[0])
                     for text in bound_differences((low, high), expected, tolerance)]
    if findings:
        return result("fail", "A written file does not match the scene.", findings)
    return result("pass", "The written files read back with the right size and object count.")


QUALITY_CHECKS.register("fbx_scale", QualityCheck(ORDER, "file", "Written files match", run))
