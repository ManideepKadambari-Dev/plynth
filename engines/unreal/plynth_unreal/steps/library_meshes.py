import os

from .. import importing, library_manifest, link_bundle, mesh_settings, ue
from ..errors import LinkError
from ..registry import step

SOURCE_PREFIX = "asset:"


# Returns the folder of a library asset: Library/Assets/<AssetPascal>.
def asset_folder(ctx, item):
    return ctx.library_assets_folder + "/" + library_manifest.pascal(item["id"])


# Imports the mesh file of each library asset variant once, over the same path when its content key changed, so every
# building that uses it shows the new one. A mesh of an unchanged key is not imported again. Nothing is deleted. The
# files to import go to the engine in one call (issue 175). With pack with materials on, the Nanite setting is only
# noted here and goes in with the slots in library_instances, so the mesh is built once for both.
@step("library_meshes", 52, "import_failed", applies=lambda ctx: ctx.job["library"] is not None and ctx.send_parts())
def run(ctx):
    ue.make_folder(ctx.library_assets_folder)
    ctx.library_nanite = {}
    plans = []
    bundled = []
    for item in ctx.library["assets"]:
        folder = asset_folder(ctx, item)
        ue.make_folder(folder)
        names = [mesh["name"] for mesh in item["meshes"]]
        if item.get("plugin_built"):
            # The plugin builds these meshes itself, so there is no mesh file to check or import.
            for name in names:
                ctx.library_meshes[(item["id"], item["variant"], name)] = folder + "/" + name
            bundled.append(item)
            continue
        filename = os.path.join(item["folder"], item["mesh_file"])
        if not os.path.isfile(filename):
            raise LinkError("import_failed", "The mesh file %s of the library asset %s is missing." % (filename, item["id"]))
        paths = [folder + "/" + name for name in names]
        source = SOURCE_PREFIX + item["key"]
        before = [ue.load(path) for path in paths]
        fresh = all(asset is not None and ue.get_tag(asset, ue.TAG_SOURCE) == source for asset in before)
        plans.append({"item": item, "folder": folder, "names": names, "filename": filename, "paths": paths,
                      "source": source, "before": before, "fresh": fresh})
    link_bundle.prepare(ctx, [], bundled + [plan["item"] for plan in plans])
    take_built(ctx, bundled)
    for plan in plans:
        states = [link_bundle.library_state(ctx, path) for path in plan["paths"]]
        plan["states"] = states if all(state is not None for state in states) else None
    importing.import_fbx_many([{"filename": plan["filename"], "folder": plan["folder"],
                                "name": plan["names"][0] if len(plan["names"]) == 1 else None,
                                "expected_names": plan["names"]} for plan in plans
                               if not plan["fresh"] and plan["states"] is None])
    for plan in plans:
        item = plan["item"]
        if plan["states"] is not None:
            for asset, path, state in zip(plan["before"], plan["paths"], plan["states"]):
                mesh = ue.load(path)
                if state == "built":
                    ue.set_tag(mesh, library_manifest.TAG_LIBRARY, SOURCE_PREFIX + item["id"])
                ctx.result.asset(path, ue.kind_of(mesh), "unchanged" if state == "cached" else ("created" if asset is None else "updated"))
        elif not plan["fresh"]:
            for asset, path in zip(plan["before"], plan["paths"]):
                mesh = ue.load(path)
                ue.set_tag(mesh, library_manifest.TAG_LIBRARY, SOURCE_PREFIX + item["id"])
                ue.set_tag(mesh, ue.TAG_SOURCE, plan["source"])
                ctx.result.asset(path, ue.kind_of(mesh), "created" if asset is None else "updated")
        else:
            for asset, path in zip(plan["before"], plan["paths"]):
                ctx.result.asset(path, ue.kind_of(asset), "unchanged")
        for mesh_entry, path in zip(item["meshes"], plan["paths"]):
            mesh = ue.load(path)
            wanted = mesh_settings.wants_nanite(ctx, mesh, mesh_entry["translucent"])
            if nanite_waits(ctx):
                ctx.library_nanite[path] = wanted
            else:
                mesh_settings.set_nanite(mesh, wanted)
            ctx.library_meshes[(item["id"], item["variant"], mesh_entry["name"])] = path


# Takes the meshes of the library assets the plugin builds from the bundle, built in one call with the rest: claims each,
# tags a new one with its asset, and stops with a plain message when the plugin did not build one, since there is no
# file to import instead.
def take_built(ctx, items):
    missing = []
    for item in items:
        folder = asset_folder(ctx, item)
        for entry in item["meshes"]:
            path = folder + "/" + entry["name"]
            state = link_bundle.library_state(ctx, path)
            if state is None:
                missing.append(path)
                continue
            mesh = ue.load(path)
            if state == "built":
                ue.set_tag(mesh, library_manifest.TAG_LIBRARY, SOURCE_PREFIX + item["id"])
            ctx.result.asset(path, ue.kind_of(mesh), "unchanged" if state == "cached" else "updated")
    if missing:
        raise LinkError("import_failed", "The Plynth Link plugin did not build %d library meshes (%s). A native send needs "
                        "the plugin loaded in the editor." % (len(missing), ", ".join(missing[:3])))


# True when library_instances runs after this step and sets Nanite together with the slots.
def nanite_waits(ctx):
    return bool(ctx.pack)
