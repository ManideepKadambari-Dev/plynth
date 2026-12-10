import os

from .. import importing, mesh_settings, placements_file, ue, user_slots
from ..context import file_hash
from ..errors import LinkError
from ..registry import step


# Imports each mesh file of the job into Meshes/, a file with several meshes into one asset each, skipping a
# file that has not changed, then the file of repeated meshes. The user's own slot materials are noted before a
# mesh is imported again, so the slots step can put them back. Every mesh then gets Nanite, unless it has a
# translucent slot or the quality target turns Nanite off, and simple collision used as complex collision, or the
# engine's default trace on its own triangles when the target asks for detailed collision.
@step("meshes", 30, "import_failed")
def run(ctx):
    for mesh in ctx.job["meshes"]:
        names = [asset["asset"] for asset in mesh["assets"]]
        translucent = set(asset["asset"] for asset in mesh["assets"] if asset["translucent"])
        bring_in(ctx, mesh["file"], names, translucent)
    instances = ctx.job["instances"]
    if instances is not None:
        read_placements(ctx, instances["placements_file"])
        bring_in(ctx, instances["file"], list(ctx.instance_meshes), set())


# Reads the placements file and notes the kind of each instance mesh.
def read_placements(ctx, name):
    filename = ctx.source(name)
    if not os.path.isfile(filename):
        raise LinkError("import_failed", "The placements file %s is missing." % filename)
    ctx.instance_doc = placements_file.read(filename)
    ctx.instance_meshes = dict((mesh["mesh"], mesh["kind"]) for mesh in ctx.instance_doc["meshes"])


# Imports one FBX file holding the named meshes, unless every one of them is already what the file gives, or the
# job's changed section says none of them changed since the last send and all are there.
def bring_in(ctx, relative, names, translucent):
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
    for name, path in zip(names, paths):
        finish(ctx, ue.load(path), path, name in translucent)
        ctx.mesh_assets[name] = path


# Returns True when the materials file has the building's weathering, or the job sends the baked shape layer (issue
# 245), so the meshes keep their vertex colours.
def weathered(ctx):
    doc = getattr(ctx, "doc", None)
    looks = ctx.job.get("looks") or {}
    return (isinstance(doc, dict) and doc.get("weathering") is not None) or bool(looks.get("shape_wear"))


# Sets Nanite and the collision complexity of one mesh, and marks it updated when that changed it.
def finish(ctx, asset, path, translucent):
    changed = mesh_settings.set_nanite(asset, mesh_settings.wants_nanite(ctx, asset, translucent))
    changed = mesh_settings.set_trace_flag(ctx, asset) or changed
    if changed:
        ctx.touched(asset, path)
