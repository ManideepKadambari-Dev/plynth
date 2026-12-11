import os
import shutil
from concurrent.futures import ThreadPoolExecutor

import bpy

from . import CHANNEL_WORDS, Step, file_format, pascal, sanitize, unique_name
from . import reuse_rules, texture_budget, texture_kinds
from .. import cache, pathfit
from ..exporters import ORM_OCCLUSION
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

ORDER = 40
# After the scene checks and every step before the files are written.
VALUES_ORDER = 59
# Raised when the way a picture is resized, converted or packed changes, so kept pictures of the old way go unused.
CACHE_VERSION = 1
# Raised when the way a picture's kind (one colour, grey, opaque alpha) is found changes.
KINDS_VERSION = 1
EXTENSIONS = (".png", ".jpg", ".jpeg", ".tga", ".tif", ".tiff", ".bmp", ".exr")
PACKED_LABELS = ("roughness", "metallic")
# Pictures whose values may pass 1, so a one colour test in 8 or 16 bit whole numbers would not hold them.
FLOAT_EXTENSIONS = (".exr", ".hdr")
# PNG writes run on this many threads; the zlib work there lets go of Python's lock.
WRITE_THREADS = 4
# The Principled input a picture's output feeds, as the channel word of ExporterEntry.values.
VALUE_SOCKETS = {"Base Color": "base_color", "Roughness": "roughness", "Metallic": "metallic", "Alpha": "opacity"}
COLOUR_SOCKETS = ("Base Color",)


# Returns a path the way two spellings of one file compare equal.
def normal_path(path):
    return os.path.abspath(bpy.path.abspath(path)).replace("\\", "/").lower()


# Returns the file name stem of one image of a material, after the profile's prefix: <Material>_<Channel> for
# a catalog material, the slot name for a neutral look, the furniture material name for furniture, and the
# image file name for a material the user made by hand.
def stem_for(final, info, node, source, prefix=""):
    entry = info["entry"]
    channel = CHANNEL_WORDS.get(node.label)
    file_part = sanitize(os.path.splitext(os.path.basename(source))[0])
    if entry is None:
        return "%s%s_%s" % (prefix, final, file_part)
    if entry.get("asset") or not entry.get("material"):
        owner = final
    else:
        owner = pascal(entry["material"])
    return "%s%s_%s" % (prefix, owner, channel or file_part)


# Works out which source file gets which name, each starting with the prefix. A part slot's copy is named like
# its shared slot's material, so the same images give the same files as before. Only images wired into the
# material are planned: the FBX writes those alone, so an occlusion map held in a loose node is not copied.
# Every entry also lists its users (the shared names of the materials that show it) and its uses (each user
# with the label of the node). Returns a list of plan entries (source, name, nodes) in a fixed order and a
# list of missing files as (material name, path).
def plan_textures(materials, prefix=""):
    taken = set()
    by_source = {}
    plan = []
    missing = []
    for final in sorted(materials, key=lambda name: (materials[name].get("base") or name, name)):
        info = materials[final]
        owner_name = info.get("base") or final
        tree = info["material"].node_tree
        if tree is None:
            continue
        for node in tree.nodes:
            if node.type != "TEX_IMAGE" or node.image is None or not node.image.filepath:
                continue
            if not any(output.is_linked for output in node.outputs):
                continue
            source = bpy.path.abspath(node.image.filepath)
            if not os.path.isfile(source):
                missing.append((owner_name, source))
                continue
            key = normal_path(source)
            if key not in by_source:
                extension = os.path.splitext(source)[1].lower()
                keep = extension in EXTENSIONS
                stem = unique_name(stem_for(owner_name, info, node, source, prefix), taken)
                entry = {"source": source, "name": stem + (extension if keep else ".png"), "convert": not keep,
                         "images": [], "users": [], "uses": [], "small": False}
                by_source[key] = entry
                plan.append(entry)
            entry = by_source[key]
            entry.setdefault("wanted", set()).add(stem_for(owner_name, info, node, source, prefix))
            if node.image not in entry["images"]:
                entry["images"].append(node.image)
            if owner_name not in entry["users"]:
                entry["users"].append(owner_name)
            use = (owner_name, node.label or "")
            if use not in entry["uses"]:
                entry["uses"].append(use)
    return plan, missing


# Returns the name a material's texture files are named after, as stem_for works it out.
def owner_of(final, info):
    entry = info["entry"]
    if entry is None or entry.get("asset") or not entry.get("material"):
        return final
    return pascal(entry["material"])


# Returns the shared names of the materials that only small items show: every object that shows one is a placed
# asset whose largest side, in its largest copy, is at most the limit in metres.
def small_owners(ctx, limit):
    materials = ctx.state["materials"]
    sides = [(obj["plynth_asset"], max(obj.dimensions)) for obj in ctx.state["meshes"] if obj.get("plynth_asset")]
    small = texture_budget.small_assets(sides, limit)
    flags = {}
    for obj in ctx.state["meshes"]:
        is_small = bool(obj.get("plynth_asset")) and obj["plynth_asset"] in small
        for material in obj.data.materials:
            info = materials.get(material.name) if material is not None else None
            if info is None:
                continue
            owner = info.get("base") or material.name
            flags[owner] = flags.get(owner, True) and is_small
    return {owner for owner, flag in flags.items() if flag}


# Works out how each material owner is used (issue 249): the kinds of part that show it, whether the shell shows it and
# whether it is a hero material, from the objects of the scene and the catalog material ids the job lists as hero.
def owner_usage(ctx, hero_materials):
    materials = ctx.state["materials"]
    hero_ids = set(hero_materials or ())
    usage = {}
    for obj in ctx.state["meshes"]:
        for material in obj.data.materials:
            info = materials.get(material.name) if material is not None else None
            if info is None:
                continue
            entry = info.get("entry") or {}
            hero = bool(hero_ids) and entry.get("material") in hero_ids
            texture_budget.note_usage(usage, info.get("base") or material.name, obj.get("plynth_kind"),
                                      obj.get("plynth_instance_kind"), hero)
    return usage


# Sets the part cap, hero flag and kinds of part of a plan entry from the usage of its users.
def mark_usage(entry, usage, sizes):
    entry.update(texture_budget.entry_usage(usage, entry["users"], sizes))


# Gives each picture a part cap applied to it, when the job asks for streaming, the kind of part it is reported under,
# so the engine can import it with mipmaps and streaming.
def mark_part_kinds(plan, budget):
    sizes = budget.get("part_max_size") or {}
    for entry in plan:
        wanted = bool(budget.get("part_streaming")) and entry.get("part_cap") and not entry.get("hero")
        entry["part_kind"] = texture_budget.report_kind(sizes, entry.get("part_kinds", ())) if wanted else ""


# Reads the occlusion, roughness and metallic maps of one material from its labelled image nodes (the
# occlusion node has no link, so it is read from the node itself). Returns the paths of the files that exist by
# channel and the value a channel without a map takes.
def orm_sources(info):
    tree = info["material"].node_tree
    sources = {}
    constants = dict(texture_budget.DEFAULT_CHANNEL_VALUES)
    for node in tree.nodes:
        if node.type == "TEX_IMAGE" and node.image is not None and node.image.filepath:
            path = bpy.path.abspath(node.image.filepath)
            if node.label in texture_budget.ORM_CHANNELS and os.path.isfile(path) and node.label not in sources:
                sources[node.label] = path
        elif node.type == "BSDF_PRINCIPLED":
            constants["roughness"] = float(node.inputs["Roughness"].default_value)
            constants["metallic"] = float(node.inputs["Metallic"].default_value)
    return sources, constants


# Adds to the plan one ORM image, named <prefix><Material>_ORM.png, for each material with two or more of its
# occlusion, roughness and metallic maps. A roughness or metallic picture that only such materials use leaves
# the plan, and its image datablocks go to the ORM entry, so those files are not written. Returns the new
# entries.
def plan_orm(materials, plan, prefix=""):
    taken = {os.path.splitext(entry["name"])[0].lower() for entry in plan}
    packed = {}
    for final in sorted(materials, key=lambda name: (materials[name].get("base") or name, name)):
        info = materials[final]
        owner_name = info.get("base") or final
        if owner_name in packed or info["material"].node_tree is None:
            continue
        sources, constants = orm_sources(info)
        if not texture_budget.can_pack(sources):
            continue
        name = unique_name("%s%s_ORM" % (prefix, owner_of(final, info)), taken) + ".png"
        packed[owner_name] = {"source": None, "name": name, "convert": False, "orm": True, "sources": sources,
                              "constants": constants, "images": [], "users": [owner_name], "uses": [],
                              "small": False}
    for entry in list(plan):
        uses = entry["uses"]
        if uses and all(owner in packed and label in PACKED_LABELS for owner, label in uses):
            plan.remove(entry)
            for owner, _ in uses:
                packed[owner]["images"].extend(i for i in entry["images"] if i not in packed[owner]["images"])
    added = [packed[owner] for owner in sorted(packed)]
    plan.extend(added)
    return added


# Returns the (width, height) of a plan entry's picture from its file's header (issue 173), so the picture is not
# decoded only for its size; a file whose header cannot be read gives the size its image datablock decodes to.
def source_size(entry):
    if entry.get("source"):
        found = texture_budget.header_size(entry["source"])
        if found is not None and found[0] > 0 and found[1] > 0:
            return tuple(found)
    return tuple(entry["images"][0].size) if entry["images"] else (0, 0)


# Works out the size a plan entry is written at and the size it came from, from the cap of its users. A picture
# that cannot be measured keeps the size it has. Without a cap nothing is made smaller. An ORM entry also keeps
# the pixels of its separate maps, for the memory the report says packing saved.
def entry_sizes(entry, budget):
    cap = texture_budget.cap_for(entry["small"], budget, entry.get("part_cap"), entry.get("hero"))
    if entry.get("orm"):
        sizes = [texture_budget.image_size(path) for path in entry["sources"].values()]
        sizes = [size for size in sizes if size[0] and size[1]]
        entry["source_pixels"] = sum(width * height for width, height in sizes)
        if not sizes:
            return (1, 1), (1, 1)
        return texture_budget.orm_size(sizes, cap), texture_budget.orm_source_size(sizes)
    size = source_size(entry)
    if size[0] and size[1] and cap:
        return texture_budget.target_size(size[0], size[1], cap), size
    return size, size


# Returns the parts a written picture depends on, or None for a plain copy, which needs no key: the files it is made
# from, the size and the format it is written in, and the versions of the code and of Blender that write it. A
# picture written in a smaller lossless form (issue 182) has its own key with that form.
def cache_parts(entry, size, source, target):
    kind = "texture"
    extension = os.path.splitext(target)[1].lower()
    if entry.get("orm"):
        sources = [[channel, cache.file_part(entry["sources"][channel])] for channel in texture_budget.ORM_CHANNELS
                   if entry["sources"].get(channel)]
        return kind, ["orm", CACHE_VERSION, bpy.app.version_string, sources, sorted(entry["constants"].items()),
                      list(size), extension]
    if entry.get("lighter"):
        return kind, ["lighter", CACHE_VERSION, KINDS_VERSION, bpy.app.version_string, cache.file_part(entry["source"]),
                      entry["lighter"], extension]
    if entry["convert"] or (size != source and size[0] and size[1]):
        return kind, ["resize", CACHE_VERSION, bpy.app.version_string, cache.file_part(entry["source"]), list(size),
                      list(source), extension]
    return None


# Returns the hash of everything a written picture is made from (issue 241), or None when it cannot be worked out: its
# file name, the size it is written at and the size it came from, how it is made (packed, converted or in a lighter form),
# the bytes of the files it is made from, the constants of a packed picture, the versions of the picture code and of
# Blender, and the code of the package. A plain copy of a picture and a resized one both hash their source's bytes.
def source_hash(entry, size, source, target):
    try:
        digest = reuse_rules.Digest("texture", os.path.basename(target), list(size), list(source), CACHE_VERSION,
                                    KINDS_VERSION, bpy.app.version_string, bool(entry.get("orm")),
                                    bool(entry["convert"]), entry.get("lighter"))
        if entry.get("orm"):
            for channel in texture_budget.ORM_CHANNELS:
                path = entry["sources"].get(channel)
                digest.text(channel, texture_budget.content_hash(path) if path else "none")
            digest.text("constants", sorted(entry["constants"].items()))
        else:
            digest.text("source", texture_budget.content_hash(entry["source"]))
        return digest.hex()
    except (OSError, KeyError, TypeError):
        return None


# Reads a picture's pixels as Blender decodes them, as data with the channels kept apart and no colour change: an
# array of (height, width, 4) values from 0 to 1, the top row first, and whether Blender keeps it as more than 8 bits.
def read_rgba(path):
    import numpy as np
    image = bpy.data.images.load(path, check_existing=False)
    try:
        image.colorspace_settings.name = "Non-Color"
        image.alpha_mode = "CHANNEL_PACKED"
        if hasattr(image, "use_half_precision"):
            image.use_half_precision = False
        width, height = int(image.size[0]), int(image.size[1])
        pixels = np.zeros(width * height * 4, dtype=np.float32)
        if width and height:
            image.pixels.foreach_get(pixels)
        is_float = bool(image.is_float)
    finally:
        bpy.data.images.remove(image)
    return pixels.reshape(height, width, 4)[::-1], is_float


# Turns decoded values into the whole numbers of a file with the channels and bits given.
def to_samples(rgba, channels, bits):
    import numpy as np
    top = (1 << bits) - 1
    pick = {1: [0], 2: [0, 3], 3: [0, 1, 2], 4: [0, 1, 2, 3]}[channels]
    values = np.rint(np.clip(rgba[:, :, pick], 0.0, 1.0) * top)
    return values.astype(np.uint16 if bits == 16 else np.uint8)


# Decodes a plan entry's picture into whole numbers as its file holds them. Returns (samples, channels, bits) with
# the channels and bits of a PNG's header, or for another format 8 bits (16 when Blender keeps more) and RGB or RGBA
# by whether its alpha is used. None when it cannot be read that way.
def decode(entry, info):
    try:
        rgba, is_float = read_rgba(entry["source"])
    except RuntimeError:
        return None
    if rgba.size == 0:
        return None
    if info is not None:
        if info["channels"] is None or info["bits"] not in (8, 16):
            return None
        return to_samples(rgba, info["channels"], info["bits"]), info["channels"], info["bits"]
    bits = 16 if is_float else 8
    samples = to_samples(rgba, 4, bits)
    if bool((samples[:, :, 3] == (1 << bits) - 1).all()):
        return samples[:, :, :3].copy(), 3, bits
    return samples, 4, bits


# Finds what a plan entry's picture is (issue 182): one colour, grey in three channels, an alpha at its top. The answer
# is kept in the build cache by the source file, so a later export decodes nothing it read before. Only pictures
# that may be one of these are decoded: a PNG of more than one channel, or one that may hold one colour. Returns
# {"constant", "grey", "opaque", "channels", "bits", "png"} or None, and the decoded samples when it decoded.
def entry_kinds(ctx, entry):
    source = entry["source"]
    extension = os.path.splitext(source)[1].lower()
    if extension in FLOAT_EXTENSIONS:
        return None, None
    parts = ["kinds", KINDS_VERSION, bpy.app.version_string, cache.file_part(source)]
    kept = cache.lookup(ctx, "texture_kinds", parts)
    if isinstance(kept, dict) and "constant" in kept:
        return kept, None
    info = texture_kinds.png_info(source) if extension == ".png" else None
    size = source_size(entry)
    try:
        size_bytes = os.path.getsize(source)
    except OSError:
        return None, None
    worth = texture_kinds.maybe_constant(size[0], size[1], size_bytes)
    if info is not None and info["channels"] in (2, 3, 4) and info["bits"] in (8, 16):
        worth = True
    kinds = {"constant": None, "grey": False, "opaque": False, "channels": None, "bits": None,
             "png": info is not None, "may_grey": texture_kinds.may_grey(info)}
    decoded = None
    if worth:
        decoded = decode(entry, info)
        if decoded is not None:
            samples, channels, bits = decoded
            found = texture_kinds.analyse(samples, bits)
            kinds.update(found)
            kinds["constant"] = list(found["constant"]) if found["constant"] is not None else None
            kinds["channels"], kinds["bits"] = channels, bits
    cache.store(ctx, "texture_kinds", parts, kinds)
    return kinds, decoded


# Works out the lighter form of a plan entry from its kinds: "constant" for one colour (a 4 by 4 PNG), or the
# channels of a smaller PNG for a grey picture or an opaque alpha, kept only for a PNG copied as it is. None when the
# entry stays as it was. A picture above its cap or off a power of two is only ever made a 4 by 4 one.
def lighter_form(entry, kinds, size, source):
    if kinds is None or entry.get("orm") or kinds.get("channels") is None:
        return None
    if kinds.get("constant") is not None:
        return {"form": "constant", "constant": list(kinds["constant"]), "bits": kinds["bits"],
                "channels": texture_kinds.smaller_channels(kinds["channels"], kinds, kinds["may_grey"])
                or kinds["channels"]}
    copied = not entry["convert"] and size == source
    if not copied or not kinds.get("png"):
        return None
    channels = texture_kinds.smaller_channels(kinds["channels"], kinds, kinds["may_grey"])
    if channels is None:
        return None
    return {"form": "smaller", "channels": channels}


# Returns the memory an engine gives the picture as the export would have written it without the cuts: its written
# size and its file's channels.
def before_weight(entry, size):
    source = entry.get("source")
    if not source:
        return None
    extension = os.path.splitext(source)[1].lower()
    info = texture_kinds.png_info(source) if extension == ".png" else None
    channels = info["channels"] if info is not None and info["channels"] else None
    if channels is None:
        channels = 3 if extension in (".jpg", ".jpeg") else 4
    try:
        size_bytes = os.path.getsize(source)
    except OSError:
        size_bytes = 0
    return {"bytes": size_bytes, "memory": texture_kinds.texture_memory(size[0], size[1], channels)}


# Starts writing one plan entry into the textures folder: an ORM image is packed without loss, a picture above its
# cap or off a power of two (only with a cap) is resized, a file the engine does not take becomes a PNG, a picture
# of one colour becomes a 4 by 4 PNG of that colour, a grey or opaque PNG is written with fewer channels (issue 182,
# decoded pixels equal), and any other is copied byte for byte. A resized, converted, packed or lighter picture is
# kept in the build cache, and a later export with the same source files, size and form copies the kept file instead
# of making it again. Work Blender must do runs here; the PNG encoding is given back as a function to run on a
# thread, or None when it is done. Returns (job, work) for finish_entry.
def start_entry(entry, folder, size, source, ctx=None, lighter=None, decoded=None):
    if lighter is not None:
        entry["lighter"] = [lighter["form"], lighter["channels"]]
        if lighter["form"] == "constant":
            size = (texture_kinds.CONSTANT_SIDE, texture_kinds.CONSTANT_SIDE)
            entry["name"] = os.path.splitext(entry["name"])[0] + ".png"
    target = os.path.join(folder, entry["name"])
    packed = texture_budget.ORM_CHANNELS if entry.get("orm") else ()
    key = cache_parts(entry, size, source, target) if ctx is not None else None
    # Issue 241: the last export's picture, copied when everything it is made from is unchanged.
    entry["source_hash"] = source_hash(entry, size, source, target)
    entry["reused"] = False
    reuse_record = ctx.params.get("reuse") if ctx is not None else None
    if reuse_record is not None and entry["source_hash"]:
        entry["reused"] = reuse_rules.copy_old(reuse_record, ctx.params["textures_folder"], "textures", entry["name"],
                                               entry["source_hash"], target)
    kept = not entry["reused"] and key is not None and cache.lookup_file(ctx, key[0], key[1], target)
    work = None
    if entry["reused"] or kept:
        pass
    elif entry.get("orm"):
        samples = texture_budget.orm_pixels({c: entry["sources"].get(c) for c in texture_budget.ORM_CHANNELS},
                                            entry["constants"], size[0], size[1])
        work = lambda: texture_budget.write_png(target, samples)  # noqa: E731
    elif lighter is not None:
        channels = lighter["channels"]
        if lighter["form"] == "constant":
            samples = texture_kinds.constant_samples(tuple(lighter["constant"]), lighter["bits"])
        else:
            if decoded is None:
                decoded = decode(entry, texture_kinds.png_info(entry["source"]))
            if decoded is None:
                raise OSError("%s could not be read again" % os.path.basename(entry["source"]))
            samples = decoded[0]
        reduced = texture_kinds.reduce_samples(samples, channels) if samples.shape[2] != channels else samples
        extra = texture_kinds.kept_chunks(texture_kinds.png_info(entry["source"]), channels)
        work = lambda: texture_kinds.write_samples(target, reduced, extra)  # noqa: E731
    elif entry["convert"] or (size != source and size[0] and size[1]):
        texture_budget.write_resized(entry["source"], target, size[0] or source[0], size[1] or source[1])
    elif not (os.path.exists(target) and os.path.samefile(entry["source"], target)):
        shutil.copyfile(entry["source"], target)
    job = {"entry": entry, "target": target, "size": size, "source": source, "packed": packed, "key": key,
           "kept": kept, "ctx": ctx}
    return job, work


# Finishes one plan entry once its file is written: keeps it in the build cache, points the image datablocks at the
# written file, loaded again when it is not the source, and returns the entry of texture_files.
def finish_entry(job):
    entry, target, size, source = job["entry"], job["target"], job["size"], job["source"]
    key, ctx = job["key"], job["ctx"]
    if key is not None and not job["kept"]:
        cache.store_file(ctx, key[0], key[1], target)
    entry["target"] = target
    changed = bool(entry.get("orm")) or size != source or bool(entry.get("lighter"))
    for image in entry["images"]:
        image.filepath = target.replace("\\", "/")
        if changed:
            image.reload()
        if entry.get("orm"):
            image[ORM_OCCLUSION] = "occlusion" in entry["sources"]
    constant = (entry.get("lighter") or [None])[0] == "constant"
    found = texture_budget.file_entry(entry["name"], size[0], size[1], source[0], source[1],
                                      os.path.getsize(target), job["packed"], entry.get("source_pixels", 0), constant,
                                      entry.get("part_kind", ""))
    if entry.get("source_hash"):
        found["source_hash"] = entry["source_hash"]
    if entry.get("reused"):
        found["reused"] = True
    return found


# Writes one plan entry into the textures folder at once (start_entry, then its encoding, then finish_entry).
# Returns the entry of texture_files.
def write_entry(entry, folder, size, source, ctx=None):
    job, work = start_entry(entry, folder, size, source, ctx)
    if work is not None:
        work()
    return finish_entry(job)


# Runs the encodings on a few threads while the next pictures are read, and finishes the entries in plan order. At
# most one encoding a thread waits, so the decoded pictures in memory stay few.
class Writer:
    # Makes the threads.
    def __init__(self):
        self.pool = ThreadPoolExecutor(max_workers=WRITE_THREADS)
        self.pending = []
        self.finished = []

    # Adds one started entry.
    def add(self, job, work):
        future = self.pool.submit(work) if work is not None else None
        self.pending.append((job, future))
        while sum(1 for _, f in self.pending if f is not None and not f.done()) > WRITE_THREADS * 2:
            self.drain_one()

    # Finishes the oldest started entry, waiting for its encoding.
    def drain_one(self):
        job, future = self.pending.pop(0)
        if future is not None:
            future.result()
        self.finished.append(finish_entry(job))

    # Finishes every entry and stops the threads. Returns the entries of texture_files in plan order.
    def close(self):
        try:
            while self.pending:
                self.drain_one()
        finally:
            self.pool.shutdown(wait=True)
        return self.finished


# Cuts the name of every entry whose path in the folder would pass the Windows limit, as pathfit does, keeping
# every name different. Names that fit are left as they are.
def fit_names(plan, folder):
    taken = {entry["name"].lower() for entry in plan}
    for entry in plan:
        fitted = pathfit.fit_name(folder, entry["name"])
        if fitted == entry["name"]:
            continue
        stem, extension = os.path.splitext(fitted)
        taken.discard(entry["name"].lower())
        entry["name"] = unique_name(stem, taken) + extension


# Returns the key that merges equal pictures for the lossless cuts: the content of the file alone, so one picture used
# as two channels is written once too. The materials file finds it through texture_names.
def content_only_key(entry):
    return texture_budget.content_hash(entry["source"])


# Returns texture_names for the result: each file name stem a material's channel wanted, by the file that holds the
# picture, where the two differ. A stem two entries want, or one a written file has, is left out.
def alias_names(plan):
    written = {os.path.splitext(entry["name"])[0].lower() for entry in plan}
    owners = {}
    for entry in plan:
        for wanted in entry.get("wanted", ()):
            owners.setdefault(wanted.lower(), (wanted, set()))[1].add(entry["name"])
    aliases = {}
    for key, (wanted, files) in owners.items():
        if key in written or len(files) != 1:
            continue
        aliases[wanted] = next(iter(files))
    return aliases


# Puts the colour of a one colour picture on the shader inputs it feeds directly, for the channels the job's format
# keeps as numbers (ExporterEntry.values), and takes the link away, so the file carries the number (issues 182 and
# 185). Returns True when the picture still feeds something and so stays in the file.
def put_values(materials, entry, value, channels):
    still_used = False
    images = set(entry["images"])
    for info in materials.values():
        tree = info["material"].node_tree
        if tree is None:
            continue
        for node in list(tree.nodes):
            if node.type != "TEX_IMAGE" or node.image not in images:
                continue
            srgb = node.image.colorspace_settings.name == "sRGB"
            shown = [texture_kinds.to_linear(v) for v in value[:3]] if srgb else list(value[:3])
            for output in node.outputs:
                for link in list(output.links):
                    target = link.to_node
                    word = VALUE_SOCKETS.get(link.to_socket.name) if target.type == "BSDF_PRINCIPLED" else None
                    if word is None or word not in channels:
                        still_used = True
                        continue
                    socket = link.to_socket
                    colour = socket.name in COLOUR_SOCKETS
                    if output.name == "Alpha":
                        if colour:
                            still_used = True
                            continue
                        socket.default_value = value[3] if len(value) > 3 else 1.0
                    elif colour:
                        socket.default_value = (shown[0], shown[1], shown[2], 1.0)
                    else:
                        socket.default_value = texture_kinds.as_number(shown)
                    tree.links.remove(link)
    return still_used


# Writes every entry of a texture plan into the folder and returns their texture_files entries in plan order. With
# lighten each picture gets its lossless cut (lighter_form), and a one colour picture is kept in
# ctx.state["texture_constants"] with the channels named (ExporterEntry.values), for the texture_values step to put
# its colour on the shader; what the cuts took goes into weight (run's record) and the colours into
# ctx.state["texture_values"]. The PNG encodings run on a few threads (issue 173). Raises OSError.
def write_plan(ctx, plan, folder, budget, lighten=True, channels=(), weight=None):
    weight = weight if weight is not None else {"before": {}, "constant": 0, "grey": 0, "opaque": 0, "unused": []}
    values = ctx.state.setdefault("texture_values", {})
    os.makedirs(folder, exist_ok=True)
    writer = Writer()
    try:
        for entry in plan:
            size, source = entry_sizes(entry, budget)
            before = before_weight(entry, size)
            kinds, decoded = entry_kinds(ctx, entry) if lighten and entry.get("source") else (None, None)
            lighter = lighter_form(entry, kinds, size, source)
            job, work = start_entry(entry, folder, size, source, ctx, lighter, decoded)
            decoded = None
            if before is not None:
                weight["before"][entry["name"]] = before
            if lighter is not None and lighter["form"] == "constant":
                weight["constant"] += 1
                value = texture_kinds.material_value(kinds["constant"], kinds["bits"], False)
                values[entry["name"]] = value
                if channels:
                    ctx.state.setdefault("texture_constants", []).append((entry, value, tuple(channels)))
            elif lighter is not None:
                if kinds["grey"] and kinds["may_grey"]:
                    weight["grey"] += 1
                if kinds["opaque"]:
                    weight["opaque"] += 1
            writer.add(job, work)
    finally:
        files = writer.close()
    return files


# Names every image after its material, with the texture prefix of the job's profile. Pictures of the same
# content are one file. With a texture budget in the job each picture is capped (a picture only small items use
# by the small item cap) and written at a power of two; with shaping.pack_orm a material's occlusion,
# roughness and metallic maps become one ORM image. With shaping.lighten (on unless the job turns it off, issue 182)
# equal pictures are one file whatever channels show them, a picture of one colour is written 4 by 4 and its colour
# goes on the shader where the file's format keeps it as a number, and grey or opaque PNGs lose the channels that
# carry nothing; every cut keeps the decoded pixels. When the job writes, each file is written once into Textures/ of
# the output folder and the image nodes point at it; the source pictures are never changed. When it only checks,
# nothing is written and the scene keeps its own images. The plan stays in ctx.state either way, and the written
# files with their sizes in ctx.state["texture_files"], the names and values for the materials file in
# ctx.state["texture_names"] and ctx.state["texture_values"], and what the cuts took in ctx.state["texture_weight"].
def run(ctx):
    prefix = ctx.state["profile"].texture_prefix
    budget = ctx.params.get("texture_budget")
    shaping = ctx.params.get("shaping") or {}
    lighten = shaping.get("lighten", True) is not False
    plan, missing = plan_textures(ctx.state["materials"], prefix)
    add_sheet_stems(ctx, plan)
    ctx.state["texture_missing"] = missing
    ctx.state["textures"] = []
    ctx.state["texture_files"] = []
    ctx.state["texture_names"] = {}
    ctx.state["texture_values"] = {}
    ctx.state["texture_constants"] = []
    weight = {"before": {}, "extra_before": [], "constant": 0, "grey": 0, "opaque": 0, "duplicates": 0, "orm": 0,
              "unused": []}
    ctx.state["texture_weight"] = weight
    small = small_owners(ctx, budget.get("small_item_size", 0.5)) if budget else set()
    sizes = (budget or {}).get("part_max_size") or {}
    usage = owner_usage(ctx, budget.get("hero_materials")) if budget and (sizes or budget.get("hero_materials")) else None
    for entry in plan:
        entry["small"] = bool(entry["users"]) and all(owner in small for owner in entry["users"])
        if usage is not None:
            mark_usage(entry, usage, sizes)
    plan = texture_budget.merge_same_content(plan, texture_budget.content_key)
    if lighten:
        merged = merge_wanted(plan, content_only_key)
        weight["duplicates"] = len(plan) - len(merged)
        weight["extra_before"].extend(dropped_before(plan, merged, budget))
        plan = merged
    if shaping.get("pack_orm"):
        separate = list(plan)
        added = plan_orm(ctx.state["materials"], plan, prefix)
        for entry in added:
            entry["small"] = all(owner in small for owner in entry["users"])
            if usage is not None:
                mark_usage(entry, usage, sizes)
        weight["orm"] = len(added)
        weight["extra_before"].extend(dropped_before(separate, plan, budget))
    if budget and usage is not None:
        mark_part_kinds(plan, budget)
    fit_names(plan, os.path.join(ctx.params["output_folder"], ctx.params["textures_folder"]))
    ctx.state["texture_plan"] = plan
    if not ctx.params["write"]:
        return
    channels = file_format.value_channels(ctx.params) if lighten else ()
    folder = os.path.join(ctx.params["output_folder"], ctx.params["textures_folder"])
    try:
        files = write_plan(ctx, plan, folder, budget, lighten, channels, weight)
    except OSError as error:
        raise WorkerError("export_failed", "The textures could not be copied: %s" % error)
    ctx.state["textures"] = [entry["name"] for entry in plan]
    ctx.state["texture_files"] = sorted(files, key=lambda entry: entry["file"])
    if lighten:
        ctx.state["texture_names"] = alias_names(plan)


# Adds to every plan entry that is a page of an atlas or trim sheet the stems the materials merged onto it wanted
# (sheets.py), so the materials file finds the page for a material that no longer shows a picture of its own.
def add_sheet_stems(ctx, plan):
    pages = ctx.state.get("sheet_wanted") or {}
    for entry in plan:
        stems = pages.get(normal_path(entry["source"])) if entry.get("source") else None
        if stems:
            entry.setdefault("wanted", set()).update(stems)


# Merges plan entries the way merge_same_content does and keeps the stems each merged entry wanted. Each key is
# worked out once.
def merge_wanted(plan, keyer):
    keys = {id(entry): keyer(entry) for entry in plan}
    wanted = {id(entry): set(entry.get("wanted", ())) for entry in plan}
    firsts = {}
    for entry in plan:
        firsts.setdefault(keys[id(entry)], entry)
    kept = texture_budget.merge_same_content(plan, lambda entry: keys[id(entry)])
    for entry in plan:
        firsts[keys[id(entry)]].setdefault("wanted", set()).update(wanted[id(entry)])
    return kept


# Returns the weight without the cuts of the entries of one plan that a later plan no longer writes: the bytes of
# each file and the memory its picture would take at the size it would have been written at.
def dropped_before(old, new, budget):
    kept = {id(entry) for entry in new}
    found = []
    for entry in old:
        if id(entry) in kept or not entry.get("source"):
            continue
        size, _ = entry_sizes(entry, budget)
        before = before_weight(entry, size)
        if before is not None:
            found.append(before)
    return found


# Puts the colour of every one colour picture on the shader inputs it feeds, for the channels the job's format keeps
# as numbers (issues 182 and 185), after the scene checks, which look for a picture on every base colour, and before
# the files are written. A picture that then feeds nothing is listed in the textures step's record as unused, so the
# weight of a file that holds its pictures leaves it out, and its texture_files entry says it became a value.
def put_constant_values(ctx):
    weight = ctx.state.get("texture_weight")
    made_values = []
    for entry, value, channels in ctx.state.get("texture_constants", []):
        if not put_values(ctx.state["materials"], entry, value, channels):
            made_values.append(entry["name"])
            if weight is not None:
                weight["unused"].append(entry["name"])
    texture_budget.mark_values(ctx.state.get("texture_files", []), made_values)


EXPORT_STEPS.register("textures", Step(ORDER, "Collecting textures", run))
EXPORT_STEPS.register("texture_values", Step(VALUES_ORDER, "Writing one colour pictures as values", put_constant_values))
