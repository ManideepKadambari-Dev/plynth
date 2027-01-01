from .. import facts, link_bundle, mesh_settings, ue
from .. import openings_near as near
from ..errors import LinkError
from ..registry import step


# Takes each mesh entry of the job from the link bundle: the Plynth Link plugin builds every mesh into Meshes/, and a mesh
# it found unchanged is left as it is. The user's own slot materials are noted before a mesh is built again, so the slots
# step can put them back. Every mesh then gets Nanite, unless it has a translucent slot or the quality target or the link
# turns Nanite off, and simple collision used as complex collision, or the engine's default trace on its own triangles
# when the target asks for detailed collision.
@step("meshes", 30, "import_failed")
def run(ctx):
    counts = [0, 0]
    if ctx.job.get("instances") is not None:
        raise LinkError("bad_job", "This job sends repeated meshes from an FBX file, which Plynth no longer makes.")
    wanted = [asset["asset"] for mesh in ctx.job["meshes"] for asset in mesh["assets"]]
    if ctx.job.get("parts") is not None and ctx.send_parts():
        wanted += [asset["asset"] for mesh in ctx.job["parts"]["meshes"] for asset in mesh["assets"]]
    link_bundle.prepare(ctx, wanted)
    for mesh in ctx.job["meshes"]:
        names = [asset["asset"] for asset in mesh["assets"]]
        translucent = set(asset["asset"] for asset in mesh["assets"] if asset["translucent"])
        if not link_bundle.is_bundle_file(mesh["file"]):
            raise LinkError("bad_job", "The mesh file %s is not a link bundle. Plynth no longer sends FBX files." % mesh["file"])
        bring_in_bundled(ctx, names, translucent, counts)
    note_counts(ctx, "building", counts)


# Notes in the send report how many meshes were imported again and how many were skipped as unchanged (issue 285).
# counts is [imported, skipped].
def note_counts(ctx, what, counts):
    if counts[0] or counts[1]:
        ctx.result.note("Meshes of the %s: %d imported, %d skipped as unchanged." % (what, counts[0], counts[1]))


# Takes the meshes of a job entry from the link bundle. The plugin must have built or found each one; without it there is nothing to import, so the send stops and says so.
def bring_in_bundled(ctx, names, translucent, counts):
    missing = [name for name in names if link_bundle.mesh_state(ctx, name) is None]
    if missing:
        raise LinkError("import_failed", "The Plynth Link plugin did not build %d of the building's meshes (%s). The "
                        "editor's output log names the reason for each." % (len(missing), ", ".join(missing[:3])))
    claim_built(ctx, names, translucent, True, counts)


# Takes the meshes the Plynth Link plugin built or found unchanged: claims each asset, then sets Nanite and collision
# as for an imported mesh, which changes nothing when the plugin already built it that way.
def claim_built(ctx, names, translucent, flagged, counts):
    for name in names:
        path = ctx.mesh_path(name)
        built = link_bundle.mesh_state(ctx, name) == "built"
        if counts is not None:
            counts[0 if built else 1] += 1
        if not built and flagged and settled(ctx, path, name in translucent):
            ctx.keep(path, "static_mesh")
            ctx.mesh_assets[name] = path
            continue
        asset = ue.load(path)
        ctx.claim(asset, path, "updated" if built else "unchanged", link_bundle.mesh_hash(ctx, name) if built else None)
        mark_leaf_glass(ctx, asset, path)
        # A mesh the plugin found unchanged is set too, since the quality target or the link's Nanite switch may have changed.
        finish(ctx, asset, path, name in translucent, flagged)
        ctx.mesh_assets[name] = path


# True when what is known of an unchanged mesh says it has the Nanite, the collision and the pane marks this send wants,
# so it need not be loaded. Notes the Nanite choice as finish does.
def settled(ctx, path, translucent):
    book = facts.book()
    if not book.knows(path, "slots", "trace"):
        return False
    wanted = mesh_settings.slots_want_nanite(ctx, [slot[1] for slot in book.get(path, "slots")], translucent)
    name = path.rsplit("/", 1)[-1]
    marks = "1" if link_bundle.pane_marks(ctx, name) else "0"
    if (not mesh_settings.nanite_settled(book, path, wanted)
            or book.get(path, "trace") != mesh_settings.wanted_flag_name(ctx)
            or near.GLASS_MESH.search(name) and book.tag(path, near.LEAF_MARKS_TAG) != marks):
        return False
    ctx.nanite_wanted[path] = wanted
    return True


# Tags a building glass mesh with whether this send's bundle marks the leaves' panes in it (openings_near), so the tag an
# earlier version left on an unchanged mesh is put right too.
def mark_leaf_glass(ctx, asset, path):
    name = path.rsplit("/", 1)[-1]
    if asset is None or not near.GLASS_MESH.search(name):
        return
    wanted = "1" if link_bundle.pane_marks(ctx, name) else "0"
    if ue.get_tag(asset, near.LEAF_MARKS_TAG) != wanted:
        ue.set_tag(asset, near.LEAF_MARKS_TAG, wanted)
        ctx.touched(asset, path)


# Sets Nanite and the collision complexity of one mesh, and marks it updated when that changed it. A mesh whose
# translucent slots the job does not flag (flagged off) gets Nanite only when the materials file gives every slot's
# blend, so a glass slot is never drawn by Nanite.
def finish(ctx, asset, path, translucent, flagged=True):
    wanted = mesh_settings.wants_nanite(ctx, asset, translucent)
    if not flagged and asset is not None:
        wanted = wanted and mesh_settings.blends_known(ctx, asset)
    mesh_settings.apply_nanite(ctx, asset, path, wanted)
    if mesh_settings.set_trace_flag(ctx, asset):
        ctx.touched(asset, path)
