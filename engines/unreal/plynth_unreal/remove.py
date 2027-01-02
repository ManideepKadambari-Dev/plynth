import os
import shutil
import time

import unreal

from . import components, kit_shared, ue, usage
from .steps import interior_blueprint, packed_level, starter_level, upgrade

# The order assets are deleted in: Blueprints first, so nothing that is deleted later is still held by one.
KIND_ORDER = {"blueprint": 0, "material_instance": 1, "material": 2, "static_mesh": 3, "texture": 4, "file": 5}


# Takes the building out of the editor for a remove job: every placed copy of its Blueprint and every loose actor an
# older send left in the open level, in one undo step, and when the job asks for it the building's content folder
# and the shared kit pieces nothing else uses. Library assets are never touched, and nothing another level or asset
# still uses is deleted: those users are listed in the result. The level is left unsaved.
def run(ctx):
    started = time.monotonic()
    actor_class = upgrade.blueprint_class(ctx)
    path = blueprint_path(ctx)
    kit = kit_pieces_of(ctx)
    with upgrade.transaction("Plynth: remove %s" % ctx.building):
        copies = [actor for actor in ue.actors().get_all_level_actors()
                  if actor_class is not None and actor.get_class() == actor_class]
        for actor in copies:
            label = actor.get_actor_label()
            ue.actors().destroy_actor(actor)
            ctx.result.actor(label, path, "removed")
        for part in interior_blueprint.made_parts(ctx):
            for actor in interior_blueprint.interior_copies(ctx, part):
                label = actor.get_actor_label()
                ue.actors().destroy_actor(actor)
                ctx.result.actor(label, interior_blueprint.interior_path(ctx, part), "removed")
        for actor in packed_level.placed_copies(ctx):
            label = actor.get_actor_label()
            ue.actors().destroy_actor(actor)
            ctx.result.actor(label, packed_level.blueprint_path(ctx), "removed")
        for actor in upgrade.old_actors(ctx, actor_class):
            label = actor.get_actor_label()
            ue.actors().destroy_actor(actor)
            ctx.result.actor(label, "", "removed")
    removed_actors = len(ctx.result.actors)
    deleted = 0
    if wants_folder(ctx):
        deleted = remove_folder(ctx) + remove_kit(ctx, kit)
    ctx.result.removed = True
    ctx.result.note("%s: %d actors taken out of the open level and %d assets deleted in %.1f s. Save the level to keep "
                    "it that way." % (ctx.building, removed_actors, deleted, time.monotonic() - started))
    if ctx.result.used_elsewhere:
        ctx.result.note("Some assets of %s are kept because these still use them: %s." % (
            ctx.building, ", ".join(usage.short_level(item) for item in ctx.result.used_elsewhere)))


# Says whether the job asks to delete the building's content folder too.
def wants_folder(ctx):
    return bool((ctx.job.get("remove") or {}).get("folder"))


# Returns the package path of the building's Blueprint.
def blueprint_path(ctx):
    return ctx.content_path + "/BP_" + ctx.building


# Returns the shared kit pieces the Blueprints in the building's folder place, read from their components before they
# are deleted: the building's own, its inside, outside only and packed versions and any other there.
def kit_pieces_of(ctx):
    folder = (ctx.kit_folder or kit_shared.KIT_PATH) + "/"
    found = set()
    for path in blueprints_in(ctx):
        blueprint = ue.load(path)
        if blueprint is None:
            continue
        try:
            _, parts = components.read(blueprint)
        except Exception as error:
            ue.warn("could not read the components of %s to find its kit pieces: %s" % (blueprint.get_name(), error))
            continue
        for _, template in parts.values():
            mesh = ue.try_get(template, "static_mesh")
            if mesh is None:
                continue
            mesh_path = ue.package_path(mesh.get_path_name())
            if mesh_path.startswith(folder):
                found.add(mesh_path)
    return sorted(found)


# Returns the package paths of the Blueprints in the building's folder, the building's own first.
def blueprints_in(ctx):
    found = [blueprint_path(ctx)] if ue.exists(blueprint_path(ctx)) else []
    for path in ue.list_folder(ctx.content_path):
        if path in found:
            continue
        asset = ue.load(path)
        if asset is not None and ue.kind_of(asset) == "blueprint":
            found.append(path)
    return found


# Deletes the building's own assets in its content folder, and its data files beside Content when nothing is kept.
# Kept: the open level, assets that are not the building's, and what a level or asset outside the folder still
# uses, with everything in the folder that it needs. Returns how many assets were deleted.
def remove_folder(ctx):
    paths = ue.list_folder(ctx.content_path)
    level = usage.open_level()
    starter = starter_level.level_path(ctx)
    kept = set()
    kinds = {}
    for path in paths:
        if path == level:
            kept.add(path)
            ctx.result.note("The open level %s is inside the building's folder, so it is kept." % path)
            continue
        if path == starter:
            kinds[path] = "file"
        else:
            asset = ue.load(path)
            if asset is None:
                continue
            if ue.get_tag(asset, ue.TAG_BUILDING) != ctx.building:
                kept.add(path)
                ue.warn("%s is in the building's folder but was not made by Plynth for it, so it is kept" % path)
                continue
            kinds[path] = ue.kind_of(asset)
            del asset
        levels, others = usage.users_outside(path, [ctx.content_path])
        if levels or others:
            kept.add(path)
            for user in levels + others:
                ctx.result.used_in(user)
    kept = with_needs(kept, ctx.content_path)
    deleted = 0
    gone_now = ue.delete_all(sorted((path for path in kinds if path not in kept), key=lambda item: (KIND_ORDER.get(kinds[item], 9), item)))
    for path in sorted(kinds, key=lambda item: (KIND_ORDER.get(kinds[item], 9), item)):
        if path in kept:
            ctx.result.asset(path, kinds[path], "unchanged")
            continue
        if path in gone_now:
            ctx.result.asset(path, kinds[path], "removed")
            deleted += 1
        else:
            ue.warn("could not delete %s" % path)
            kept.add(path)
    remove_empty_folders(ctx.content_path, paths)
    if not kept:
        remove_data_files(ctx)
    return deleted


# Returns the kept assets with every asset in the folder they need, as the asset registry knows it, so a kept
# Blueprint keeps its meshes, materials and textures.
def with_needs(kept, folder):
    found = set(kept)
    waiting = list(kept)
    while waiting:
        path = waiting.pop()
        for need in dependencies(path):
            if need.startswith(folder + "/") and need not in found:
                found.add(need)
                waiting.append(need)
    return found


# Returns the packages an asset needs, from the asset registry.
def dependencies(path):
    try:
        registry = unreal.AssetRegistryHelpers.get_asset_registry()
        found = registry.get_dependencies(unreal.Name(path), unreal.AssetRegistryDependencyOptions())
        return [ue.package_path(str(item)) for item in found or []]
    except Exception as error:
        ue.warn("could not ask what %s needs: %s" % (path, error))
        return []


# Deletes the folders that held the given assets when no asset is left in them, deepest first, then the root.
def remove_empty_folders(root, paths):
    folders = set()
    for path in paths:
        folder = path.rsplit("/", 1)[0]
        while folder.startswith(root + "/"):
            folders.add(folder)
            folder = folder.rsplit("/", 1)[0]
    for folder in sorted(folders, key=lambda item: (-item.count("/"), item)) + [root]:
        try:
            ue.delete_folder_if_empty(folder)
        except Exception as error:
            ue.warn("could not remove the empty folder %s: %s" % (folder, error))


# Deletes the building's gameplay data and license files that sends copy beside Content, then their folders when empty.
def remove_data_files(ctx):
    relative = ctx.content_path[len("/Game/"):]
    root = ue.project_folder_on_disk() + "/" + relative
    folder = root + "/Data"
    if os.path.isdir(folder):
        for name in sorted(os.listdir(folder)):
            if os.path.isfile(folder + "/" + name):
                ctx.result.asset(relative + "/Data/" + name, "file", "removed")
        shutil.rmtree(folder, ignore_errors=True)
    for path in (root, os.path.dirname(root)):
        try:
            if os.path.isdir(path) and not os.listdir(path):
                os.rmdir(path)
        except OSError:
            pass


# Deletes each shared kit piece the building placed that nothing uses any more, now that its Blueprint is gone. A
# piece another building, level or asset uses is kept. Returns how many were deleted.
def remove_kit(ctx, pieces):
    deleted = 0
    for path in pieces:
        if not ue.exists(path):
            continue
        users = [user for user in usage.referencers(path) if user != path and not gone(ctx, user)]
        if users:
            ctx.result.asset(path, "static_mesh", "unchanged")
            continue
        if ue.delete(path):
            ctx.result.asset(path, "static_mesh", "removed")
            deleted += 1
        else:
            ue.warn("could not delete the kit piece %s" % path)
    for folder in sorted(set(path.rsplit("/", 1)[0] for path in pieces), key=lambda item: (-item.count("/"), item)):
        try:
            ue.delete_folder_if_empty(folder)
        except Exception as error:
            ue.warn("could not remove the empty folder %s: %s" % (folder, error))
    return deleted


# True for a package of the building's folder that this remove deleted, whose old use of a piece no longer counts.
def gone(ctx, package):
    return package.startswith(ctx.content_path + "/") and not ue.exists(package)
