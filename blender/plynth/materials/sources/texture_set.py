import os
import shutil

from .. import (CHANNELS, IMAGE_SUFFIXES, UNREADABLE_SUFFIXES, ChannelPlan, Loaded, SourceEntry,
                detect_normal_convention, image_rank, names, packed_channel_held, resolve_separated, sidecar,
                unreadable_note)
from ... import shading
from ...importers import zip as zip_importer
from ...jobs import WorkerError
from ...registry import MATERIAL_SOURCES
from ...stores import fab_materials

SIDECAR_NAME = "material.json"
ALPHA_SUFFIXES = (".png", ".tga", ".tif", ".tiff", ".exr")
# The channels a packed map may fill: the six every material lists and the height of an ORDp map.
PACKED_CHANNELS = CHANNELS + ("height",)
UDIM_NOT_EXACT = "UDIM tiles (only tile 1001 is used)"
DEFAULT_VALUES = {"roughness": 0.5, "metallic": 0.0}


# Says whether a file name is an image the set may use.
def is_image(path):
    return os.path.splitext(path)[1].lower() in IMAGE_SUFFIXES


# Returns every image under a folder, the material.json nearest the top, if any, and the pictures Blender cannot read.
def scan_folder(folder):
    images = []
    unreadable = []
    sidecars = []
    for current, directories, files in os.walk(folder):
        directories[:] = sorted(d for d in directories if not d.startswith(".") and d != "__MACOSX")
        depth = os.path.relpath(current, folder).count(os.sep) if current != folder else 0
        for name in sorted(files):
            if name.startswith("."):
                continue
            path = os.path.join(current, name)
            if name.lower() == SIDECAR_NAME:
                sidecars.append((depth, path))
            elif is_image(name):
                images.append(path)
            elif os.path.splitext(name)[1].lower() in UNREADABLE_SUFFIXES:
                unreadable.append(path)
    sidecars.sort()
    return images, (sidecars[0][1] if sidecars else None), unreadable


# Finds what the source path holds. Returns (images, sidecar path or None, true when it is one image file, the
# pictures Blender cannot read).
def locate(ctx, path):
    if os.path.isdir(path):
        images, side, unreadable = scan_folder(path)
        return images, side, False, unreadable
    if not os.path.isfile(path):
        raise WorkerError("import_failed", "%s does not exist." % path)
    suffix = os.path.splitext(path)[1].lower()
    if suffix == ".zip":
        folder = os.path.join(ctx.work_folder, "unpacked_material")
        shutil.rmtree(folder, ignore_errors=True)
        ctx.state.setdefault("temp_folders", []).append(folder)
        zip_importer.unpack(path, folder)
        images, side, unreadable = scan_folder(folder)
        return images, side, False, unreadable
    if suffix in IMAGE_SUFFIXES:
        return [path], None, True, []
    if suffix in UNREADABLE_SUFFIXES:
        raise WorkerError("import_failed", unreadable_note(os.path.basename(path)))
    raise WorkerError("import_failed", "%s is not a folder, a zip or an image file." % os.path.basename(path))


# Raises import_failed when a file named by the user or by material.json is not there.
def require_file(path, where):
    if not os.path.isfile(path):
        raise WorkerError("import_failed", "The %s %s does not exist." % (where, os.path.basename(path)))
    return path


# Returns the normal map convention to use: the job's, then material.json's, then the file name's, then what the
# height map of the set shows. A map that says nothing anywhere is read as OpenGL, with a warning.
def normal_convention(ctx, source, side, filename, height=None):
    if source.get("normal", "auto") != "auto":
        return source["normal"]
    if side is not None and side.get("normal", "auto") != "auto":
        return side["normal"]
    return names.classify(filename)[1] or detect_normal_convention(ctx, filename, height)


# Returns the convention of a coat normal map: the job's, then material.json's, then the file name's, else OpenGL.
def coat_convention(source, side, filename):
    if source.get("normal", "auto") != "auto":
        return source["normal"]
    if side is not None and side.get("normal", "auto") != "auto":
        return side["normal"]
    return names.classify(filename)[1] or "opengl"


LIBRARY_FILES = ("thumb.png", "info.json", "material.json")


# Deals with the pictures of a set that Blender cannot read (KTX2). One that stands for a channel nothing else fills
# stops the import with import_failed, naming the file and its format. One beside a readable picture of its channel is
# said to be left out with unused_image.
def refuse_unreadable(ctx, files, plans):
    groups = names.group(files)
    filled = {channel for channel, plan in plans.items() if plan.kind not in ("value", "color")}
    for kind, found in groups["channels"].items():
        for path in found:
            if kind not in filled:
                raise WorkerError("import_failed", unreadable_note(os.path.basename(path)))
            ctx.warn("unused_image", "%s was not used: Blender cannot read it, and a readable picture of the channel "
                     "was used." % os.path.basename(path))
    for path in groups["packed"] + groups["gloss"]:
        if not filled & {"roughness", "metallic", "occlusion"}:
            raise WorkerError("import_failed", unreadable_note(os.path.basename(path)))
        ctx.warn("unused_image", "%s was not used: Blender cannot read it." % os.path.basename(path))
    for path in groups["ignored"] + groups["unmatched"]:
        ctx.warn("unused_image", "%s matched no channel and was not used." % os.path.basename(path))


# Reads the source, decides which image or value feeds each channel and returns Loaded. Warns ambiguous_map
# and unused_image. Raises import_failed and no_base_color.
def load(ctx, source):
    images, sidecar_path, single, unreadable = locate(ctx, source["path"])
    side = sidecar.read(sidecar_path) if sidecar_path else None
    side_folder = os.path.dirname(sidecar_path) if sidecar_path else None
    if not images and side is None:
        if unreadable:
            raise WorkerError("import_failed", unreadable_note(os.path.basename(unreadable[0])))
        raise WorkerError("import_failed", "%s holds no image files." % os.path.basename(source["path"]))

    sizes = {}

    # Ranks an image by pixels, bits, a lossless file over a JPG and file size, reading each file once.
    def rank(path):
        if path not in sizes:
            sizes[path] = image_rank(path)
        return sizes[path]

    request_maps = {c: require_file(p, "map") for c, p in source.get("maps", {}).items()}
    request_values = dict(source.get("values", {}))
    side_maps = {c: require_file(os.path.join(side_folder, p), "map") for c, p in (side or {}).get("maps", {}).items()
                 if c in sidecar.MAP_CHANNELS + shading.EXTRA_CHANNELS}
    side_values = sidecar.clamp_with_warnings(ctx, (side or {}).get("values", {}),
                                              os.path.basename(sidecar_path) if sidecar_path else "material.json")
    groups = resolve_separated(ctx, names.group(images))
    hint = " ".join([str((side or {}).get("class", "")), str((side or {}).get("name", ""))])
    groups = fab_materials.resolve_translucency(groups, hint)
    used = set()
    plans = {}

    # Takes the image of a channel by its channel word (displacement before bump), then the first UDIM tile, then
    # the best by rank. Only images with an equal channel word that are not other UDIM tiles are ambiguous.
    def pick(channel, found):
        best = max(found, key=lambda path: (names.word_rank(path), names.udim_rank(path), rank(path), path))
        used.update(found)
        top = (names.word_rank(best), names.udim_rank(best))
        if sum(1 for path in found if (names.word_rank(path), names.udim_rank(path)) == top) > 1:
            ctx.warn("ambiguous_map", "Several images fit %s; used %s." % (channel, os.path.basename(best)))
        if any(names.udim_rank(path) == 0 for path in found):
            not_exact = ctx.state.setdefault("not_exact", [])
            if UDIM_NOT_EXACT not in not_exact:
                not_exact.append(UDIM_NOT_EXACT)
        return best

    def file_plan(channel, path, kind="file", node=None):
        used.add(path)
        return ChannelPlan(channel, kind, path, None, node)

    def value_plan(channel, value):
        return ChannelPlan(channel, "value", None, value, None)

    # The height map of the set, which can show the convention of a normal map whose name does not say it.
    heights = groups["channels"].get("height", [])
    height_file = request_maps.get("height") or side_maps.get("height") or (
        max(heights, key=lambda path: (names.word_rank(path), names.udim_rank(path), path)) if heights else None)

    for channel in ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion"):
        path = request_maps.get(channel) or side_maps.get(channel)
        if path is None and channel in request_values:
            plans[channel] = value_plan(channel, request_values[channel])
            continue
        if path is None and channel in side_values:
            plans[channel] = value_plan(channel, side_values[channel])
            continue
        if path is None and channel == "base_color" and single:
            path = images[0]
        if path is None and channel in groups["channels"]:
            path = pick(channel, groups["channels"][channel])
        if path is None:
            continue
        kind = "file"
        if channel == "normal" and normal_convention(ctx, source, side, path, height_file) == "directx":
            kind = "directx"
        plans[channel] = file_plan(channel, path, kind)

    all_values = dict(side_values)
    all_values.update(request_values)
    for channel in shading.EXTRA_CHANNELS:
        path = request_maps.get(channel) or side_maps.get(channel)
        if path is None and channel in all_values:
            plans[channel] = value_plan(channel, all_values[channel])
            continue
        named = path is not None
        if path is None and channel in groups["channels"]:
            path = pick(channel, groups["channels"][channel])
        if path is None:
            continue
        kind = "file"
        if channel == "coat_normal" and coat_convention(source, side, path) == "directx":
            kind = "directx"
        elif channel == "specular" and not named:
            # A specular map found by its name holds the reflectance (F0); one named by material.json or the job
            # is Plynth's own, already Principled's level.
            kind = "specular"
        plans[channel] = file_plan(channel, path, kind, fab_materials.surface_node(channel, path, all_values))

    if "roughness" not in plans and groups["gloss"]:
        plans["roughness"] = file_plan("roughness", pick("roughness", groups["gloss"]), "gloss")
    packed = max(groups["packed"], key=lambda path: (rank(path), path)) if groups["packed"] else None
    if packed is not None:
        for channel, index in names.packed_layout(packed):
            if not packed_channel_held(packed, index):
                ctx.warn("unused_image", "%s has no alpha, so its %s was not read." % (
                    os.path.basename(packed), "smoothness" if channel == "gloss" else channel))
            elif channel == "gloss" and "roughness" not in plans:
                plans["roughness"] = file_plan("roughness", packed, "packed_gloss", index)
            elif channel in PACKED_CHANNELS and channel not in plans:
                plans[channel] = file_plan(channel, packed, "packed", fab_materials.packed_node(
                    channel, index, packed, all_values))

    refuse_unreadable(ctx, unreadable, plans)

    for plan in plans.values():
        if plan.file and rank(plan.file)[0] == 0:
            raise WorkerError("import_failed", "%s could not be read as a %s picture. Convert it to PNG or EXR and "
                              "import again." % (os.path.basename(plan.file),
                                                 os.path.splitext(plan.file)[1].lstrip(".").upper()))

    if "base_color" not in plans and side is not None and "base_color_value" in side:
        plans["base_color"] = ChannelPlan("base_color", "color", None, list(side["base_color_value"]), None)
    if "base_color" not in plans:
        raise WorkerError("no_base_color", "The set has no base color image or color.")

    base = plans["base_color"]
    if "opacity" not in plans and base.kind == "file" and os.path.splitext(base.file)[1].lower() in ALPHA_SUFFIXES:
        plans["opacity"] = ChannelPlan("opacity", "alpha", base.file, None, None)
    if "normal" not in plans:
        plans["normal"] = value_plan("normal", "flat")
    for channel, value in DEFAULT_VALUES.items():
        if channel not in plans:
            plans[channel] = value_plan(channel, value)

    named = {os.path.normcase(os.path.abspath(p)) for p in request_maps.values()}
    for path in images:
        if os.path.basename(path).lower() in LIBRARY_FILES or os.path.normcase(os.path.abspath(path)) in named:
            continue
        if path not in used and path not in groups["ignored"]:
            ctx.warn("unused_image", "%s matched no channel and was not used." % os.path.basename(path))
    tile = side.get("tile_size") if side else None
    return Loaded(plans, None, sidecar.info_of(side) if side is not None else None, tile)


MATERIAL_SOURCES.register("texture_set", SourceEntry(("texture_set",), load))
