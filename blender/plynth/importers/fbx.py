import bpy

from . import ImporterEntry, hints
from ..registry import IMPORTERS


# Imports an FBX file. Blender applies the file's own unit scale. The emissive, specular, transparency and bump
# properties come in through Blender's importer as Principled inputs; a glowing material gets a strength.
def load(ctx, path):
    bpy.ops.import_scene.fbx(filepath=path)
    hints.fix_scene_emission()


IMPORTERS.register("fbx", ImporterEntry((".fbx",), load))
