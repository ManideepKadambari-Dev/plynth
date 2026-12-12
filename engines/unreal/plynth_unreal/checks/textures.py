from .. import texture_settings, ue
from ..check_cache import settings_of
from ..registry import check


# Checks every texture of the materials file exists with its channel's compression and sRGB, and that a send
# without Pack with materials left no texture asset in the building folder. The far version keeps its own picture, glow
# picture and material in every send, because it has no materials file to take them from, so those are not counted.
@check("textures", 40, inputs=lambda ctx: None if not ctx.pack else (
    [ctx.texture_folder + "/" + texture["asset"] for texture in ctx.texture_list],
    [settings_of(ctx), ctx.texture_list]))
def run(ctx):
    if not ctx.pack:
        owned = getattr(ctx, "far_owned", set())
        left = [path for path in ue.list_folder(ctx.content_path)
                if path not in owned and texture_settings.is_texture(ue.load(path))]
        if left:
            return "fail", "Pack with materials is off, but %d textures are still there: %s." % (
                len(left), ", ".join(path.rsplit("/", 1)[-1] for path in left[:10]))
        return "pass", "Pack with materials is off and the building has no texture assets."
    problems = []
    for texture in ctx.texture_list:
        asset = ue.load(ctx.texture_folder + "/" + texture["asset"])
        if not texture_settings.is_texture(asset):
            problems.append("%s is missing" % texture["asset"])
            continue
        problem = texture_settings.problem(asset, texture["channel"], texture["srgb"])
        if not problem and texture.get("decal"):
            problem = texture_settings.decal_problem(asset)
        if problem:
            problems.append("%s %s" % (texture["asset"], problem))
    if problems:
        return "fail", "%d textures are wrong: %s." % (len(problems), "; ".join(problems[:10]))
    return "pass", "All %d textures are there with the right compression and sRGB." % len(ctx.texture_list)
