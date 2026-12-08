import os
import shutil

import bpy

from . import Step
from ..materials import map_math
from ..registry import CLEANUP_STEPS

ORDER = 70
SKIPPED_SOURCES = {"GENERATED", "VIEWER"}
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg", ".bmp", ".tga", ".tif", ".tiff", ".exr", ".hdr", ".webp", ".dds"}
EXTENSIONS = {"PNG": ".png", "JPEG": ".jpg", "BMP": ".bmp", "TARGA": ".tga", "TIFF": ".tif", "OPEN_EXR": ".exr",
              "HDR": ".hdr", "WEBP": ".webp"}


# Splits a stored image path into its parts in lower case, with / and \ both as separators.
def path_parts(path):
    return [part.lower() for part in path.replace("\\", "/").split("/") if part and part not in (".", "..")]


# Looks for an image file under the given folders by its stored path. Candidates are the files with its name,
# ignoring letter case, in sorted order; the one whose folders match the most trailing folders of the stored
# path wins (Wood/Color.png beside Metal/Color.png). Returns (path or None, number of candidates that tie).
def find_texture(stored, folders):
    wanted = path_parts(stored)
    if not wanted:
        return None, 0
    found = []
    seen = set()
    for folder in folders:
        for root, dirs, files in os.walk(folder):
            dirs.sort()
            for candidate in sorted(files):
                path = os.path.join(root, candidate)
                key = os.path.normcase(os.path.abspath(path))
                if candidate.lower() == wanted[-1] and key not in seen:
                    seen.add(key)
                    found.append(path)
    if not found:
        return None, 0

    # Counts how many trailing parts of the candidate's path match the stored path.
    def matching(path):
        parts = path_parts(path)
        count = 0
        while count < min(len(parts), len(wanted)) and parts[-1 - count] == wanted[-1 - count]:
            count += 1
        return count

    best = max(matching(path) for path in found)
    tied = [path for path in found if matching(path) == best]
    return tied[0], len(tied)


# Returns a file name for a packed image, with an ending that matches its format.
def packed_name(image):
    name = os.path.basename(bpy.path.abspath(image.filepath)) if image.filepath else ""
    name = name or image.name
    if not os.path.splitext(name)[1]:
        name += EXTENSIONS.get(image.file_format, ".png")
    return "".join(c if c not in '<>:"/\\|?*' else "_" for c in name)


# Returns a name that is not used yet in the textures folder, adding _2, _3 and so on.
def free_name(name, used):
    stem, ext = os.path.splitext(name)
    candidate, number = name, 2
    while candidate.lower() in used:
        candidate = "%s_%d%s" % (stem, number, ext)
        number += 1
    return candidate


# Copies the tiles of a UDIM image into the textures folder, each found by its own path or else by its name under
# the search folders, and points the image at the copies. Returns the names written, or None when a tile is
# missing; nothing is changed then.
def collect_tiles(ctx, image, textures, used):
    pattern = bpy.path.abspath(image.filepath)
    stored = image.filepath[2:] if image.filepath.startswith("//") else image.filepath
    found = {}
    for tile in image.tiles:
        path = map_math.udim_tile_path(pattern, tile.number)
        if not os.path.isfile(path):
            path, _ = find_texture(map_math.udim_tile_path(stored, tile.number), ctx.state["search_folders"])
        if path is None or not os.path.isfile(path):
            return None
        found[tile.number] = path
    name = os.path.basename(pattern)
    if "<UDIM>" not in name:
        name = map_math.udim_tile_path(name, "<UDIM>") if str(map_math.UDIM_FIRST) in name else name
    prefix, number = "", 2
    while any(map_math.udim_tile_path(prefix + name, n).lower() in used for n in found):
        prefix, number = "%d_" % number, number + 1
    os.makedirs(textures, exist_ok=True)
    written = []
    for tile_number, path in sorted(found.items()):
        target = map_math.udim_tile_path(prefix + name, tile_number)
        shutil.copyfile(path, os.path.join(textures, target))
        written.append(target)
    image.filepath = os.path.join(textures, prefix + name)
    image.reload()
    return written


# Copies every image the model uses into textures/ beside asset.blend and links it by its full path, so it
# still loads while the scene is unsaved; saving asset.blend makes the paths relative. Packed images are written
# there too. Images whose file cannot be found are listed as missing.
def run(ctx):
    output = ctx.params["output_folder"]
    textures = os.path.join(output, "textures")
    bpy.data.orphans_purge(do_recursive=True)

    used = set()
    copied = {}
    names = []
    missing = []
    for image in bpy.data.images:
        if image.source in SKIPPED_SOURCES or image.type != "IMAGE":
            continue
        if image.source == "TILED" and image.packed_file is None:
            written = collect_tiles(ctx, image, textures, used)
            if written is None:
                missing.append(os.path.basename(image.filepath) or image.name)
                continue
            for name in written:
                used.add(name.lower())
                if "textures/" + name not in names:
                    names.append("textures/" + name)
            continue
        if image.packed_file is not None:
            name = free_name(packed_name(image), used)
            os.makedirs(textures, exist_ok=True)
            with open(os.path.join(textures, name), "wb") as handle:
                handle.write(image.packed_file.data)
            image.unpack(method="REMOVE")
            image.filepath = os.path.join(textures, name)
            image.reload()
        else:
            original = bpy.path.abspath(image.filepath) if image.filepath else ""
            loadable = os.path.isfile(original) and image.size[0] > 0
            if not loadable:
                stored = image.filepath[2:] if image.filepath.startswith("//") else image.filepath
                original, ties = find_texture(stored or original, ctx.state["search_folders"])
                if ties > 1:
                    shown = "/".join(original.replace("\\", "/").split("/")[-2:])
                    ctx.warn("ambiguous_map", "Several files fit the image %s; used %s." % (
                        os.path.basename(stored or image.name), shown))
            if (original is None or not os.path.isfile(original)
                    or os.path.splitext(original)[1].lower() not in IMAGE_SUFFIXES):
                missing.append(os.path.basename(image.filepath) or image.name)
                continue
            key = os.path.normcase(os.path.abspath(original))
            if key in copied:
                name = copied[key]
            else:
                name = free_name(os.path.basename(original), used)
                os.makedirs(textures, exist_ok=True)
                shutil.copyfile(original, os.path.join(textures, name))
                copied[key] = name
            image.filepath = os.path.join(textures, name)
            if not loadable:
                image.reload()
                if image.size[0] == 0:
                    os.remove(os.path.join(textures, name))
                    copied.pop(key, None)
                    missing.append(os.path.basename(original))
                    continue
        used.add(name.lower())
        if "textures/" + name not in names:
            names.append("textures/" + name)

    ctx.state["textures"] = sorted(names)
    ctx.state["missing_textures"] = sorted(set(missing))


CLEANUP_STEPS.register("collect_textures", Step(ORDER, "Collecting textures", run))
