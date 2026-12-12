import os

from .. import assembly, components, importing, kit_shared, mesh_settings, ue
from ..errors import LinkError
from ..registry import step


# Puts the building's kit pieces in the shared kit folder, which every building of the project uses. A piece that is
# already there with the same fingerprint is left alone, a piece that is missing is imported, and a piece that is there
# with another fingerprint stops the send, because a shared piece is never overwritten. Nothing is ever deleted
# here: a piece another building uses stays whatever this building holds. Every piece then gets Nanite, unless the
# link or the quality target turns it off or a component of this building shows a translucent material on a slot the
# piece has.
@step("kit", 40, "import_failed", applies=lambda ctx: ctx.job["kit"] is not None and "file" in ctx.job["kit"])
def run(ctx):
    layout = ctx.read_kit_layout()
    filename = ctx.source(ctx.job["kit"]["file"])
    if not os.path.isfile(filename):
        raise LinkError("import_failed", "The kit file %s is missing." % filename)
    if not layout["pieces"]:
        return
    existing = {}
    versions = {}
    for piece in layout["pieces"]:
        path = kit_shared.piece_path(ctx.kit_folder, piece)
        asset = ue.load(path)
        if asset is not None:
            existing[path] = ue.get_tag(asset, ue.TAG_SOURCE)
            versions[path] = ue.get_tag(asset, kit_shared.TAG_CONTENT)
    keys = assembly.keys_by_asset(ctx)
    placed = set(keys)
    planned = kit_shared.plan_pieces(layout, ctx.kit_folder, existing, versions, placed)
    for piece, path, action in planned:
        if action == kit_shared.ACTION_CONFLICT:
            raise LinkError("import_failed", kit_shared.conflict_message(piece, path, existing[path]))
    missing = [(piece, path) for piece, path, action in planned if action == kit_shared.ACTION_IMPORT]
    if missing:
        import_missing(ctx, filename, kit_shared.mesh_names(layout), missing)
    upgraded = upgrade_in_place(ctx, filename, planned)
    created = set(path for _, path in missing)
    for piece, path, _ in planned:
        asset = ue.load(path)
        if asset is None:
            raise LinkError("import_failed", "The kit piece %s is not in Unreal after the import." % path)
        action = "created" if path in created else "updated" if path in upgraded else "unchanged"
        claim(ctx, asset, path, action, piece["hash"], piece["mesh"] in placed)
        ctx.mesh_assets[piece["mesh"]] = path
    for piece, path, action in planned:
        asset = ue.load(path)
        shown = assembly.keys_on_slots(keys.get(piece["mesh"]), components.mesh_slot_names(asset))
        # Glass any building shows on the piece is kept as a tag, so a building without it does not turn Nanite back on.
        if "translucent" in mesh_settings.key_blends(ctx, shown) and not ue.get_tag(asset, kit_shared.TAG_TRANSLUCENT):
            ue.set_tag(asset, kit_shared.TAG_TRANSLUCENT, "1")
            ctx.touched(asset, path)
        wanted = mesh_settings.wants_nanite(ctx, asset, False, shown) and not ue.get_tag(asset, kit_shared.TAG_TRANSLUCENT)
        mesh_settings.apply_nanite(ctx, asset, path, wanted)


# Makes again, in place, the shared pieces an older send made with the doors, windows and glass the building now sends
# itself (kit_shared.ACTION_UPGRADE). The kit file is imported into each such piece's own folder over the same asset
# paths, so every Blueprint that shows the piece keeps it. The other pieces of this layout already in that folder have
# their fingerprint, so they come back as they were and are recorded again with their tags; pieces the folder did not
# have are taken away again. Returns the package paths imported over, and notes how many pieces were made again.
def upgrade_in_place(ctx, filename, planned):
    made = set()
    folders = kit_shared.upgrades_by_folder(planned)
    for folder, names in folders:
        importing.import_fbx(filename, folder, None, names)
        made.update(path for _, path, action in planned if path.rsplit("/", 1)[0] == folder
                    and action in (kit_shared.ACTION_UPGRADE, kit_shared.ACTION_SKIP))
    count = sum(len(names) for _, names in folders)
    if count:
        ctx.result.note("%d shared kit pieces an older send made with their doors, windows or glass were made again in "
                        "place without them, as the building sends those itself; every building that shows them keeps "
                        "them." % count)
    return made


# Imports the whole kit file into a staging folder inside the kit folder, moves the pieces that were missing to their
# own place, and clears the staging folder, so a piece that was already there is never touched.
def import_missing(ctx, filename, names, missing):
    staging = kit_shared.staging_folder(ctx.kit_folder)
    clear_folder(staging)
    try:
        importing.import_fbx(filename, staging, None, names)
        for piece, path in missing:
            folder = path.rsplit("/", 1)[0]
            ue.make_folder(folder)
            if not ue.rename(staging + "/" + piece["mesh"], path):
                raise LinkError("import_failed", "Unreal Engine could not move the kit piece %s to %s." % (
                    piece["mesh"], path))
    finally:
        clear_folder(staging)


# Deletes what is left in a staging folder, and the folder.
def clear_folder(folder):
    for path in ue.list_folder(folder):
        if not ue.delete(path):
            ue.warn("could not delete %s, which an earlier kit import left" % path)
    ue.delete_folder_if_empty(folder)


# Records a shared kit piece. A piece this send made, or made again, gets the fingerprint, the kit tag and the job, and
# the content version when the building places it; it is not tagged as one building's, so no building's cleanup ever
# looks at it.
def claim(ctx, asset, path, action, full_hash, placed=False):
    ctx.expected.add(path)
    if action in ("created", "updated"):
        ue.set_tag(asset, ue.TAG_SOURCE, full_hash)
        ue.set_tag(asset, kit_shared.TAG_KIT, "1")
        ue.set_tag(asset, ue.TAG_JOB, ctx.job["job_id"])
        if placed:
            ue.set_tag(asset, kit_shared.TAG_CONTENT, kit_shared.CONTENT_VERSION)
    ctx.result.asset(path, ue.kind_of(asset), action)
