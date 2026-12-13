import math
import os
import time

import bmesh
import bpy
import numpy as np

from . import eevee_render
from .. import (NORMAL_CHANNELS, RGB_CHANNELS, SRGB_CHANNELS, BakerEntry, ImageMissing, colour_layers, coordinates,
                is_magenta, encode, map_entry, read_pixels, write_grey, write_png)
from ..surface_math import dilate, fill_rest, fit_into_square, generated_coordinates, loops_of
from ... import scene
from ...jobs import WorkerError
from ...registry import BAKERS

ORDER = 5
UV_NAME = "PlynthBake"
SURFACE_NAME = "plynth_bake_surface"
# The space between islands in pixels (kBakeMarginPixels of the job contract) and how far the maps are grown past
# their islands, so filtering and mip maps do not pick up the background.
MARGIN_PIXELS = 4
DILATE_STEPS = 8
SMART_ANGLE = 66.0
MAX_UV_MAPS = 8
# The colour attributes that carry the model's own coordinates to the flat surface the bake renders.
OBJECT_ATTRIBUTE = "plynth_object"
GENERATED_ATTRIBUTE = "plynth_generated"
POSITION_ATTRIBUTE = "plynth_position"
FLAT_NORMAL = (0.5, 0.5, 1.0)


class Layout:
    # What a material's bake needs: the objects using it with the faces that do.
    def __init__(self, parts):
        self.parts = parts


# Says whether this baker can make the channel: a node plan marked as laid out over the surface.
def can_bake(ctx, plan):
    return plan.kind == "node" and isinstance(plan.node, dict) and bool(plan.node.get("surface"))


# Returns the indices of the faces of a mesh object that use the material.
def faces_using(obj, material):
    slots = [index for index, slot in enumerate(obj.material_slots) if slot.material == material]
    if not slots:
        return np.empty(0, dtype=np.int64)
    indices = np.zeros(len(obj.data.polygons), dtype=np.int32)
    obj.data.polygons.foreach_get("material_index", indices)
    return np.nonzero(np.isin(indices, slots))[0]


# Returns where each face's loops start and how many it has, as arrays.
def face_loops(mesh):
    starts = np.zeros(len(mesh.polygons), dtype=np.int64)
    try:
        mesh.polygons.foreach_get("loop_start", starts)
    except (RuntimeError, TypeError, AttributeError):
        starts = np.array([polygon.loop_start for polygon in mesh.polygons], dtype=np.int64)
    ends = np.append(starts[1:], len(mesh.loops))
    return starts, ends - starts


# Runs the smart projection of the selected faces of every object being edited, packed together.
def smart_project(size):
    margin = MARGIN_PIXELS / float(size)
    options = dict(angle_limit=math.radians(SMART_ANGLE), island_margin=margin, area_weight=0.0,
                   correct_aspect=True, scale_to_bounds=False)
    try:
        bpy.ops.uv.smart_project(margin_method="ADD", **options)
    except TypeError:
        bpy.ops.uv.smart_project(**options)


# Selects the faces of every part in edit mode, which holds all of them at once.
def select_faces(parts):
    bpy.ops.mesh.reveal(select=False)
    bpy.ops.mesh.select_mode(type="FACE")
    bpy.ops.mesh.select_all(action="DESELECT")
    for obj, faces in parts:
        shape = bmesh.from_edit_mesh(obj.data)
        shape.faces.ensure_lookup_table()
        for index in faces:
            shape.faces[int(index)].select_set(True)
        bmesh.update_edit_mesh(obj.data, loop_triangles=False, destructive=False)


# Makes sure the islands lie inside the unit square, scaling them down together when the projection left some
# outside. Raises WorkerError when the faces got no area at all.
def keep_inside(parts, size):
    pieces = []
    for obj, faces in parts:
        mesh = obj.data
        layer = mesh.uv_layers[UV_NAME]
        starts, totals = face_loops(mesh)
        loops = loops_of(starts, totals, faces)
        uv = np.zeros(len(mesh.loops) * 2, dtype=np.float32)
        layer.data.foreach_get("uv", uv)
        pieces.append((layer, loops, uv.reshape(-1, 2)))
    mine = np.concatenate([uv[loops] for _, loops, uv in pieces])
    if len(mine) == 0 or float((mine.max(axis=0) - mine.min(axis=0)).max()) <= 0.0:
        raise WorkerError("bake_failed", "The surface could not be unwrapped.")
    fit = fit_into_square(mine, MARGIN_PIXELS / float(size))
    if fit is None:
        return
    scale, shift = fit
    for layer, loops, uv in pieces:
        uv[loops] = uv[loops] * scale + shift
        layer.data.foreach_set("uv", uv.reshape(-1))


# Selects exactly the given objects. The view layer is brought up to date first, because objects removed earlier
# (the surface and camera of a finished bake, an empty the cleanup dropped) stay in its list as None until then.
def select_only(chosen):
    view = bpy.context.view_layer
    view.update()
    for other in view.objects:
        if other is not None:
            other.select_set(False)
    for obj in chosen:
        obj.select_set(True)


# Returns the mesh objects of the scene that the view layer shows. One in a collection the layer leaves out cannot
# be selected or edited, so it takes no part in the unwrap.
def shown_meshes():
    view = bpy.context.view_layer
    view.update()
    shown = {obj.name for obj in view.objects if obj is not None}
    return [obj for obj in scene.mesh_objects(scene.scene_objects()) if obj.name in shown]


# Gives every object using the material the UV map PlynthBake, a smart projection of all their faces with it packed
# together with a margin of MARGIN_PIXELS at the bake size, and returns the layout. A face using another material
# is not touched, so materials share the one map name without sharing space.
def prepare(ctx, material):
    parts = []
    for obj in shown_meshes():
        faces = faces_using(obj, material)
        if len(faces):
            parts.append((obj, faces))
    if not parts:
        raise WorkerError("bake_failed", "No face uses the material %s." % material.name)
    size = eevee_render.bake_size(ctx, material)
    context = bpy.context
    view = context.view_layer
    tool = context.scene.tool_settings
    sync = tool.use_uv_select_sync
    made = []
    active = []
    for obj, _ in parts:
        layers = obj.data.uv_layers
        if layers.get(UV_NAME) is None:
            if len(layers) >= MAX_UV_MAPS:
                raise WorkerError("bake_failed", "%s has no room for another UV map." % obj.name)
            layers.new(name=UV_NAME)
            made.append(obj.data)
        active.append((layers, layers.active.name if layers.active is not None else None))
        layers.active = layers[UV_NAME]
    select_only([obj for obj, _ in parts])
    view.objects.active = parts[0][0]
    tool.use_uv_select_sync = True
    try:
        bpy.ops.object.mode_set(mode="EDIT")
        select_faces(parts)
        smart_project(size)
    finally:
        if context.mode != "OBJECT":
            bpy.ops.object.mode_set(mode="OBJECT")
        tool.use_uv_select_sync = sync
        for layers, name in active:
            if name is not None and layers.get(name) is not None:
                layers.active = layers[name]
    try:
        keep_inside(parts, size)
    except WorkerError:
        for mesh in made:
            mesh.uv_layers.remove(mesh.uv_layers[UV_NAME])
        raise
    return Layout(parts)


# Returns the two corners of a mesh's texture space box, which Blender's generated coordinates run across.
def texture_box(mesh):
    if mesh.use_auto_texspace:
        points = np.zeros(len(mesh.vertices) * 3, dtype=np.float32)
        mesh.vertices.foreach_get("co", points)
        points = points.reshape(-1, 3)
        return points.min(axis=0), points.max(axis=0)
    centre = np.array(mesh.texspace_location, dtype=np.float32)
    half = np.array(mesh.texspace_size, dtype=np.float32)
    return centre - half, centre + half


# Returns the linear colours of one colour layer at the given corners of a mesh, as an array of (corners, 4). corner
# holds the point each corner of the mesh belongs to.
def corner_colours(attribute, corner, loops):
    values = colour_layers.layer_values(attribute)
    return values[corner[loops]] if attribute.domain == "POINT" else values[loops]


# Collects what the flat surface needs from every part: the new corner positions from PlynthBake, the corner
# counts of the faces, the model's own object, generated and world coordinates at each corner, every UV map and
# every colour layer of the model (white where a part has none), with the name of the one the model shows.
def surface_data(layout):
    counts, local, generated, world = [], [], [], []
    maps = {}
    layers = {}
    render_layer = None
    render_colour = None
    for number, (obj, faces) in enumerate(layout.parts):
        mesh = obj.data
        starts, totals = face_loops(mesh)
        loops = loops_of(starts, totals, faces)
        corner = np.zeros(len(mesh.loops), dtype=np.int32)
        mesh.loops.foreach_get("vertex_index", corner)
        points = np.zeros(len(mesh.vertices) * 3, dtype=np.float32)
        mesh.vertices.foreach_get("co", points)
        points = points.reshape(-1, 3)[corner[loops]]
        low, high = texture_box(mesh)
        matrix = np.array(obj.matrix_world, dtype=np.float32)
        counts.append(totals[faces])
        local.append(points)
        generated.append(generated_coordinates(points, low, high))
        world.append(points @ matrix[:3, :3].T + matrix[:3, 3])
        for layer in mesh.uv_layers:
            uv = np.zeros(len(mesh.loops) * 2, dtype=np.float32)
            layer.data.foreach_get("uv", uv)
            maps.setdefault(layer.name, {})[number] = uv.reshape(-1, 2)[loops]
            if render_layer is None and layer.active_render:
                render_layer = layer.name
        for attribute in mesh.color_attributes:
            if not attribute.name.startswith(colour_layers.OWN_PREFIXES):
                layers.setdefault(attribute.name, {})[number] = corner_colours(attribute, corner, loops)
        if render_colour is None:
            render_colour = colour_layers.render_name(mesh)
    filled = {}
    for name, pieces in maps.items():
        filled[name] = np.concatenate([
            pieces.get(number, np.zeros((len(local[number]), 2), dtype=np.float32))
            for number in range(len(layout.parts))])
    colours = {}
    for name, pieces in layers.items():
        colours[name] = np.concatenate([
            pieces.get(number, np.ones((len(local[number]), 4), dtype=np.float32))
            for number in range(len(layout.parts))])
    return {
        "counts": np.concatenate(counts), "local": np.concatenate(local),
        "generated": np.concatenate(generated), "world": np.concatenate(world),
        "maps": filled, "render_layer": render_layer, "colours": colours, "render_colour": render_colour,
    }


# Adds a float colour attribute to a mesh whose corners are all separate points, holding three numbers each.
def set_attribute(mesh, name, values):
    attribute = mesh.color_attributes.new(name=name, type="FLOAT_COLOR", domain="POINT")
    colours = np.ones((len(values), 4), dtype=np.float32)
    colours[:, :3] = values
    attribute.data.foreach_set("color", colours.reshape(-1))


# Adds a float colour attribute to a mesh whose corners are all separate points, holding the four numbers of each.
def set_colours(mesh, name, values):
    attribute = mesh.color_attributes.new(name=name, type="FLOAT_COLOR", domain="POINT")
    attribute.data.foreach_set("color", np.asarray(values, dtype=np.float32).reshape(-1))


# Builds the object the bake renders: the model's faces laid flat where PlynthBake puts them, with the model's UV
# maps and its real coordinates carried along as attributes, wearing the material.
def build_surface(layout, material):
    data = surface_data(layout)
    total = len(data["local"])
    points = np.zeros((total, 3), dtype=np.float32)
    points[:, :2] = data["maps"][UV_NAME]
    faces = []
    cursor = 0
    for count in data["counts"]:
        faces.append(tuple(range(cursor, cursor + int(count))))
        cursor += int(count)
    mesh = bpy.data.meshes.new(SURFACE_NAME)
    mesh.from_pydata(points.tolist(), [], faces)
    for name, uv in data["maps"].items():
        layer = mesh.uv_layers.new(name=name)
        layer.data.foreach_set("uv", uv.reshape(-1))
        if name == data["render_layer"]:
            layer.active_render = True
    set_attribute(mesh, OBJECT_ATTRIBUTE, data["local"])
    set_attribute(mesh, GENERATED_ATTRIBUTE, data["generated"])
    set_attribute(mesh, POSITION_ATTRIBUTE, data["world"])
    for name, values in data["colours"].items():
        set_colours(mesh, name, values)
    attributes = mesh.color_attributes
    shown = next((i for i, a in enumerate(attributes) if a.name == data["render_colour"]), None)
    if shown is not None:
        attributes.render_color_index = shown
    mesh.materials.append(material)
    surface = bpy.data.objects.new(SURFACE_NAME, mesh)
    bpy.context.scene.collection.objects.link(surface)
    return surface


# Adds an Attribute node that reads one of the carried coordinates and returns it.
def attribute_node(tree, name):
    node = tree.nodes.new("ShaderNodeAttribute")
    node.attribute_type = "GEOMETRY"
    node.attribute_name = name
    return node


# Moves every link that leaves a socket to leave the Vector output of another node.
def redirect(tree, socket, source):
    for link in list(socket.links):
        target = link.to_socket
        tree.links.remove(link)
        tree.links.new(source.outputs["Vector"], target)


# Feeds the nodes of a tree the model's own coordinates: Object and Generated of Texture Coordinate, Position of
# Geometry, and the generated coordinates a procedural texture uses when nothing is linked to it. Node groups are
# copied first, since the copy of a material shares them with the original. copies lists the groups made; done
# maps the groups already handled to their copies.
def feed_coordinates(tree, copies, done):
    sources = {}

    def source(name):
        if name not in sources:
            sources[name] = attribute_node(tree, name)
        return sources[name]

    for node in list(tree.nodes):
        kind = node.bl_idname
        if kind == "ShaderNodeGroup" and node.node_tree is not None:
            original = node.node_tree
            if original.as_pointer() not in done:
                copy = original.copy()
                copies.append(copy)
                done[original.as_pointer()] = copy
                feed_coordinates(copy, copies, done)
            node.node_tree = done[original.as_pointer()]
        elif kind == "ShaderNodeTexCoord":
            for output, name in (("Object", OBJECT_ATTRIBUTE), ("Generated", GENERATED_ATTRIBUTE)):
                if node.outputs[output].is_linked:
                    redirect(tree, node.outputs[output], source(name))
        elif kind == "ShaderNodeNewGeometry":
            if node.outputs["Position"].is_linked:
                redirect(tree, node.outputs["Position"], source(POSITION_ATTRIBUTE))
        elif kind in coordinates.GENERATED_BY_DEFAULT and not node.inputs["Vector"].is_linked:
            tree.links.new(source(GENERATED_ATTRIBUTE).outputs["Vector"], node.inputs["Vector"])


# Points the tangent space Normal Map nodes of a tree at PlynthBake, whose frame on the flat surface is plain X, Y
# and Z, so the rendered normal is the tangent space one the map stores.
def use_bake_frame(tree, done):
    for node in tree.nodes:
        if node.bl_idname == "ShaderNodeNormalMap" and node.space == "TANGENT":
            node.uv_map = UV_NAME
        elif node.bl_idname == "ShaderNodeGroup" and node.node_tree is not None:
            if node.node_tree.as_pointer() not in done:
                done.add(node.node_tree.as_pointer())
                use_bake_frame(node.node_tree, done)


# Renders the channel's node output over the model's surface laid out in UV space with Eevee, grows the islands and
# writes the map. Returns its entry, or None when an opacity map is all opaque. Raises ImageMissing for a missing
# image and a base color that comes out magenta.
def bake(ctx, plan, textures):
    size = eevee_render.bake_size(ctx, bpy.data.materials[plan.node["material"]])
    deep = eevee_render.reads_deep_images(bpy.data.materials[plan.node["material"]])
    channel = plan.channel
    layout = ctx.state["surface_layouts"][plan.node["material"]]
    eevee_render.check_images(plan.node, channel)
    material = eevee_render.emission_copy(plan.node, channel in NORMAL_CHANNELS)
    copies = []
    feed_coordinates(material.node_tree, copies, {})
    if channel in NORMAL_CHANNELS:
        use_bake_frame(material.node_tree, set())
    target = os.path.join(textures, "_render_%s.png" % channel)
    surface = camera = world = None
    hidden = eevee_render.hide_others()
    started = time.monotonic()
    try:
        surface = build_surface(layout, material)
        camera = eevee_render.build_camera()
        world = eevee_render.configure(size, target, channel, deep)
        bpy.context.scene.render.film_transparent = True
        bpy.context.scene.render.image_settings.color_mode = "RGBA"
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
        eevee_render.tear_down((surface, camera), world, hidden)
        bpy.data.materials.remove(material)
        for copy in copies:
            bpy.data.node_groups.remove(copy)
    print("Baked %s over the surface with Eevee at %d px in %.2f s" % (channel, size, time.monotonic() - started))
    covered = pixels[:, :, 3] > 0.5
    if not covered.any():
        raise WorkerError("bake_failed", "The surface of the %s map covers no pixel." % channel)
    colour, covered = dilate(pixels[:, :, :3], covered, DILATE_STEPS)
    colour = fill_rest(colour, covered, FLAT_NORMAL if channel in NORMAL_CHANNELS else None)
    if channel in SRGB_CHANNELS and is_magenta(colour):
        raise ImageMissing("The %s of the material %s came out magenta, the colour Blender shows for an "
                           "image it cannot load." % (channel.replace("_", " "), plan.node["material"]))
    path = os.path.join(textures, channel + ".png")
    if channel in RGB_CHANNELS or channel in NORMAL_CHANNELS:
        write_png(path, encode(colour, deep))
    else:
        plane = colour[:, :, 0]
        if channel == "opacity" and plane.min() >= 0.999:
            return None
        write_grey(path, plane, deep)
    return map_entry(channel, "baked", "Eevee over the surface, %d px" % size)


BAKERS.register("eevee_surface", BakerEntry(ORDER, can_bake, bake))
