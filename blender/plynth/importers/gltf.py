import json
import os
import struct

import bpy

from . import ImporterEntry, hints
from ..jobs import WorkerError
from ..materials import UNREADABLE_SUFFIXES, unreadable_note
from ..registry import IMPORTERS

# Extensions whose effect the maps cannot carry, and the name each one goes by in a material's not exact list.
NOT_EXACT = {"KHR_materials_anisotropy": "anisotropy", "KHR_materials_iridescence": "thin_film",
             "KHR_materials_dispersion": "dispersion", "KHR_materials_diffuse_transmission": "diffuse_transmission"}
# The cutoff of a MASK material that names none, and the level an opacity map that is already cut is cut at.
DEFAULT_CUTOFF = 0.5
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


# Returns {material name: {"two_sided": True, "alpha_mode": "mask" or "blend", "alpha_cutoff": number}} for the
# materials of a glTF document, each key only when the file says so: doubleSided, alphaMode MASK with its
# alphaCutoff (0.5 when it names none) and alphaMode BLEND. Materials without a name are left out.
def surface_notes_of(document):
    found = {}
    for material in (document or {}).get("materials", []):
        if not isinstance(material, dict) or not isinstance(material.get("name"), str):
            continue
        entry = {}
        if material.get("doubleSided") is True:
            entry["two_sided"] = True
        mode = material.get("alphaMode")
        if mode == "MASK":
            cutoff = material.get("alphaCutoff", DEFAULT_CUTOFF)
            if isinstance(cutoff, bool) or not isinstance(cutoff, (int, float)):
                cutoff = DEFAULT_CUTOFF
            entry["alpha_mode"] = "mask"
            entry["alpha_cutoff"] = min(1.0, max(0.0, float(cutoff)))
        elif mode == "BLEND":
            entry["alpha_mode"] = "blend"
        if entry:
            found[material["name"]] = entry
    return found


# Takes out the two nodes Blender puts before the Alpha of a MASK material (1 - (alpha < cutoff)), so the
# opacity map keeps the file's own alpha and the cutoff travels as a number an engine can cut at. Returns True
# when it did; a material built another way keeps its nodes and its map comes out already cut.
def unclip_alpha(material):
    shader = hints.principled(material)
    alpha = shader.inputs.get("Alpha") if shader is not None else None
    if alpha is None or not alpha.is_linked:
        return False
    invert = alpha.links[0].from_node
    if invert.type != "MATH" or invert.operation != "SUBTRACT" or not invert.inputs[1].is_linked:
        return False
    less = invert.inputs[1].links[0].from_node
    if less.type != "MATH" or less.operation != "LESS_THAN" or not less.inputs[0].is_linked:
        return False
    tree = material.node_tree
    tree.links.new(less.inputs[0].links[0].from_socket, alpha)
    tree.nodes.remove(invert)
    tree.nodes.remove(less)
    return True


# Notes what a glTF document says about the sides and the alpha of each material Blender made from it.
def note_surfaces(ctx, document):
    for name, entry in surface_notes_of(document).items():
        material = bpy.data.materials.get(name)
        if material is None:
            continue
        if entry.get("two_sided"):
            hints.note_two_sided(ctx, material.name)
        if entry.get("alpha_mode") == "mask":
            kept = unclip_alpha(material)
            hints.note_alpha(ctx, material.name, "mask", entry["alpha_cutoff"] if kept else DEFAULT_CUTOFF)
        elif entry.get("alpha_mode") == "blend":
            hints.note_alpha(ctx, material.name, "blend")


# Returns the texture numbers a glTF material uses: every "...Texture" entry of it, such as baseColorTexture.
def used_textures(value):
    found = set()
    if isinstance(value, dict):
        for key, item in value.items():
            if key.endswith("Texture") and isinstance(item, dict) and isinstance(item.get("index"), int):
                found.add(item["index"])
            found |= used_textures(item)
    elif isinstance(value, list):
        for item in value:
            found |= used_textures(item)
    return found


# Returns (file name, format name) of a glTF image whose picture Blender cannot read, or None. The name is the
# image's file name, its name, or its number.
def unreadable_image(document, index):
    images = document.get("images") or []
    if not isinstance(index, int) or not 0 <= index < len(images) or not isinstance(images[index], dict):
        return None
    image = images[index]
    uri = image.get("uri") if isinstance(image.get("uri"), str) and not image["uri"].startswith("data:") else ""
    name = os.path.basename(uri.replace("\\", "/")) or image.get("name") or "image %d" % index
    ending = os.path.splitext(uri)[1].lower()
    if image.get("mimeType") == "image/ktx2" or ending == ".ktx2":
        return name, UNREADABLE_SUFFIXES[".ktx2"]
    if ending in UNREADABLE_SUFFIXES:
        return name, UNREADABLE_SUFFIXES[ending]
    return None


# Returns [(file name, format name)] of the pictures the materials of a glTF document use that Blender cannot read:
# a texture whose only source is a KTX2 picture (KHR_texture_basisu without a PNG or JPG beside it), or whose
# own source is one.
def unreadable_textures(document):
    document = document or {}
    textures = document.get("textures") or []
    wanted = set()
    for material in document.get("materials") or []:
        wanted |= used_textures(material)
    found = []
    for number in sorted(wanted):
        if not 0 <= number < len(textures) or not isinstance(textures[number], dict):
            continue
        texture = textures[number]
        source = texture.get("source")
        if source is None:
            basisu = (texture.get("extensions") or {}).get("KHR_texture_basisu") or {}
            source = basisu.get("source")
            hit = unreadable_image(document, source) or (
                ("image %s" % source, UNREADABLE_SUFFIXES[".ktx2"]) if source is not None else None)
        else:
            hit = unreadable_image(document, source)
        if hit and hit not in found:
            found.append(hit)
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


# Imports a glTF or GLB file, then notes what the maps cannot carry (volume, anisotropy, thin film), the sides and
# alpha use the file names and the occlusion image of each material, for the capture to read.
def load(ctx, path):
    document = read_document(path)
    for name, format_name in unreadable_textures(document)[:1]:
        raise WorkerError("import_failed", unreadable_note(name, format_name))
    bpy.ops.import_scene.gltf(filepath=path)
    note_surfaces(ctx, document)


    for name, what in not_exact_of(document).items():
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
