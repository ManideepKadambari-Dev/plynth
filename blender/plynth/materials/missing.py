import os

import bpy

from . import unloadable_images
from .sources import blend
from ..jobs import WorkerError

# The value a missing image gets by channel when the shader input has no value of its own to give: base colour mid
# grey (0.5 sRGB), a flat normal.
NEUTRAL_BASE = 0.5
FLAT_NORMAL = (0.5, 0.5, 1.0)
SIZE = 4
CHANNEL_INPUTS = dict(blend.SOCKETS, emission="Emission Color", specular="Specular IOR Level",
                      specular_tint="Specular Tint", transmission="Transmission Weight",
                      subsurface="Subsurface Weight", subsurface_radius="Subsurface Radius", sheen="Sheen Weight",
                      sheen_tint="Sheen Tint", sheen_roughness="Sheen Roughness", coat="Coat Weight",
                      coat_roughness="Coat Roughness", coat_normal="Coat Normal")


# Returns the trees a node reaches: the tree itself and every node group inside it.
def trees_below(tree, seen):
    if tree is None or tree.as_pointer() in seen:
        return []
    seen.add(tree.as_pointer())
    found = [tree]
    for node in tree.nodes:
        if node.bl_idname == "ShaderNodeGroup":
            found.extend(trees_below(node.node_tree, seen))
    return found


# Returns the image texture nodes of a material that feed its output and have no pixels, as (tree, node) pairs.
def broken_nodes(material):
    tree = material.node_tree if material.use_nodes else None
    output = blend.output_node(tree) if tree is not None else None
    if output is None:
        return []
    names = set(unloadable_images(output))
    if not names:
        return []
    found = []
    for inner in trees_below(tree, set()):
        for node in inner.nodes:
            if node.bl_idname != "ShaderNodeTexImage":
                continue
            image = node.image
            if (image is None and node.name in names) or (image is not None and image.name in names):
                found.append((inner, node))
    return found


# Returns the file name a node's image stands for: the file name of its path, or its name.
def image_name(node):
    image = node.image
    if image is None:
        return node.name
    path = image.filepath.replace("\\", "/") if image.filepath else ""
    return os.path.basename(path) or image.name


# Lists the names of the images the materials use that cannot be loaded.
def missing_names(materials):
    names = []
    for material in materials:
        for _tree, node in broken_nodes(material):
            name = image_name(node)
            if name not in names:
                names.append(name)
    return names


# Returns the channel each node of a material feeds, by walking up from the Principled BSDF inputs and through node
# groups. The first channel that reaches a node names it.
def channels_of(material):
    principled = blend.readable_principled(material.node_tree) if material.use_nodes else None
    reached = {}
    if principled is None:
        return reached
    for channel, name in CHANNEL_INPUTS.items():
        socket = principled.inputs.get(name)
        pending = [link.from_node for link in socket.links] if socket is not None else []
        seen = set()
        while pending:
            node = pending.pop()
            if node.as_pointer() in seen:
                continue
            seen.add(node.as_pointer())
            reached.setdefault(node.as_pointer(), channel)
            if node.bl_idname == "ShaderNodeGroup" and node.node_tree is not None:
                for inner in node.node_tree.nodes:
                    reached.setdefault(inner.as_pointer(), channel)
            for entry in node.inputs:
                pending.extend(link.from_node for link in entry.links)
    return reached


# Returns the linear value of an sRGB value from 0 to 1.
def to_linear(value):
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


# Returns the linear (red, green, blue) a missing image's channel gets: the shader input's own value, mid grey for
# the base colour, a flat normal.
def neutral_value(material, channel):
    if channel in ("normal", "coat_normal"):
        return FLAT_NORMAL
    principled = blend.readable_principled(material.node_tree)
    socket = principled.inputs.get(CHANNEL_INPUTS[channel]) if channel and principled is not None else None
    if channel is None or channel == "base_color" or socket is None:
        return (to_linear(NEUTRAL_BASE),) * 3
    value = socket.default_value
    if hasattr(value, "__len__"):
        return tuple(float(c) for c in value[:3])
    return (float(value),) * 3


# Makes a small image holding one linear value as it is, so the node reads exactly that number.
def neutral_image(name, value):
    image = bpy.data.images.new("plynth_neutral_" + name, SIZE, SIZE, alpha=True)
    image.colorspace_settings.name = "Non-Color"
    image.pixels.foreach_set([value[0], value[1], value[2], 1.0] * (SIZE * SIZE))
    return image


# Gives the missing images of the materials a neutral value for their channel and warns for each. Returns the
# names. The value is fed straight into the node as a generated image, so no bake ever sees a missing image.
def make_neutral(ctx, materials):
    done = []
    for material in materials:
        channels = channels_of(material)
        for _tree, node in broken_nodes(material):
            name = image_name(node)
            channel = channels.get(node.as_pointer())
            node.image = neutral_image(name, neutral_value(material, channel))
            ctx.warn("image_missing", "The image %s of the material %s could not be found, so a neutral %s is used "
                     "instead." % (name, material.name, "colour" if channel in (None, "base_color") else
                                   channel.replace("_", " ")))
            if name not in done:
                done.append(name)
    return done


# Stops the job with images_missing when a material uses an image that cannot be loaded, unless the job asks to go
# on with neutral values. Returns the names that were made neutral.
def handle(ctx, materials):
    names = missing_names(materials)
    if not names:
        return []
    if ctx.params.get("missing_images") != "neutral":
        owners = sorted({m.name for m in materials if broken_nodes(m)})
        raise WorkerError("images_missing", "The model uses %d image%s that could not be found: %s (used by %s)." % (
            len(names), "" if len(names) == 1 else "s", ", ".join(names), ", ".join(owners)), {"images": names})
    return make_neutral(ctx, materials)
