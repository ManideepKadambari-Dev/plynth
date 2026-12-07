import os
import shutil

import bpy

from . import CHANNEL_WORDS, Step, pascal, sanitize, unique_name
from . import texture_budget
from .. import cache, pathfit
from ..jobs import WorkerError
from ..registry import EXPORT_STEPS

ORDER = 40
# Raised when the way a picture is resized, converted or packed changes, so kept pictures of the old way go unused.
CACHE_VERSION = 1
EXTENSIONS = (".png", ".jpg", ".jpeg", ".tga", ".tif", ".tiff", ".bmp", ".exr")
PACKED_LABELS = ("roughness", "metallic")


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


# Works out the size a plan entry is written at and the size it came from, from the cap of its users. A picture
# that cannot be measured keeps the size it has. Without a cap nothing is made smaller. An ORM entry also keeps
# the pixels of its separate maps, for the memory the report says packing saved.
def entry_sizes(entry, budget):
    cap = texture_budget.cap_for(entry["small"], budget)
    if entry.get("orm"):
        sizes = [texture_budget.image_size(path) for path in entry["sources"].values()]
        sizes = [size for size in sizes if size[0] and size[1]]
        entry["source_pixels"] = sum(width * height for width, height in sizes)
        if not sizes:
            return (1, 1), (1, 1)
        return texture_budget.orm_size(sizes, cap), texture_budget.orm_source_size(sizes)
    size = tuple(entry["images"][0].size) if entry["images"] else (0, 0)
    if size[0] and size[1] and cap:
        return texture_budget.target_size(size[0], size[1], cap), size
    return size, size


# Returns the parts a written picture depends on, or None for a plain copy, which needs no key: the files it is made
# from, the size and the format it is written in, and the versions of the code and of Blender that write it.
def cache_parts(entry, size, source, target):
    kind = "texture"
    extension = os.path.splitext(target)[1].lower()
    if entry.get("orm"):
        sources = [[channel, cache.file_part(entry["sources"][channel])] for channel in texture_budget.ORM_CHANNELS
                   if entry["sources"].get(channel)]
        return kind, ["orm", CACHE_VERSION, bpy.app.version_string, sources, sorted(entry["constants"].items()),
                      list(size), extension]
    if entry["convert"] or (size != source and size[0] and size[1]):
        return kind, ["resize", CACHE_VERSION, bpy.app.version_string, cache.file_part(entry["source"]), list(size),
                      list(source), extension]
    return None


# Writes one plan entry into the textures folder: an ORM image is packed without loss, a picture above its cap
# or off a power of two (only with a cap) is resized, a file the engine does not take becomes a PNG, and any other is copied byte for
# byte. A resized, converted or packed picture is kept in the build cache, and a later export with the same source
# files, size and format copies the kept file instead of making it again. The image datablocks of the entry then
# point at the written file, loaded again when it is not the source. Returns the entry of texture_files.
def write_entry(entry, folder, size, source, ctx=None):
    target = os.path.join(folder, entry["name"])
    packed = ()
    key = cache_parts(entry, size, source, target) if ctx is not None else None
    kept = key is not None and cache.lookup_file(ctx, key[0], key[1], target)
    if entry.get("orm"):
        packed = texture_budget.ORM_CHANNELS
    if kept:
        pass
    elif entry.get("orm"):
        texture_budget.write_orm(target, {c: entry["sources"].get(c) for c in texture_budget.ORM_CHANNELS},
                                 entry["constants"], size[0], size[1])
    elif entry["convert"] or (size != source and size[0] and size[1]):
        texture_budget.write_resized(entry["source"], target, size[0] or source[0], size[1] or source[1])
    elif not (os.path.exists(target) and os.path.samefile(entry["source"], target)):
        shutil.copyfile(entry["source"], target)
    if key is not None and not kept:
        cache.store_file(ctx, key[0], key[1], target)
    entry["target"] = target
    changed = bool(entry.get("orm")) or size != source
    for image in entry["images"]:
        image.filepath = target.replace("\\", "/")
        if changed:
            image.reload()
    return texture_budget.file_entry(entry["name"], size[0], size[1], source[0], source[1],
                                     os.path.getsize(target), packed, entry.get("source_pixels", 0))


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


# Names every image after its material, with the texture prefix of the job's profile. Pictures of the same
# content are one file. With a texture budget in the job each picture is capped (a picture only small items use
# by the small item cap) and written at a power of two; with shaping.pack_orm a material's occlusion,
# roughness and metallic maps become one ORM image. When the job writes, each file is written once into
# Textures/ of the output folder and the image nodes point at it; the source pictures are never changed. When
# it only checks, nothing is written and the scene keeps its own images. The plan stays in ctx.state either
# way, and the written files with their sizes in ctx.state["texture_files"].
def run(ctx):
    prefix = ctx.state["profile"].texture_prefix
    budget = ctx.params.get("texture_budget")
    shaping = ctx.params.get("shaping") or {}
    plan, missing = plan_textures(ctx.state["materials"], prefix)
    ctx.state["texture_missing"] = missing
    ctx.state["textures"] = []
    ctx.state["texture_files"] = []
    small = small_owners(ctx, budget.get("small_item_size", 0.5)) if budget else set()
    for entry in plan:
        entry["small"] = bool(entry["users"]) and all(owner in small for owner in entry["users"])
    plan = texture_budget.merge_same_content(plan, texture_budget.content_key)
    if shaping.get("pack_orm"):
        for entry in plan_orm(ctx.state["materials"], plan, prefix):
            entry["small"] = all(owner in small for owner in entry["users"])
    fit_names(plan, os.path.join(ctx.params["output_folder"], ctx.params["textures_folder"]))
    ctx.state["texture_plan"] = plan
    if not ctx.params["write"]:
        return
    folder = os.path.join(ctx.params["output_folder"], ctx.params["textures_folder"])
    files = []
    try:
        os.makedirs(folder, exist_ok=True)
        for entry in plan:
            size, source = entry_sizes(entry, budget)
            files.append(write_entry(entry, folder, size, source, ctx))
    except OSError as error:
        raise WorkerError("export_failed", "The textures could not be copied: %s" % error)
    ctx.state["textures"] = [entry["name"] for entry in plan]
    ctx.state["texture_files"] = sorted(files, key=lambda entry: entry["file"])


EXPORT_STEPS.register("textures", Step(ORDER, "Collecting textures", run))
