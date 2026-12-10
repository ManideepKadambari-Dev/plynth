from .. import placements_file


# Returns the job's group meshes, each with the label its Blueprint component is named after, its mesh path and the
# label of its group's first mesh (None for that first mesh, which takes the group's own label).
def actor_plan(ctx):
    planned = []
    for mesh in ctx.job["meshes"]:
        for number, asset in enumerate(mesh["assets"]):
            label = mesh["actor"] if number == 0 else child_label(mesh["actor"], asset["asset"])
            planned.append({"label": label, "path": ctx.mesh_path(asset["asset"]),
                            "parent": None if number == 0 else mesh["actor"]})
    return planned


# Returns the label of the actor for a group's further mesh: the mesh name without SM_, after the group's actor
# label unless it starts with it already.
def child_label(actor, asset):
    stem = placements_file.short_name(asset)
    return stem if stem.startswith(actor) else actor + "_" + stem
