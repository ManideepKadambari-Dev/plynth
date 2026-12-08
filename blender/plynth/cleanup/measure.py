import bpy

from . import Step, default_material
from .. import scene
from ..registry import CLEANUP_STEPS

ORDER = 80


# Returns one entry for each mesh object: its name, the names of the materials in its slots and its triangles.
# Every slot has a name, so the list lines up with the slot numbers; a slot still empty is named Default.
def parts_of(objects):
    parts = []
    for obj in sorted(objects, key=lambda item: item.name):
        obj.data.calc_loop_triangles()
        names = [slot.material.name if slot.material is not None else default_material.NAME
                 for slot in obj.material_slots]
        parts.append({"name": obj.name, "materials": names, "triangles": len(obj.data.loop_triangles)})
    return parts


# Measures the model: size, triangles, objects, materials and parts.
def run(ctx):
    bpy.context.view_layer.update()
    objects = scene.mesh_objects(scene.scene_objects())
    ctx.state.update(scene.describe(objects))
    ctx.state["parts"] = parts_of(objects)


CLEANUP_STEPS.register("measure", Step(ORDER, "Measuring", run))
