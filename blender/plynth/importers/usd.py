import bpy

from . import ImporterEntry, hints
from ..registry import IMPORTERS

# What is asked of Blender's USD importer. The stage's own units and up axis are applied, so a file in
# centimetres with Y up arrives in metres with Z up. Meshes come with every UV set, colour set and attribute;
# materials are read from their preview surface; textures inside a .usdz are packed, and the cleanup writes them
# out. Only what a render shows is read: the render purpose, not guides or proxies. Cameras, lights, skeletons
# and volumes are left out, as the cleanup would remove them. An option this Blender does not have is left out.
OPTIONS = {
    "import_meshes": True, "import_curves": True, "import_shapes": True, "import_materials": True,
    "import_cameras": False, "import_lights": False, "import_volumes": False, "import_skeletons": False,
    "import_blendshapes": False, "import_points": False,
    "import_render": True, "import_guide": False, "import_proxy": False, "import_visible_only": True,
    "import_usd_preview": True, "set_material_blend": True, "import_all_materials": False,
    "mtl_name_collision_mode": "MAKE_UNIQUE", "import_textures_mode": "IMPORT_PACK",
    "read_mesh_uvs": True, "read_mesh_colors": True, "read_mesh_attributes": True,
    "support_scene_instancing": True, "apply_unit_conversion_scale": True, "scale": 1.0,
    "set_frame_range": False, "create_collection": False, "relative_path": False,
}


# Returns the options of OPTIONS that this Blender's USD importer has.
def known_options():
    have = {prop.identifier for prop in bpy.ops.wm.usd_import.get_rna_type().properties}
    return {name: value for name, value in OPTIONS.items() if name in have}


# Imports a USD file (.usd, .usda, .usdc or .usdz). Instances come in as collection instances, which the cleanup
# makes real. A glowing material gets a strength, as for the other formats.
def load(ctx, path):
    bpy.ops.wm.usd_import(filepath=path, **known_options())
    hints.fix_scene_emission()


IMPORTERS.register("usd", ImporterEntry((".usd", ".usda", ".usdc", ".usdz"), load))
