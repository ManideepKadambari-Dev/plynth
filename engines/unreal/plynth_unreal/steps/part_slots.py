import os

from .. import placements_file
from ..errors import LinkError
from .level import child_label


# Returns the name a library mesh has in a word: the PascalCase asset id of the mesh name, with the variant.
def short_name(mesh, library):
    return placements_file.short_name(mesh) + ("_" + library["variant"] if library["variant"] else "")


# Returns the package path of the shared mesh of a library asset: SM_<AssetPascal>[_<variant>] in the asset's
# folder of the shared library (core EngineLibrary.h).
def library_mesh_path(ctx, mesh, library):
    variant = library["variant"]
    base = mesh[:-len(variant) - 1] if variant and mesh.endswith("_" + variant) else mesh
    name = "SM_" + base + ("_" + library["variant"] if library["variant"] else "")
    return "%s/%s/%s" % (ctx.library_assets_folder, base, name)


# Reads the parts placements file of the job.
def read_doc(ctx):
    filename = ctx.source(ctx.job["parts"]["placements_file"])
    if not os.path.isfile(filename):
        raise LinkError("import_failed", "The parts file %s is missing." % filename)
    ctx.parts_doc = placements_file.read(filename)
    return ctx.parts_doc


# Works out the library meshes of the parts file: one entry for each library mesh used in each group. A mesh placed
# once becomes one mesh component of the building's Blueprint, named for the part it stands for; a mesh placed two or
# more times one instanced component whose instances are the slots.
def plan(ctx, doc):
    actors = dict((mesh["group"], mesh["actor"]) for mesh in ctx.job["meshes"])
    first = ctx.job["meshes"][0]["actor"]
    found = {}
    order = []
    for mesh in doc["meshes"]:
        library = mesh.get("library")
        if library is None:
            continue
        for placement in mesh["placements"]:
            owner = actors.get(placement["group"], first)
            key = (owner, mesh["mesh"], library["variant"])
            if key not in found:
                found[key] = {"owner": owner, "mesh": mesh["mesh"], "library": library, "kind": mesh["kind"],
                              "path": library_mesh_path(ctx, mesh["mesh"], library), "placements": [],
                              "cull": mesh.get("cull_distance")}
                order.append(key)
            found[key]["placements"].append(
                (placement.get("id"), placements_file.to_unreal(placement["matrix"])))
    planned = []
    for key in order:
        item = found[key]
        short = short_name(item["mesh"], item["library"])
        item["short"] = short
        if len(item["placements"]) >= 2:
            item["label"] = "%s_%s" % (item["owner"], short)
            item["single"] = False
            planned.append(item)
            continue
        slot_id, transform = item["placements"][0]
        item["label"] = "%s_%s_%s" % (item["owner"], item["kind"], slot_id or short)
        item["single"] = True
        planned.append(item)
    return planned


# Lists the meshes of the Plynth-made parts files with the label each one's Blueprint component is named after.
def plain_parts(ctx):
    found = []
    for mesh in ctx.job["parts"]["meshes"]:
        for number, asset in enumerate(mesh["assets"]):
            label = mesh["actor"] if number == 0 else child_label(mesh["actor"], asset["asset"])
            found.append({"label": label, "path": ctx.mesh_path(asset["asset"]),
                          "parent": ctx.job["meshes"][0]["actor"]})
    return found
