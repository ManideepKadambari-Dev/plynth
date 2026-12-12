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
    for piece in layout["pieces"]:
        path = kit_shared.piece_path(ctx.kit_folder, piece)
        asset = ue.load(path)
        if asset is not None:
            existing[path] = ue.get_tag(asset, ue.TAG_SOURCE)
    planned = kit_shared.plan_pieces(layout, ctx.kit_folder, existing)
    for piece, path, action in planned:
        if action == kit_shared.ACTION_CONFLICT:
            raise LinkError("import_failed", kit_shared.conflict_message(piece, path, existing[path]))
    missing = [(piece, path) for piece, path, action in planned if action == kit_shared.ACTION_IMPORT]
    if missing:
        import_missing(ctx, filename, kit_shared.mesh_names(layout), missing)
    created = set(path for _, path in missing)
    for piece, path, _ in planned:
        asset = ue.load(path)
        if asset is None:
            raise LinkError("import_failed", "The kit piece %s is not in Unreal after the import." % path)
        claim(ctx, asset, path, "created" if path in created else "unchanged", piece["hash"])
        ctx.mesh_assets[piece["mesh"]] = path
    keys = assembly.keys_by_asset(ctx)
    old_glass = []
    for piece, path, action in planned:
        asset = ue.load(path)
        shown = assembly.keys_on_slots(keys.get(piece["mesh"]), components.mesh_slot_names(asset))
        wanted = mesh_settings.wants_nanite(ctx, asset, False, shown)
        if action == kit_shared.ACTION_SKIP and "translucent" in mesh_settings.key_blends(ctx, shown):
            old_glass.append(path)
        mesh_settings.apply_nanite(ctx, asset, path, wanted)
    note_old_glass(ctx, old_glass)


# Notes the shared kit pieces this send found in Unreal that still show glass on a slot of their own. Since 0.5.6 a
# send puts the glass of every placed kit piece into the building's glass mesh, so such a piece was made by an older
# send: it draws without Nanite and its glass shows twice. A shared piece is never overwritten, so only deleting it
# lets the next send make it again.
def note_old_glass(ctx, paths):
    if not paths:
        return
    ctx.result.note("%d shared kit pieces in Unreal still hold their glass from a send before Plynth 0.5.6, so they "
                    "draw without Nanite and their glass shows twice, such as %s. Delete them and send again, and "
                    "Plynth makes them without their glass." % (len(paths), paths[0]))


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


# Records a shared kit piece. A piece this send made gets the fingerprint, the kit tag and the job; it is not tagged
# as one building's, so no building's cleanup ever looks at it.
def claim(ctx, asset, path, action, full_hash):
    ctx.expected.add(path)
    if action == "created":
        ue.set_tag(asset, ue.TAG_SOURCE, full_hash)
        ue.set_tag(asset, kit_shared.TAG_KIT, "1")
        ue.set_tag(asset, ue.TAG_JOB, ctx.job["job_id"])
    ctx.result.asset(path, ue.kind_of(asset), action)
