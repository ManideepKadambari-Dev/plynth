import os
import time

import bpy

from .. import (NORMAL_CHANNELS, RGB_CHANNELS, SRGB_CHANNELS, BakerEntry, ImageMissing, encode, is_magenta, map_entry,
                map_math, read_pixels, unloadable_images, write_grey, write_png)
from ... import thumbnail
from ...jobs import WorkerError
from ...registry import BAKERS

ORDER = 20
PROCEDURAL_SIZE = 2048
MIN_SIZE = 256
MAX_SIZE = 8192
TILE_NAME = "plynth_bake_tile"
CAMERA_NAME = "plynth_bake_camera"
# Nodes that name the UV map they read, and how many UV maps a mesh can have.
UV_NODES = ("ShaderNodeUVMap", "ShaderNodeNormalMap", "ShaderNodeTangent")
MAX_UV_MAPS = 8
# Nodes a texture coordinate passes through on its way to an image, and how far back to look.
PASS_NODES = ("NodeReroute", "ShaderNodeMapping", "ShaderNodeVectorMath")
MAX_STEPS = 32


# Says whether this baker can make the channel: anything that comes from a node of a Blender material.
def can_bake(ctx, plan):
    return plan.kind == "node"


# Returns the UV map names the nodes of a material ask for by name, looking inside node groups.
def uv_names(material):
    names = []
    seen = set()
    pending = [material.node_tree]
    while pending:
        tree = pending.pop()
        if tree is None or tree.as_pointer() in seen:
            continue
        seen.add(tree.as_pointer())
        for node in tree.nodes:
            name = getattr(node, "uv_map", "") if node.bl_idname in UV_NODES else ""
            if name and name not in names:
                names.append(name)
            if node.bl_idname == "ShaderNodeGroup":
                pending.append(node.node_tree)
    return names


# Returns how many times a Mapping or Vector Math node repeats the coordinates that pass through it, 1 when it
# does not scale them or its scale comes from a link.
def repeats_of(node):
    if node.bl_idname == "ShaderNodeMapping":
        scale = node.inputs.get("Scale")
        if scale is None or scale.is_linked:
            return 1.0
        values = [abs(float(v)) for v in scale.default_value[:2]]
        if node.vector_type == "TEXTURE":
            return 1.0 / max(min(values), 1e-6)
        return max(values)
    if node.bl_idname == "ShaderNodeVectorMath":
        if node.operation == "SCALE":
            scale = node.inputs.get("Scale")
            return abs(float(scale.default_value)) if scale is not None and not scale.is_linked else 1.0
        if node.operation == "MULTIPLY":
            free = [socket for socket in list(node.inputs)[:2] if not socket.is_linked]
            if len(free) == 1:
                return max(abs(float(v)) for v in free[0].default_value[:2])
    return 1.0


# Follows the Vector input of an image node back to where its coordinates come from. Returns (uv map, repeats):
# the UV map name a UV Map node names (None for the mesh's own render UV map, also when nothing is linked) and
# how many times the nodes on the way repeat the image.
def coordinates_of(node):
    socket = node.inputs.get("Vector")
    repeats = 1.0
    for _ in range(MAX_STEPS):
        if socket is None or not socket.is_linked:
            return None, repeats
        source = socket.links[0].from_node
        if source.bl_idname == "ShaderNodeUVMap":
            return source.uv_map or None, repeats
        if source.bl_idname not in PASS_NODES:
            return None, repeats
        repeats *= repeats_of(source)
        socket = source.inputs[0] if source.bl_idname != "ShaderNodeVectorMath" else next(
            (item for item in list(source.inputs)[:2] if item.is_linked), None)
    return None, repeats


# Returns (image, uv map, repeats) for every image node a material reads, looking inside node groups. uv map and
# repeats are as coordinates_of gives them.
def image_uses(material):
    found = []
    seen = set()
    pending = [material.node_tree]
    while pending:
        tree = pending.pop()
        if tree is None or tree.as_pointer() in seen:
            continue
        seen.add(tree.as_pointer())
        for node in tree.nodes:
            if node.bl_idname == "ShaderNodeTexImage" and node.image is not None:
                uv_map, repeats = coordinates_of(node)
                found.append((node.image, uv_map, repeats))
            elif node.bl_idname == "ShaderNodeGroup":
                pending.append(node.node_tree)
    return found


# Returns the largest side in pixels of the images the nodes of a material read, looking inside node groups, or 0
# when it reads none.
def largest_image(material):
    return max((int(max(image.size[0], image.size[1])) for image, _, _ in image_uses(material)), default=0)


# Says whether any image a material reads has more than 8 bits, so its baked maps are kept 16 bit.
def reads_deep_images(material):
    return any(image.is_float for image, _, _ in image_uses(material))


# Returns the pixels across a map baked from the material. A bake_size in the job is used as given. Without one
# (missing or 0) the size follows the images the material reads, each times the repeats its coordinates make, so
# a 4K image tiled four times keeps its pixels per repeat, rounded up to a power of two: a 4K material stays 4K.
# A material that reads no image gets at least PROCEDURAL_SIZE. The size is never lowered below the source and
# stops at MAX_SIZE.
def bake_size(ctx, material):
    given = int(ctx.params.get("bake_size") or 0)
    if given:
        return given
    sides = [(int(max(image.size[0], image.size[1])), repeats) for image, _, repeats in image_uses(material)]
    size = map_math.tiled_size([item for item in sides if item[0] > 0], MIN_SIZE, MAX_SIZE)
    return size or PROCEDURAL_SIZE


# Adds an orthographic camera straight above the unit square at the origin that sees exactly that square, makes it
# the scene's camera and returns it.
def build_camera():
    scene = bpy.context.scene
    data = bpy.data.cameras.new(CAMERA_NAME)
    data.type = "ORTHO"
    data.ortho_scale = 1.0
    data.clip_start = 0.1
    data.clip_end = 10.0
    camera = bpy.data.objects.new(CAMERA_NAME, data)
    camera.location = (0.5, 0.5, 2.0)
    scene.collection.objects.link(camera)
    scene.camera = camera
    return camera


# Adds a one metre tile at the origin with UVs from 0 to 1, and an orthographic camera straight above it that
# sees exactly the tile. The tile has a UV map of each name the material asks for, all the same, since a name it
# lacks reads as one corner of each image: a leaf atlas would bake to the black of its empty corner.
# Returns both objects.
def build_tile(material):
    mesh = bpy.data.meshes.new(TILE_NAME)
    mesh.from_pydata([(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)], [], [(0, 1, 2, 3)])
    for name in (["UVMap"] + [n for n in uv_names(material) if n != "UVMap"])[:MAX_UV_MAPS]:
        layer = mesh.uv_layers.new(name=name)
        if layer is None:
            break
        for loop, uv in zip(mesh.polygons[0].loop_indices, [(0, 0), (1, 0), (1, 1), (0, 1)]):
            layer.data[loop].uv = uv
    mesh.materials.append(material)
    tile = bpy.data.objects.new(TILE_NAME, mesh)
    bpy.context.scene.collection.objects.link(tile)
    return tile, build_camera()


# Makes a copy of the material that shows one node output as emitted light and nothing else. A vector (the
# normal) is shown as vector * 0.5 + 0.5.
def emission_copy(reference, vector):
    material = bpy.data.materials[reference["material"]].copy()
    tree = material.node_tree
    outputs = [n for n in tree.nodes if n.bl_idname == "ShaderNodeOutputMaterial"]
    output = next((n for n in outputs if n.is_active_output and n.target in ("ALL", "EEVEE")), outputs[0])
    for name in ("Surface", "Displacement", "Volume"):
        for link in list(output.inputs[name].links):
            tree.links.remove(link)
    emission = tree.nodes.new("ShaderNodeEmission")
    emission.inputs["Strength"].default_value = 1.0
    source = tree.nodes[reference["node"]].outputs[reference["socket"]]
    if vector:
        scale = tree.nodes.new("ShaderNodeVectorMath")
        scale.operation = "MULTIPLY_ADD"
        scale.inputs[1].default_value = (0.5, 0.5, 0.5)
        scale.inputs[2].default_value = (0.5, 0.5, 0.5)
        tree.links.new(source, scale.inputs[0])
        source = scale.outputs["Vector"]
    tree.links.new(source, emission.inputs["Color"])
    tree.links.new(emission.outputs["Emission"], output.inputs["Surface"])
    return material


# Sets the render up to write the emitted values untouched: no filter, one sample, no dither, and the Raw view
# transform (Standard for base color, which is stored as sRGB). deep writes the picture 16 bit. Returns the world
# made for it.
def configure(size, target, channel, deep=False):
    scene = bpy.context.scene
    thumbnail.configure_output(size, target)
    if deep:
        scene.render.image_settings.color_depth = "16"
    scene.view_settings.view_transform = "Standard" if channel in SRGB_CHANNELS else "Raw"
    scene.render.filter_size = 0.0
    scene.render.use_compositing = False
    scene.render.use_sequencer = False
    world = bpy.data.worlds.new("plynth_bake_world")
    scene.world = world
    if not thumbnail.select_eevee():
        raise WorkerError("bake_failed", "Eevee is not available in this Blender.")
    thumbnail.try_set(scene.eevee, "taa_render_samples", 1)
    return world


# Hides every other object from the render and returns what to restore.
def hide_others():
    hidden = [(obj, obj.hide_render) for obj in bpy.context.scene.collection.all_objects]
    for obj, _ in hidden:
        obj.hide_render = True
    return hidden


# Removes the objects, their data and the world made for a render, and shows the hidden objects again.
def tear_down(objects, world, hidden):
    for obj, state in hidden:
        obj.hide_render = state
    for obj in objects:
        if obj is not None:
            data = obj.data
            bpy.data.objects.remove(obj)
            if data.users == 0:
                (bpy.data.meshes if isinstance(data, bpy.types.Mesh) else bpy.data.cameras).remove(data)
    if world is not None:
        bpy.data.worlds.remove(world)
    bpy.context.view_layer.update()


# Raises ImageMissing when an image the node output reads has no pixels, since Eevee would show it as magenta.
def check_images(reference, channel):
    material = bpy.data.materials[reference["material"]]
    missing = unloadable_images(material.node_tree.nodes[reference["node"]])
    if missing:
        raise ImageMissing("The %s of the material %s uses the image %s, which could not be loaded, so its map "
                           "would be magenta." % (channel.replace("_", " "), material.name, ", ".join(missing)))


# Renders the channel's node output onto one tile with Eevee and writes the map. Returns its entry, or None
# when an opacity map is all opaque. Raises ImageMissing for a missing image and a base color that comes out
# magenta.
def bake(ctx, plan, textures):
    size = bake_size(ctx, bpy.data.materials[plan.node["material"]])
    deep = reads_deep_images(bpy.data.materials[plan.node["material"]])
    channel = plan.channel
    check_images(plan.node, channel)
    material = emission_copy(plan.node, channel in NORMAL_CHANNELS)
    target = os.path.join(textures, "_render_%s.png" % channel)
    tile = camera = world = None
    hidden = hide_others()
    started = time.monotonic()
    try:
        tile, camera = build_tile(material)
        world = configure(size, target, channel, deep)
        bpy.context.view_layer.update()
        try:
            bpy.ops.render.render(write_still=True)
        except Exception as error:
            raise WorkerError("bake_failed", "Rendering the %s map failed: %s" % (channel, error))
        if not os.path.isfile(target):
            raise WorkerError("bake_failed", "The Eevee render of the %s map wrote no picture." % channel)
        pixels = read_pixels(target)
    finally:
        if os.path.exists(target):
            os.remove(target)
        tear_down((tile, camera), world, hidden)
        bpy.data.materials.remove(material)
    print("Baked %s with Eevee at %d px in %.2f s" % (channel, size, time.monotonic() - started))
    if channel in SRGB_CHANNELS and is_magenta(pixels):
        raise ImageMissing("The %s of the material %s came out magenta, the colour Blender shows for an "
                           "image it cannot load." % (channel.replace("_", " "), plan.node["material"]))
    path = os.path.join(textures, channel + ".png")
    if channel in RGB_CHANNELS or channel in NORMAL_CHANNELS:
        write_png(path, encode(pixels[:, :, :3], deep))
    else:
        plane = pixels[:, :, 0]
        if channel == "opacity" and plane.min() >= 0.999:
            return None
        write_grey(path, plane, deep)
    return map_entry(channel, "baked", "Eevee, %d px" % size)


BAKERS.register("eevee_render", BakerEntry(ORDER, can_bake, bake))
