import json

from .. import link_bundle, mesh_settings, placements_file, ue
from ..check_cache import settings_of
from ..registry import check


# Returns the paths of the meshes a bundle job has with no collision by design: the doors, windows and their leaves, which
# a box would close, the far version, the glass meshes and every mesh the assembly file says carries none (a decal, or a
# part of an asset whose other parts carry its shapes). The assembly file gives each mesh its role.
def moving_pieces(ctx):
    found = set()
    name = ctx.job.get("assembly_file")
    if not name or not link_bundle.bundle_job(ctx.job):
        return found
    try:
        with open(ctx.source(name), "r", encoding="utf-8") as handle:
            doc = json.load(handle)
    except (OSError, ValueError):
        return found
    for mesh in doc.get("meshes", []):
        if mesh.get("role") in ("opening", "far") or mesh.get("translucent") or mesh.get("collision") == "none":
            found.add(ctx.mesh_path(mesh["asset"]))
    # The far version of the whole building is a job mesh but not in the assembly.
    for _, asset in ctx.group_assets():
        if asset["asset"].endswith("_Far"):
            found.add(ctx.mesh_path(asset["asset"]))
    return found


# Checks every static mesh of the job but the Plynth-made parts, the kit pieces too, has simple collision from its
# UCX_ meshes, except the repeated doors, windows and railings, which have none, and that every mesh of the job
# answers traces with its simple collision, or with its own triangles when the quality target asks for detailed
# collision.
@check("collision", 30, inputs=lambda ctx: (ctx.all_mesh_paths(False), settings_of(ctx)))
def run(ctx):
    free = set(ctx.mesh_path(name) for name, kind in ctx.instance_meshes.items()
               if kind not in placements_file.COLLISION_KINDS)
    free |= moving_pieces(ctx)
    missing = []
    paths = [path for path in ctx.all_mesh_paths(False) if path not in free]
    for path in paths:
        mesh = ue.load(path)
        if mesh is None or ue.collision_count(mesh) <= 0:
            missing.append(path.rsplit("/", 1)[-1])
    if missing:
        return "fail", "%d of %d meshes have no collision: %s." % (len(missing), len(paths), ", ".join(missing[:10]))
    detailed = mesh_settings.quality(ctx)["collision"] == "detailed"
    complex_wrong = []
    for path in ctx.job_mesh_paths():
        mesh = ue.load(path)
        if mesh is not None and mesh_settings.trace_flag_right(ctx, mesh) is False:
            complex_wrong.append(path.rsplit("/", 1)[-1])
    if complex_wrong:
        if detailed:
            return "fail", "%d meshes do not answer traces with their own triangles: %s." % (
                len(complex_wrong), ", ".join(complex_wrong[:10]))
        return "fail", "%d meshes do not use their simple collision as complex collision: %s." % (
            len(complex_wrong), ", ".join(complex_wrong[:10]))
    if detailed:
        return "pass", "All %d meshes have simple collision, and traces hit their own triangles." % len(paths)
    return "pass", "All %d meshes have simple collision used as complex collision." % len(paths)
