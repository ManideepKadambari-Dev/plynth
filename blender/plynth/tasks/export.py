import time

from .. import exporting as exporting_package
from .. import registry
from ..exporting import part_slots, profiles as profiles_package, reuse_rules, sheets, split_meshes
from ..exporting.groups import is_standalone
from ..jobs import WorkerError, progress
from ..registry import EXPORT_PROFILES, TASKS


# Checks the params of the job. A missing or wrong field, or a profile no module registered, is a bad_job.
def check_params(params):
    profile_id = params.get("profile")
    if not isinstance(profile_id, str) or EXPORT_PROFILES.get(profile_id) is None:
        raise WorkerError("bad_job", "The job has no known export profile (%s)." % profile_id)
    for key in ("blend_file", "output_folder", "textures_folder"):
        if not isinstance(params.get(key), str) or not params[key]:
            raise WorkerError("bad_job", "The job has no %s." % key)
    for key in ("groups", "materials"):
        if not isinstance(params.get(key), list):
            raise WorkerError("bad_job", "The job has no %s list." % key)
    if not params["groups"]:
        raise WorkerError("bad_job", "The job has no groups.")
    for group in params["groups"]:
        if not isinstance(group, dict) or not isinstance(group.get("file"), str) or not group["file"]:
            raise WorkerError("bad_job", "A group has no file name.")
        for key in ("kinds", "ids"):
            if not isinstance(group.get(key), list):
                raise WorkerError("bad_job", "A group has no %s list." % key)
        for member in group.get("members") or []:
            if not isinstance(member, dict) or not isinstance(member.get("kind"), str) or "id" not in member:
                raise WorkerError("bad_job", "A group has a member without a kind and an id.")
        if not isinstance(group.get("rest", False), bool):
            raise WorkerError("bad_job", "A group has a rest switch that is not true or false.")
    kit = params.get("kit")
    if kit is not None and not isinstance(kit, dict):
        raise WorkerError("bad_job", "The job has a kit that is not an object.")
    for key in ("build", "limits"):
        if not isinstance(params.get(key), dict):
            raise WorkerError("bad_job", "The job has no %s." % key)
    for key in ("force", "write"):
        if not isinstance(params.get(key), bool):
            raise WorkerError("bad_job", "The job has no %s switch." % key)
    if not isinstance(params.get("lod_groups", False), bool):
        raise WorkerError("bad_job", "The job has an lod_groups switch that is not true or false.")
    found = reuse_rules.problem(params.get("reuse"))
    if found:
        raise WorkerError("bad_job", found)


# Exports the last build with the job's profile: runs every registered export step in order and reports what
# was written.
def run(ctx):
    registry.discover(profiles_package)
    check_params(ctx.params)
    ctx.state["profile_id"] = ctx.params["profile"]
    ctx.state["profile"] = EXPORT_PROFILES.get(ctx.params["profile"])
    registry.discover(exporting_package)
    steps = sorted(registry.EXPORT_STEPS.all(), key=lambda pair: pair[1].order)
    ctx.state["written"] = False
    timings = []
    for index, (step_id, step) in enumerate(steps, start=1):
        progress(step_id, index, len(steps), step.message)
        started = time.monotonic()
        step.run(ctx)
        timings.append({"step": step_id, "ms": int((time.monotonic() - started) * 1000)})
    sheets.clean_up(ctx)

    meshes = [o for o in ctx.state["meshes"] if not is_standalone(o)]
    collision = [o for o in ctx.state["collision"] if not is_standalone(o)]
    written = ctx.state["written"]
    translucent = set((ctx.params.get("shaping") or {}).get("translucent_slots") or [])
    covered = {o.get("plynth_collision_for") for o in ctx.state["collision"]}
    ctx.output = {
        "written": written,
        "files": [file_output(f, translucent, covered) for f in ctx.state["written_files"]],
        "textures": sorted(ctx.state["textures"]) if written else [],
        "texture_files": list(ctx.state.get("texture_files", [])) if written else [],
        "hidden_faces_removed": int(ctx.state.get("hidden_faces_removed", 0)),
        "hidden_triangles_removed": int(ctx.state.get("hidden_triangles_removed", 0)),
        "objects": len(meshes) + len(collision),
        "triangles": sum(_triangles(o) for o in meshes),
        "collision_objects": len(collision),
        "empty_groups": list(ctx.state.get("empty_groups", [])),
        "part_slots": part_slots.report(ctx),
        "lightmap_uvs": ctx.state.get("lightmap_report"),
        "lods": ctx.state.get("lod_report"),
        "kit": ctx.state.get("kit_output"),
        "items": ctx.state.get("item_output", []),
        "lights": ctx.state.get("light_report", []),
        "instances": ctx.state.get("instances_output"),
        "parts": ctx.state.get("parts_output"),
        "openings": ctx.state.get("openings_output"),
        "checks": ctx.state.get("check_results", []),
        "steps": timings,
    }
    # Issue 124: the far version, or the warning that says why there is none.
    if ctx.params.get("far_proxy"):
        ctx.output["far_proxy"] = ctx.state.get("far_report") if written else None
    if ctx.state.get("far_warning"):
        ctx.output["checks"] = list(ctx.output["checks"]) + [
            {"id": "far_proxy", "name": "Far version", "phase": "scene", "status": "warning",
             "message": ctx.state["far_warning"], "findings": []}]
    # Issues 121, 122 and 161: what the atlas, the trim sheets and the baked wear did, each only when it was on.
    for key, found in (("atlas", ctx.state.get("sheet_reports", {}).get("atlas")),
                       ("trim_sheet", ctx.state.get("sheet_reports", {}).get("trim")),
                       ("bake_wear", ctx.state.get("wear_report"))):
        if found is not None:
            ctx.output.setdefault("sheets", {})[key] = found
    # Issues 123 and 256: how the faces were told inside from outside, and the outside only version.
    if ctx.state.get("zone_report"):
        ctx.output["interior_split"] = ctx.state["zone_report"]
    if written and ctx.state.get("exterior_output"):
        ctx.output["exterior"] = ctx.state["exterior_output"]
    if written and ctx.state.get("no_collision"):
        ctx.output["no_collision"] = sorted(ctx.state["no_collision"])
    # Issue 257: the room pictures behind the windows, only when fake interiors were asked for.
    if ctx.state.get("interiors_report") is not None:
        ctx.output["interiors"] = ctx.state["interiors_report"]
    # Issue 182: the weight before and after the lossless cuts, and what the materials file needs to know of them.
    if written and ctx.state.get("weight"):
        ctx.output["weight"] = ctx.state["weight"]
    if ctx.state.get("culled_props"):
        ctx.output["culled_props"] = int(ctx.state["culled_props"])
    if written and ctx.state.get("texture_names"):
        ctx.output["texture_names"] = dict(sorted(ctx.state["texture_names"].items()))
    if written and ctx.state.get("texture_values"):
        ctx.output["texture_values"] = dict(sorted(ctx.state["texture_values"].items()))


# Describes one written file for the output: its group, name, object and triangle counts, the material slots over
# its meshes and each mesh with its own slots, triangles, hash and collision.
def file_output(entry, translucent, covered=None):
    slots, meshes = split_meshes.file_summary(entry["objects"], translucent, covered)
    found = {"group": entry["group"], "file": entry["file"], "objects": len(entry["objects"]),
             "triangles": entry["triangles"], "slots": slots, "meshes": meshes}
    if entry.get("role"):
        found["role"] = entry["role"]
    if entry.get("hash"):
        found["hash"] = entry["hash"]
    if entry.get("reused"):
        found["reused"] = True
    return found


# Counts the triangles of one mesh object.
def _triangles(obj):
    obj.data.calc_loop_triangles()
    return len(obj.data.loop_triangles)


TASKS.register("export", run)
