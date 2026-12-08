import os
import re

import bpy
from mathutils import Vector

from . import QualityCheck, finding, result
from .scale import bound_differences
from .. import scene
from ..exporters.fbx import add_light_stand_ins, light_setting_groups  # noqa: F401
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
# bounds of every mesh by its name). The objects are the ones the import added. The file goes through its
# exporter's read_back, so each format brings its own importer.
def read_back(entry, walls):
    exporter = EXPORTERS.get(format_of(entry))
    if exporter is None or exporter.read_back is None:
        raise RuntimeError("the exporter '%s' cannot read its files back" % format_of(entry))
    before = snapshot()
    known = set(before["objects"])
    exporter.read_back(entry["path"])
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
