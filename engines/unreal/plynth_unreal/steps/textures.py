import json
import os

from .. import facts, importing, link_bundle, shared_content, texture_settings, ue
from ..context import file_hash
from ..errors import LinkError
from ..registry import step


# Returns the file names of the textures the job wants imported with mipmaps and streaming (issue 249).
def streaming_files(ctx):
    choices = ctx.job.get("export_choices") or {}
    return set(choices.get("streaming_textures") or [])


# The file beside Content, in the building's Data folder, that remembers which shared texture each texture file of
# the last send became, so a send whose changed section says a file is the same needs no hash of it (issue 241).
MAP_FILE = ".plynth/shared_textures.json"


# Returns a texture's name in the job's changed section: its file inside Textures/.
def texture_key(relative):
    relative = relative.replace("\\", "/")
    return relative[len("Textures/"):] if relative.startswith("Textures/") else relative


# Returns the path on disk of the building's map of shared textures.
def map_path(ctx):
    return ue.project_folder_on_disk() + "/" + ctx.content_path[len("/Game/"):] + "/Data/" + MAP_FILE


# Reads the map of the last send, or an empty one when there is none or it cannot be read.
def read_map(ctx):
    try:
        with open(map_path(ctx), "r", encoding="utf-8") as handle:
            found = json.load(handle)
        return found if isinstance(found, dict) else {}
    except (OSError, ValueError):
        return {}


# Writes the map of this send when it differs from the last one.
def write_map(ctx, old, new):
    if new == old:
        return
    path = map_path(ctx)
    try:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as handle:
            json.dump(new, handle, indent=1, sort_keys=True)
    except OSError as error:
        ue.warn("could not write %s, so the next send hashes its textures again: %s" % (path, error))


# Returns the asset name of a shared texture: T_<name>_<hash start>, or the name of a texture of the same content and
# settings another building imported under another name, such as an equal trim sheet page whose first trim had
# another name (issue 268).
def shared_name(ctx, folder, asset, source_hash):
    name = shared_content.texture_name(asset, source_hash)
    if ue.exists(folder + "/" + name):
        return name
    found = shared_content.find_by_content(ctx, folder, source_hash)
    return found.rsplit("/", 1)[-1] if found else name


# Takes a texture the Plynth Link plugin imported by content hash: sets its channel's settings and claims it. Returns
# False when the plugin did not bring this file, so the texture is imported the usual way.
def take_linked(ctx, texture, folder, map_key, new_map):
    name = link_bundle.texture_asset(ctx, texture["file"])
    if name is None:
        return False
    path = folder + "/" + name
    asset = ue.load(path)
    if asset is None:
        return False
    texture["asset"] = new_map[map_key] = name
    texture_settings.apply(asset, texture["channel"], texture["srgb"])
    if texture.get("decal"):
        texture_settings.apply_decal(asset, texture["channel"])
    elif os.path.basename(texture["file"]) in streaming_files(ctx):
        texture_settings.apply_streaming(asset)
    shared_content.remember(ctx, folder, path)
    ctx.claim_shared(asset, path, "unchanged" if not ctx.changed("textures", texture_key(texture["file"])) else "updated",
                     shared_content.TAG, name[len("T_"):])
    return True


# Imports each texture of the materials file once by content into Shared/Textures (issue 268), with the compression
# and sRGB of its channel, as T_<name>_<start of its content hash>. A texture of the same picture and settings that
# any building brought in before is used as it is, so equal materials of two buildings bind the same textures. The
# texture list then names these assets. A file the job's changed section says is the same as at the last send keeps
# the shared texture the building's map names, without reading the file. Shared textures are never deleted.
@step("textures", 50, "material_failed", applies=lambda ctx: ctx.pack and ctx.job["library"] is None)
def run(ctx):
    folder = shared_content.TEXTURES_FOLDER
    if ctx.texture_list:
        ue.make_folder(folder)
    streaming = streaming_files(ctx)
    old_map = read_map(ctx)
    new_map = {}
    for texture in ctx.texture_list:
        filename = ctx.source(texture["file"])
        streamed = os.path.basename(texture["file"]) in streaming
        if not os.path.isfile(filename):
            raise LinkError("material_failed", "The texture file %s is missing." % filename)
        decal = bool(texture.get("decal"))
        extra = (texture["channel"], texture["srgb"]) + (("streaming",) if streamed else ()) + (("decal",) if decal else ())
        map_key = "|".join([texture["file"]] + [str(value) for value in extra])
        made = take_linked(ctx, texture, folder, map_key, new_map)
        if made:
            continue
        remembered = old_map.get(map_key)
        if isinstance(remembered, str) and not ctx.changed("textures", texture_key(texture["file"])):
            if facts.book().knows(folder + "/" + remembered, "kind"):
                texture["asset"] = new_map[map_key] = remembered
                ctx.keep(folder + "/" + remembered, facts.book().get(folder + "/" + remembered, "kind"))
                continue
            asset = ue.load(folder + "/" + remembered)
            if asset is not None:
                texture["asset"] = new_map[map_key] = remembered
                ctx.claim_shared(asset, folder + "/" + remembered, "unchanged", shared_content.TAG)
                continue
        source_hash = file_hash(filename, *extra)
        texture["asset"] = new_map[map_key] = shared_name(ctx, folder, texture["asset"], source_hash)
        path = folder + "/" + texture["asset"]
        if ctx.still_holds(path, source_hash):
            ctx.keep(path, facts.book().get(path, "kind"))
            continue
        asset = ue.load(path)
        if ctx.unchanged(asset, source_hash):
            ctx.claim_shared(asset, path, "unchanged", shared_content.TAG)
            continue
        action = "created" if asset is None else "updated"
        asset = importing.import_texture(filename, folder, texture["asset"])
        shared_content.remember(ctx, folder, path)
        texture_settings.apply(asset, texture["channel"], texture["srgb"])
        if decal:
            texture_settings.apply_decal(asset, texture["channel"])
        elif streamed:
            texture_settings.apply_streaming(asset)
        ctx.claim_shared(asset, path, action, shared_content.TAG, source_hash)
    write_map(ctx, old_map, new_map)
    ctx.texture_assets = dict((texture["file"], texture["asset"]) for texture in ctx.texture_list)
    ctx.texture_folder = folder
