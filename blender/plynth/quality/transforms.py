import bpy

from . import QualityCheck, finding, result
from ._common import exported_objects, plan_id
from ..registry import QUALITY_CHECKS

ORDER = 40
TOLERANCE = 1e-6


# Says whether a matrix is the identity.
def is_identity(matrix):
    return all(abs(matrix[r][c] - (1.0 if r == c else 0.0)) <= TOLERANCE for r in range(4) for c in range(4))


# The pass message. Before the file is written every object sits at the origin; repeated items then share one mesh
# placed by their transform (DESIGN 7.16), unless the job turns that off.
def pass_message(params):
    if ((params or {}).get("shaping") or {}).get("share_repeats", True) is False:
        return "Every object has an identity transform and no parent."
    return ("Every object has applied transforms and no parent. Repeated items share one mesh in the file, placed by "
            "their transform.")


# Fails for an exported object whose transform is not the identity or that has a parent.
def run(ctx):
    bpy.context.view_layer.update()
    findings = []
    for obj in exported_objects(ctx):
        if obj.parent is not None:
            findings.append(finding("%s has a parent (%s)." % (obj.name, obj.parent.name), obj.name, plan_id(obj)))
        elif not is_identity(obj.matrix_world):
            findings.append(finding("%s is moved, turned or scaled. Apply its transform." % obj.name, obj.name,
                                    plan_id(obj)))
    if findings:
        return result("fail", "Some objects do not sit at the origin with applied transforms.", findings)
    return result("pass", pass_message(ctx.params))


QUALITY_CHECKS.register("transforms", QualityCheck(ORDER, "scene", "Pivots and applied transforms", run))
