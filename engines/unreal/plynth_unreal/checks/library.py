from .. import ue
from ..registry import check
from ..steps.library_meshes import asset_folder


# Checks every library asset and texture the manifest lists is in the project, and that no texture is there twice
# by content.
@check("library", 45)
def run(ctx):
    if ctx.library is None:
        return "pass", "The job has no library."
    problems = []
    for item in ctx.library["assets"]:
        for mesh in item["meshes"]:
            if ue.load(asset_folder(ctx, item) + "/" + mesh["name"]) is None:
                problems.append("%s is missing" % mesh["name"])
    seen = {}
    for texture in ctx.texture_list:
        asset = ue.load(ctx.library_textures_folder + "/" + texture["asset"])
        if asset is None:
            problems.append("%s is missing" % texture["asset"])
    for path in ue.list_folder(ctx.library_textures_folder, False):
        asset = ue.load(path)
        content = ue.get_tag(asset, ue.TAG_SOURCE) if asset is not None else ""
        if content in seen and content:
            problems.append("%s and %s hold the same content" % (seen[content], path.rsplit("/", 1)[-1]))
        seen[content] = path.rsplit("/", 1)[-1]
    if problems:
        return "fail", "%d library problems: %s." % (len(problems), "; ".join(problems[:10]))
    return "pass", "The library has %d assets and every texture once by content." % len(ctx.library["assets"])
