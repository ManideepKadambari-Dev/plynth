import os

import bpy

from . import ORM_OCCLUSION, ExporterEntry, glb_read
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


# Blender's glTF exporter reads a material's occlusion only from the Occlusion input of a node group with this name
# (or the older "glTF Settings").
SETTINGS_GROUP = "glTF Material Output"
SETTINGS_GROUPS = ("gltf material output", "gltf settings")
OCCLUSION_LABEL = "occlusion"


# Returns the materials the export writes: those of the objects, or every material when objects is None.
def export_materials(objects):
    if objects is None:
        return [m for m in bpy.data.materials if m.node_tree is not None]
    found = []
    for obj in objects:
        for slot in obj.material_slots:
            material = slot.material
            if material is not None and material.node_tree is not None and material not in found:
                found.append(material)
    return found


# Says whether an image has pixels the exporter can read: packed in the scene or a file that exists.
def has_pixels(image):
    if image is None:
        return False
    if image.packed_file is not None:
        return True
    return bool(image.filepath) and os.path.isfile(bpy.path.abspath(image.filepath))


# Says whether a material already gives the exporter its occlusion through a glTF settings group.
def has_settings_occlusion(tree):
    for node in tree.nodes:
        group = node.node_tree if node.type == "GROUP" else None
        if group is not None and group.name.lower().startswith(SETTINGS_GROUPS):
            socket = node.inputs.get("Occlusion")
            if socket is not None and socket.is_linked:
                return True
    return False


# Returns the image node a material's occlusion comes from: the roughness or metallic node when the export packed
# them into an ORM file that holds the occlusion in red, so the GLB keeps one picture for all three, else the loose
# node labelled occlusion. None when it has neither.
def occlusion_source(tree):
    for node in tree.nodes:
        if node.type != "BSDF_PRINCIPLED":
            continue
        for name in ("Roughness", "Metallic"):
            for link in node.inputs[name].links:
                source = link.from_node
                if source.type == "TEX_IMAGE" and has_pixels(source.image) and source.image.get(ORM_OCCLUSION):
                    return source
    for node in tree.nodes:
        if node.type == "TEX_IMAGE" and node.label == OCCLUSION_LABEL and has_pixels(node.image):
            return node
    return None


# Gives each material with an occlusion map a glTF settings node whose Occlusion input reads the map's colour, so
# the exporter writes occlusionTexture from its red channel. Returns what was added, for remove_occlusion.
def add_occlusion(materials):
    group = None
    nodes = []
    for material in materials:
        tree = material.node_tree
        if material.library is not None or has_settings_occlusion(tree):
            continue
        source = occlusion_source(tree)
        if source is None:
            continue
        if group is None:
            group = bpy.data.node_groups.new(SETTINGS_GROUP, "ShaderNodeTree")
            group.interface.new_socket("Occlusion", in_out="INPUT", socket_type="NodeSocketFloat")
        node = tree.nodes.new("ShaderNodeGroup")
        node.node_tree = group
        tree.links.new(source.outputs["Color"], node.inputs["Occlusion"])
        nodes.append((tree, node))
    return group, nodes


# Takes the settings nodes and their group away again, so the scene is as it was for the other exports.
def remove_occlusion(added):
    group, nodes = added
    for tree, node in nodes:
        tree.nodes.remove(node)
    if group is not None:
        bpy.data.node_groups.remove(group)


# Exports objects (or the whole scene when None) to one GLB file with the pictures inside. path_mode and embed are
# taken for the registry's form only: a GLB always holds its pictures. Occlusion maps get the settings node the
# exporter reads them from only while it runs.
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
    added = add_occlusion(export_materials(objects))
    try:
        bpy.ops.export_scene.gltf(**options)
    finally:
        remove_occlusion(added)


# Imports a written GLB file into the scene with Blender's glTF importer.
def read_back(filepath):
    bpy.ops.import_scene.gltf(filepath=filepath)


# glTF carries base colour, roughness, metallic and opacity as numbers, so a one colour picture of these becomes
# the number (issue 182).
EXPORTERS.register("glb", ExporterEntry(".glb", export, glb_read.inspect,
                                        ("base_color", "roughness", "metallic", "opacity"), read_back))
