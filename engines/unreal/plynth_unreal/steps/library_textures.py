import gc
import os

from .. import facts, importing, library_manifest, link_bundle, materials_file, stand_ins, texture_settings, ue
from ..errors import LinkError
from ..registry import step

SOURCE_PREFIX = "texture:"
# One batch of texture imports holds at most this many pictures and this much estimated memory.
BATCH_TEXTURES = 32
BATCH_BYTES = 1024 * 1024 * 1024
# The plugin decodes this many batches in the background while one is saved, as far as the memory allows.
BATCHES_AHEAD = 4


# Reads the library manifest and imports every texture of the building and of the library exports once, by content
# hash, into Library/Textures, only when pack with materials is on. A texture that is already there with the same content is not imported again, and no
# texture is ever deleted. The building's texture list and the library items' lists then name these assets.
@step("library_textures", 21, "material_failed", applies=lambda ctx: ctx.job["library"] is not None)
def run(ctx):
    ctx.library = library_manifest.read(ctx.source(ctx.job["library"]["manifest_file"]))
    index = library_manifest.texture_index(ctx.library)
    ue.make_folder(ctx.library_path)
    ue.make_folder(ctx.library_textures_folder)
    ctx.library_docs = []
    if not ctx.pack:
        return
    made = {}
    present = present_textures(ctx)
    plan = []
    for texture in ctx.texture_list:
        filename = building_file(ctx, texture["file"])
        texture["asset"] = bring_in(ctx, made, present, index, filename, texture["channel"], plan)
    ctx.texture_assets = dict((texture["file"], texture["asset"]) for texture in ctx.texture_list)
    ctx.texture_folder = ctx.library_textures_folder
    for item in ctx.library["assets"] + ctx.library["materials"]:
        doc = materials_file.read(os.path.join(item["folder"], item["materials_file"]))
        if item in ctx.library["assets"] and stand_ins.item_waits(ctx, item):
            ctx.library_docs.append({"item": item, "doc": doc, "texture_assets": {}})
            continue
        textures = materials_file.texture_list(doc)
        for texture in textures:
            texture["asset"] = bring_in(ctx, made, present, index, os.path.join(item["folder"], texture["file"]),
                                        texture["channel"], plan)
        assets = dict((texture["file"], texture["asset"]) for texture in textures)
        ctx.library_docs.append({"item": item, "doc": doc, "texture_assets": assets})
    finish(ctx, plan)


# Imports the textures of the plan in batches that fit the editor's memory (issue 175 for the calls, the plugin for the
# memory): each batch is estimated at width * height * 4 * 1.5 bytes a texture, waits until that fits above the free
# floor, gets its settings and tags, and is then compiled, saved and unloaded, so a library of hundreds of pictures never
# piles up in memory. Then records every texture of the plan in the result in the order they were met.
def finish(ctx, plan):
    wanted = [entry for entry in plan if entry["import"]]
    plugin = link_bundle.plugin_library()
    batches = split_batches(wanted)
    begin = getattr(plugin, "begin_texture_batch", None) if plugin is not None else None
    before = None
    for number, batch in enumerate(batches, start=1):
        need = sum(entry["bytes"] for entry in batch)
        if plugin is not None and not plugin.wait_for_memory(need):
            if before is not None:
                before = finish_batch(ctx, plugin, number - 1, len(batches), before)
            if not plugin.wait_for_memory(need):
                raise LinkError("material_failed", "Not enough free memory to import %d textures (about %d MB). Close other "
                                "programs and send again; textures already imported are kept." %
                                (len(batch), need // (1024 * 1024)))
        bring_in_batch(ctx, plugin, batch)
        read_ahead(plugin, batches[number:number + BATCHES_AHEAD])
        for entry in batch:
            facts.book().change(entry["path"])
        # This batch is compressed in the background while the one before is packed and saved on the main thread.
        if begin is not None:
            begin([entry["path"] for entry in batch])
        if before is not None:
            finish_batch(ctx, plugin, number - 1, len(batches), before)
        before = batch
    if before is not None:
        finish_batch(ctx, plugin, len(batches), len(batches), before)
    for entry in plan:
        ctx.result.asset(entry["path"], entry["kind"], entry["action"])


# Has the plugin compile, save and unload one imported batch. Returns None.
def finish_batch(ctx, plugin, number, total, batch):
    book = facts.book()
    held = book.before_save([entry["path"] for entry in batch]) if plugin is not None else {}
    # Python must let go of the textures first, or the engine cannot unload them and their source data stays.
    gc.collect()
    if plugin is not None:
        summary = plugin.finish_texture_batch([entry["path"] for entry in batch])
        book.saved(held)
        ctx.result.note("Library texture batch %d: %s" % (number, summary))
        ue.log("library texture batch %d of %d: %s" % (number, total, summary))


# Has the plugin decode the next batches while this one is compiled and saved. Stops at the first that has no room yet.
def read_ahead(plugin, batches):
    reading = getattr(plugin, "read_textures_ahead", None) if plugin is not None else None
    if reading is None:
        return
    for batch in batches:
        if not reading([entry["file"] for entry in batch], sum(entry["bytes"] for entry in batch)):
            return


# Imports one batch. With the plugin the pictures are decoded side by side on every core and become textures with their
# compression, colour space and tags set; a file the plugin does not take (a format it does not read) is imported the usual
# way and given its settings and tags here. Returns the textures the usual way made, which Python must let go of before the
# batch is finished.
def bring_in_batch(ctx, plugin, batch):
    folder = ctx.library_textures_folder
    taking = getattr(plugin, "import_textures_fast", None) if plugin is not None else None
    left = list(batch)
    if taking is not None:
        try:
            answer = taking(folder, [e["file"] for e in batch], [e["name"] for e in batch], [e["role"] for e in batch],
                            [SOURCE_PREFIX + e["content"] for e in batch], [e["source"] for e in batch])
            # The engine answers with the failed files, after the true or false the function returns when it has both.
            failed = answer[-1] if isinstance(answer, tuple) else answer
            failed = set(os.path.normcase(os.path.normpath(str(path))) for path in failed)
        except Exception as error:
            ue.warn("the plugin could not import the textures (%s), so they are imported the usual way" % error)
            failed = set(os.path.normcase(os.path.normpath(e["file"])) for e in batch)
        left = [e for e in batch if os.path.normcase(os.path.normpath(e["file"])) in failed]
        for entry in batch:
            if entry not in left:
                entry["kind"] = "texture"
    if not left:
        return []
    textures = importing.import_textures(folder, [(entry["file"], entry["name"]) for entry in left])
    for entry, asset in zip(left, textures):
        texture_settings.apply(asset, entry["role"])
        ue.set_tag(asset, library_manifest.TAG_LIBRARY, SOURCE_PREFIX + entry["content"])
        ue.set_tag(asset, ue.TAG_SOURCE, entry["source"])
        entry["kind"] = ue.kind_of(asset)
    return textures


# Splits the textures to import into batches of at most BATCH_TEXTURES files and BATCH_BYTES of estimated memory. A texture
# over the byte limit goes alone.
def split_batches(entries):
    found = []
    current = []
    used = 0
    for entry in entries:
        if current and (len(current) >= BATCH_TEXTURES or used + entry["bytes"] > BATCH_BYTES):
            found.append(current)
            current, used = [], 0
        current.append(entry)
        used += entry["bytes"]
    if current:
        found.append(current)
    return found


# Returns the estimated memory of importing a texture: width * height * 4 bytes, one and a half times for its mip chain
# and the compressor's copy. A picture of unknown size counts as 4096 by 4096.
def estimate_bytes(listed):
    width = int(listed.get("width") or 0) if listed else 0
    height = int(listed.get("height") or 0) if listed else 0
    if width < 1 or height < 1:
        width = height = 4096
    return int(width * height * 4 * 1.5)


# Returns the file of a building texture: its own file, or the file of the cached export of the library material the
# entry stands for when the building export did not copy it.
def building_file(ctx, relative):
    filename = ctx.source(relative)
    if os.path.isfile(filename):
        return filename
    for entry in ctx.doc["materials"]:
        library = entry.get("library")
        if not library or relative not in entry["textures"].values():
            continue
        for item in ctx.library["materials"]:
            if item["id"] == library["id"]:
                return os.path.join(item["folder"], relative)
    raise LinkError("material_failed", "The texture file %s is missing." % filename)


# Plans one texture file: an asset of its content that is there is kept, anything else is added to the plan for
# import. Returns the asset name. Two roles that share a content get two assets, since their settings differ.
def bring_in(ctx, made, present, index, filename, channel, plan):
    if not os.path.isfile(filename):
        raise LinkError("material_failed", "The texture file %s is missing." % filename)
    content = library_manifest.texture_hash(index, filename)
    listed = index.get(library_manifest.norm(filename))
    role = listed["role"] if listed else channel
    key = (content, role)
    if key in made:
        return made[key]
    source = "%s%s:%s" % (SOURCE_PREFIX, content, role)
    if source in present:
        name = present[source]
        plan.append({"import": False, "path": ctx.library_textures_folder + "/" + name, "kind": "texture",
                     "action": "unchanged"})
        made[key] = name
        return name
    name = library_manifest.texture_name(filename, content)
    if any(other[0] == content for other in made):
        name += "_" + role
    path = ctx.library_textures_folder + "/" + name
    there = facts.book().tag(path, ue.TAG_SOURCE)
    if there == source:
        plan.append({"import": False, "path": path, "kind": facts.book().get(path, "kind"), "action": "unchanged"})
    else:
        plan.append({"import": True, "path": path, "kind": None, "action": "created" if there is None else "updated",
                     "file": filename, "name": name, "role": role, "content": content, "source": source,
                     "bytes": estimate_bytes(listed)})
    made[key] = name
    present[source] = name
    return name


# Returns the textures already in Library/Textures, by their content and role, so a file whose content an earlier
# send already brought in is not imported again under another name.
def present_textures(ctx):
    found = {}
    for path in ue.list_folder(ctx.library_textures_folder, False):
        source = facts.book().tag(path, ue.TAG_SOURCE) or ""
        if source.startswith(SOURCE_PREFIX):
            found.setdefault(source, path.rsplit("/", 1)[-1])
    return found
