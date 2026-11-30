import re

import bpy

from . import UNREAL, QualityCheck, finding, result
from .fbx_scale import base_name, restore, snapshot
from .transforms import is_identity
from ..exporting import shape_rules
from ..registry import QUALITY_CHECKS

ORDER = 125


# Reads the instances file into the scene next to the existing objects and returns the mesh objects the import
# added. The caller removes them again.
def read_instances(path):
    known = set(bpy.data.objects.keys())
    bpy.ops.import_scene.fbx(filepath=path)
    bpy.context.view_layer.update()
    return [o for o in bpy.data.objects if o.name not in known and o.type == "MESH"]


# Fails unless the instances file holds every instance mesh once with an identity transform, and every item or
# set dressing mesh has a UCX_ collision mesh in it. Skipped when the job does not ask for instances, nothing
# was written or no instance mesh was made. The import is removed again.
def run(ctx):
    shaping = ctx.params.get("shaping") or {}
    made = ctx.state.get("instances_output")
    path = ctx.state.get("instances_path")
    if not shaping.get("instances") or not ctx.state.get("written") or not made or not path:
        return result("skipped", "There is no instances file, so it was not checked.")
    findings = []
    before = snapshot()
    try:
        found = {}
        for obj in read_instances(path):
            found.setdefault(base_name(obj.name), []).append(obj)
        for mesh in made["meshes"]:
            name = mesh["name"]
            objects = found.get(name, [])
            if len(objects) != 1:
                findings.append(finding("The instances file holds %s %d times." % (name, len(objects)), name))
                continue
            if not is_identity(objects[0].matrix_world):
                findings.append(finding("%s is moved, turned or scaled in the instances file." % name, name))
            hull = re.compile(r"^UCX_%s_\d+$" % re.escape(name))
            if shape_rules.wants_hull(mesh["kind"]) and not any(hull.match(base_name(n)) for n in found):
                findings.append(finding("%s has no UCX_ collision mesh in the instances file." % name, name))
    except Exception as error:
        findings.append(finding("The instances file could not be read back: %s" % error))
    finally:
        restore(before)
    if findings:
        return result("fail", "The instances file does not match the repeated assets.", findings)
    return result("pass", "The instances file holds every repeated asset once, at its own origin, with collision.")


QUALITY_CHECKS.register("instances_file", QualityCheck(ORDER, "file", "Repeated assets", run, (UNREAL,)))
