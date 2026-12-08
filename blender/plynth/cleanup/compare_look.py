import os

import bpy
import numpy as np

from . import Step
from .. import scene as scene_tools
from .. import thumbnail
from ..jobs import WorkerError
from ..materials import read_pixels, to_bytes, write_png
from ..registry import CLEANUP_STEPS

ORDER = 95
LOOK_SIZE = 512
BACKGROUND = [0.0549, 0.0667, 0.0863]
# The look changed when the mean Delta E 2000 over the asset's pixels is above LOOK_LIMIT, or the mean of its worst
# WORST_SHARE of pixels is above twice that. LOOK_LIMIT is kLookDifferenceLimit of core AssetJobs.h.
LOOK_LIMIT = 3.0
WORST_SHARE = 0.05
BACKGROUND_TOLERANCE = 3.0 / 255.0
# A material is named when it holds at least this share of the worst pixels.
NAMING_SHARE = 0.15
COMPARE_NAME = "compare.png"
TEMPORARY = "plynth_look.png"
ID_PREFIX = "plynth_look_id_"


# Returns the specification the thumbnail rig takes for a look picture.
def look_spec(ctx):
    background = ctx.params.get("thumbnail", {}).get("background") or BACKGROUND
    return {"size": LOOK_SIZE, "background": background}


# Puts every see-through material in blended mode for the look picture and returns the function that puts them
# back. A dithered material renders as noise, which the rebuilt material (always blended) does not have, and
# the noise alone would raise the warning.
def blend_see_through():
    changed = []
    for material in bpy.data.materials:
        if (not material.use_nodes or getattr(material, "surface_render_method", "BLENDED") == "BLENDED"
                or material.node_tree is None):
            continue
        for node in material.node_tree.nodes:
            alpha = node.inputs.get("Alpha") if node.type == "BSDF_PRINCIPLED" else None
            if alpha is not None and (alpha.is_linked or alpha.default_value < 0.999):
                changed.append((material, material.surface_render_method))
                material.surface_render_method = "BLENDED"
                break

    def restore():
        for material, method in changed:
            material.surface_render_method = method
    return restore


# Renders the asset as the thumbnail does, at LOOK_SIZE, and returns its pixels (height, width, 3) as floats, top row
# first. The rig, the world and the render settings it changed are put back.
def render_look(ctx):
    from .material_maps import remember_scene
    path = os.path.join(ctx.work_folder, TEMPORARY)
    restore = remember_scene()
    restore_blend = blend_see_through()
    try:
        thumbnail.render_thumbnail(path, look_spec(ctx))
        return read_pixels(path)[:, :, :3]
    finally:
        restore_blend()
        if os.path.exists(path):
            os.remove(path)
        thumbnail.remove_old_rig()
        world = bpy.data.worlds.get("plynth_thumb_world")
        if world is not None:
            bpy.data.worlds.remove(world)
        bpy.context.view_layer.update()
        restore()


# Renders the asset with the materials it has now and keeps the picture, so the look check can compare it with the
# rebuilt materials. A render that fails leaves no picture and the check is skipped.
def snapshot(ctx):
    ctx.state.pop("look_before", None)
    if not scene_tools.mesh_objects(scene_tools.scene_objects()):
        return
    try:
        ctx.state["look_before"] = render_look(ctx)
    except (WorkerError, RuntimeError) as error:
        print("The look check has no picture of the original: %s" % getattr(error, "message", error))


# Converts sRGB values from 0 to 1 to CIE Lab (D65), shape (..., 3).
def to_lab(srgb):
    linear = np.where(srgb <= 0.04045, srgb / 12.92, ((srgb + 0.055) / 1.055) ** 2.4)
    matrix = np.array([[0.4124564, 0.3575761, 0.1804375], [0.2126729, 0.7151522, 0.0721750],
                       [0.0193339, 0.1191920, 0.9503041]])
    xyz = linear @ matrix.T / np.array([0.95047, 1.0, 1.08883])
    f = np.where(xyz > 216.0 / 24389.0, np.cbrt(xyz), (24389.0 / 27.0 * xyz + 16.0) / 116.0)
    return np.stack([116.0 * f[..., 1] - 16.0, 500.0 * (f[..., 0] - f[..., 1]), 200.0 * (f[..., 1] - f[..., 2])],
                    axis=-1)


# Returns the CIE Delta E 2000 between two pictures of Lab values, one number for each pixel.
def delta_e_2000(first, second):
    l1, a1, b1 = first[..., 0], first[..., 1], first[..., 2]
    l2, a2, b2 = second[..., 0], second[..., 1], second[..., 2]
    c1, c2 = np.hypot(a1, b1), np.hypot(a2, b2)
    mean_c = (c1 + c2) / 2.0
    g = 0.5 * (1.0 - np.sqrt(mean_c ** 7 / (mean_c ** 7 + 25.0 ** 7)))
    a1p, a2p = (1.0 + g) * a1, (1.0 + g) * a2
    c1p, c2p = np.hypot(a1p, b1), np.hypot(a2p, b2)
    h1p = np.degrees(np.arctan2(b1, a1p)) % 360.0
    h2p = np.degrees(np.arctan2(b2, a2p)) % 360.0
    dl = l2 - l1
    dc = c2p - c1p
    dh = h2p - h1p
    dh = np.where(dh > 180.0, dh - 360.0, np.where(dh < -180.0, dh + 360.0, dh))
    dh = np.where(c1p * c2p == 0.0, 0.0, dh)
    dhp = 2.0 * np.sqrt(c1p * c2p) * np.sin(np.radians(dh) / 2.0)
    mean_l = (l1 + l2) / 2.0
    mean_cp = (c1p + c2p) / 2.0
    total = h1p + h2p
    mean_h = np.where(np.abs(h1p - h2p) <= 180.0, total / 2.0, np.where(total < 360.0, (total + 360.0) / 2.0,
                                                                         (total - 360.0) / 2.0))
    mean_h = np.where(c1p * c2p == 0.0, total, mean_h)
    t = (1.0 - 0.17 * np.cos(np.radians(mean_h - 30.0)) + 0.24 * np.cos(np.radians(2.0 * mean_h))
         + 0.32 * np.cos(np.radians(3.0 * mean_h + 6.0)) - 0.20 * np.cos(np.radians(4.0 * mean_h - 63.0)))
    sl = 1.0 + 0.015 * (mean_l - 50.0) ** 2 / np.sqrt(20.0 + (mean_l - 50.0) ** 2)
    sc = 1.0 + 0.045 * mean_cp
    sh = 1.0 + 0.015 * mean_cp * t
    rotation = (-2.0 * np.sqrt(mean_cp ** 7 / (mean_cp ** 7 + 25.0 ** 7))
                * np.sin(np.radians(60.0 * np.exp(-(((mean_h - 275.0) / 25.0) ** 2)))))
    return np.sqrt((dl / sl) ** 2 + (dc / sc) ** 2 + (dhp / sh) ** 2 + rotation * (dc / sc) * (dhp / sh))


# Returns which pixels belong to the asset: the ones that differ from the plain background in either picture.
def asset_pixels(first, second, background):
    wanted = np.asarray(background, dtype=np.float32)
    return ((np.abs(first - wanted).max(axis=-1) > BACKGROUND_TOLERANCE)
            | (np.abs(second - wanted).max(axis=-1) > BACKGROUND_TOLERANCE))


# Measures how far apart two pictures are over the asset's pixels. Returns (mean, worst, differences, mask): the
# mean Delta E, the mean of the worst WORST_SHARE of pixels, and the per pixel numbers with the asset mask.
def measure_difference(before, after, background):
    differences = delta_e_2000(to_lab(before), to_lab(after))
    mask = asset_pixels(before, after, background)
    if not mask.any():
        return 0.0, 0.0, differences, mask
    values = np.sort(differences[mask])
    worst = values[-max(1, int(round(len(values) * WORST_SHARE))):]
    return float(values.mean()), float(worst.mean()), differences, mask


# Renders every material as a flat colour of its own over the same view and returns the picture with the names in
# the order of the colours, so a pixel can be told from the material it shows.
def material_picture(ctx):
    slots = []
    flat = []
    names = []
    for obj in scene_tools.mesh_objects(scene_tools.scene_objects()):
        for slot in obj.material_slots:
            if slot.material is not None:
                slots.append((slot, slot.material))
    for _slot, material in slots:
        if material.name not in names:
            names.append(material.name)
    try:
        for index, name in enumerate(names):
            material = bpy.data.materials.new(ID_PREFIX + name)
            material.use_nodes = True
            tree = material.node_tree
            tree.nodes.clear()
            emission = tree.nodes.new("ShaderNodeEmission")
            emission.inputs["Color"].default_value = identity_colour(index)
            output = tree.nodes.new("ShaderNodeOutputMaterial")
            tree.links.new(emission.outputs["Emission"], output.inputs["Surface"])
            flat.append(material)
        for slot, material in slots:
            slot.material = flat[names.index(material.name)]
        pixels = render_look(ctx)
    finally:
        for slot, material in slots:
            slot.material = material
        for material in flat:
            bpy.data.materials.remove(material)
    return pixels, names


# Returns the linear colour that stands for the material with this number: its number in the red and green bytes.
def identity_colour(index):
    low, high = (index + 1) % 16, (index + 1) // 16
    return (srgb_to_linear(low * 16 / 255.0), srgb_to_linear(high * 16 / 255.0), 0.0, 1.0)


# Returns the linear value of an sRGB value from 0 to 1.
def srgb_to_linear(value):
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


# Returns the names of the materials that hold the most of the worst pixels.
def worst_materials(ctx, differences, mask):
    try:
        picture, names = material_picture(ctx)
    except (WorkerError, RuntimeError):
        return []
    codes = np.rint(picture * 255.0 / 16.0).astype(np.int32)
    index = codes[..., 0] + codes[..., 1] * 16 - 1
    values = np.sort(differences[mask])
    cutoff = values[-max(1, int(round(len(values) * WORST_SHARE)))]
    worst = mask & (differences >= cutoff)
    if not worst.any():
        return []
    found = []
    for number, name in enumerate(names):
        if float(np.mean(index[worst] == number)) >= NAMING_SHARE:
            found.append(name)
    return found


# Writes the original on the left and the result on the right as one picture.
def write_compare(path, before, after):
    write_png(path, to_bytes(np.concatenate([before, after], axis=1)))


# Compares the render made before the maps with the asset as it is now. A clear difference gives the warning
# look_changed with the materials of the worst region and writes compare.png into the item folder.
def run(ctx):
    before = ctx.state.pop("look_before", None)
    if before is None:
        return
    try:
        after = render_look(ctx)
    except (WorkerError, RuntimeError) as error:
        print("The look check could not render the result: %s" % getattr(error, "message", error))
        return
    if after.shape != before.shape:
        return
    background = look_spec(ctx)["background"]
    mean, worst, differences, mask = measure_difference(before, after, background)
    flagged = mean > LOOK_LIMIT or worst > 2.0 * LOOK_LIMIT
    ctx.state["look"] = {"difference": round(mean, 4), "flagged": bool(flagged)}
    if not flagged:
        return
    names = worst_materials(ctx, differences, mask)
    ctx.warn("look_changed", "The look of the asset changed (mean difference %.1f)%s. See %s." % (
        mean, ", most in the materials " + ", ".join(names) if names else "", COMPARE_NAME))
    write_compare(os.path.join(ctx.params["output_folder"], COMPARE_NAME), before, after)


CLEANUP_STEPS.register("compare_look", Step(ORDER, "Checking the look", run))
