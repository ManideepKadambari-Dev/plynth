import os
import shutil
import struct
import zlib
from collections import namedtuple

import bpy
import numpy as np

from ..jobs import WorkerError
from . import map_math, names

CHANNELS = ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")
# The extra channels of issue 167, in the order core lists them. Colour maps are written as RGB (sRGB for base color,
# emission, specular_tint and sheen_tint, linear for subsurface_radius) and the normal maps as tangent space
# vectors; every other map is grey.
EXTRA_CHANNELS = ("emission", "height", "specular", "specular_tint", "transmission", "subsurface",
                  "subsurface_radius", "sheen", "sheen_tint", "sheen_roughness", "coat", "coat_roughness",
                  "coat_normal")
SRGB_CHANNELS = ("base_color", "emission", "specular_tint", "sheen_tint")
RGB_CHANNELS = SRGB_CHANNELS + ("subsurface_radius",)
NORMAL_CHANNELS = ("normal", "coat_normal")
REQUIRED_CHANNELS = ("base_color", "normal", "roughness", "metallic")
# The picture endings a texture set may hold. core/src/catalog/MaterialImporterRegistry.cpp keeps the same list for
# core and the app, and a test checks that the lists are equal.
IMAGE_SUFFIXES = (".png", ".jpg", ".jpeg", ".tga", ".tif", ".tiff", ".bmp", ".exr", ".hdr", ".webp", ".dds")
# Pictures that Blender cannot read, with the name shown for each. An import that needs one stops and says so.
UNREADABLE_SUFFIXES = {".ktx2": "KTX2", ".basis": "Basis Universal"}
KEEP_SUFFIXES = (".png", ".jpg", ".jpeg")
# Files that hold linear values: their colour maps are turned into sRGB when they are written.
LINEAR_SUFFIXES = (".exr", ".hdr")
# Files that keep every pixel as it was saved, preferred over a JPG of the same map and size.
LOSSLESS_SUFFIXES = (".png", ".tga", ".tif", ".tiff", ".bmp", ".exr", ".hdr")
DEFAULT_TILE = 1.0
# A map counts as magenta when this share of its pixels is the pure magenta of a missing image.
MAGENTA_SHARE = 0.9
# The node of an opacity file plan whose image keeps its alpha apart, so only its colour is the opacity.
IGNORE_ALPHA = "ignore alpha"
# How much each of red, green and blue counts when Blender turns a colour into one value.
LUMINANCE = (0.2126, 0.7152, 0.0722)

# What a source says about one channel. kind is file, directx, gloss, packed, packed_gloss, alpha, value, color or node;
# file is an image path, value a number or an sRGB triple, node something only the source understands.
ChannelPlan = namedtuple("ChannelPlan", "channel kind file value node")
# A source: the job source kinds it reads and load(ctx, source) -> Loaded.
SourceEntry = namedtuple("SourceEntry", "kinds load")
# A baker: order, can_bake(ctx, plan) -> bool and bake(ctx, plan, folder) -> map or None.
BakerEntry = namedtuple("BakerEntry", "order can_bake bake")
# A check: order and run(ctx, found) which reports through ctx.warn.
CheckEntry = namedtuple("CheckEntry", "order run")
# What a source returns: plans by channel, the picked material, what material.json said and its tile size.
Loaded = namedtuple("Loaded", "plans picked_material source_info tile_size")
# What the checks see: the maps made, their absolute paths, the tile size.
Found = namedtuple("Found", "maps paths tile_size")


# Returns the dictionary of one finished map in the form of the result schema.
def map_entry(channel, origin, detail, suffix=".png"):
    if origin == "none":
        return {"file": None, "from": "none", "detail": ""}
    return {"file": "textures/%s%s" % (channel, suffix), "from": origin, "detail": detail}


# Writes a PNG without colour management. data is rows of pixels, shape (height, width, 1, 3 or 4), top row
# first. A uint16 array is written as a 16 bit PNG, anything else as 8 bit. Each row gets the cheapest of three
# filters.
def write_png(path, data):
    depth = 16 if getattr(data, "dtype", None) == np.uint16 else 8
    data = np.ascontiguousarray(data, dtype=np.uint16 if depth == 16 else np.uint8)
    height, width, channels = data.shape
    step = channels * depth // 8
    raw = data.astype(">u2").view(np.uint8) if depth == 16 else data
    flat = raw.reshape(height, width * step).astype(np.int16)
    left = np.zeros_like(flat)
    left[:, step:] = flat[:, :-step]
    up = np.zeros_like(flat)
    up[1:] = flat[:-1]
    options = [(flat & 255).astype(np.uint8), ((flat - left) & 255).astype(np.uint8),
               ((flat - up) & 255).astype(np.uint8)]
    costs = [np.abs(option.view(np.int8).astype(np.int32)).sum(axis=1) for option in options]
    best = np.argmin(np.stack(costs), axis=0)
    rows = bytearray()
    for index in range(height):
        rows.append(int(best[index]))
        rows += options[int(best[index])][index].tobytes()
    color_type = {1: 0, 3: 2, 4: 6}[channels]

    def chunk(kind, body):
        block = kind + body
        return struct.pack(">I", len(body)) + block + struct.pack(">I", zlib.crc32(block) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, depth, color_type, 0, 0, 0)
    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows), 6))
                     + chunk(b"IEND", b""))


# Returns the bits each colour of a loaded image has: 8, or 16 for a 16 bit PNG or TIFF, or 32 for an EXR or HDR,
# which Blender all keeps as floats.
def bits_of(image, path):
    if not image.is_float:
        return 8
    return 32 if os.path.splitext(path)[1].lower() in LINEAR_SUFFIXES else 16


# Loads an image file and returns (pixels, bits): its pixels as floats, shape (height, width, 4), top row first,
# and the bits of each colour in the file. The values are the file's own: no colour space is applied.
def read_image(path):
    try:
        image = bpy.data.images.load(path, check_existing=False)
    except Exception as error:
        raise ValueError("%s could not be read: %s" % (os.path.basename(path), error))
    try:
        image.colorspace_settings.name = "Non-Color"
        image.alpha_mode = "CHANNEL_PACKED"
        width, height = image.size
        if width == 0 or height == 0:
            raise ValueError("%s has no pixels." % os.path.basename(path))
        buffer = np.empty(width * height * 4, dtype=np.float32)
        image.pixels.foreach_get(buffer)
        bits = bits_of(image, path)
    finally:
        bpy.data.images.remove(image)
    return np.flipud(buffer.reshape(height, width, 4)), bits


# Loads an image file and returns its pixels as floats, shape (height, width, 4), top row first. The values are
# the file's own: no colour space is applied.
def read_pixels(path):
    return read_image(path)[0]


# Loads an image file and returns its pixels scaled so its longest side is at most side, as floats, shape (height,
# width, 4), top row first, with no colour space applied. For a look at a picture, never for a map.
def read_small(path, side=512):
    try:
        image = bpy.data.images.load(path, check_existing=False)
    except Exception as error:
        raise ValueError("%s could not be read: %s" % (os.path.basename(path), error))
    try:
        image.colorspace_settings.name = "Non-Color"
        image.alpha_mode = "CHANNEL_PACKED"
        width, height = image.size
        if width == 0 or height == 0:
            raise ValueError("%s has no pixels." % os.path.basename(path))
        if max(width, height) > side:
            factor = side / float(max(width, height))
            width, height = max(1, int(round(width * factor))), max(1, int(round(height * factor)))
            image.scale(width, height)
        buffer = np.empty(width * height * 4, dtype=np.float32)
        image.pixels.foreach_get(buffer)
    finally:
        bpy.data.images.remove(image)
    return np.flipud(buffer.reshape(height, width, 4))


# Returns the convention a height map shows for the normal map of the same surface: "opengl", "directx", or None
# when there is no height map, a picture cannot be read or the two do not agree clearly enough to tell.
def convention_from_height(normal, height):
    if not height:
        return None
    try:
        pixels = read_small(normal)
        relief = read_small(height)
    except ValueError:
        return None
    if pixels.shape != relief.shape:
        return None
    return map_math.normal_convention(pixels[:, :, :3], relief[:, :, 0])


# Reads the convention of a normal map whose name does not say it from the height map of the same set, and says
# what was done as a normal_convention warning: its green is flipped when the height shows it is DirectX, and it is
# read as OpenGL with a word on how to change that when nothing can tell. Returns "opengl" or "directx".
def detect_normal_convention(ctx, normal, height):
    name = os.path.basename(normal)
    found = convention_from_height(normal, height)
    if found == "directx":
        ctx.warn("normal_convention", "%s does not name its convention; its height map shows it is DirectX, so its "
                 "green was flipped. Import with the normal option opengl if that is wrong." % name)
    elif found is None:
        ctx.warn("normal_convention", "%s does not name its convention and was read as OpenGL. If bumps look pushed "
                 "in, import with the normal option directx." % name)
    return found or "opengl"


# Returns the sentence that tells a user how to go on with a picture Blender cannot read: its format by name, given
# or taken from the ending of the file name.
def unreadable_note(name, format_name=None):
    ending = os.path.splitext(name)[1].lower()
    return "%s is a %s picture, which Blender cannot read. Convert it to PNG or EXR and import again." % (
        name, format_name or UNREADABLE_SUFFIXES.get(ending, ending.lstrip(".").upper() or "unknown"))


# Returns (width, height, bits) of an image file. Raises ValueError when it cannot be read.
def read_info(path):
    try:
        image = bpy.data.images.load(path, check_existing=False)
    except Exception as error:
        raise ValueError("%s could not be read: %s" % (os.path.basename(path), error))
    try:
        width, height = int(image.size[0]), int(image.size[1])
        bits = bits_of(image, path)
    finally:
        bpy.data.images.remove(image)
    if width == 0 or height == 0:
        raise ValueError("%s has no readable pixels." % os.path.basename(path))
    return width, height, bits


# Returns (width, height) of an image file. Raises ValueError when it cannot be read.
def read_size(path):
    return read_info(path)[:2]


# Returns how good an image is as the source of a map, higher is better: its pixels, then its bits, then a
# lossless file over a JPG, then its file size. A file that cannot be read ranks lowest.
def image_rank(path):
    try:
        width, height, bits = read_info(path)
    except ValueError:
        width = height = bits = 0
    lossless = os.path.splitext(path)[1].lower() in LOSSLESS_SUFFIXES
    return width * height, bits, lossless, os.path.getsize(path) if os.path.isfile(path) else 0


# Says whether one colour of a packed map holds anything: red, green and blue always do, the alpha (index 3) only
# when the file has one that is not full everywhere. A file that cannot be read holds nothing.
def packed_channel_held(path, index):
    if index < 3:
        return True
    try:
        return bool(np.any(read_pixels(path)[:, :, 3] < 0.999))
    except ValueError:
        return False


# Says whether the colours of a picture differ clearly, as the three maps of a packed picture do: a grey picture is one
# map. A file that cannot be read is not packed.
def picture_is_packed(path):
    try:
        return map_math.planes_differ(read_small(path, 256))
    except ValueError:
        return False


# Splits the separated packed names of a set (rock_ao_rough_metal) by looking at each picture, and warns
# ambiguous_map with how each was read. groups is as names.group returns it; the same dictionary is returned.
def resolve_separated(ctx, groups):
    groups, found = names.split_separated(groups, picture_is_packed)
    for path, layout, packed in found:
        ctx.warn("ambiguous_map", names.separated_message(path, layout, packed, names.classify(path)[0]))
    return groups


# Says whether an image file holds linear values (EXR, HDR).
def is_linear_file(path):
    return os.path.splitext(path)[1].lower() in LINEAR_SUFFIXES


# Converts floats from 0 to 1 to bytes.
def to_bytes(values):
    return np.clip(np.rint(np.asarray(values) * 255.0), 0, 255).astype(np.uint8)


# Converts floats from 0 to 1 to 16 bit words, for maps whose source has more than 8 bits.
def to_words(values):
    return np.clip(np.rint(np.asarray(values, dtype=np.float64) * 65535.0), 0, 65535).astype(np.uint16)


# Converts linear colour values, as EXR and HDR files hold them, to sRGB values from 0 to 1. Values above 1 are
# cut to 1 and below 0 to 0.
def linear_to_srgb(values):
    linear = np.clip(np.asarray(values, dtype=np.float64), 0.0, 1.0)
    return np.where(linear <= 0.0031308, linear * 12.92, 1.055 * np.power(linear, 1.0 / 2.4) - 0.055)


# Converts sRGB values from 0 to 1 to linear values.
def srgb_to_linear(values):
    srgb = np.clip(np.asarray(values, dtype=np.float64), 0.0, 1.0)
    return np.where(srgb <= 0.04045, srgb / 12.92, np.power((srgb + 0.055) / 1.055, 2.4))


# Turns a specular map that holds the reflectance at straight view (F0, as linear values) into Principled's
# Specular IOR Level for a material of the given IOR: 0.5 keeps the IOR's own reflectance, 1 doubles it.
# Returns (levels, exact): exact is False when some reflectance is higher than the level can reach, as the
# coloured specular of a metal is.
def specular_level(f0, ior=1.5):
    reflectance = ((ior - 1.0) / (ior + 1.0)) ** 2
    levels = np.asarray(f0, dtype=np.float64) / (2.0 * reflectance)
    exact = bool(np.all(levels <= 1.0 + 1e-6))
    return np.clip(levels, 0.0, 1.0), exact


# Converts floats from 0 to 1 to 16 bit words when deep is true, else to bytes.
def encode(values, deep):
    return to_words(values) if deep else to_bytes(values)


# Writes a grey map from one 2D array of floats from 0 to 1, as a grey PNG with three equal channels, 16 bit when
# deep is true.
def write_grey(path, plane, deep=False):
    plane = encode(plane, deep)
    write_png(path, np.repeat(plane[:, :, None], 3, axis=2))


# Copies a file unless source and target are the same file.
def copy_file(source, target):
    if os.path.exists(target) and os.path.samefile(source, target):
        return
    shutil.copyfile(source, target)



class ImageMissing(WorkerError):
    # Says which image a map needs and could not load. It stops the import instead of baking a magenta map.
    def __init__(self, message):
        super().__init__("import_failed", message)


# Says whether most pixels are the pure magenta Blender shows for an image it cannot load. pixels are floats
# from 0 to 1 with three or four channels.
def is_magenta(pixels):
    rgb = np.asarray(pixels, dtype=np.float32)[..., :3]
    if rgb.size == 0:
        return False
    close = (rgb[..., 0] > 0.99) & (rgb[..., 1] < 0.01) & (rgb[..., 2] > 0.99)
    return float(close.mean()) >= MAGENTA_SHARE


# Says whether an image file is mostly pure magenta. A file that cannot be read is not.
def file_is_magenta(path):
    try:
        return is_magenta(read_pixels(path))
    except ValueError:
        return False


# Says whether a file image points at a file that is not there, as the placeholder an OBJ material leaves does.
def file_is_gone(image):
    if image.source != "FILE" or image.packed_file is not None or not image.filepath:
        return False
    return not os.path.isfile(bpy.path.abspath(image.filepath))


# Returns the names of the images that feed a node and have no pixels, looking inside node groups. An image
# node without an image counts too, by its node name.
def unloadable_images(node):
    names = set()
    seen = set()
    pending = [node]
    while pending:
        current = pending.pop()
        if current.as_pointer() in seen:
            continue
        seen.add(current.as_pointer())
        if current.bl_idname == "ShaderNodeTexImage":
            image = current.image
            if image is None:
                names.add(current.name)
            elif image.source in ("FILE", "SEQUENCE", "TILED") and (
                    image.size[0] == 0 or not image.has_data or file_is_gone(image)):
                names.add(image.name)
        if current.bl_idname == "ShaderNodeGroup" and current.node_tree is not None:
            pending.extend(current.node_tree.nodes)
        for socket in current.inputs:
            pending.extend(link.from_node for link in socket.links)
    return sorted(names)
