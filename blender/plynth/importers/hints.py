import os

import bpy

STATE_KEY = "import_hints"
EMISSION_STRENGTH_DEFAULT = 1.0


# Returns the notes importers leave for the material capture: {material name: {"not_exact": [names],
# "occlusion": image path}}. Each key is there only when the importer found something.
def notes(ctx):
    return ctx.state.setdefault(STATE_KEY, {})


# Records something about a material that the maps cannot carry, such as volume or anisotropy.
def note_not_exact(ctx, material_name, what):
    entry = notes(ctx).setdefault(material_name, {})
    if what not in entry.setdefault("not_exact", []):
        entry["not_exact"].append(what)


# Records the image a material uses for ambient occlusion, which Principled has no input for.
def note_occlusion(ctx, material_name, image_path):
    notes(ctx).setdefault(material_name, {})["occlusion"] = image_path


# Returns the Principled BSDF node of a material, or None.
def principled(material):
    if material is None or material.node_tree is None:
        return None
    for node in material.node_tree.nodes:
        if node.type == "BSDF_PRINCIPLED":
            return node
    return None


# Returns the file of the image that feeds a socket through plain image nodes, or None.
def image_behind(socket):
    seen = set()
    while socket is not None and socket.is_linked and id(socket) not in seen:
        seen.add(id(socket))
        node = socket.links[0].from_node
        if node.type == "TEX_IMAGE":
            image = node.image
            return bpy.path.abspath(image.filepath) if image is not None and image.filepath else None
        inputs = [item for item in node.inputs if item.is_linked]
        socket = inputs[0] if inputs else None
    return None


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
