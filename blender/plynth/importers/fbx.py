from . import ImporterEntry, hints
from ..exporters import fbx as fbx_file
from ..registry import IMPORTERS


# Imports an FBX file. Blender applies the file's own unit scale. The emissive, specular, transparency and bump
# properties come in through Blender's importer as Principled inputs; a glowing material gets a strength. The file
# is read with the light stand ins in place, since Blender 5.2's FBX importer stops on a file with lights otherwise.
def load(ctx, path):
    fbx_file.read_back(path)
    hints.fix_scene_emission()


IMPORTERS.register("fbx", ImporterEntry((".fbx",), load))
