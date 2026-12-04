import json
import os

import bpy

from .jobs import WorkerError

STATE_FILE = "partial-state.json"
STATE_FORMAT = "plynth-partial-state"
STATE_VERSION = 1
COLLISION = "Collision"
NEUTRAL_TILE = (1.0, 1.0)


# Refuses the partial build. Core answers by building everything.
def refuse(message):
    raise WorkerError("partial_refused", message)


# Returns the partial part of the job, or None for a build of everything.
def requested(ctx):
    return ctx.params.get("partial")


# Returns True while this run rebuilds only some floors.
def active(ctx):
    return "partial" in ctx.state


# Returns the path of the file that keeps what the next partial build needs from this one.
def state_path(params):
    return os.path.join(params["output_folder"], STATE_FILE)


# Reads the kept state of the last build and checks it belongs to the building.blend that is there.
def read_state(ctx, partial):
    blend = os.path.join(ctx.params["output_folder"], ctx.params["blend_file"])
    try:
        with open(state_path(ctx.params), "r", encoding="utf-8") as handle:
            state = json.load(handle)
        size = os.path.getsize(blend)
    except (OSError, ValueError):
        refuse("There is no earlier build to start from.")
    ok = (isinstance(state, dict) and state.get("format") == STATE_FORMAT and state.get("version") == STATE_VERSION
          and state.get("complete") is True and state.get("job_id") == partial.get("previous_job")
          and state.get("blend_size") == size)
    if not ok:
        refuse("The earlier build is not the one the partial build expects.")
    return state


# Returns the reason a job cannot be built in parts, or None. Furniture, catalog doors and windows, generator
# items, dressing and the site share assets and collections between floors, so they always build everything.
def unsuitable(params):
    if params.get("assets") or params.get("site_parts") or params.get("generators"):
        return "The job uses catalog assets, generators or a site."
    for floor in params["floors"]:
        if floor.get("items") or floor.get("generator_items") or floor.get("dressing"):
            return "A floor holds furniture, generator items or set dressing."
        if any(opening.get("asset") for opening in floor.get("openings", [])):
            return "An opening uses a catalog asset."
        if floor.get("strip_lights"):
            return "A floor holds light strips, whose glow is shared by every floor."
    return None


# Opens the building.blend of the last build and removes everything the floors to rebuild made, so the steps
# that follow make those floors again in their old collections. The steps then see only those floors.
def prepare(ctx, partial):
    all_floors = ctx.params["floors"]
    ids = [floor["id"] for floor in all_floors]
    rebuild = list(partial.get("floors", []))
    if not rebuild or any(floor_id not in ids for floor_id in rebuild) or len(set(rebuild)) == len(ids):
        refuse("The floors to rebuild are not a part of the building.")
    reason = unsuitable(ctx.params)
    if reason:
        refuse(reason)
    prior = read_state(ctx, partial)
    if prior.get("floors") != ids:
        refuse("The floors changed since the last build.")
    blend = os.path.join(ctx.params["output_folder"], ctx.params["blend_file"])
    try:
        bpy.ops.wm.open_mainfile(filepath=blend, load_ui=False)
    except Exception as error:
        refuse("building.blend could not be opened: %s" % error)
    top = [child.name for child in bpy.context.scene.collection.children if child.name != COLLISION]
    if top != ids:
        refuse("building.blend does not hold the floors the job lists.")
    if bpy.context.scene.collection.objects:
        refuse("building.blend holds objects outside the floors.")
    remove_floors(rebuild)
    kept = {obj.name for obj in bpy.data.objects}
    ctx.state["partial"] = {"floors": rebuild, "prior": prior, "kept_objects": kept}
    ctx.state["all_floors"] = all_floors
    ctx.params["floors"] = [floor for floor in all_floors if floor["id"] in rebuild]


# Removes the objects of the floors, the collision meshes made for them and the data only they used.
def remove_floors(rebuild):
    objects = []
    for floor_id in rebuild:
        objects += list(bpy.data.collections[floor_id].all_objects)
    names = {obj.name for obj in objects}
    collision = bpy.data.collections.get(COLLISION)
    if collision is not None:
        objects += [obj for obj in collision.all_objects if obj.get("plynth_collision_for") in names]
    data = [obj.data for obj in objects if obj.data is not None]
    for obj in objects:
        bpy.data.objects.remove(obj, do_unlink=True)
    for block in data:
        if block.users == 0:
            for owner in (bpy.data.meshes, bpy.data.lights):
                if owner.get(block.name) == block:
                    owner.remove(block)
                    break


# Gives the build state the kept floors' share: the materials and objects they use, the tile sizes and the
# texture placements.
def keep_earlier(ctx):
    partial = ctx.state["partial"]
    prior = partial["prior"]
    objects = [entry for entry in prior["built_objects"] if entry["name"] in partial["kept_objects"]]
    used = {slot for entry in objects for slot in entry["slots"] if slot}
    materials = [entry for entry in prior["built_materials"] if entry["name"] in used]
    ctx.state["kept_materials"] = {entry["name"]: entry for entry in materials}
    ctx.state["built_materials"] = list(materials)
    ctx.state["built_objects"] = list(objects)
    ctx.state["material_tiles"] = {
        entry["name"]: ((entry["tile_size"]["width"], entry["tile_size"]["height"])
                        if "tile_size" in entry else NEUTRAL_TILE)
        for entry in materials}
    ctx.state["material_placements"] = {
        entry["name"]: (entry["uv_offset"][0], entry["uv_offset"][1], entry.get("uv_rotation", 0.0))
        for entry in materials if "uv_offset" in entry}


# Returns the objects the materials step works on: all built ones, or only those this run made.
def own_objects(ctx, objects):
    if not active(ctx):
        return objects
    kept = ctx.state["partial"]["kept_objects"]
    return [obj for obj in objects if obj.name not in kept]


# Brings the totals up to date before building.blend is saved: the counts and problems of the kept floors join
# this run's, an empty Collision collection goes, and a count nobody attributed to a floor is noticed. Sets
# ctx.state["partial_complete"] to False when the build is not one a later partial build can start from.
def finish(ctx):
    problems = ctx.state.get("problems", [])
    floors = ctx.state.get("all_floors") or ctx.params["floors"]
    ids = [floor["id"] for floor in floors]
    own = ctx.state.get("floor_counts", {})
    complete = not any(problem.get("floor") not in ids for problem in problems)
    if active(ctx) and not complete:
        refuse("A problem with no floor came up, so the kept floors cannot be trusted.")
    per_floor = {floor_id: dict(counts) for floor_id, counts in own.items() if floor_id}
    if set(own.get("", {})) - {"materials"}:
        complete = False
    if active(ctx):
        prior = ctx.state["partial"]["prior"]
        rebuilt = set(ctx.state["partial"]["floors"])
        kept_problems = []
        counts = ctx.state["counts"]
        for floor_id in ids:
            if floor_id in rebuilt:
                continue
            per_floor[floor_id] = dict(prior["floor_counts"].get(floor_id, {}))
            kept_problems += [dict(problem) for problem in prior["floor_problems"].get(floor_id, [])]
            for name, amount in per_floor[floor_id].items():
                counts[name] = counts.get(name, 0) + amount
        problems[:0] = kept_problems
        collision = bpy.data.collections.get(COLLISION)
        if collision is not None and not collision.all_objects:
            bpy.data.collections.remove(collision)
    if active(ctx):
        ctx.state["counts"]["materials"] = len(ctx.state.get("built_materials", []))
    for name, total in ctx.state["counts"].items():
        if name != "materials" and total != sum(c.get(name, 0) for c in per_floor.values()):
            complete = False
    ctx.state["partial_complete"] = complete
    ctx.state["partial_floor_counts"] = per_floor


# Writes what the next partial build needs from this build, after building.blend is in place.
def write_state(ctx):
    blend = os.path.join(ctx.params["output_folder"], ctx.params["blend_file"])
    floors = ctx.state.get("all_floors") or ctx.params["floors"]
    ids = [floor["id"] for floor in floors]
    by_floor = {floor_id: [] for floor_id in ids}
    for problem in ctx.state.get("problems", []):
        if problem.get("floor") in by_floor:
            by_floor[problem["floor"]].append(problem)
    data = {
        "format": STATE_FORMAT,
        "version": STATE_VERSION,
        "job_id": ctx.job.job_id,
        "blend_size": os.path.getsize(blend),
        "complete": bool(ctx.state.get("partial_complete")),
        "floors": ids,
        "built_materials": ctx.state.get("built_materials", []),
        "built_objects": ctx.state.get("built_objects", []),
        "floor_counts": ctx.state.get("partial_floor_counts", {}),
        "floor_problems": by_floor,
    }
    target = state_path(ctx.params)
    temporary = target + ".part"
    with open(temporary, "w", encoding="utf-8") as handle:
        json.dump(data, handle)
    os.replace(temporary, target)
