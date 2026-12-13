import os

import numpy as np

from .. import (IGNORE_ALPHA, KEEP_SUFFIXES, LUMINANCE, SRGB_CHANNELS, BakerEntry, copy_file, encode, is_linear_file,
                linear_to_srgb, map_entry, map_math, read_image, read_size, srgb_to_linear, to_bytes, to_words,
                write_grey, write_png)
from ... import shading
from ...registry import BAKERS

ORDER = 10
FLAT_NORMAL = (128, 128, 255)
# The state key of the changes made to maps while writing them, which the surface numbers must follow.
CHANGES_KEY = "map_changes"
DEFAULT_IOR = 1.5


# Returns the path a map is written to in the textures folder.
def target(textures, channel, suffix):
    return os.path.join(textures, channel + suffix)


# Records a change made to a map so its surface numbers give the same result: on the plan's own numbers when it
# carries them, and in the state by channel and file for the asset maps to read.
def record_change(ctx, plan, change):
    if isinstance(plan.node, dict) and not map_math.apply_change(plan.node, change):
        note_not_exact(ctx, "a %s beyond what the map's numbers can hold" % plan.channel.replace("_", " "))
    ctx.state.setdefault(CHANGES_KEY, {})[(plan.channel, plan.file)] = change


# Adds a reason the maps are not exact, for the result's not_exact list.
def note_not_exact(ctx, what):
    found = ctx.state.setdefault("not_exact", [])
    if what not in found:
        found.append(what)


# Turns the linear values of an EXR or HDR into what the channel's map holds: sRGB for colour maps (an emission
# brighter than 1 is scaled down and its strength up), a height brought into 0 to 1 with its numbers changed to
# keep the depth, and the values as they are, cut to 0 to 1, for the rest.
def from_linear(ctx, plan, rgb):
    if plan.channel == "height":
        plane, low, high = map_math.normalise_height(rgb[:, :, 0])
        if low is not None:
            record_change(ctx, plan, ("height", low, high))
        return np.repeat(plane[:, :, None], 3, axis=2)
    if plan.channel == "emission":
        rgb, peak = map_math.normalise_peak(rgb)
        if peak is not None:
            record_change(ctx, plan, ("emission", peak))
    if plan.channel in SRGB_CHANNELS:
        return linear_to_srgb(rgb)
    return np.clip(rgb, 0.0, 1.0)


# Copies a png or jpg as it is after checking it reads, or rewrites any other image as png, 16 bit when the source
# has more than 8 bits and with EXR and HDR values turned into what the map holds. Opacity is read by
# opacity_from_file.
def from_file(ctx, plan, textures):
    suffix = os.path.splitext(plan.file)[1].lower()
    name = os.path.basename(plan.file)
    if plan.channel == "opacity":
        return opacity_from_file(ctx, plan, textures)
    if suffix in KEEP_SUFFIXES:
        read_size(plan.file)
        copy_file(plan.file, target(textures, plan.channel, suffix))
        return map_entry(plan.channel, "file", name, suffix)
    pixels, bits = read_image(plan.file)
    rgb = pixels[:, :, :3]
    if is_linear_file(plan.file):
        rgb = from_linear(ctx, plan, rgb)
    write_png(target(textures, plan.channel, ".png"), encode(rgb, bits > 8))
    return map_entry(plan.channel, "file", name)


# Writes the opacity Blender reads from an image's Color output: the grey of its colour, times its alpha unless
# the image keeps its alpha apart, so a cut-out held in the alpha of a white image is kept. The map is grey, as
# the preview reads its red channel, and 16 bit for a deeper source. A grey png or jpg with no alpha is copied as
# it is. None when the image is opaque everywhere.
def opacity_from_file(ctx, plan, textures):
    suffix = os.path.splitext(plan.file)[1].lower()
    name = os.path.basename(plan.file)
    pixels, bits = read_image(plan.file)
    rgb = pixels[:, :, :3]
    plane = rgb @ np.asarray(LUMINANCE, dtype=np.float32)
    alpha = pixels[:, :, 3]
    uses_alpha = plan.node != IGNORE_ALPHA and not np.all(alpha >= 0.999)
    if uses_alpha:
        plane = plane * alpha
    if np.all(plane >= 0.999):
        return None
    grey = np.all(np.abs(rgb - rgb[:, :, :1]) <= 1.0 / 255.0)
    if grey and not uses_alpha and suffix in KEEP_SUFFIXES:
        copy_file(plan.file, target(textures, plan.channel, suffix))
        return map_entry(plan.channel, "file", name, suffix)
    write_grey(target(textures, plan.channel, ".png"), np.clip(plane, 0.0, 1.0), bits > 8)
    return map_entry(plan.channel, "file", name)


# Writes a DirectX normal map with its green channel flipped, so it reads as OpenGL. A deeper source stays 16 bit.
def from_directx(ctx, plan, textures):
    pixels, bits = read_image(plan.file)
    if bits > 8:
        rgb = np.clip(pixels[:, :, :3].astype(np.float64), 0.0, 1.0)
        rgb[:, :, 1] = 1.0 - rgb[:, :, 1]
        rgb = to_words(rgb)
    else:
        rgb = to_bytes(pixels[:, :, :3])
        rgb[:, :, 1] = 255 - rgb[:, :, 1]
    write_png(target(textures, plan.channel, ".png"), rgb)
    return map_entry(plan.channel, "file", os.path.basename(plan.file))


# Writes roughness as one minus a glossiness map, 16 bit for a deeper source.
def from_gloss(ctx, plan, textures):
    pixels, bits = read_image(plan.file)
    if bits > 8:
        write_grey(target(textures, plan.channel, ".png"), 1.0 - np.clip(pixels[:, :, 0], 0.0, 1.0), True)
    else:
        plane = to_bytes(pixels[:, :, 0])
        write_grey(target(textures, plan.channel, ".png"), (255 - plane) / 255.0)
    return map_entry(plan.channel, "file", os.path.basename(plan.file))


# Returns the colour index a packed plan reads: its node, or the index in its numbers.
def packed_index(plan):
    return plan.node["index"] if isinstance(plan.node, dict) else plan.node


# Writes the grey map held in one channel of a packed image (occlusion, roughness, metallic, height).
def from_packed(ctx, plan, textures):
    pixels, bits = read_image(plan.file)
    write_grey(target(textures, plan.channel, ".png"), pixels[:, :, packed_index(plan)], bits > 8)
    return map_entry(plan.channel, "file", os.path.basename(plan.file))


# Writes roughness as one minus the smoothness held in one channel of a packed image (the alpha of Unity's
# MetallicSmoothness and MaskMap), 16 bit for a deeper source.
def from_packed_gloss(ctx, plan, textures):
    pixels, bits = read_image(plan.file)
    write_grey(target(textures, plan.channel, ".png"), 1.0 - np.clip(pixels[:, :, packed_index(plan)], 0.0, 1.0),
               bits > 8)
    return map_entry(plan.channel, "file", os.path.basename(plan.file))


# Writes opacity from the alpha channel of the base color image. None when nothing is see-through.
def from_alpha(ctx, plan, textures):
    pixels, bits = read_image(plan.file)
    alpha = pixels[:, :, 3]
    if np.all(alpha >= 0.999):
        return None
    write_grey(target(textures, plan.channel, ".png"), alpha, bits > 8)
    return map_entry(plan.channel, "file", os.path.basename(plan.file))


# Writes Principled's Specular IOR Level from a specular map that holds the reflectance at straight view (F0),
# sRGB in an image and linear in an EXR, for the IOR the plan's numbers give. The level is written 16 bit, since
# it is a new value per pixel. A coloured or too bright map is reported as not exact.
def from_specular(ctx, plan, textures):
    pixels, _ = read_image(plan.file)
    rgb = pixels[:, :, :3].astype(np.float64)
    f0 = np.clip(rgb, 0.0, None) if is_linear_file(plan.file) else srgb_to_linear(rgb)
    ior = plan.node.get("ior", DEFAULT_IOR) if isinstance(plan.node, dict) else DEFAULT_IOR
    levels, exact = map_math.specular_levels(f0, ior)
    if not exact:
        note_not_exact(ctx, "a coloured or metal specular map")
    write_grey(target(textures, plan.channel, ".png"), levels, True)
    return map_entry(plan.channel, "file", os.path.basename(plan.file))


# Writes a small constant image for a single value. Opacity and occlusion of 1 give None.
def from_value(ctx, plan, textures):
    path = target(textures, plan.channel, ".png")
    if plan.channel in ("normal", "coat_normal"):
        shading.write_constant_png(path, FLAT_NORMAL)
        return map_entry(plan.channel, "value", "flat")
    if plan.channel in ("opacity", "occlusion") and plan.value >= 1.0:
        return None
    grey = shading.to_byte(plan.value)
    shading.write_constant_png(path, (grey, grey, grey))
    return map_entry(plan.channel, "value", "%g" % plan.value)


# Writes a small constant image of an sRGB color.
def from_color(ctx, plan, textures):
    rgb = tuple(shading.to_byte(c) for c in plan.value)
    shading.write_constant_png(target(textures, plan.channel, ".png"), rgb)
    return map_entry(plan.channel, "value", ", ".join("%g" % c for c in plan.value))


HANDLERS = {
    "file": from_file,
    "directx": from_directx,
    "gloss": from_gloss,
    "packed": from_packed,
    "packed_gloss": from_packed_gloss,
    "alpha": from_alpha,
    "specular": from_specular,
    "value": from_value,
    "color": from_color,
}


# Says whether this baker can make the channel: anything that is an image or a single value.
def can_bake(ctx, plan):
    return plan.kind in HANDLERS


# Makes the map of one channel into the textures folder. Returns its entry, or None when there is no map.
def bake(ctx, plan, textures):
    return HANDLERS[plan.kind](ctx, plan, textures)


BAKERS.register("direct", BakerEntry(ORDER, can_bake, bake))
