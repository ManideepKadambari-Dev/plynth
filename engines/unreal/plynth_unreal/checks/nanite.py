from .. import mesh_settings, ue
from ..check_cache import settings_of
from ..registry import check


# Checks every mesh of the job without a translucent slot has Nanite on (off for all when the quality target
# turns it off) and none has more slots than Nanite takes.
@check("nanite", 35, inputs=lambda ctx: (ctx.job_mesh_paths(), [settings_of(ctx), [
    [asset["asset"], asset["translucent"]] for _, asset in ctx.group_assets()]]))
def run(ctx):
    flagged = set(ctx.mesh_path(asset["asset"]) for _, asset in ctx.group_assets() if asset["translucent"])
    problems = []
    unknown = 0
    paths = ctx.job_mesh_paths()
    for path in paths:
        name = path.rsplit("/", 1)[-1]
        mesh = ue.load(path)
        if mesh is None:
            problems.append("%s is missing" % name)
            continue
        if mesh_settings.slot_count(mesh) > mesh_settings.MAX_SLOTS:
            problems.append("%s has %d slots, more than %d" % (name, mesh_settings.slot_count(mesh),
                                                                mesh_settings.MAX_SLOTS))
        wanted = mesh_settings.wants_nanite(ctx, mesh, path in flagged)
        actual = mesh_settings.nanite_enabled(mesh)
        if actual is None:
            unknown += 1
        elif actual != wanted:
            problems.append("%s has Nanite %s" % (name, "on" if actual else "off"))
        elif actual and not mesh_settings.fallback_full(mesh_settings.nanite_settings(mesh)):
            problems.append("%s has a reduced Nanite fallback" % name)
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    if unknown:
        return "warning", "This engine does not say whether Nanite is on for %d of %d meshes." % (unknown, len(paths))
    if not mesh_settings.quality(ctx)["nanite"]:
        return "pass", "Nanite is off for all %d meshes, as the quality target asks." % len(paths)
    return "pass", "Nanite is on for every mesh without a translucent slot, among %d meshes." % len(paths)
