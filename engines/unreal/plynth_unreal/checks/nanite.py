from .. import mesh_settings, ue
from ..check_cache import settings_of
from ..registry import check


# Returns the meshes the check looks at, each with the Nanite choice a step noted for it or None: the job's meshes,
# then every other mesh a step noted (parts, kit pieces, moving pieces, the far version).
def planned(ctx):
    found = dict((path, ctx.nanite_wanted.get(path)) for path in ctx.job_mesh_paths())
    for path, wanted in sorted(ctx.nanite_wanted.items()):
        found.setdefault(path, wanted)
    return found


# Checks every opaque or masked mesh of the send has Nanite on with a full detail fallback (off for all when the
# quality target or the link turns it off), every translucent one has it off, and none has more slots than Nanite
# takes. Says how many meshes use Nanite.
@check("nanite", 35, inputs=lambda ctx: (sorted(planned(ctx)), [settings_of(ctx), sorted(ctx.nanite_wanted.items()), [
    [asset["asset"], asset["translucent"]] for _, asset in ctx.group_assets()]]))
def run(ctx):
    flagged = set(ctx.mesh_path(asset["asset"]) for _, asset in ctx.group_assets() if asset["translucent"])
    found = planned(ctx)
    problems = []
    unknown = 0
    on = 0
    for path, noted in found.items():
        name = path.rsplit("/", 1)[-1]
        mesh = ue.load(path)
        if mesh is None:
            problems.append("%s is missing" % name)
            continue
        if mesh_settings.slot_count(mesh) > mesh_settings.MAX_SLOTS:
            problems.append("%s has %d slots, more than %d" % (name, mesh_settings.slot_count(mesh),
                                                                mesh_settings.MAX_SLOTS))
        wanted = noted if noted is not None else mesh_settings.wants_nanite(ctx, mesh, path in flagged)
        actual = mesh_settings.nanite_enabled(mesh)
        if actual is None:
            unknown += 1
            continue
        if actual != wanted:
            problems.append("%s has Nanite %s" % (name, "on" if actual else "off"))
        elif actual and not mesh_settings.fallback_full(mesh_settings.nanite_settings(mesh)):
            problems.append("%s has a reduced Nanite fallback" % name)
        on += 1 if actual else 0
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    if unknown:
        return "warning", "This engine does not say whether Nanite is on for %d of %d meshes." % (unknown, len(found))
    if not mesh_settings.quality(ctx)["nanite"]:
        why = "the link" if ctx.job.get("nanite") is False else "the quality target"
        return "pass", "Nanite is off for all %d meshes, as %s asks." % (len(found), why)
    return "pass", "Nanite is on for %d of %d meshes; the other %d have a see-through slot." % (
        on, len(found), len(found) - on)
