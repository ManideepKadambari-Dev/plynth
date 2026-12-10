from .. import instance_state, ue
from ..registry import step


# Deletes this building's assets that the job no longer lists, the kit pieces an older version kept in the
# building's own Kit folder among them (the shared kit folder is never looked at), such as the textures and materials of an
# earlier send with Pack with materials, or the per group meshes after Grouped was turned off. Assets
# without this building's tag are left alone, and so is a material instance the user changed.
@step("cleanup", 110, "import_failed")
def run(ctx):
    for path in ue.list_folder(ctx.content_path):
        if path in ctx.expected or kept_for_parts(ctx, path):
            continue
        asset = ue.load(path)
        if asset is None or ue.get_tag(asset, ue.TAG_BUILDING) != ctx.building:
            continue
        if changed_by_user(ctx, asset):
            ue.warn("%s was changed after Plynth made it, so it is kept although the building no longer uses it"
                    % path)
            ctx.edited.append(path)
            ctx.result.asset(path, ue.kind_of(asset), "unchanged")
            continue
        kind = ue.kind_of(asset)
        del asset
        if ue.delete(path):
            ctx.result.asset(path, kind, "removed")
        else:
            ue.warn("could not delete %s, which this building no longer uses" % path)
    for folder in (ctx.old_kit_folder, ctx.textures_folder, ctx.materials_folder, ctx.openings_folder, ctx.blueprints_folder):
        try:
            ue.delete_folder_if_empty(folder)
        except Exception as error:
            ue.warn("could not remove the empty folder %s: %s" % (folder, error))


# Returns True for a material instance that carries Plynth's note of its values and no longer matches it.
def changed_by_user(ctx, asset):
    if ue.kind_of(asset) != "material_instance":
        return False
    if not ue.get_tag(asset, instance_state.TAG_VALUES):
        return False
    return instance_state.user_edited(ctx, asset)


# True for an asset of the parts that a shell send leaves alone: the moving pieces and their Blueprint, which only
# a parts send makes again.
def kept_for_parts(ctx, path):
    if ctx.send_parts():
        return False
    return path.startswith(ctx.openings_folder + "/") or path.startswith(ctx.blueprints_folder + "/")
