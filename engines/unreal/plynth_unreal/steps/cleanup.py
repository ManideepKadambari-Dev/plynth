from .. import instance_state, live_meshes, live_paint, ue, usage
from ..registry import step


# Deletes this building's assets that the job no longer lists, the kit pieces an older version kept in the
# building's own Kit folder among them (the shared kit folder is never looked at), such as the textures and materials of an
# earlier send with Pack with materials, or the per group meshes after Grouped was turned off. Assets
# without this building's tag are left alone, and so is a material instance the user changed. An asset that a level
# which is not open still uses, such as a mesh of the loose actors an older send left there, or that an asset outside
# the building's folder uses, is kept too, and those levels are listed in the result.
@step("cleanup", 110, "import_failed")
def run(ctx):
    unused = {}
    for path in ue.list_folder(ctx.content_path):
        if path in ctx.expected or kept_for_parts(ctx, path):
            continue
        asset = ue.load(path)
        if asset is None or ue.get_tag(asset, ue.TAG_BUILDING) != ctx.building:
            continue
        if live_in_part(ctx, path, asset):
            continue
        if changed_by_user(ctx, asset):
            ue.warn("%s was changed after Plynth made it, so it is kept although the building no longer uses it"
                    % path)
            ctx.edited.append(path)
            ctx.result.asset(path, ue.kind_of(asset), "unchanged")
            continue
        if used_elsewhere(ctx, path):
            ctx.result.asset(path, ue.kind_of(asset), "unchanged")
            continue
        unused[path] = ue.kind_of(asset)
    asset = None
    gone = ue.delete_all(sorted(unused))
    for path, kind in sorted(unused.items()):
        if path in gone:
            ctx.result.asset(path, kind, "removed")
        else:
            ue.warn("could not delete %s, which this building no longer uses" % path)
    if ctx.result.old_actors_elsewhere:
        ctx.result.note("Some assets of %s are kept because levels that are not open still use them: %s. Open each one "
                        "and send again to replace its older actors." % (ctx.building, ", ".join(
                            usage.short_level(level) for level in sorted(ctx.result.old_actors_elsewhere))))
    for folder in (ctx.old_kit_folder, ctx.textures_folder, ctx.materials_folder, ctx.openings_folder, ctx.blueprints_folder):
        try:
            ue.delete_folder_if_empty(folder)
        except Exception as error:
            ue.warn("could not remove the empty folder %s: %s" % (folder, error))


# Returns True when a level that is not open or an asset outside the building's folder still uses the asset, and
# notes the levels in the result so the user can open them and send again.
def used_elsewhere(ctx, path):
    levels, others = usage.users_outside(path, [ctx.content_path])
    for level in levels:
        ctx.result.old_actors_in(level)
    if not levels and not others:
        return False
    ue.warn("%s is kept although the building no longer uses it, because %s still use it"
            % (path, ", ".join(levels + others)))
    return True


# Returns True for a material instance that carries Plynth's note of its values and no longer matches it.
def changed_by_user(ctx, asset):
    if ue.kind_of(asset) != "material_instance":
        return False
    if not ue.get_tag(asset, instance_state.TAG_VALUES):
        return False
    return instance_state.user_edited(ctx, asset)


# True for a mesh or material a live change made, when only a part of the building is sent: the parts left alone may
# still show it. The next send of the whole building deletes it.
def live_in_part(ctx, path, asset):
    if all(ctx.sends(group) for group in ("shell", "openings", "props")):
        return False
    return path.endswith(live_paint.SUFFIX) or bool(ue.get_tag(asset, live_meshes.TAG_DONE))


# True for an asset of the parts that a shell send leaves alone: the moving pieces and their Blueprint, which only
# a parts send makes again.
def kept_for_parts(ctx, path):
    if ctx.send_parts():
        return False
    return path.startswith(ctx.openings_folder + "/") or path.startswith(ctx.blueprints_folder + "/")
