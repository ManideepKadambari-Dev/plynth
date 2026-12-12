import os

from .. import importing, shared_content, texture_settings, ue
from ..context import file_hash
from ..errors import LinkError
from ..registry import step


# Returns the file names of the textures the job wants imported with mipmaps and streaming (issue 249).
def streaming_files(ctx):
    choices = ctx.job.get("export_choices") or {}
    return set(choices.get("streaming_textures") or [])


# Imports each texture of the materials file once by content into Shared/Textures (issue 268), with the compression
# and sRGB of its channel, as T_<name>_<start of its content hash>. A texture of the same picture and settings that
# any building brought in before is used as it is, so equal materials of two buildings bind the same textures. The
# texture list then names these assets. Shared textures are never deleted.
@step("textures", 50, "material_failed", applies=lambda ctx: ctx.pack and ctx.job["library"] is None)
def run(ctx):
    folder = shared_content.TEXTURES_FOLDER
    if ctx.texture_list:
        ue.make_folder(folder)
    streaming = streaming_files(ctx)
    for texture in ctx.texture_list:
        filename = ctx.source(texture["file"])
        streamed = os.path.basename(texture["file"]) in streaming
        if not os.path.isfile(filename):
            raise LinkError("material_failed", "The texture file %s is missing." % filename)
        decal = bool(texture.get("decal"))
        extra = (texture["channel"], texture["srgb"]) + (("streaming",) if streamed else ()) + (("decal",) if decal else ())
        source_hash = file_hash(filename, *extra)
        texture["asset"] = shared_content.texture_name(texture["asset"], source_hash)
        path = folder + "/" + texture["asset"]
        asset = ue.load(path)
        if ctx.unchanged(asset, source_hash):
            ctx.claim_shared(asset, path, "unchanged", shared_content.TAG)
            continue
        action = "created" if asset is None else "updated"
        asset = importing.import_texture(filename, folder, texture["asset"])
        texture_settings.apply(asset, texture["channel"], texture["srgb"])
        if decal:
            texture_settings.apply_decal(asset, texture["channel"])
        elif streamed:
            texture_settings.apply_streaming(asset)
        ctx.claim_shared(asset, path, action, shared_content.TAG, source_hash)
    ctx.texture_assets = dict((texture["file"], texture["asset"]) for texture in ctx.texture_list)
    ctx.texture_folder = folder
