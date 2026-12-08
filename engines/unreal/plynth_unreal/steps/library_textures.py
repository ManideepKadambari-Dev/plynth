import os

from .. import importing, library_manifest, materials_file, texture_settings, ue
from ..errors import LinkError
from ..registry import step

SOURCE_PREFIX = "texture:"


# Reads the library manifest and imports every texture of the building and of the library exports once, by content
# hash, into Library/Textures, only when pack with materials is on. A texture that is already there with the same content is not imported again, and no
# texture is ever deleted. The building's texture list and the library items' lists then name these assets.
@step("library_textures", 49, "material_failed", applies=lambda ctx: ctx.job["library"] is not None)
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
        textures = materials_file.texture_list(doc)
        for texture in textures:
            texture["asset"] = bring_in(ctx, made, present, index, os.path.join(item["folder"], texture["file"]),
                                        texture["channel"], plan)
        assets = dict((texture["file"], texture["asset"]) for texture in textures)
        ctx.library_docs.append({"item": item, "doc": doc, "texture_assets": assets})
    finish(ctx, plan)


# Imports every texture the plan holds in one call for each batch (issue 175), gives each its settings and tags,
# then records every texture of the plan in the result in the order they were met.
def finish(ctx, plan):
    wanted = [entry for entry in plan if entry["import"]]
    textures = importing.import_textures(ctx.library_textures_folder, [(entry["file"], entry["name"]) for entry in wanted])
    for entry, asset in zip(wanted, textures):
        texture_settings.apply(asset, entry["role"])
        ue.set_tag(asset, library_manifest.TAG_LIBRARY, SOURCE_PREFIX + entry["content"])
        ue.set_tag(asset, ue.TAG_SOURCE, entry["source"])
        entry["kind"] = ue.kind_of(asset)
    for entry in plan:
        ctx.result.asset(entry["path"], entry["kind"], entry["action"])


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
    asset = ue.load(path)
    if asset is not None and ue.get_tag(asset, ue.TAG_SOURCE) == source:
        plan.append({"import": False, "path": path, "kind": ue.kind_of(asset), "action": "unchanged"})
    else:
        plan.append({"import": True, "path": path, "kind": None, "action": "created" if asset is None else "updated",
                     "file": filename, "name": name, "role": role, "content": content, "source": source})
    made[key] = name
    present[source] = name
    return name


# Returns the textures already in Library/Textures, by their content and role, so a file whose content an earlier
# send already brought in is not imported again under another name.
def present_textures(ctx):
    found = {}
    for path in ue.list_folder(ctx.library_textures_folder, False):
        asset = ue.load(path)
        source = ue.get_tag(asset, ue.TAG_SOURCE) if asset is not None else ""
        if source.startswith(SOURCE_PREFIX):
            found.setdefault(source, path.rsplit("/", 1)[-1])
    return found
