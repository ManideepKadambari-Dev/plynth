import os

from .. import link_bundle, mesh_settings, ue
from ..context import file_hash, value_hash
from ..lod_rules import lod_file, lod_screen_sizes
from ..registry import step

# The tag of the lod_reduction step on a mesh whose distance versions the engine made; this step leaves those alone.
REDUCED_TAG = "PlynthLods"
# The fingerprint of the version files a mesh's levels were imported from.
FILES_TAG = "PlynthLodFiles"
# The tag the Plynth Link plugin puts on a mesh it built, with the number of distance versions it made from the bundle.
LINK_LODS_TAG = "PlynthLinkLods"


# Brings in the distance versions of each mesh and sets when each one shows. The export writes each version as a
# file of its own beside the meshes (see-through meshes, and every mesh when the quality target turns Nanite
# off), and this step imports them as the levels of the mesh, at most the target's count. A mesh with Nanite on
# gets none, as Nanite does its own, and a mesh without version files is left as it is, or gets versions made by the
# engine in the lod_reduction step. The levels are imported again when the mesh itself was made or imported again this
# send, or the version files changed, so they never keep the shape of an earlier mesh.
# A job from the link bundle has no distance version files: the plugin made every level in its one build, so this
# step has nothing to do and opens no mesh.
@step("lods", 32, "import_failed", applies=lambda ctx: not link_bundle.bundle_job(ctx.job))
def run(ctx):
    tools = ue.mesh_tools()
    for _, asset_entry in ctx.group_assets():
        path = ctx.mesh_path(asset_entry["asset"])
        mesh = ue.load(path)
        if mesh is None or nanite_on(mesh) or link_levels(mesh):
            continue
        files = wanted_files(ctx, asset_entry["asset"])
        if not files and (tools.get_lod_count(mesh) < 2 or ue.get_tag(mesh, REDUCED_TAG)):
            continue
        stamp = files_stamp(files)
        renew = bool(files) and (ctx.result.asset_action(path) in ("created", "updated")
                                 or ue.get_tag(mesh, FILES_TAG) != stamp)
        changed = bring_in(tools, mesh, files, renew)
        if changed and files:
            ue.set_tag(mesh, FILES_TAG, stamp)
        changed = set_sizes(tools, mesh) or changed
        if changed:
            ctx.touched(mesh, path)


# Returns True when the Plynth Link plugin built the mesh with its own distance versions from the link bundle.
def link_levels(mesh):
    return ue.get_tag(mesh, LINK_LODS_TAG) not in ("", "0")


# Returns the version files of a mesh to bring in: those that exist, at most the quality target's count.
def wanted_files(ctx, asset):
    return version_files(ctx, asset)[:mesh_settings.quality(ctx)["lod_count"]]


# Returns the version files of a mesh that exist in the export folder, nearest first, up to the first gap.
def version_files(ctx, asset):
    found = []
    while True:
        filename = ctx.source(lod_file(asset, len(found) + 1))
        if not os.path.isfile(filename):
            return found
        found.append(filename)


# Returns True when the mesh has Nanite turned on.
def nanite_on(mesh):
    settings = ue.try_get(mesh, "nanite_settings", None)
    return bool(settings is not None and ue.try_get(settings, "enabled", False))


# Returns the fingerprint of a mesh's version files, in their order.
def files_stamp(files):
    return value_hash("lod-files", [file_hash(filename) for filename in files])


# Makes the mesh's levels match the files: nothing to do when the count is right and renew is off, else the old levels
# are removed and every file imported again. Returns True when something changed.
def bring_in(tools, mesh, files, renew=False):
    if tools.get_lod_count(mesh) == len(files) + 1 and not renew:
        return False
    if tools.get_lod_count(mesh) > 1:
        tools.remove_lods(mesh)
    for level, filename in enumerate(files, start=1):
        if tools.import_lod(mesh, level, filename) < 0:
            ue.warn("%s: the distance version %s could not be imported" % (mesh.get_name(), filename))
    return True


# Sets the screen sizes of one mesh's levels and turns off the engine's own sizing. Returns True when they
# changed.
def set_sizes(tools, mesh):
    count = tools.get_lod_count(mesh)
    if count < 2:
        return False
    wanted = [round(size, 4) for size in lod_screen_sizes(count)]
    reader = getattr(tools, "get_lod_screen_sizes", None)
    current = [round(float(size), 4) for size in reader(mesh)] if reader else []
    # Unreal Engine 5.9 has no auto_compute_lod_screen_size property; without it only the sizes say whether to change.
    if current == wanted and not ue.try_get(mesh, "auto_compute_lod_screen_size", False):
        return False
    ue.try_set(mesh, "auto_compute_lod_screen_size", False)
    if not tools.set_lod_screen_sizes(mesh, wanted):
        ue.warn("%s: the screen sizes of its %d levels could not be set" % (mesh.get_name(), count))
    return True
