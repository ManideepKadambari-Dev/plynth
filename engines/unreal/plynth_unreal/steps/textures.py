import os

from .. import importing, texture_settings, ue
from ..context import file_hash
from ..errors import LinkError
from ..registry import step


# Returns the file names of the textures the job wants imported with mipmaps and streaming (issue 249).
def streaming_files(ctx):
    choices = ctx.job.get("export_choices") or {}
    return set(choices.get("streaming_textures") or [])


# Returns a texture's name in the job's changed section: its file inside Textures/.
def texture_key(relative):
    relative = relative.replace("\\", "/")
    return relative[len("Textures/"):] if relative.startswith("Textures/") else relative


# Imports each texture of the materials file into Textures/ with the compression and sRGB of its channel. A texture
# the job's changed section says is the same as at the last send is left as it is when it is there.
@step("textures", 50, "material_failed", applies=lambda ctx: ctx.pack and ctx.job["library"] is None)
def run(ctx):
    if ctx.texture_list:
        ue.make_folder(ctx.textures_folder)
    streaming = streaming_files(ctx)
    for texture in ctx.texture_list:
        filename = ctx.source(texture["file"])
        streamed = os.path.basename(texture["file"]) in streaming
        if not os.path.isfile(filename):
            raise LinkError("material_failed", "The texture file %s is missing." % filename)
        path = ctx.textures_folder + "/" + texture["asset"]
        decal = bool(texture.get("decal"))
        extra = (texture["channel"], texture["srgb"]) + (("streaming",) if streamed else ()) + (("decal",) if decal else ())
        asset = ue.load(path)
        if asset is not None and not ctx.changed("textures", texture_key(texture["file"])):
            ctx.claim(asset, path, "unchanged")
            continue
        source_hash = file_hash(filename, *extra)
        if ctx.unchanged(asset, source_hash):
            ctx.claim(asset, path, "unchanged")
            continue
        action = "created" if asset is None else "updated"
        asset = importing.import_texture(filename, ctx.textures_folder, texture["asset"])
        texture_settings.apply(asset, texture["channel"], texture["srgb"])
        if decal:
            texture_settings.apply_decal(asset, texture["channel"])
        elif streamed:
            texture_settings.apply_streaming(asset)
        ctx.claim(asset, path, action, source_hash)
