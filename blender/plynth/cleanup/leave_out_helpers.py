import bpy

from . import Step
from .. import scene
from ..importers import helper_names
from ..registry import CLEANUP_STEPS

ORDER = 12
SHOWN = 6


# Returns the names as a short list for a message: the first few, then how many more.
def listed(names):
    if len(names) <= SHOWN:
        return ", ".join(names)
    return "%s and %d more" % (", ".join(names[:SHOWN]), len(names) - SHOWN)


# Removes the helpers a model file made for a game engine carries beside the model: its lower levels of detail,
# which would lie on top of the finest one, and its collision shapes, which would show as solid blocks. Plynth
# makes both itself for every export. An object that hangs from a removed one keeps its place. A removed_objects
# warning names what was left out.
def run(ctx):
    meshes = {obj.name: obj for obj in scene.mesh_objects(scene.scene_objects())}
    lods, collisions = helper_names.helpers(meshes)
    if not lods and not collisions:
        return
    bpy.context.view_layer.update()
    gone = {meshes[name] for name in lods + collisions}
    places = [(obj, obj.matrix_world.copy()) for obj in scene.scene_objects()
              if obj.parent in gone and obj not in gone]
    for obj, world in places:
        obj.parent = None
        obj.matrix_world = world
    for obj in gone:
        bpy.data.objects.remove(obj, do_unlink=True)
    bpy.context.view_layer.update()
    parts = []
    if lods:
        parts.append("%d lower level%s of detail (%s)" % (len(lods), "" if len(lods) == 1 else "s", listed(lods)))
    if collisions:
        parts.append("%d collision shape%s (%s)" % (len(collisions), "" if len(collisions) == 1 else "s",
                                                    listed(collisions)))
    ctx.warn("removed_objects", "Left out %s: Plynth makes its own for every export." % " and ".join(parts))


CLEANUP_STEPS.register("leave_out_helpers", Step(ORDER, "Leaving out engine helpers", run))
