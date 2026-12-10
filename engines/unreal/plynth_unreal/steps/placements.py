from .. import placements_file


# Works out the repeated meshes of the placements file: for each group and mesh, a label, the group it belongs to,
# the mesh and the transforms in Unreal's frame. The building's Blueprint gets one instanced component for each. A
# placement whose group is not one of the job's groups goes to the first group.
def plan(ctx):
    doc = ctx.instance_doc
    if doc is None:
        return []
    actors = dict((mesh["group"], mesh["actor"]) for mesh in ctx.job["meshes"])
    first = ctx.job["meshes"][0]["actor"]
    found = {}
    order = []
    for mesh in doc["meshes"]:
        for placement in mesh["placements"]:
            owner = actors.get(placement["group"], first)
            key = (owner, mesh["mesh"])
            if key not in found:
                found[key] = {"label": "%s_%s" % (owner, placements_file.short_name(mesh["mesh"])), "parent": owner,
                              "mesh": mesh["mesh"], "path": ctx.mesh_path(mesh["mesh"]), "transforms": [],
                              "cull": mesh.get("cull_distance")}
                order.append(key)
            found[key]["transforms"].append(placements_file.to_unreal(placement["matrix"]))
    return [found[key] for key in order]
