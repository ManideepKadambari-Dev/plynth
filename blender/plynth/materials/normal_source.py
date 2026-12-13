import os

import bpy

from . import NORMAL_CHANNELS, convention_from_height, coordinates, names
from ..importers import format_for_file
from .sources import blend

# File formats whose normal maps are OpenGL by their own rules, so a name that says nothing needs no warning.
SILENT_FORMATS = ("gltf", "usd")
UNNAMED_KEY = "normal_unnamed"
SHOWN_NAMES = 3


# Returns the format of the model that was read: the one inside a zip, else the job's.
def model_format(ctx):
    picked = ctx.state.get("picked_file")
    return (format_for_file(picked) if picked else None) or ctx.params["source"]["format"]


# Returns the file name of an image, or its Blender name when it has no file.
def image_name(image):
    return os.path.basename(image.filepath.replace("\\", "/")) or image.name


# Returns the file of an image on disk, or None.
def image_path(image):
    path = bpy.path.abspath(image.filepath) if image.filepath else None
    return path if path and os.path.isfile(path) else None


# Returns the images that feed the Color input of a Normal Map node.
def images_behind(node):
    found = blend.resolve_link(node.inputs["Color"])
    if found is None:
        return []
    return [n.image for n in coordinates.upstream(found[0]) if n.bl_idname == "ShaderNodeTexImage" and n.image]


# Says whether the normal map behind one Normal Map node is DirectX. The job's choice decides first, then a word in
# an image's file name, then the material's height map. A map nothing speaks for is noted for warn_unnamed.
def is_directx(ctx, material, images, choice, height_file):
    if choice == "directx":
        return True
    said = [names.classify(image_name(image))[1] for image in images]
    if "directx" in said:
        return True
    if None not in said:
        return False
    image = images[said.index(None)]
    path = image_path(image)
    shown = convention_from_height(path, height_file) if path else None
    if shown == "directx":
        ctx.warn("normal_convention", "%s of %s does not name its convention; the material's height map shows it is "
                 "DirectX, so its green was flipped. Import the model again with --normal opengl if that is wrong."
                 % (image_name(image), material.name))
        return True
    if shown is None:
        ctx.state.setdefault(UNNAMED_KEY, []).append(image_name(image))
    return False


# Decides which normal maps of a material are DirectX. Returns {channel: [names of its Normal Map nodes to flip]}
# for normal and coat_normal. A Fab zip is left alone: its importer has turned its maps already.
def decide(ctx, material, plans, principled, sockets):
    choice = ctx.params.get("normal", "auto")
    flips = {}
    if choice == "opengl" or ctx.params["source"]["format"] == "fab":
        return flips
    height = plans.get("height")
    height_file = height.file if height is not None and height.kind == "file" else None
    for channel in NORMAL_CHANNELS:
        plan = plans.get(channel)
        if plan is None or plan.kind not in ("file", "node"):
            continue
        socket = sockets.get(channel)
        if socket is None:
            socket = principled.inputs[blend.SOCKETS[channel]]
        found = blend.resolve_link(socket)
        if found is None:
            continue
        behind = coordinates.upstream(found[0])
        nodes = [n for n in behind if n.bl_idname == "ShaderNodeNormalMap" and n.space == "TANGENT"]
        if choice == "directx" and not nodes and any(n.bl_idname == "ShaderNodeGroup" for n in behind):
            ctx.warn("normal_convention", "The normal map of %s sits inside a node group and was not flipped."
                     % material.name)
        chosen = []
        for node in nodes:
            images = images_behind(node)
            if images and is_directx(ctx, material, images, choice, height_file if channel == "normal" else None):
                chosen.append(node.name)
        if chosen:
            flips[channel] = chosen
    return flips


# Puts one minus the green between a Normal Map node and what feeds its Color input.
def flip_input(tree, node):
    color = node.inputs["Color"]
    found = blend.resolve_link(color)
    if found is None:
        return
    separate = tree.nodes.new("ShaderNodeSeparateColor")
    combine = tree.nodes.new("ShaderNodeCombineColor")
    invert = tree.nodes.new("ShaderNodeMath")
    invert.operation = "SUBTRACT"
    invert.inputs[0].default_value = 1.0
    tree.links.new(found[1], separate.inputs[0])
    tree.links.new(separate.outputs[0], combine.inputs[0])
    tree.links.new(separate.outputs[1], invert.inputs[1])
    tree.links.new(invert.outputs[0], combine.inputs[1])
    tree.links.new(separate.outputs[2], combine.inputs[2])
    tree.links.new(combine.outputs[0], color)


# Makes the DirectX normal maps of a material come out as OpenGL: an image that is copied gets its green flipped
# while it is written, and one that is drawn again gets its green flipped in the nodes before it is drawn.
def apply(material, plans, flips):
    for channel, node_names in flips.items():
        plan = plans.get(channel)
        if plan is None:
            continue
        if plan.kind == "file":
            plans[channel] = plan._replace(kind="directx")
        elif plan.kind == "node":
            for name in node_names:
                flip_input(material.node_tree, material.node_tree.nodes[name])


# Warns once for the whole model about normal maps nothing speaks for, which were read as OpenGL. A glTF or USD
# model is OpenGL by its format, so it gets no warning.
def warn_unnamed(ctx):
    found = list(dict.fromkeys(ctx.state.pop(UNNAMED_KEY, [])))
    if not found or model_format(ctx) in SILENT_FORMATS:
        return
    shown = ", ".join(found[:SHOWN_NAMES])
    if len(found) > SHOWN_NAMES:
        shown += " and %d more" % (len(found) - SHOWN_NAMES)
    what = "normal map %s does not name its" % shown if len(found) == 1 else \
        "normal maps %s do not name their" % shown
    ctx.warn("normal_convention", "The %s convention and %s read as OpenGL. If bumps look pushed in, import the "
             "model again with --normal directx (Normal maps: DirectX in the app's import options)."
             % (what, "was" if len(found) == 1 else "were"))
