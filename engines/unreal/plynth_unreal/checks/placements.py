from .. import ue
from ..registry import check
from ..steps.level import PLACEMENT_TAG, has_tag
from ..steps.placements import find_component


# Returns the package path of the static mesh a component shows, or None.
def component_mesh_path(component):
    mesh = ue.try_get(component, "static_mesh")
    return None if mesh is None else ue.package_path(mesh.get_path_name())


# Checks each repeated mesh has in the level as many copies as the placements file lists for it.
@check("placements", 65)
def run(ctx):
    if ctx.job.get("parts") is not None:
        return "pass", "The job has parts, so the slots are counted by the parts check."
    doc = ctx.instance_doc
    tag = ctx.job["level"]["tag"]
    ours = [actor for actor in ue.actors().get_all_level_actors() if has_tag(actor, tag)
            and has_tag(actor, PLACEMENT_TAG)]
    if not ctx.job["level"]["place_actors"]:
        return "pass", "The job did not ask for actors, so no copies were placed."
    if doc is None:
        if ours:
            return "fail", "%d instance actors are in the level, but the job lists no instances." % len(ours)
        return "pass", "The job lists no instances."
    found = {}
    for actor in ours:
        component = find_component(actor)
        if component is not None:
            path, count = component_mesh_path(component), int(component.get_instance_count())
        else:
            component = ue.try_get(actor, "static_mesh_component")
            path, count = (component_mesh_path(component) if component is not None else None), 1
        found[path] = found.get(path, 0) + count
    problems = []
    for mesh in doc["meshes"]:
        expected = len(mesh["placements"])
        actual = found.pop(ctx.mesh_path(mesh["mesh"]), 0)
        if actual != expected:
            problems.append("%s has %d copies instead of %d" % (mesh["mesh"], actual, expected))
    for path, count in found.items():
        problems.append("%s has %d copies the file does not list" % (path or "an actor with no mesh", count))
    if problems:
        return "fail", "%s." % "; ".join(problems[:10])
    total = sum(len(mesh["placements"]) for mesh in doc["meshes"])
    return "pass", "All %d copies of %d repeated meshes are in the level." % (total, len(doc["meshes"]))
