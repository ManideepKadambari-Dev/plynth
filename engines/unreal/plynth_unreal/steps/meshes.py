import os

from .. import importing, link_bundle, mesh_settings, placements_file, ue, user_slots
from .. import openings_near as near
from ..context import file_hash
from ..errors import LinkError
from ..registry import step


# Imports each mesh file of the job into Meshes/, a file with several meshes into one asset each, skipping a
# file that has not changed, then the file of repeated meshes. The user's own slot materials are noted before a
# mesh is imported again, so the slots step can put them back. Every mesh then gets Nanite, unless it has a
# translucent slot or the quality target or the link turns Nanite off, and simple collision used as complex collision, or the
# engine's default trace on its own triangles when the target asks for detailed collision. The job flags no repeated
# mesh as translucent, so one gets Nanite only when the materials file gives the blend of each of its slots.
@step("meshes", 30, "import_failed")
def run(ctx):
    counts = [0, 0]
    instances = ctx.job["instances"]
    if instances is not None:
        read_placements(ctx, instances["placements_file"])
    wanted = [asset["asset"] for mesh in ctx.job["meshes"] for asset in mesh["assets"]] + list(ctx.instance_meshes)
    if ctx.job.get("parts") is not None and ctx.send_parts():
        wanted += [asset["asset"] for mesh in ctx.job["parts"]["meshes"] for asset in mesh["assets"]]
    link_bundle.prepare(ctx, wanted)
    for mesh in ctx.job["meshes"]:
        names = [asset["asset"] for asset in mesh["assets"]]
        translucent = set(asset["asset"] for asset in mesh["assets"] if asset["translucent"])
        if link_bundle.is_bundle_file(mesh["file"]):
            bring_in_bundled(ctx, names, translucent, counts)
        else:
            bring_in(ctx, mesh["file"], names, translucent, counts=counts)
    if instances is not None:
        bring_in(ctx, instances["file"], list(ctx.instance_meshes), set(), flagged=False, counts=counts)
    note_counts(ctx, "building", counts)


# Notes in the send report how many meshes were imported again and how many were skipped as unchanged (issue 285).
# counts is [imported, skipped].
def note_counts(ctx, what, counts):
    if counts[0] or counts[1]:
        ctx.result.note("Meshes of the %s: %d imported, %d skipped as unchanged." % (what, counts[0], counts[1]))


# Reads the placements file and notes the kind of each instance mesh.
def read_placements(ctx, name):
    filename = ctx.source(name)
    if not os.path.isfile(filename):
        raise LinkError("import_failed", "The placements file %s is missing." % filename)
    ctx.instance_doc = placements_file.read(filename)
    ctx.instance_meshes = dict((mesh["mesh"], mesh["kind"]) for mesh in ctx.instance_doc["meshes"])


# Takes the meshes of a job entry that has no FBX file because they come from the link bundle (a native export). The
# plugin must have built or found each one; without it there is nothing to import, so the send stops and says so.
def bring_in_bundled(ctx, names, translucent, counts):
    missing = [name for name in names if link_bundle.mesh_state(ctx, name) is None]
    if missing:
        raise LinkError("import_failed", "The Plynth Link plugin did not build %d of the building's meshes (%s). A native "
                        "send needs the plugin loaded in the editor: close and open Unreal Engine once after the plugin "
                        "was put into the project, then send again." % (len(missing), ", ".join(missing[:3])))
    claim_built(ctx, names, translucent, True, counts)


# Imports one FBX file holding the named meshes, unless every one of them is already what the file gives, or the
# job's changed section says none of them changed since the last send and all are there. flagged off says the job does
# not flag the file's translucent meshes. counts, when given, is [imported, skipped] and gets this file's meshes added.
def bring_in(ctx, relative, names, translucent, flagged=True, counts=None):
    if all(link_bundle.mesh_state(ctx, name) is not None for name in names):
        claim_built(ctx, names, translucent, flagged, counts)
        return
    filename = ctx.source(relative)
    if not os.path.isfile(filename):
        raise LinkError("import_failed", "The mesh file %s is missing." % filename)
    paths = [ctx.mesh_path(name) for name in names]
    source_hash = None if not any(ctx.changed("meshes", name) for name in names) else file_hash(filename, "mesh", names)
    before = [ue.load(path) for path in paths]
    if not any(ctx.changed("meshes", name) for name in names) and all(asset is not None for asset in before) \
            and not any(path in ctx.force_meshes for path in paths):
        source_hash = None
        same = True
    else:
        same = all(ctx.unchanged(asset, source_hash) and path not in ctx.force_meshes
                   for asset, path in zip(before, paths))
    if counts is not None:
        counts[1 if same else 0] += len(names)
    if same:
        for asset, path in zip(before, paths):
            ctx.claim(asset, path, "unchanged")
    else:
        source_hash = source_hash or file_hash(filename, "mesh", names)
        for path in paths:
            user_slots.remember(ctx, path)
        extra = {"vertex_colours": True} if weathered(ctx) else {}
        importing.import_fbx(filename, ctx.meshes_folder, names[0] if len(names) == 1 else None, names, **extra)
        for asset, path in zip(before, paths):
            ctx.claim(ue.load(path), path, "created" if asset is None else "updated", source_hash)
            mark_leaf_glass(ctx, ue.load(path), path)
    for name, path in zip(names, paths):
        finish(ctx, ue.load(path), path, name in translucent, flagged)
        ctx.mesh_assets[name] = path


# Takes the meshes the Plynth Link plugin built or found unchanged: claims each asset, then sets Nanite and collision
# as for an imported mesh, which changes nothing when the plugin already built it that way.
def claim_built(ctx, names, translucent, flagged, counts):
    for name in names:
        path = ctx.mesh_path(name)
        built = link_bundle.mesh_state(ctx, name) == "built"
        asset = ue.load(path)
        if counts is not None:
            counts[0 if built else 1] += 1
        ctx.claim(asset, path, "updated" if built else "unchanged", link_bundle.mesh_hash(ctx, name) if built else None)
        if built:
            mark_leaf_glass(ctx, asset, path)
        # A mesh the plugin found unchanged keeps the Nanite and collision settings an earlier send gave it.
        if built or not link_bundle.bundle_job(ctx.job):
            finish(ctx, asset, path, name in translucent, flagged)
        else:
            ctx.nanite_wanted[path] = bool(mesh_settings.wants_nanite(ctx, asset, name in translucent))
        ctx.mesh_assets[name] = path


# Tags a building glass mesh just imported with whether its export marks the leaves' panes in it (openings_near).
def mark_leaf_glass(ctx, asset, path):
    if asset is None or not near.GLASS_MESH.search(path.rsplit("/", 1)[-1]):
        return
    ue.set_tag(asset, near.LEAF_MARKS_TAG, "1" if near.job_marks(ctx.job) else "0")


# Returns True when the materials file has the building's weathering, or the job sends the baked shape layer (issue
# 245), so the meshes keep their vertex colours.
def weathered(ctx):
    doc = getattr(ctx, "doc", None)
    looks = ctx.job.get("looks") or {}
    return (isinstance(doc, dict) and doc.get("weathering") is not None) or bool(looks.get("shape_wear"))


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
