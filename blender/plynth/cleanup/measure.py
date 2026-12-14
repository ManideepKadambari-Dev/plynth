import bpy

from . import Step, default_material, piece_rules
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


# Returns the separate pieces of each material of the objects, in the asset's frame (issue 294): where a lamp's bulb,
# tube or diffuser is and how big, so its light can sit inside it.
def pieces_of(objects):
    faces = {}
    points = {}
    for number, obj in enumerate(sorted(objects, key=lambda item: item.name)):
        matrix = obj.matrix_world
        scale = abs(matrix.to_3x3().determinant()) ** (2.0 / 3.0)
        mesh = obj.data
        for vertex in mesh.vertices:
            points[(number, vertex.index)] = tuple(matrix @ vertex.co)
        names = [slot.material.name if slot.material is not None else default_material.NAME
                 for slot in obj.material_slots] or [default_material.NAME]
        for polygon in mesh.polygons:
            name = names[min(polygon.material_index, len(names) - 1)]
            faces.setdefault(name, []).append(([(number, index) for index in polygon.vertices], polygon.area * scale))
    return piece_rules.material_pieces(faces, points)


# Measures the model: size, triangles, objects, materials, parts and the pieces of each material.
def run(ctx):
    bpy.context.view_layer.update()
    objects = scene.mesh_objects(scene.scene_objects())
    ctx.state.update(scene.describe(objects))
    ctx.state["parts"] = parts_of(objects)
    ctx.state["pieces"] = pieces_of(objects)


CLEANUP_STEPS.register("measure", Step(ORDER, "Measuring", run))
