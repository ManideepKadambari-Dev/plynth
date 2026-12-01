import bpy

from . import Step
from .. import scene
from ..registry import CLEANUP_STEPS

ORDER = 80


# Returns one entry for each mesh object: its name, the names of the materials in its slots and its triangles.
def parts_of(objects):
    parts = []
    for obj in sorted(objects, key=lambda item: item.name):
        obj.data.calc_loop_triangles()
        names = [slot.material.name for slot in obj.material_slots if slot.material is not None]
        parts.append({"name": obj.name, "materials": names, "triangles": len(obj.data.loop_triangles)})
    return parts


# Measures the model: size, triangles, objects, materials and parts.
def run(ctx):
    bpy.context.view_layer.update()
    objects = scene.mesh_objects(scene.scene_objects())
    ctx.state.update(scene.describe(objects))
    ctx.state["parts"] = parts_of(objects)


CLEANUP_STEPS.register("measure", Step(ORDER, "Measuring", run))
