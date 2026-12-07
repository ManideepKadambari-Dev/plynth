import os

import bpy

from .. import pathfit

CHANNELS = ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion", "emission", "height", "specular",
            "specular_tint", "transmission", "subsurface", "subsurface_radius", "sheen", "sheen_tint",
            "sheen_roughness", "coat", "coat_roughness", "coat_normal")
PNG_EXTENSIONS = (".png",)
JPEG_EXTENSIONS = (".jpg", ".jpeg")
PNG_SIGNATURE = bytes([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])
JPEG_SIGNATURE = bytes([0xFF, 0xD8])


# Returns a path the way two spellings of one file compare equal: absolute, forward slashes, lower case.
def normal_path(path):
    return os.path.abspath(bpy.path.abspath(path)).replace("\\", "/").lower()


# Returns the file name stem each material of the scene is copied under: the catalog material id for a built
# surface that shows one, the asset id and material name for furniture. Neutral looks are left out, their
# images are single colour and tiny.
def owners(ctx):
    result = {}
    for entry in ctx.state.get("built_materials", []):
        if entry["material"]:
            result[entry["name"]] = entry["material"]
    for entry in ctx.state.get("asset_materials", []):
        result[entry["name"]] = "%s_%s" % (entry["asset"], entry["name"])
    return result


# Returns the path and extension a preview copy of the source file gets: the same format when that is PNG or
# JPEG, PNG otherwise.
def copy_target(source, target_stem, folder):
    extension = os.path.splitext(source)[1].lower()
    if extension not in PNG_EXTENSIONS + JPEG_EXTENSIONS:
        extension = ".png"
    return os.path.join(folder, target_stem + extension).replace("\\", "/"), extension


# Returns the pixel size a copy of an image gets when its longest side is brought to limit.
def copy_size(width, height, limit):
    factor = limit / float(max(width, height))
    return max(1, int(round(width * factor))), max(1, int(round(height * factor)))


# Returns the (width, height) written in the header of a PNG or JPEG file, or None when it cannot be read.
# Only the header is read, so the picture is not decoded.
def header_size(path):
    try:
        with open(path, "rb") as handle:
            head = handle.read(24)
            if head[:8] == PNG_SIGNATURE and head[12:16] == b"IHDR":
                return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")
            if head[:2] != JPEG_SIGNATURE:
                return None
            handle.seek(2)
            while True:
                marker = handle.read(2)
                if len(marker) < 2 or marker[0] != 0xFF:
                    return None
                if marker[1] in (0xD8, 0x01) or 0xD0 <= marker[1] <= 0xD7:
                    continue
                length = handle.read(2)
                if len(length) < 2:
                    return None
                if marker[1] in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
                    frame = handle.read(5)
                    return int.from_bytes(frame[3:5], "big"), int.from_bytes(frame[1:3], "big")
                handle.seek(int.from_bytes(length, "big") - 2, 1)
    except OSError:
        return None


# Returns True when a copy an earlier build wrote can be kept: it carries the change time of the source file
# (write_copy sets it) and has the size a new copy would get.
def copy_is_current(source, target, size):
    try:
        if os.stat(target).st_mtime_ns != os.stat(source).st_mtime_ns:
            return False
    except OSError:
        return False
    return header_size(target) == size


# Writes a copy of the image no larger than limit pixels on its longest side, in the same format when that
# is PNG or JPEG and as PNG otherwise, with the same colour space. The image is scaled as a copy held in memory,
# so the file is not read again, and the copy gets the change time of the source file so a later build can
# keep it. Returns the new file's path.
def write_copy(image, source, target_stem, folder, limit):
    width, height = image.size
    target, extension = copy_target(source, target_stem, folder)
    scaled = image.copy()
    try:
        scaled.colorspace_settings.name = image.colorspace_settings.name
        scaled.scale(*copy_size(width, height, limit))
        scaled.filepath_raw = target
        scaled.file_format = "JPEG" if extension in JPEG_EXTENSIONS else "PNG"
        scaled.save()
    finally:
        bpy.data.images.remove(scaled)
    stat = os.stat(source)
    os.utime(target, ns=(stat.st_atime_ns, stat.st_mtime_ns))
    return target


# Deletes the png and jpg files of the preview folder that are not in keep (lower case normal paths), which
# are the copies an earlier build made, and removes the folder when it ends up empty. Other files are left alone.
def clear_old_copies(folder, keep=()):
    if not os.path.isdir(folder):
        return
    for name in os.listdir(folder):
        path = os.path.join(folder, name)
        if os.path.isfile(path) and name.lower().endswith(PNG_EXTENSIONS + JPEG_EXTENSIONS):
            if normal_path(path) not in keep:
                os.remove(path)
    if not os.listdir(folder):
        os.rmdir(folder)


# Points every image node of the given objects' materials that holds an image larger than preview_texture_size
# on its longest side at a scaled copy in the job's preview_textures folder, one copy per source file. The
# copies are named <owner>_<channel>. A copy an earlier build wrote is kept when its source file is unchanged,
# and copies no longer used are deleted. Call it only after building.blend is saved, because it changes the
# scene. Returns a dictionary from the normal_path of each source file to the path of its copy.
def make_preview_copies(ctx, objects):
    limit = ctx.params["preview_texture_size"]
    folder = os.path.join(ctx.params["output_folder"], ctx.params["preview_textures_folder"])
    names = owners(ctx)
    copies = {}
    loaded = {}
    used = set()
    done = set()
    for obj in objects:
        for mat in obj.data.materials:
            if mat is None or mat.name in done or mat.node_tree is None or mat.name not in names:
                continue
            done.add(mat.name)
            for node in mat.node_tree.nodes:
                if node.type != "TEX_IMAGE" or node.image is None or not node.image.filepath:
                    continue
                source = bpy.path.abspath(node.image.filepath)
                if not os.path.isfile(source) or max(node.image.size) <= limit:
                    continue
                key = normal_path(source)
                if key not in copies:
                    channel = node.label if node.label in CHANNELS else "image"
                    extension = copy_target(source, "x", folder)[1]
                    stem = unique_stem(pathfit.fit_stem(folder, "%s_%s" % (names[mat.name], channel), extension), used)
                    os.makedirs(folder, exist_ok=True)
                    target, _ = copy_target(source, stem, folder)
                    size = copy_size(*node.image.size, limit)
                    if copy_is_current(source, target, size):
                        copies[key] = target
                    else:
                        copies[key] = write_copy(node.image, source, stem, folder, limit)
                if key not in loaded:
                    image = bpy.data.images.load(copies[key], check_existing=False)
                    image.colorspace_settings.name = node.image.colorspace_settings.name
                    loaded[key] = image
                node.image = loaded[key]
    clear_old_copies(folder, {normal_path(path) for path in copies.values()})
    return copies


# Returns the stem, with a number added when it is already used, and remembers it.
def unique_stem(stem, used):
    candidate = stem
    number = 2
    while candidate.lower() in used:
        candidate = "%s_%d" % (stem, number)
        number += 1
    used.add(candidate.lower())
    return candidate


# Returns the maps dictionary of a materials file entry with every path that has a preview copy replaced by
# the copy.
def repoint_maps(maps, copies):
    result = {}
    for channel, path in maps.items():
        result[channel] = copies.get(normal_path(path), path) if path else path
    return result
