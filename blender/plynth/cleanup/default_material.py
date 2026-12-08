import bpy

from . import Step
from .. import scene
from ..registry import CLEANUP_STEPS

ORDER = 76
NAME = "Default"
# Blender's own default surface: base color 0.8 linear, roughness 0.5, metallic 0.
BASE_COLOR = (0.8, 0.8, 0.8, 1.0)
ROUGHNESS = 0.5
METALLIC = 0.0


# Returns the material every piece without one gets, made once with Blender's own default surface.
def default_material():
    material = bpy.data.materials.get(NAME)
    if material is not None:
        return material
    material = bpy.data.materials.new(NAME)
    material.use_nodes = True
    shader = next(node for node in material.node_tree.nodes if node.bl_idname == "ShaderNodeBsdfPrincipled")
    shader.inputs["Base Color"].default_value = BASE_COLOR
    shader.inputs["Roughness"].default_value = ROUGHNESS
    shader.inputs["Metallic"].default_value = METALLIC
    return material


# Says whether an object has a slot without a material, or no slot at all.
def has_none(obj):
    return not obj.material_slots or any(slot.material is None for slot in obj.material_slots)


# Gives every empty slot of a mesh piece, and every piece without a slot, the material Default, so the faces
# on an empty slot look in the library as they did in the source and no slot is left empty. Slots that have a
# material are left alone.
def run(ctx):
    bare = [obj for obj in scene.mesh_objects(scene.scene_objects()) if has_none(obj)]
    if not bare:
        return
    material = default_material()
    for obj in bare:
        if obj.material_slots:
            for slot in obj.material_slots:
                if slot.material is None:
                    slot.material = material
        else:
            obj.data.materials.append(material)
    names = ", ".join(sorted(obj.name for obj in bare))
    print("Gave the material %s to %d piece%s without one: %s" % (NAME, len(bare), "" if len(bare) == 1 else "s", names))


CLEANUP_STEPS.register("default_material", Step(ORDER, "Giving pieces without a material the default", run))
