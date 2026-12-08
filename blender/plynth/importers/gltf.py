import json
import struct

import bpy

from . import ImporterEntry, hints
from ..registry import IMPORTERS

# Extensions whose effect the maps cannot carry, and the name each one goes by in a material's not exact list.
NOT_EXACT = {"KHR_materials_anisotropy": "anisotropy", "KHR_materials_iridescence": "thin_film",
             "KHR_materials_dispersion": "dispersion", "KHR_materials_diffuse_transmission": "diffuse_transmission"}
GLB_MAGIC = 0x46546C67
JSON_CHUNK = 0x4E4F534A


# Reads the JSON part of a .gltf or .glb file, or None when it cannot be read.
def read_document(path):
    try:
        with open(path, "rb") as handle:
            data = handle.read()
        if len(data) >= 20 and struct.unpack("<I", data[:4])[0] == GLB_MAGIC:
            length, kind = struct.unpack("<II", data[12:20])
            return json.loads(data[20:20 + length].decode("utf-8")) if kind == JSON_CHUNK else None
        return json.loads(data.decode("utf-8"))
    except (OSError, ValueError, struct.error):
        return None


# Returns {material name: [what is not exact]} for the materials of a glTF document: volume with a thickness,
# and the extensions in NOT_EXACT. Materials without a name are left out.
def not_exact_of(document):
    found = {}
    for material in (document or {}).get("materials", []):
        if not isinstance(material, dict) or not isinstance(material.get("name"), str):
            continue
        extensions = material.get("extensions") or {}
        what = [NOT_EXACT[key] for key in sorted(extensions) if key in NOT_EXACT]
        volume = extensions.get("KHR_materials_volume")
        if isinstance(volume, dict) and (volume.get("thicknessFactor", 0) > 0 or "thicknessTexture" in volume):
            what.append("volume")
        if what:
            found[material["name"]] = sorted(what)
    return found


# Returns (image, index) behind the Occlusion input of the glTF settings node Blender makes: the image, packed
# for a GLB, and the colour that holds the occlusion (glTF keeps it in red), or (None, None).
def occlusion_image(material):
    if material.node_tree is None:
        return None, None
    for node in material.node_tree.nodes:
        if node.type == "GROUP" and node.node_tree is not None and node.node_tree.name.startswith(
                ("glTF Material Output", "glTF Settings")):
            socket = node.inputs.get("Occlusion")
            return hints.source_behind(socket) if socket is not None else (None, None)
    return None, None


# Imports a glTF or GLB file, then notes what the maps cannot carry (volume, anisotropy, thin film) and the
# occlusion image of each material, for the capture to read.
def load(ctx, path):
    bpy.ops.import_scene.gltf(filepath=path)
    for name, what in not_exact_of(read_document(path)).items():
        material = bpy.data.materials.get(name)
        if material is not None:
            for item in what:
                hints.note_not_exact(ctx, material.name, item)
    for material in bpy.data.materials:
        image, index = occlusion_image(material)
        if image is not None:
            path = bpy.path.abspath(image.filepath) if image.filepath else None
            hints.note_occlusion(ctx, material.name, image=image.name, path=path, index=index)


IMPORTERS.register("gltf", ImporterEntry((".gltf", ".glb"), load))
