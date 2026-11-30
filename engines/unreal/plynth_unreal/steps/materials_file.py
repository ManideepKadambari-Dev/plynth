import os

from .. import materials_file
from ..errors import LinkError
from ..registry import step


# Reads the materials file the job names and works out the texture list and the slot to material map from it.
@step("materials_file", 15, "bad_job", applies=lambda ctx: ctx.pack)
def run(ctx):
    path = ctx.source(ctx.job["materials_file"])
    if not os.path.isfile(path):
        raise LinkError("material_failed", "The materials file %s is missing." % path)
    ctx.doc = materials_file.read(path)
    ctx.texture_list = materials_file.texture_list(ctx.doc)
    ctx.texture_assets = dict((texture["file"], texture["asset"]) for texture in ctx.texture_list)
    ctx.slot_keys = dict((slot["slot"].lower(), slot["material"]) for slot in ctx.doc["slots"])
