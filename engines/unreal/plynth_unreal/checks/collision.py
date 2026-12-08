from .. import mesh_settings, placements_file, ue
from ..check_cache import settings_of
from ..registry import check


# Checks every static mesh of the job but the Plynth-made parts, the kit pieces too, has simple collision from its
# UCX_ meshes, except the repeated doors, windows and railings, which have none, and that every mesh of the job
# answers traces with its simple collision, or with its own triangles when the quality target asks for detailed
# collision.
@check("collision", 30, inputs=lambda ctx: (ctx.all_mesh_paths(False), settings_of(ctx)))
def run(ctx):
    free = set(ctx.mesh_path(name) for name, kind in ctx.instance_meshes.items()
               if kind not in placements_file.COLLISION_KINDS)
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
