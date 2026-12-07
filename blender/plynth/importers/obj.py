import bpy

from . import ImporterEntry, mtl
from ..registry import IMPORTERS


# Imports an OBJ file with Blender's default axes, so the file's front becomes -Y. The MTL statements Blender's
# importer leaves out (emission, sheen, coat, transmission, displacement, maps for them) are added afterwards.
def load(ctx, path):
    bpy.ops.wm.obj_import(filepath=path)
    mtl.apply(ctx, path)


IMPORTERS.register("obj", ImporterEntry((".obj",), load))
