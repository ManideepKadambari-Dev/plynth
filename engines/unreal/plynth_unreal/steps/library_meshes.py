from .. import library_manifest, link_bundle, mesh_settings, ue
from ..errors import LinkError
from ..registry import step

SOURCE_PREFIX = "asset:"


# Returns the folder of a library asset: Library/Assets/<AssetPascal>.
def asset_folder(ctx, item):
    return ctx.library_assets_folder + "/" + library_manifest.pascal(item["id"])


# Takes the mesh of each library asset variant from the link bundle: the Plynth Link plugin builds them all in one call
# (issue 175), over the same path when the content key changed, so every building that uses one shows the new one. A mesh
# of an unchanged key is not built again. Nothing is deleted. With pack with materials on, the Nanite setting is only
# noted here and goes in with the slots in library_instances, so the mesh is built once for both.
@step("library_meshes", 52, "import_failed", applies=lambda ctx: ctx.job["library"] is not None and ctx.send_parts())
def run(ctx):
    ue.make_folder(ctx.library_assets_folder)
    ctx.library_nanite = {}
    bundled = []
    for item in ctx.library["assets"]:
        folder = asset_folder(ctx, item)
        ue.make_folder(folder)
        if not item.get("plugin_built"):
            raise LinkError("import_failed", "The library asset %s has no mesh built from the link bundle. Plynth no longer "
                            "sends FBX files." % item["id"])
        for entry in item["meshes"]:
            ctx.library_meshes[(item["id"], item["variant"], entry["name"])] = folder + "/" + entry["name"]
        bundled.append(item)
    link_bundle.prepare(ctx, [], bundled)
    take_built(ctx, bundled)
    done = []
    for item in bundled:
        folder = asset_folder(ctx, item)
        for mesh_entry in item["meshes"]:
            path = folder + "/" + mesh_entry["name"]
            mesh = ue.load(path)
            mesh_settings.set_library_trace_flag(ctx, mesh)
            wanted = mesh_settings.wants_nanite(ctx, mesh, mesh_entry["translucent"])
            if nanite_waits(ctx):
                ctx.library_nanite[path] = wanted
            else:
                mesh_settings.set_nanite(mesh, wanted)
            mesh = None
            done = freed_at_times(done, path)
    link_bundle.save_and_free(done)


# Adds a mesh a step is done with, and saves and frees them when enough have gathered. Returns the ones still waiting.
def freed_at_times(done, path):
    done = done + [path]
    if len(done) < link_bundle.MESHES_AT_ONCE:
        return done
    link_bundle.save_and_free(done)
    return []


# Takes the meshes of the library assets the plugin builds from the bundle, built in one call with the rest: claims each,
# tags a new one with its asset, and stops with a plain message when the plugin did not build one.
def take_built(ctx, items):
    missing = []
    done = []
    for item in items:
        folder = asset_folder(ctx, item)
        for entry in item["meshes"]:
            path = folder + "/" + entry["name"]
            state = link_bundle.library_state(ctx, path)
            if state is None:
                missing.append(path)
                continue
            mesh = ue.load(path)
            # The plugin tags what it builds. Writing the tag again would have every mesh saved a second time.
            tag = SOURCE_PREFIX + item["id"]
            if state == "built" and ue.get_tag(mesh, library_manifest.TAG_LIBRARY) != tag:
                ue.set_tag(mesh, library_manifest.TAG_LIBRARY, tag)
            ctx.result.asset(path, ue.kind_of(mesh), "unchanged" if state == "cached" else "updated")
            mesh = None
            done = freed_at_times(done, path)
    link_bundle.save_and_free(done)
    if missing:
        raise LinkError("import_failed", "The Plynth Link plugin did not build %d library meshes (%s). A native send needs "
                        "the plugin loaded in the editor." % (len(missing), ", ".join(missing[:3])))


# True when library_instances runs after this step and sets Nanite together with the slots.
def nanite_waits(ctx):
    return bool(ctx.pack)
