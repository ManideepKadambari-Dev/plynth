import bpy

from . import ExporterEntry, glb_read
from ..registry import EXPORTERS

# The options every GLB of Plynth is written with: binary glTF 2.0 in metres, Y up, modifiers applied, every map of
# the materials with the pictures inside the file in their own format at full size, the plynth_ properties as
# extras. No Draco, meshopt or other compression that loses anything, and no vertex colours a material does not
# read, because glTF viewers multiply the base colour by them. Objects that share one mesh share it in the file.
OPTIONS = {
    "export_format": "GLB",
    "export_yup": True,
    "export_apply": True,
    "export_extras": True,
    "export_texcoords": True,
    "export_normals": True,
    "export_tangents": False,
    "export_materials": "EXPORT",
    "export_image_format": "AUTO",
    "export_image_add_webp": False,
    "export_image_webp_fallback": False,
    "export_keep_originals": False,
    "export_unused_images": False,
    "export_unused_textures": False,
    "export_draco_mesh_compression_enable": False,
    "export_meshopt_compression_enable": False,
    "export_use_gltfpack": False,
    "export_vertex_color": "MATERIAL",
    "export_all_vertex_colors": False,
    "export_active_vertex_color_when_no_material": False,
    "export_attributes": False,
    "use_mesh_edges": False,
    "use_mesh_vertices": False,
    "export_cameras": False,
    "export_lights": False,
    "export_animations": False,
    "export_skins": False,
    "export_morph": False,
    "export_gpu_instances": False,
    "export_shared_accessors": False,
    "use_visible": False,
    "use_renderable": False,
    "use_active_collection": False,
    "use_active_scene": False,
}


# Returns the option names the glTF exporter of this Blender knows, so an option a newer or older Blender lacks is
# left out instead of stopping the export.
def known_options():
    try:
        return {prop.identifier for prop in bpy.ops.export_scene.gltf.get_rna_type().properties}
    except Exception:
        return None


# Exports objects (or the whole scene when None) to one GLB file with the pictures inside. path_mode and embed are
# taken for the registry's form only: a GLB always holds its pictures.
def export(objects, filepath, path_mode, embed=True):
    known = known_options()
    options = {key: value for key, value in OPTIONS.items() if known is None or key in known}
    options["filepath"] = filepath
    options["use_selection"] = objects is not None
    if objects is not None:
        for obj in bpy.context.scene.collection.all_objects:
            obj.select_set(False)
        for obj in objects:
            obj.select_set(True)
    bpy.ops.export_scene.gltf(**options)


# Imports a written GLB file into the scene with Blender's glTF importer.
def read_back(filepath):
    bpy.ops.import_scene.gltf(filepath=filepath)


# glTF carries base colour, roughness, metallic and opacity as numbers, so a one colour picture of these becomes
# the number (issue 182).
EXPORTERS.register("glb", ExporterEntry(".glb", export, glb_read.inspect,
                                        ("base_color", "roughness", "metallic", "opacity"), read_back))
