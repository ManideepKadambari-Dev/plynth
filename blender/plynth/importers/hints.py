import os

import bpy

STATE_KEY = "import_hints"
EMISSION_STRENGTH_DEFAULT = 1.0
# The colour index each output of a Separate Color node gives.
SEPARATE_OUTPUTS = {"Red": 0, "Green": 1, "Blue": 2, "R": 0, "G": 1, "B": 2}


# Returns the notes importers leave for the material capture: {material name: {"not_exact": [names],
# "occlusion": {"image", "path", "index"}, "two_sided": True, "alpha_mode": "mask" or "blend",
# "alpha_cutoff": number}}. Each key is there only when the importer found something.
def notes(ctx):
    return ctx.state.setdefault(STATE_KEY, {})


# Records something about a material that the maps cannot carry, such as volume or anisotropy.
def note_not_exact(ctx, material_name, what):
    entry = notes(ctx).setdefault(material_name, {})
    if what not in entry.setdefault("not_exact", []):
        entry["not_exact"].append(what)


# Records that the file says a material shows both of its sides.
def note_two_sided(ctx, material_name):
    notes(ctx).setdefault(material_name, {})["two_sided"] = True


# Records how the file says a material's alpha is used: "mask" cuts it at the cutoff, "blend" fades it.
def note_alpha(ctx, material_name, mode, cutoff=None):
    entry = notes(ctx).setdefault(material_name, {})
    entry["alpha_mode"] = mode
    if mode == "mask" and cutoff is not None:
        entry["alpha_cutoff"] = float(cutoff)


# Records the image a material uses for ambient occlusion, which Principled has no input for: the Blender image
# by name (a GLB's images are packed and get their file only when the textures are collected), or a file path,
# and the colour index that holds it, or None for the whole picture.
def note_occlusion(ctx, material_name, image=None, path=None, index=None):
    notes(ctx).setdefault(material_name, {})["occlusion"] = {"image": image, "path": path, "index": index}


# Returns (path, index) of a material's noted occlusion as it is now: the file of its image, which a packed image
# has once the textures are collected. path is None when there is no file.
def occlusion_file(note):
    if isinstance(note, str):
        return note, None
    path = note.get("path")
    image = bpy.data.images.get(note["image"]) if note.get("image") else None
    if image is not None and image.filepath:
        path = bpy.path.abspath(image.filepath)
    return (path if path and os.path.isfile(path) else None), note.get("index")


# Returns the Principled BSDF node of a material, or None.
def principled(material):
    if material is None or material.node_tree is None:
        return None
    for node in material.node_tree.nodes:
        if node.type == "BSDF_PRINCIPLED":
            return node
    return None


# Returns (image, index) for the image node that feeds a socket through plain nodes, or (None, None). index is
# the colour a Separate Color node on the way takes (0 red, 1 green, 2 blue), or None. A packed image, as a GLB
# gives, is found too.
def source_behind(socket):
    seen = set()
    index = None
    while socket is not None and socket.is_linked and id(socket) not in seen:
        seen.add(id(socket))
        link = socket.links[0]
        node = link.from_node
        if node.type == "TEX_IMAGE":
            return node.image, index
        if node.type in ("SEPARATE_COLOR", "SEPRGB") and index is None:
            index = SEPARATE_OUTPUTS.get(link.from_socket.name)
        inputs = [item for item in node.inputs if item.is_linked]
        socket = inputs[0] if inputs else None
    return None, None


# Returns the file of the image that feeds a socket through plain image nodes, or None.
def image_behind(socket):
    image, _ = source_behind(socket)
    return bpy.path.abspath(image.filepath) if image is not None and image.filepath else None


# Gives a material that glows an Emission Strength above zero, since the importers of some formats leave
# Blender's own default (0) beside an emission color or map. A material that does not glow is left as it is.
# Blender's default color is white, so a white color counts as a glow only when the caller knows the file set it.
def fix_emission_strength(material, color_set=False):
    shader = principled(material)
    if shader is None:
        return
    color = shader.inputs["Emission Color"]
    strength = shader.inputs["Emission Strength"]
    values = [float(channel) for channel in color.default_value[:3]]
    glows = (color.is_linked or color_set
             or (any(channel > 0.0 for channel in values) and any(abs(channel - 1.0) > 1e-4 for channel in values)))
    if glows and not strength.is_linked and strength.default_value <= 0.0:
        strength.default_value = EMISSION_STRENGTH_DEFAULT


# Applies fix_emission_strength to the materials the importer made: every material the scene's objects use.
def fix_scene_emission():
    seen = set()
    for obj in bpy.context.scene.objects:
        for slot in obj.material_slots:
            if slot.material is not None and slot.material.name not in seen:
                seen.add(slot.material.name)
                fix_emission_strength(slot.material)


# Returns the first existing file among the places a texture name may live, or the name next to the model.
def find_texture(name, folders):
    name = name.replace("\\", "/")
    for folder in folders:
        candidate = os.path.normpath(os.path.join(folder, name))
        if os.path.isfile(candidate):
            return candidate
        candidate = os.path.join(folder, os.path.basename(name))
        if os.path.isfile(candidate):
            return candidate
    return os.path.normpath(os.path.join(folders[0], name)) if folders else name
