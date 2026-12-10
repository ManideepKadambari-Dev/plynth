import bpy

from . import UNREAL, QualityCheck, finding, result
from .fbx_scale import base_name, restore, snapshot
from .. import scene
from ..registry import QUALITY_CHECKS

ORDER = 130
# How far a collision mesh may reach past the box of its mesh, in metres.
SLACK = 0.05
# The share of its mesh's box the collision meshes together must cover for the collision to match the shape.
MIN_COVER = 0.4


# Reads a parts file into the scene next to the existing objects and returns the mesh objects the import added. The
# caller removes them again.
def read_file(path):
    known = set(bpy.data.objects.keys())
    bpy.ops.import_scene.fbx(filepath=path)
    bpy.context.view_layer.update()
    return [o for o in bpy.data.objects if o.name not in known and o.type == "MESH"]


# Returns the volume of a (low, high) box.
def volume(box):
    size = [max(0.0, box[1][axis] - box[0][axis]) for axis in range(3)]
    return size[0] * size[1] * size[2]


# Returns the box that holds every box in the list.
def union(boxes):
    return ([min(b[0][axis] for b in boxes) for axis in range(3)], [max(b[1][axis] for b in boxes) for axis in range(3)])


# Fails when a part model that should have collision has no UCX_ mesh in the written parts file, when one that should
# have none has one, or when the file does not hold a model once. Warns when a collision mesh reaches more than SLACK
# metres past its mesh's box, or when the collision meshes together cover less than MIN_COVER of its mesh's box (a box or
# hull that does not match the part's shape). The import is removed again.
def run(ctx):
    records = ctx.state.get("part_model_records") or []
    files = [f for f in ctx.state.get("written_files", []) if f.get("role") == "parts"]
    if not records or not files or not ctx.state.get("written"):
        return result("skipped", "There are no part models, so their collision was not checked.")
    words = {r["mesh"]: r["model"]["collision"] for r in records}
    findings = []
    shapes = []
    before = snapshot()
    try:
        found = {}
        for entry in files:
            for obj in read_file(entry["path"]):
                found.setdefault(base_name(obj.name), []).append(obj)
        hulls = {}
        for name, objects in found.items():
            if name.startswith("UCX_"):
                owner = name[len("UCX_"):].rsplit("_", 1)[0]
                hulls.setdefault(owner, []).extend(objects)
        for mesh, word in sorted(words.items()):
            objects = found.get(mesh, [])
            if len(objects) != 1:
                findings.append(finding("The parts file holds %s %d times." % (mesh, len(objects)), mesh))
                continue
            mine = hulls.get(mesh, [])
            if word == "none":
                if mine:
                    findings.append(finding("%s should have no collision but has %d collision meshes." % (mesh, len(mine)), mesh))
                continue
            if not mine:
                findings.append(finding("%s has no UCX_ collision mesh in the parts file." % mesh, mesh))
                continue
            box = scene.world_bounds(objects)
            boxes = [scene.world_bounds([h]) for h in mine if len(h.data.vertices)]
            if not box or not boxes:
                continue
            reach = union(boxes)
            if any(reach[0][axis] < box[0][axis] - SLACK or reach[1][axis] > box[1][axis] + SLACK for axis in range(3)):
                shapes.append(finding("The collision of %s reaches outside its mesh." % mesh, mesh))
            elif volume(box) > 0.0 and volume(reach) < MIN_COVER * volume(box):
                shapes.append(finding("The collision of %s does not match its shape." % mesh, mesh))
    except Exception as error:
        findings.append(finding("The parts file could not be read back: %s" % error))
    finally:
        restore(before)
    if findings:
        return result("fail", "The collision of some part models is missing or wrong.", findings + shapes)
    if shapes:
        return result("warning", "The collision of some part models does not match their shape.", shapes)
    return result("pass", "Every part model has simple collision that matches its shape, or none where it is walked "
                          "through or tiny.")


QUALITY_CHECKS.register("part_collision", QualityCheck(ORDER, "file", "Part collision", run, (UNREAL,)))
