import math
import os
import traceback

import bmesh
import bpy
import numpy as np
from mathutils import Vector

from . import Step, far_rules, glass_rules, rooms, will_write
from . import exterior_only, zone_rules
from .. import exporters, scene
from ..exporters import fbx  # noqa: F401
from ..registry import EXPORT_STEPS

ORDER = far_rules.step_order(28)
WRITE_ORDER = 60.8
WELD_DISTANCE = 0.001
BAKE_MARGIN = 4
CAGE_EXTRUSION = 0.1
GLOW_ATTRIBUTE = "FarGlow"


# Makes the far version of the building when the job asks for it (issue 124): copies of the shell, the doors and the
# windows are joined, simplified to the job's triangle limit, unwrapped into one picture and the base colour of the
# real materials is baked into it. The bake happens here, where the building still has its shell as it was; the files
# are written later by write, once the checks have decided whether the building is written at all. The building's own
# objects are never changed. Anything that goes wrong only leaves the far version out: ctx.state["far_report"] stays
# None and ctx.state["far_warning"] says why.
def run(ctx):
    ctx.state["far_report"] = None
    ctx.state["far_warning"] = None
    ctx.state["far_build"] = None
    far = ctx.params.get("far_proxy")
    if not far or not will_write(ctx):
        return
    try:
        ctx.state["far_build"] = make(ctx, far)
    except Exception as error:
        traceback.print_exc()
        ctx.state["far_warning"] = "The far version could not be made: %s." % error


# Writes the far mesh and its pictures when the building is written (no failed check, or forced), then takes what the
# bake left out of the file in every case. Fills ctx.state["far_report"].
def write(ctx):
    held = ctx.state.get("far_build")
    if held is None:
        return
    ctx.state["far_build"] = None
    try:
        if will_write(ctx) and ctx.state.get("written"):
            ctx.state["far_report"] = write_files(ctx, ctx.params["far_proxy"], held)
    except Exception as error:
        traceback.print_exc()
        ctx.state["far_warning"] = "The far version could not be made: %s." % error
    finally:
        release(held)


# Returns the objects that make the far mesh. The inside pieces of a split are left out, and so is the glass the parts
# step kept of the library assets, whose frames are not in the far mesh either.
def source_objects(ctx):
    return [o for o in ctx.state["meshes"] if far_rules.is_source_kind(o.get("plynth_kind")) and o.type == "MESH"
            and len(o.data.polygons) > 0 and not far_rules.is_inside_object(o.get("plynth_zone"))
            and o.get(glass_rules.MARK) is None]


# Removes the faces the inside step tagged as inside from a mesh. The tags are there whether or not the send splits
# the inside off.
def drop_inside(mesh):
    attribute = mesh.attributes.get(far_rules.INSIDE_ATTRIBUTE)
    if attribute is None or attribute.domain != "FACE" or attribute.data_type != "INT":
        return
    editor = bmesh.new()
    editor.from_mesh(mesh)
    layer = editor.faces.layers.int.get(far_rules.INSIDE_ATTRIBUTE)
    if layer is not None:
        flags = [f[layer] for f in editor.faces]
        gone = set(far_rules.inside_faces(flags))
        if gone:
            bmesh.ops.delete(editor, geom=[f for f in editor.faces if f.index in gone], context="FACES")
            editor.to_mesh(mesh)
    editor.free()
    mesh.update()


# Paints the window glow into a mesh in world space (issue 221): a colour on every corner, the lit value of the window
# in red and 1 in green on the faces of a glass material, 0 on every other face. The faces of one pane touch, and the
# panes of one window lie close together, so each window gets one value (far_rules.window_values), as the building's
# glass mesh carries it (part_glass.mark_window_values), and the room it lights in blue (rooms.room_finder), so the
# engine can switch the far windows room by room.
def paint_glow(mesh, middle, room_of=None):
    glass = [far_rules.is_glass_material(m.name if m else "", bool(m and m.get("plynth_glass")))
             for m in mesh.materials]
    editor = bmesh.new()
    editor.from_mesh(mesh)
    faces = [f for f in editor.faces if f.material_index < len(glass) and glass[f.material_index]]
    groups = far_rules.face_groups([[v.index for v in f.verts] for f in faces])
    panes = []
    for group in groups:
        members = [faces[i] for i in group]
        biggest = max(members, key=lambda f: f.calc_area())
        panes.append(([tuple(v.co) for f in members for v in f.verts], tuple(biggest.normal)))
    values = {}
    for group, mark in zip(groups, far_rules.window_marks(panes, middle, room_of)):
        for i in group:
            values[faces[i].index] = mark
    layer = editor.loops.layers.float_color.get(GLOW_ATTRIBUTE) or editor.loops.layers.float_color.new(GLOW_ATTRIBUTE)
    for face in editor.faces:
        colour = far_rules.glow_colour(*values.get(face.index, (None, 0))) + (1.0,)
        for loop in face.loops:
            loop[layer] = colour
    editor.to_mesh(mesh)
    editor.free()
    mesh.update()


# Makes one joined copy of the source objects in world space, every opening of a wall closed with a flat back plane (as
# the outside only version does), so the place of a library door or window, whose own mesh is not in the building here,
# is not a hole. Returns the new object. With a middle of the building it also carries the window glow colours.
def joined_copy(sources, middle=None, room_of=None):
    copies = []
    for source in sources:
        mesh = source.data.copy()
        drop_inside(mesh)
        if not len(mesh.polygons):
            bpy.data.meshes.remove(mesh)
            continue
        mesh.transform(source.matrix_world)
        copy = bpy.data.objects.new("far_source_%d" % len(copies), mesh)
        bpy.context.scene.collection.objects.link(copy)
        exterior_only.close_openings(copy)
        if middle is not None:
            paint_glow(mesh, middle, room_of)
        copies.append(copy)
    if not copies:
        raise ValueError("the building has no outside faces to make it from")
    lead = copies[0]
    if len(copies) > 1:
        with bpy.context.temp_override(active_object=lead, selected_editable_objects=copies, selected_objects=copies):
            bpy.ops.object.join()
    return lead


# Welds the points of a mesh, drops the faces of the underside and cuts every face into triangles.
def clean_mesh(mesh):
    editor = bmesh.new()
    editor.from_mesh(mesh)
    bmesh.ops.remove_doubles(editor, verts=editor.verts[:], dist=WELD_DISTANCE)
    if editor.verts:
        lowest = min(v.co.z for v in editor.verts)
        down = [f for f in editor.faces if f.normal.z < far_rules.UNDERSIDE_NORMAL
                and all(v.co.z - lowest < far_rules.UNDERSIDE_HEIGHT for v in f.verts)]
        if len(down) < len(editor.faces):
            bmesh.ops.delete(editor, geom=down, context="FACES")
    bmesh.ops.triangulate(editor, faces=editor.faces[:])
    editor.to_mesh(mesh)
    editor.free()
    mesh.update()


# Returns a new mesh with the decimate modifier applied at the ratio, taken from the source object's evaluated form.
def decimated(obj, ratio):
    for modifier in list(obj.modifiers):
        obj.modifiers.remove(modifier)
    modifier = obj.modifiers.new("far", "DECIMATE")
    modifier.decimate_type = "COLLAPSE"
    modifier.ratio = ratio
    modifier.use_collapse_triangulate = True
    bpy.context.view_layer.update()
    evaluated = obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
    return bpy.data.meshes.new_from_object(evaluated)


# Simplifies the mesh of an object to at most wanted triangles. Returns the new mesh.
def simplify(obj, wanted):
    source = len(obj.data.polygons)
    ratio = far_rules.target_ratio(source, wanted)
    mesh = None
    for _ in range(far_rules.MAX_TRIES):
        if mesh is not None:
            bpy.data.meshes.remove(mesh)
        mesh = decimated(obj, ratio)
        produced = len(mesh.polygons)
        if produced <= wanted or ratio <= 0.001:
            break
        ratio = far_rules.next_ratio(ratio, produced, wanted)
    return mesh


# Gives the mesh one fresh UV map unwrapped into the whole picture.
def unwrap(obj, size):
    mesh = obj.data
    for layer in list(mesh.uv_layers):
        mesh.uv_layers.remove(layer)
    mesh.uv_layers.new(name="FarUV")
    view = bpy.context.view_layer
    for other in bpy.context.scene.collection.all_objects:
        other.select_set(False)
    view.objects.active = obj
    obj.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    try:
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.uv.smart_project(angle_limit=math.radians(66.0), island_margin=far_rules.island_margin(size))
    finally:
        bpy.ops.object.mode_set(mode="OBJECT")


# Makes the far material: one picture on the base colour, rough, not metallic. Returns the material and the picture node.
def far_material(name, image):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    principled = next(n for n in tree.nodes if n.type == "BSDF_PRINCIPLED")
    node = tree.nodes.new("ShaderNodeTexImage")
    node.image = image
    node.label = "Base Color"
    tree.links.new(node.outputs["Color"], principled.inputs["Base Color"])
    principled.inputs["Roughness"].default_value = 0.9
    principled.inputs["Metallic"].default_value = 0.0
    tree.nodes.active = node
    node.select = True
    return material


# Gives the object copies of its materials that show only the base colour, as an emission: the colour a Principled
# shader gets from its picture or its value, with no lighting, metal or roughness in it. The originals are not
# touched. Returns the copies, to be removed by the caller.
def flat_colour_materials(obj):
    copies = []
    for index, material in enumerate(obj.data.materials):
        if material is None:
            continue
        copy = material.copy()
        obj.data.materials[index] = copy
        copies.append(copy)
        if not copy.use_nodes or copy.node_tree is None:
            copy.use_nodes = True
            copy.node_tree.nodes.clear()
            principled = None
        else:
            principled = next((n for n in copy.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        tree = copy.node_tree
        emission = tree.nodes.new("ShaderNodeEmission")
        output = next((n for n in tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None)
        if output is None:
            output = tree.nodes.new("ShaderNodeOutputMaterial")
        socket = principled.inputs["Base Color"] if principled is not None else None
        if socket is not None and socket.is_linked:
            tree.links.new(socket.links[0].from_socket, emission.inputs["Color"])
        elif socket is not None:
            emission.inputs["Color"].default_value = socket.default_value
        else:
            emission.inputs["Color"].default_value = tuple(copy.diffuse_color)
        tree.links.new(emission.outputs["Emission"], output.inputs["Surface"])
    return copies


# Returns whether any face of the sources is glass.
def has_glass(sources):
    for source in sources:
        for material in source.data.materials:
            if material is not None and far_rules.is_glass_material(material.name, bool(material.get("plynth_glass"))):
                return True
    return False


# Gives the glow copy one material that shows its glow colours as an emission, so a bake reads them as they are.
def glow_source_material(high):
    material = bpy.data.materials.new("far_glow_source")
    material.use_nodes = True
    tree = material.node_tree
    tree.nodes.clear()
    attribute = tree.nodes.new("ShaderNodeAttribute")
    attribute.attribute_name = GLOW_ATTRIBUTE
    emission = tree.nodes.new("ShaderNodeEmission")
    output = tree.nodes.new("ShaderNodeOutputMaterial")
    tree.links.new(attribute.outputs["Color"], emission.inputs["Color"])
    tree.links.new(emission.outputs["Emission"], output.inputs["Surface"])
    high.data.materials.clear()
    high.data.materials.append(material)
    index = [0] * len(high.data.polygons)
    high.data.polygons.foreach_set("material_index", index)
    high.data.update()
    return material


# Bakes the window glow of the sources into a second picture of the far mesh. The picture holds raw numbers, not a
# colour, so it is not colour managed. Returns (the picture's file name, the picture, its material); the caller saves
# the picture and removes both.
def bake_glow(ctx, far, sources, proxy, size, reach, middle):
    glow = joined_copy(sources, middle, rooms.room_finder(ctx))
    material = image = glow_material = None
    try:
        glow_material = glow_source_material(glow)
        name = far_rules.glow_texture_name(far["texture"])
        image = bpy.data.images.new(os.path.splitext(name)[0], size, size, alpha=False)
        image.colorspace_settings.name = "Non-Color"
        material = far_material(far_rules.material_name(far["file"]) + "_Glow", image)
        proxy.data.materials.clear()
        proxy.data.materials.append(material)
        bake(glow, proxy, size, reach)
        return name, image, material
    except Exception:
        for datablock, store in ((material, bpy.data.materials), (image, bpy.data.images)):
            if datablock is not None:
                store.remove(datablock)
        raise
    finally:
        data = glow.data
        bpy.data.objects.remove(glow, do_unlink=True)
        if data.users == 0:
            bpy.data.meshes.remove(data)
        if glow_material is not None:
            bpy.data.materials.remove(glow_material)


# Bakes the base colour of the high object into the far object's picture.
def bake(high, low, size, reach):
    scene_now = bpy.context.scene
    engine = scene_now.render.engine
    samples = scene_now.cycles.samples if hasattr(scene_now, "cycles") else None
    device = scene_now.cycles.device if hasattr(scene_now, "cycles") else None
    try:
        scene_now.render.engine = "CYCLES"
        scene_now.cycles.device = "CPU"
        scene_now.cycles.samples = 1
        for other in scene_now.collection.all_objects:
            other.select_set(False)
        high.select_set(True)
        low.select_set(True)
        bpy.context.view_layer.objects.active = low
        bpy.ops.object.bake(type="EMIT", use_selected_to_active=True,
                            cage_extrusion=CAGE_EXTRUSION, max_ray_distance=reach, margin=BAKE_MARGIN,
                            margin_type="EXTEND", use_clear=True, target="IMAGE_TEXTURES")
    finally:
        scene_now.render.engine = engine
        if samples is not None:
            scene_now.cycles.samples = samples
        if device is not None:
            scene_now.cycles.device = device


# Paints the part of the picture no face uses with the average colour of the rest, so the smaller copies of the picture
# an engine makes never blend black into the edges of the shapes.
def fill_empty(image):
    pixels = np.empty(len(image.pixels), dtype=np.float32)
    image.pixels.foreach_get(pixels)
    pixels = pixels.reshape(-1, 4)
    empty = np.all(pixels[:, :3] < 1e-6, axis=1)
    if empty.all() or not empty.any():
        return
    pixels[empty, :3] = pixels[~empty, :3].mean(axis=0)
    pixels[:, 3] = 1.0
    image.pixels.foreach_set(pixels.ravel())
    image.update()


# Returns the middle of a pair of corners.
def glow_middle(bounds):
    return tuple((a + b) / 2.0 for a, b in zip(bounds[0], bounds[1]))


# Bakes the far version and keeps it for write: the far mesh (out of the scene's collections, so no step sees it), its
# picture and material, the glow picture when the building has glass, and the numbers of the result.
def make(ctx, far):
    sources = source_objects(ctx)
    if not sources:
        raise ValueError("the building has no walls, floors or roofs to make it from")
    size = int(far["texture_size"])
    wanted = int(far["triangles"])
    prefix = ctx.state["profile"].mesh_prefix
    held = {"proxy": None, "image": None, "material": None, "glow": None, "back": None, "size": size}
    made = []
    mesh = None
    flat = []
    try:
        held["back"] = None if bpy.data.materials.get(zone_rules.BACK_SLOT) else zone_rules.BACK_SLOT
        exterior_only.prepare_back_material()
        high = joined_copy(sources)
        made.append(high)
        flat = flat_colour_materials(high)
        held["source_triangles"] = scene.triangle_count([high])
        bounds = scene.world_bounds([high])
        largest = max(b - a for a, b in zip(bounds[0], bounds[1]))
        low_mesh = high.data.copy()
        clean_mesh(low_mesh)
        draft = bpy.data.objects.new("far_draft", low_mesh)
        bpy.context.scene.collection.objects.link(draft)
        made.append(draft)
        mesh = simplify(draft, wanted)
        mesh.materials.clear()
        mesh.name = far_rules.mesh_name(far["file"], prefix)
        proxy = bpy.data.objects.new(mesh.name, mesh)
        bpy.context.scene.collection.objects.link(proxy)
        held["proxy"] = proxy
        unwrap(proxy, size)
        image = bpy.data.images.new(os.path.splitext(far["texture"])[0], size, size, alpha=False)
        held["image"] = image
        image.colorspace_settings.name = "sRGB"
        material = far_material(far_rules.material_name(far["file"]), image)
        held["material"] = material
        mesh.materials.append(material)
        bake(high, proxy, size, far_rules.ray_distance(largest))
        fill_empty(image)
        if has_glass(sources):
            held["glow"] = bake_glow(ctx, far, sources, proxy, size, far_rules.ray_distance(largest),
                                     glow_middle(bounds))
            proxy.data.materials.clear()
            proxy.data.materials.append(material)
        held["triangles"] = scene.triangle_count([proxy])
        bpy.context.scene.collection.objects.unlink(proxy)
    except Exception:
        release(held)
        raise
    finally:
        for obj in made:
            data = obj.data
            bpy.data.objects.remove(obj, do_unlink=True)
            if data is not None and data.users == 0:
                bpy.data.meshes.remove(data)
        for copy in flat:
            bpy.data.materials.remove(copy)
    return held


# Saves the far picture, the glow picture and the far mesh into the output folder. Returns the entry of the result's
# far_proxy.
def write_files(ctx, far, held):
    folder = os.path.join(ctx.params["output_folder"], ctx.params["textures_folder"])
    os.makedirs(folder, exist_ok=True)
    pictures = [(held["image"], far["texture"])]
    if held["glow"]:
        pictures.append((held["glow"][1], held["glow"][0]))
    for picture, name in pictures:
        picture.filepath_raw = os.path.join(folder, name)
        picture.file_format = "PNG"
        picture.save()
    proxy = held["proxy"]
    bpy.context.scene.collection.objects.link(proxy)
    try:
        target = os.path.join(ctx.params["output_folder"], far["file"])
        exporters.write_file("fbx", [proxy], target, "RELATIVE")
    finally:
        bpy.context.scene.collection.objects.unlink(proxy)
    return {"file": far["file"], "texture": far["texture"], "texture_size": held["size"],
            "triangles": held["triangles"], "source_triangles": held["source_triangles"],
            "distance": float(far["distance"])}


# Removes what the bake made from the file: the far mesh, its pictures and materials, and the dark back material when
# the bake was the one that made it.
def release(held):
    proxy = held.get("proxy")
    if proxy is not None:
        data = proxy.data
        bpy.data.objects.remove(proxy, do_unlink=True)
        if data is not None and data.users == 0:
            bpy.data.meshes.remove(data)
    for datablock, store in ((held.get("material"), bpy.data.materials), (held.get("image"), bpy.data.images)):
        if datablock is not None:
            store.remove(datablock)
    if held.get("glow"):
        _, image, material = held["glow"]
        bpy.data.materials.remove(material)
        bpy.data.images.remove(image)
    if held.get("back") and bpy.data.materials.get(held["back"]) is not None:
        bpy.data.materials.remove(bpy.data.materials[held["back"]])


EXPORT_STEPS.register("far_proxy", Step(ORDER, "Making the far version", run))
EXPORT_STEPS.register("far_proxy_write", Step(WRITE_ORDER, "Writing the far version", write))
