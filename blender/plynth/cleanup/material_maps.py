import os
import re
import time

import bpy
import numpy as np

from . import Step, compare_look
from .. import meshes, registry, scene, shading
from ..jobs import WorkerError
from ..importers import hints as import_hints
from ..materials import CHANNELS, EXTRA_CHANNELS, ImageMissing, read_pixels, read_size, to_bytes, write_png
from ..materials import bakers, colour_layers, coordinates, extras, map_math, missing, normal_source, udim
from ..materials.bakers import direct, eevee_surface
from ..materials.sources import blend
from ..registry import CLEANUP_STEPS

ORDER = 90
PREVIEW_SIZE = 1024
MAPS_FOLDER = "textures/maps"
PREVIEW_FOLDER = "textures/preview"
MAX_KEY_LENGTH = 64
NONE_ENTRY = {"file": None, "from": "none", "detail": ""}
# What share of a glass material stays visible in its opacity map, and the brightest red an opacity map may have
# and still count as black all over.
GLASS_OPACITY = 0.25
BLACK_LEVEL = 2.0 / 255.0

# The render settings the Eevee baker changes, put back after the maps are made.
SETTINGS = (
    ("render", ("engine", "resolution_x", "resolution_y", "resolution_percentage", "filepath", "filter_size",
                "use_compositing", "use_sequencer", "film_transparent", "dither_intensity", "use_file_extension")),
    ("view_settings", ("view_transform", "look", "exposure", "gamma")),
    ("display_settings", ("display_device",)),
)


# Makes a folder name from a material name the way the app makes catalog ids: lower case, other runs of
# characters become one underscore, at most 64 characters.
def catalog_key(name):
    key = re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")
    if not key:
        return "asset"
    if key[0].isdigit():
        key = "a_" + key
    return key[:MAX_KEY_LENGTH].rstrip("_") or "asset"


# Returns a key no other material of the asset uses, adding _2, _3 and so on.
def unique_key(name, used):
    base = catalog_key(name)
    key, number = base, 2
    while key in used:
        suffix = "_%d" % number
        key = base[:MAX_KEY_LENGTH - len(suffix)] + suffix
        number += 1
    used.add(key)
    return key


upstream = coordinates.upstream
is_object_bound = coordinates.is_object_bound


# Returns the Principled BSDF to read a material from, possibly one made from a node group, a mix of shaders or
# another shader, or None.
def principled_of(material):
    tree = material.node_tree if material.use_nodes else None
    return blend.readable_principled(tree) if tree is not None else None


# Returns the plan for one channel: the blend source's plan, or a constant when it reads an image that is missing.
def plan_channel(ctx, channel, socket, material, folder):
    plan = blend.plan_for(ctx, channel, socket, material.name, folder)
    if plan.kind != "node":
        return plan
    node = material.node_tree.nodes[plan.node["node"]]
    if node.bl_idname == "ShaderNodeTexImage" and (node.image is None or node.image.size[0] == 0):
        return blend.value_plan(channel, socket)
    return plan


# Returns the plans of a material, or None when it has no Principled BSDF to read. Glass is made see-through first.
def plans_of(ctx, material, folder, glass=None):
    principled = principled_of(material)
    if principled is None:
        return None
    if glass is not None:
        see_through(material.node_tree, principled)
    return {channel: plan_channel(ctx, channel, principled.inputs[name], material, folder)
            for channel, name in blend.SOCKETS.items()}


# Lowers the Alpha of a glass material's Principled BSDF by the light its transmission lets through, so the opacity
# map is see-through where the glass is, in the preview and in every export: full transmission leaves
# GLASS_OPACITY of the material's own alpha.
def see_through(tree, principled):
    weight = blend.transmission_input(principled)
    if weight is None:
        return
    alpha = principled.inputs["Alpha"]
    if blend.resolve_link(weight) is None and blend.resolve_link(alpha) is None:
        alpha.default_value = alpha.default_value * (1.0 - weight.default_value * (1.0 - GLASS_OPACITY))
        return
    through = tree.nodes.new("ShaderNodeMath")
    through.operation = "MULTIPLY_ADD"
    blend.copy_input(tree, weight, through.inputs[0])
    through.inputs[1].default_value = GLASS_OPACITY - 1.0
    through.inputs[2].default_value = 1.0
    both = tree.nodes.new("ShaderNodeMath")
    both.operation = "MULTIPLY"
    blend.copy_input(tree, alpha, both.inputs[0])
    tree.links.new(through.outputs[0], both.inputs[1])
    tree.links.new(both.outputs[0], alpha)


# Says whether a map that was written for an entry is black all over.
def is_black(folder, entry):
    path = os.path.join(folder, os.path.basename(entry["file"]))
    return float(read_pixels(path)[:, :, 0].max()) <= BLACK_LEVEL


# Replaces an opacity map that came out black all over, which would hide the whole material, by the alpha of the
# base color image when it has cut-outs, or by no map. Returns the entry and the reason to report.
def opacity_fallback(ctx, plans, folder, entry):
    os.remove(os.path.join(folder, os.path.basename(entry["file"])))
    base = plans.get("base_color")
    if base is not None and base.kind == "file":
        found = bake_plan(ctx, blend.ChannelPlan("opacity", "alpha", base.file, None, None), folder)
        if found and not is_black(folder, found):
            return found, "its opacity came out fully see-through, so the alpha of its base color is used"
        if found:
            os.remove(os.path.join(folder, os.path.basename(found["file"])))
    return None, "its opacity came out fully see-through and was left out"


# Gives a rebuilt glass material its transmission and IOR back, and keeps them as custom properties so a build
# that rebuilds the material again can do the same. A transmission from a texture stays in the opacity map only.
def keep_glass(material, glass):
    material["plynth_glass"] = True
    material["plynth_ior"] = glass.ior
    if glass.transmission is None:
        return
    material["plynth_transmission"] = glass.transmission
    shader = next((n for n in material.node_tree.nodes if n.bl_idname == "ShaderNodeBsdfPrincipled"), None)
    weight = blend.transmission_input(shader) if shader is not None else None
    if weight is not None:
        weight.default_value = glass.transmission
        shader.inputs["IOR"].default_value = glass.ior


# Returns constant plans for a material that has no Principled BSDF: its viewport color and metallic value.
def constant_plans(material):
    color = [blend.to_srgb(c) for c in material.diffuse_color[:3]]
    return {
        "base_color": blend.ChannelPlan("base_color", "color", None, color, None),
        "normal": blend.ChannelPlan("normal", "value", None, "flat", None),
        "roughness": blend.ChannelPlan("roughness", "value", None, 0.5, None),
        "metallic": blend.ChannelPlan("metallic", "value", None, float(material.metallic), None),
    }


# Returns the plan of a constant for a channel whose nodes could not be rendered: the Principled input's own value.
def default_plan(material, channel):
    principled = principled_of(material)
    if principled is None:
        return constant_plans(material)[channel]
    return blend.value_plan(channel, principled.inputs[blend.SOCKETS[channel]])


# Returns the plan of a channel for a bake over the model's surface: a node reference marked for the surface baker
# when anything feeds the channel, or the plan itself when it is a plain value or colour.
def surface_plan(material, channel, plan, principled, sockets):
    if plan.kind in ("value", "color"):
        return plan
    if plan.kind == "node":
        return plan._replace(node=dict(plan.node, surface=True))
    socket = sockets.get(channel)
    if socket is None and channel in blend.SOCKETS:
        socket = principled.inputs[blend.SOCKETS[channel]]
    if socket is None:
        return plan
    found = blend.resolve_link(socket)
    if found is None:
        return plan
    node, out = found
    if node.bl_idname == "ShaderNodeTexImage" and (node.image is None or node.image.size[0] == 0):
        return blend.value_plan(channel, socket)
    reference = {"material": material.name, "node": node.name, "socket": list(node.outputs).index(out),
                 "surface": True}
    return blend.ChannelPlan(channel, "node", None, None, reference)


# Says whether any channel is fed by nodes that read object or generated coordinates or colour layers a surface bake
# can give. colours holds the names of the colour layers of the material's models that hold something.
def wants_surface(material, plans, colours=()):
    for plan in plans.values():
        if plan.kind == "node" and coordinates.feedable_nodes(material.node_tree.nodes[plan.node["node"]], colours):
            return True
    return False


# Gives the material's objects the UV map PlynthBake and returns the plans of all its channels laid out in it, or
# None when the material needs no surface bake or could not be unwrapped (the reason is then added to reasons). Every
# channel of the material must use the same layout, so images and values that were copied over are drawn again.
def plan_surface(ctx, material, plans, reasons, sockets, force=False):
    colours = colour_layers.live_names(material)
    if not ctx.params.get("surface_bake", False) or not (force or wants_surface(material, plans, colours)):
        return None
    try:
        layout = eevee_surface.prepare(ctx, material)
    except (WorkerError, RuntimeError, TypeError, ValueError) as error:
        reasons.append("it could not be unwrapped for a bake over its surface (%s)" % getattr(error, "message", error))
        return None
    ctx.state.setdefault("surface_layouts", {})[material.name] = layout
    ctx.state.setdefault("uv_maps", {})[material.name] = eevee_surface.UV_NAME
    principled = principled_of(material)
    converted = {channel: surface_plan(material, channel, plan, principled, sockets) for channel, plan in plans.items()}
    normal = plans.get("normal")
    if normal is not None and normal.kind in ("file", "directx"):
        reasons.append("its normal map keeps the directions of the model's own UV layout")
    return converted


# Returns the plan of the occlusion an importer noted for a material: the whole picture, or one colour of it as a
# GLB's occlusion is. None when its image has no file.
def occlusion_plan(note):
    path, index = import_hints.occlusion_file(note)
    if path is None:
        return None
    if index is None:
        return blend.ChannelPlan("occlusion", "file", path, None, None)
    return blend.ChannelPlan("occlusion", "packed", path, None, index)


# Lays the maps of a material out in the UV map its images read: another UV map than the mesh's own is kept for
# the material, images on several UV maps are baked over the surface when that is on, and an occlusion on a UV
# map of its own is left out. Returns the plans laid out over the surface, or None. Reasons the maps are not exact
# are added to not_exact.
def plan_uv_maps(ctx, material, plans, reasons, sockets, not_exact):
    name, mixed, occlusion_apart = udim.uv_choice(material)
    if mixed:
        laid_out = plan_surface(ctx, material, plans, reasons, sockets, force=True)
        if laid_out is None:
            not_exact.append("maps on several UV maps")
        return laid_out
    if name:
        ctx.state.setdefault("uv_maps", {})[material.name] = name
    if occlusion_apart and "occlusion" in plans:
        del plans["occlusion"]
        not_exact.append("an occlusion map on another UV map")
    return None


# Changes the surface numbers for a map the baker brought into 0 to 1 (an EXR height or a bright emission), so
# the result stays the same. A number cut to core's range is added to not_exact.
def follow_change(ctx, plan, numbers, not_exact):
    change = ctx.state.get(direct.CHANGES_KEY, {}).pop((plan.channel, plan.file), None)
    if change is not None and not map_math.apply_change(numbers, change):
        not_exact.append("a %s beyond what the map's numbers can hold" % plan.channel.replace("_", " "))


# Makes one map with the first baker that can. Returns its entry, or None when there is no map.
def bake_plan(ctx, plan, folder):
    entries = sorted(registry.BAKERS.all(), key=lambda pair: pair[1].order)
    baker = next((entry for _, entry in entries if entry.can_bake(ctx, plan)), None)
    if baker is None:
        raise WorkerError("bake_failed", "No baker can make the %s map." % plan.channel)
    return baker.bake(ctx, plan, folder)


# Makes the maps of one material into textures/maps/<key>/. Returns the entries by channel. glass is how the
# material lets light through, or None.
def make_material_maps(ctx, material, key, glass=None):
    output = ctx.params["output_folder"]
    folder = os.path.join(output, *MAPS_FOLDER.split("/"), key)
    os.makedirs(folder, exist_ok=True)
    udim_reason = udim.lay_out(ctx, material) if material.use_nodes and material.node_tree is not None else None
    colour_layers.fold_white(material)
    colours = colour_layers.live_names(material)
    plans = plans_of(ctx, material, output, glass)
    reasons = []
    surface = False
    numbers, not_exact = {}, []
    if plans is not None:
        found, sockets, numbers, not_exact = extras.capture(ctx, material, principled_of(material), output)
        plans.update(found)
        hints = ctx.state.get("import_hints", {}).get(material.name) or {}
        not_exact = list(dict.fromkeys(not_exact + list(hints.get("not_exact", []))))
        if udim_reason:
            not_exact.append(udim_reason)
        if hints.get("occlusion") and "occlusion" not in plans:
            occlusion = occlusion_plan(hints["occlusion"])
            if occlusion is not None:
                plans["occlusion"] = occlusion
        flips = normal_source.decide(ctx, material, plans, principled_of(material), sockets)
        laid_out = plan_surface(ctx, material, plans, reasons, sockets)
        if laid_out is None:
            laid_out = plan_uv_maps(ctx, material, plans, reasons, sockets, not_exact)
        if laid_out is not None:
            plans, surface = laid_out, True
        normal_source.apply(material, plans, flips)
    if plans is None:
        plans = constant_plans(material)
        reasons.append("it has no Principled BSDF")
        if glass is not None:
            plans["opacity"] = blend.ChannelPlan("opacity", "value", None, GLASS_OPACITY, None)
    maps = {}
    for channel in CHANNELS + tuple(c for c in EXTRA_CHANNELS if c in plans):
        plan = plans.get(channel)
        entry = None
        if plan is not None:
            label = channel.replace("_", " ")
            if plan.kind == "node":
                node = material.node_tree.nodes[plan.node["node"]]
                if surface:
                    if coordinates.blocking_nodes(node, colours):
                        reasons.append("its %s depends on the view or on data the maps cannot keep" % label)
                elif colours and any(n.bl_idname in coordinates.COLOUR_NODES for n in upstream(node)):
                    reasons.append("its %s reads the model's colour layers, which only a bake over the surface "
                                   "keeps" % label)
                elif any(is_object_bound(n) for n in upstream(node)):
                    reasons.append("its %s uses object or generated coordinates" % label)
            try:
                entry = bake_plan(ctx, plan, folder)
            except ImageMissing:
                raise
            except (WorkerError, ValueError, OSError) as error:
                message = getattr(error, "message", str(error))
                if plan.kind != "node":
                    raise WorkerError("save_failed", "The %s map of %s could not be made: %s" % (
                        channel, material.name, message))
                reasons.append("its %s could not be rendered" % label)
                entry = bake_plan(ctx, default_plan(material, channel), folder)
            follow_change(ctx, plan, numbers, not_exact)
            if channel == "opacity" and entry and plan.kind != "value" and is_black(folder, entry):
                entry, reason = opacity_fallback(ctx, plans, folder, entry)
                reasons.append(reason)
        if channel in EXTRA_CHANNELS and not entry:
            continue
        maps[channel] = dict(entry) if entry else dict(NONE_ENTRY)
        if entry:
            maps[channel]["file"] = "%s/%s/%s" % (MAPS_FOLDER, key, os.path.basename(entry["file"]))
    if reasons:
        ctx.warn("material_approximated", "%s looks different as maps: %s." % (
            material.name, "; ".join(dict.fromkeys(reasons))))
    numbers = {key: value for key, value in numbers.items() if extras.keeps_number(key, maps)}
    not_exact = list(dict.fromkeys(not_exact))
    if not_exact:
        ctx.warn("material_not_exact", "%s is not exact as maps: %s." % (material.name, ", ".join(not_exact)))
    ctx.state.setdefault("map_extras", {})[material.name] = {"surface": numbers, "not_exact": not_exact}
    return maps


# Returns what the model file said about a material's sides and alpha, for its entry: "two_sided", and
# "alpha_mode" with "alpha_cutoff" only when the material has an opacity map to use them on.
def source_surface(ctx, material, maps):
    hints = ctx.state.get("import_hints", {}).get(material.name) or {}
    found = {}
    if hints.get("two_sided"):
        found["two_sided"] = True
    if hints.get("alpha_mode") and (maps.get("opacity") or {}).get("file"):
        found["alpha_mode"] = hints["alpha_mode"]
        if hints["alpha_mode"] == "mask":
            found["alpha_cutoff"] = float(hints.get("alpha_cutoff", 0.5))
    return found


# Returns the absolute path of a map entry.
def absolute(output, entry):
    return os.path.join(output, *entry["file"].split("/"))


# Returns the pixels of a loaded image as floats, shape (height, width, 4), top row first.
def read_loaded(image):
    width, height = image.size
    buffer = np.empty(width * height * 4, dtype=np.float32)
    image.pixels.foreach_get(buffer)
    return np.flipud(buffer.reshape(height, width, 4))


# Writes a copy of the map scaled so its longest side is PREVIEW_SIZE and returns its entry, or the same
# entry when the map is small enough.
def preview_entry(output, key, channel, entry):
    if not entry["file"]:
        return dict(entry)
    path = absolute(output, entry)
    width, height = read_size(path)
    if max(width, height) <= PREVIEW_SIZE:
        return dict(entry)
    factor = PREVIEW_SIZE / float(max(width, height))
    new_size = (max(1, int(round(width * factor))), max(1, int(round(height * factor))))
    folder = os.path.join(output, *PREVIEW_FOLDER.split("/"))
    os.makedirs(folder, exist_ok=True)
    image = bpy.data.images.load(path, check_existing=False)
    try:
        image.colorspace_settings.name = "Non-Color"
        image.alpha_mode = "CHANNEL_PACKED"
        image.scale(*new_size)
        pixels = to_bytes(read_loaded(image))
    finally:
        bpy.data.images.remove(image)
    name = "%s_%s.png" % (key, channel)
    write_png(os.path.join(folder, name), pixels[:, :, :3])
    copy = dict(entry)
    copy["file"] = "%s/%s" % (PREVIEW_FOLDER, name)
    return copy


# Points every image that has a preview copy at the copy, for an FBX the app loads. Returns what to give
# back to restore_images. Images with no copy in textures/preview/ are left alone.
def use_preview_images(folder):
    swapped = []
    for image in bpy.data.images:
        path = image.filepath.replace("\\", "/")
        match = re.match(r"^//textures/maps/([^/]+)/([^/]+)\.[A-Za-z]+$", path)
        if image.source != "FILE" or not match:
            continue
        name = "%s_%s.png" % (match.group(1), match.group(2))
        if os.path.isfile(os.path.join(folder, *PREVIEW_FOLDER.split("/"), name)):
            swapped.append((image, image.filepath))
            image.filepath = "//%s/%s" % (PREVIEW_FOLDER, name)
    return swapped


# Puts the images back to the files use_preview_images replaced.
def restore_images(swapped):
    for image, path in swapped:
        image.filepath = path


# Remembers the render settings the baker changes and returns a function that puts them back.
def remember_scene():
    scene = bpy.context.scene
    saved = []
    for holder, names in SETTINGS:
        target = getattr(scene, holder)
        saved.extend((target, name, getattr(target, name)) for name in names)
    saved.append((scene.eevee, "taa_render_samples", getattr(scene.eevee, "taa_render_samples", None)))
    world = scene.world.name if scene.world is not None else None
    camera = scene.camera.name if scene.camera is not None else None

    def restore():
        for target, name, value in saved:
            try:
                if value is not None:
                    setattr(target, name, value)
            except (AttributeError, TypeError, RuntimeError):
                pass
        scene.world = bpy.data.worlds.get(world) if world is not None else None
        scene.camera = bpy.data.objects.get(camera) if camera is not None else None
    return restore


# Rebuilds a material from its maps in textures/maps/. Saving asset.blend makes the image paths relative.
def rebuild_material(output, material, maps, uv_map=None, surface=None):
    paths = {channel: absolute(output, entry) for channel, entry in maps.items() if entry["file"]}
    shading.apply_maps(material, paths, uv_map, surface or None)


# Lists the image files the rebuilt materials use, relative to the output folder, and deletes the copies of
# the source images that nothing uses any more.
def update_textures(ctx):
    output = ctx.params["output_folder"]
    used = set()
    for image in bpy.data.images:
        if image.source == "FILE" and image.users > 0:
            absolute_path = os.path.abspath(bpy.path.abspath(image.filepath, start=output))
            used.add(os.path.relpath(absolute_path, output).replace("\\", "/"))
    for name in ctx.state.get("textures", []):
        if name not in used and os.path.isfile(os.path.join(output, *name.split("/"))):
            os.remove(os.path.join(output, *name.split("/")))
    ctx.state["textures"] = sorted(used)


# Puts the UV map each material's maps are laid out in (a bake over the surface, a file's second set of UVs) into
# the first UV map of every mesh, on the faces of that material, so no material names a UV map any more. A game
# engine reads the first UV map for every material, and so does every build that places the asset.
def first_uv_map(ctx):
    named = ctx.state.get("uv_maps", {})
    if not named:
        return
    meshes.unify_object_uv_maps(scene.mesh_objects(scene.scene_objects()), named)
    named.clear()


# Makes the maps of every material of the asset, rebuilds the materials from them and writes the preview copies.
def run(ctx):
    registry.discover(bakers)
    output = ctx.params["output_folder"]
    ctx.state["material_maps"] = []
    started = time.monotonic()
    materials = [bpy.data.materials[name] for name in ctx.state.get("materials", []) if name in bpy.data.materials]
    missing.handle(ctx, materials)
    compare_look.snapshot(ctx)
    restore = remember_scene()
    used = set()
    made = []
    try:
        for name in ctx.state.get("materials", []):
            material = bpy.data.materials.get(name)
            if material is not None:
                key = unique_key(name, used)
                glass = blend.glass_of(material.node_tree) if material.use_nodes else None
                made.append((material, key, make_material_maps(ctx, material, key, glass), glass))
    finally:
        restore()
    first_uv_map(ctx)
    for material, key, maps, glass in made:
        uv_map = ctx.state.get("uv_maps", {}).get(material.name)
        try:
            extra = ctx.state.get("map_extras", {}).get(material.name, {})
            rebuild_material(output, material, maps, uv_map, extra.get("surface"))
            if glass is not None:
                keep_glass(material, glass)
            previews = {channel: preview_entry(output, key, channel, entry) for channel, entry in maps.items()}
        except (shading.MapError, ValueError, OSError) as error:
            raise WorkerError("save_failed", "The maps of %s could not be used: %s" % (material.name, error))
        entry = {"name": material.name, "maps": maps, "preview_maps": previews}
        if uv_map:
            entry["uv_map"] = uv_map
        if extra.get("surface"):
            entry["surface"] = extra["surface"]
        if extra.get("not_exact"):
            entry["not_exact"] = extra["not_exact"]
        entry.update(source_surface(ctx, material, maps))
        if entry.get("two_sided"):
            material.use_backface_culling = False
        ctx.state["material_maps"].append(entry)
    normal_source.warn_unnamed(ctx)
    bpy.data.orphans_purge(do_recursive=True)
    update_textures(ctx)
    print("Made the maps of %d materials in %.2f s" % (len(made), time.monotonic() - started))


CLEANUP_STEPS.register("material_maps", Step(ORDER, "Making the material maps", run))
