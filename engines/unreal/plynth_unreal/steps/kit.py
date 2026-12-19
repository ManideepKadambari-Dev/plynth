import os

from .. import assembly, components, importing, kit_shared, link_bundle, mesh_settings, ue
from ..errors import LinkError
from ..registry import step


# Puts the building's kit pieces in the shared kit folder, which every building of the project uses. A piece that is
# already there with the same fingerprint is left alone, a piece that is missing is imported, and a piece that is there
# with another fingerprint stops the send, because a shared piece is never overwritten. Pieces are made under a name
# with the content version (kit_shared.CONTENT_SUFFIX), so a piece an older send made, with its doors, windows and
# glass, stays for the buildings that still use it and is never changed under them. Nothing is ever deleted here: a
# piece another building uses stays whatever this building holds, and "link unreal clean" removes the older pieces
# once no building uses them. Every piece then gets Nanite, unless the
# link or the quality target turns it off or a component of this building shows a translucent material on a slot the
# piece has. A native send (the job's kit says bundle) has no kit file: each piece is a mesh of the link bundle, which the
# Plynth Link plugin builds, and only the pieces that are missing are built.
@step("kit", 40, "import_failed", applies=lambda ctx: ctx.job["kit"] is not None and ("file" in ctx.job["kit"] or ctx.job["kit"].get("bundle") is True))
def run(ctx):
    layout = ctx.read_kit_layout()
    bundled = ctx.job["kit"].get("bundle") is True
    filename = None if bundled else ctx.source(ctx.job["kit"]["file"])
    if not bundled and not os.path.isfile(filename):
        raise LinkError("import_failed", "The kit file %s is missing." % filename)
    if not layout["pieces"]:
        return
    existing = {}
    for piece in layout["pieces"]:
        path = kit_shared.piece_path(ctx.kit_folder, piece)
        asset = ue.load(path)
        if asset is not None:
            existing[path] = ue.get_tag(asset, ue.TAG_SOURCE)
    keys = assembly.keys_by_asset(ctx)
    placed = set(keys)
    planned = kit_shared.plan_pieces(layout, ctx.kit_folder, existing)
    for piece, path, action in planned:
        if action == kit_shared.ACTION_CONFLICT:
            raise LinkError("import_failed", kit_shared.conflict_message(piece, path, existing[path]))
    missing = [(piece, path) for piece, path, action in planned if action == kit_shared.ACTION_IMPORT]
    if missing and bundled:
        build_missing(ctx, missing)
    elif missing:
        import_missing(ctx, filename, kit_shared.mesh_names(layout), missing)
    created = set(path for _, path in missing)
    for piece, path, _ in planned:
        asset = ue.load(path)
        if asset is None:
            raise LinkError("import_failed", "The kit piece %s is not in Unreal after the import." % path)
        claim(ctx, asset, path, "created" if path in created else "unchanged", piece["hash"])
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


# Has the plugin build the missing pieces from the link bundle and moves each from where the plugin made it, in this
# building's folder, to its place in the shared kit folder.
def build_missing(ctx, missing):
    path = link_bundle.bundle_path(ctx)
    if path is None or not link_bundle.plugin_ready():
        raise LinkError("import_failed", "The kit pieces are meshes of the link bundle, so the Plynth Link plugin must be loaded in the editor to make them.")
    bundle = link_bundle.read_json(path)
    if bundle is None or bundle.get("format") != link_bundle.BUNDLE_FORMAT or bundle.get("version") != link_bundle.PROTOCOL_VERSION:
        raise LinkError("import_failed", "The link bundle %s is not a version %d bundle." % (path, link_bundle.PROTOCOL_VERSION))
    entries = {}
    for mesh in bundle.get("meshes", []):
        if "library" not in mesh:
            entries[mesh.get("asset")] = mesh
    for piece, _ in missing:
        if piece["mesh"] not in entries:
            raise LinkError("import_failed", "The link bundle has no mesh for the kit piece %s." % piece["mesh"])
    import unreal
    result_path = link_bundle.bundle_result_path(
        unreal.PlynthLinkLibrary.run_bundle(path, [entries[piece["mesh"]]["id"] for piece, _ in missing], False)) or \
        link_bundle.result_path_of(path)
    result = link_bundle.read_json(result_path)
    if result is None or result.get("format") != link_bundle.RESULT_FORMAT:
        raise LinkError("import_failed", "The Plynth Link plugin wrote no result for the kit pieces.")
    for item in result.get("meshes", []):
        if item.get("state") == "failed":
            raise LinkError("import_failed", "The Plynth Link plugin could not build the kit piece %s: %s" % (
                item.get("id"), item.get("message", "no reason given")))
    for step_result in result.get("steps", []):
        ctx.result.step("link_" + step_result["step"], int(step_result["ms"]))
    roots = [ctx.content_path, str((bundle.get("settings") or {}).get("content_root", "")).rstrip("/")]
    for piece, target in missing:
        entry = entries[piece["mesh"]]
        folder = str(entry.get("folder", "")).strip("/")
        built = next((root + "/" + folder + "/" + entry["asset"] for root in roots
                      if root and ue.load(root + "/" + folder + "/" + entry["asset"]) is not None), None)
        if built is None:
            raise LinkError("import_failed", "The kit piece %s was not built from the link bundle." % piece["mesh"])
        ue.make_folder(target.rsplit("/", 1)[0])
        if not ue.rename(built, target):
            raise LinkError("import_failed", "Unreal Engine could not move the kit piece %s to %s." % (piece["mesh"], target))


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


# Records a shared kit piece. A piece this send made gets the fingerprint, the kit tag, the job and the content version;
# it is not tagged as one building's, so no building's cleanup ever looks at it.
def claim(ctx, asset, path, action, full_hash):
    ctx.expected.add(path)
    if action == "created":
        ue.set_tag(asset, ue.TAG_SOURCE, full_hash)
        ue.set_tag(asset, kit_shared.TAG_KIT, "1")
        ue.set_tag(asset, ue.TAG_JOB, ctx.job["job_id"])
        ue.set_tag(asset, kit_shared.TAG_CONTENT, kit_shared.CONTENT_VERSION)
    ctx.result.asset(path, ue.kind_of(asset), action)
