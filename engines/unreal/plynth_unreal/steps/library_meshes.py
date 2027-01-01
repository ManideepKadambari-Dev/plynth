from .. import facts, library_manifest, link_bundle, mesh_settings, stand_ins, ue
from ..errors import LinkError
from ..registry import step

SOURCE_PREFIX = "asset:"


# Returns the folder of a library asset: Library/Assets/<AssetPascal>.
def asset_folder(ctx, item):
    return ctx.library_assets_folder + "/" + library_manifest.pascal(item["id"])


# Takes the mesh of each library asset variant from the link bundle: the Plynth Link plugin builds them all in one call
# (issue 175), over the same path when the content key changed, so every building that uses one shows the new one. A mesh
# of an unchanged key is not built again. Nothing is deleted. With pack with materials on, the Nanite setting is only
# noted here and goes in with the slots in library_instances, so the mesh is built once for both. The plugin gives a new
# mesh the materials library_materials made before it builds it, so most meshes are saved once.
@step("library_meshes", 53, "import_failed", applies=lambda ctx: ctx.job["library"] is not None and ctx.send_parts())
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
    with stand_ins.room(ctx):
        link_bundle.prepare(ctx, [], bundled)
    take_built(ctx, bundled)
    done = []
    for item in bundled:
        folder = asset_folder(ctx, item)
        for mesh_entry in item["meshes"]:
            path = folder + "/" + mesh_entry["name"]
            if path in stand_ins.paths(ctx):
                # Planned as the real mesh, so the building's parts come out the same.
                ctx.library_nanite[path] = mesh_settings.slots_want_nanite(
                    ctx, [[slot] for slot in stand_ins.paths(ctx)[path]["slots"]], mesh_entry["translucent"])
                continue
            if settled(ctx, path, mesh_entry["translucent"]):
                continue
            mesh = ue.load(path)
            changed = mesh_settings.set_library_trace_flag(ctx, mesh)
            wanted = mesh_settings.wants_nanite(ctx, mesh, mesh_entry["translucent"])
            if nanite_waits(ctx):
                ctx.library_nanite[path] = wanted
            else:
                changed = mesh_settings.set_nanite(mesh, wanted) or changed
            keep_or_change(path, mesh, changed)
            mesh = None
            done = freed_at_times(done, path)
    link_bundle.save_and_free(done)


# True when what is known of a library mesh says it has the collision and the Nanite this send wants, so it need not be
# loaded. Notes the Nanite choice for library_instances as run does.
def settled(ctx, path, translucent):
    book = facts.book()
    if not book.knows(path, "slots", "trace", "shapes"):
        return False
    if book.get(path, "shapes") > 0 and book.get(path, "trace") != mesh_settings.wanted_flag_name(ctx):
        return False
    wanted = mesh_settings.slots_want_nanite(ctx, [slot[1] for slot in book.get(path, "slots")], translucent)
    if nanite_waits(ctx):
        ctx.library_nanite[path] = wanted
        return True
    return mesh_settings.nanite_settled(book, path, wanted)


# Keeps the facts of a loaded mesh a step left alone, or says that it changed.
def keep_or_change(path, mesh, changed):
    if changed:
        facts.book().change(path)
    elif mesh is not None:
        facts.book().learn(path, mesh)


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
            if path in stand_ins.paths(ctx):
                ctx.result.asset(path, "static_mesh", "created")
                continue
            state = link_bundle.library_state(ctx, path)
            if state is None:
                missing.append(path)
                continue
            if state == "cached" and facts.book().knows(path, "kind"):
                ctx.result.asset(path, facts.book().get(path, "kind"), "unchanged")
                continue
            mesh = ue.load(path)
            # The plugin tags what it builds. Writing the tag again would have every mesh saved a second time.
            tag = SOURCE_PREFIX + item["id"]
            if state == "built" and ue.get_tag(mesh, library_manifest.TAG_LIBRARY) != tag:
                facts.book().change(path)
                ue.set_tag(mesh, library_manifest.TAG_LIBRARY, tag)
            ctx.result.asset(path, ue.kind_of(mesh), "unchanged" if state == "cached" else "updated")
            if mesh is not None:
                facts.book().learn(path, mesh)
            mesh = None
            done = freed_at_times(done, path)
    link_bundle.save_and_free(done)
    if missing:
        raise LinkError("import_failed", "The Plynth Link plugin did not build %d library meshes (%s). A native send needs "
                        "the plugin loaded in the editor." % (len(missing), ", ".join(missing[:3])))


# True when library_instances runs after this step and sets Nanite together with the slots.
def nanite_waits(ctx):
    return bool(ctx.pack)
