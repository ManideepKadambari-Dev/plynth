import gc
import json
import os

from . import facts, library_manifest, ue
from .parameters import ROOM_UV

BUNDLE_FORMAT = "plynth-link-bundle"
RESULT_FORMAT = "plynth-link-result"
PROTOCOL_VERSION = 1
MESH_FOLDER = "Meshes"


class Run:
    # Holds what one call of the plugin did: the state of each mesh asset and the texture asset names by file.
    def __init__(self):
        self.meshes = {}
        self.library = {}
        self.textures = {}
        self.steps = []
        self.hashes = {}
        self.pane_marks = set()


# Returns True when the Plynth Link plugin is loaded in this editor and reads the version of the bundle this file reads.
def plugin_ready():
    return loaded_protocol() == PROTOCOL_VERSION


NOT_INSTALLED = ("Plynth Link is not installed in this Unreal project. Install it from the export window or with "
                 "plynth link unreal plugin install, then restart Unreal.")
NOT_LOADED = "Plynth Link is installed but not loaded yet. Restart Unreal, then send again."
OLD_LOADED = "Unreal has an older Plynth Link loaded. Restart Unreal to load the new one, then send again."


# Returns the protocol version of the Plynth Link plugin loaded in this editor, or None when it is not loaded.
def loaded_protocol():
    try:
        import unreal
        library = getattr(unreal, "PlynthLinkLibrary", None)
        return None if library is None else int(library.get_protocol_version())
    except Exception:
        return None


# Returns True when the project holds a copy of the plugin, loaded or not.
def plugin_on_disk():
    try:
        return os.path.isfile(os.path.join(ue.project_folder_on_disk(), "Plugins", "PlynthLink", "PlynthLink.uplugin"))
    except Exception:
        return False


# Stops a send before anything is imported when the plugin is not loaded with this protocol. Every mesh of a send
# comes from the plugin, so without it the send could only import nothing. The message says what to do.
def require_plugin():
    from .errors import LinkError
    version = loaded_protocol()
    if version == PROTOCOL_VERSION:
        return
    if version is not None:
        raise LinkError("plugin_not_loaded", OLD_LOADED)
    raise LinkError("plugin_not_loaded", NOT_LOADED if plugin_on_disk() else NOT_INSTALLED)


# Returns the plugin's function library when it is loaded and reads this protocol, else None. The memory helpers of the
# texture imports come from it.
def plugin_library():
    if not plugin_ready():
        return None
    import unreal
    library = unreal.PlynthLinkLibrary
    return library if hasattr(library, "wait_for_memory") and hasattr(library, "finish_texture_batch") else None


# Puts materials on slots of a mesh, given as (slot index, material) pairs, without building it again. Returns False when
# the plugin is not there or too old, for the caller to use the engine's own call.
def set_materials(mesh, changed):
    library = plugin_library()
    if library is None or not hasattr(library, "set_mesh_materials"):
        return False
    return bool(library.set_mesh_materials(mesh, [index for index, _ in changed], [material for _, material in changed]))


# Tells the plugin which materials the meshes it is about to build show on their slots, and the tags of the building's own,
# so each is saved once. meshes are the bundle entries of the library with the library asset and the package path of each,
# own those of the building with the package path of each.
def expect_materials(ctx, meshes, own=()):
    library = plugin_library()
    if library is None or not hasattr(library, "set_next_materials"):
        return
    if own and hasattr(library, "set_next_tags"):
        tags = ctx.own_tags()
        library.set_next_tags(list(tags), [str(value) for value in tags.values()])
    from .steps.library_instances import slot_key
    from .steps.slots import key_for
    made = getattr(ctx, "library_made", None) or {}
    paths, slots, materials = [], [], []
    for mesh, path in own if ctx.pack else ():
        for slot in mesh.get("slots") or []:
            material = ctx.instances.get(key_for(ctx, [slot]))
            if material is not None:
                paths.append(path)
                slots.append(slot)
                materials.append(material)
    for item, mesh, path in meshes:
        keys, wanted, _ = made.get((item["id"], item["variant"]), ({}, {}, {}))
        for slot in mesh.get("slots") or []:
            material = keys.get(wanted.get(slot_key(slot)))
            if material is not None:
                paths.append(path)
                slots.append(slot)
                materials.append(material)
    library.set_next_materials(paths, slots, materials)


# Frees the meshes, textures, Blueprints and material instances under a folder that nothing uses, and returns what the
# plugin says about it, or an empty text without the plugin. Python lets go of what it still holds first.
def release_memory(folder):
    library = plugin_library()
    if library is None or not hasattr(library, "release_memory"):
        return ""
    gc.collect()
    return str(library.release_memory(folder))


# So many meshes are held loaded at once by a step that goes through all of them.
MESHES_AT_ONCE = 24


# Saves some assets and frees the ones nothing uses. Does nothing without the plugin.
def save_and_free(paths):
    library = plugin_library()
    if not paths or library is None or not hasattr(library, "save_and_free"):
        return
    held = facts.book().before_save(paths)
    if library.save_and_free(list(paths)):
        facts.book().saved(held)
    else:
        ue.warn("could not save %d assets to free their memory" % len(paths))


# Holds a Blueprint while many parts are added or removed, so Unreal prepares it once at the end and not after every
# part, and lets it go again. Does nothing without the plugin.
def hold_blueprint(blueprint, hold, changed=False):
    library = plugin_library()
    if library is not None and hasattr(library, "hold_blueprint"):
        library.hold_blueprint(blueprint, hold, changed)


# Adds many parts under the named part of a Blueprint at once. Returns the new parts in order, or None when the plugin is
# not there, too old or refused a name, for the caller to add them one by one.
def add_parts(blueprint, parent, names, classes):
    library = plugin_library()
    if library is None or not hasattr(library, "add_parts") or not names:
        return None
    added = list(library.add_parts(blueprint, parent, names, classes) or [])
    return added if len(added) == len(names) else None


# Takes many parts out of a Blueprint at once and returns the names of those that are gone; the caller removes the rest.
def remove_parts(blueprint, names):
    library = plugin_library()
    if library is None or not hasattr(library, "remove_parts") or not names:
        return set()
    return set(str(name) for name in library.remove_parts(blueprint, list(names)))


# Shows changed, new and removed parts in the placed buildings without compiling the Blueprint. Returns False when the
# plugin is not there, too old or could not do it, for the caller to compile.
def update_placed(blueprint, names):
    library = plugin_library()
    if library is None or not hasattr(library, "update_placed_parts"):
        return False
    return bool(library.update_placed_parts(blueprint, sorted(names)))


# The parts that follow a Blueprint's own parts, by lower case name, or None when the plugin cannot tell.
def followers(blueprint):
    library = plugin_library()
    if library is None or not hasattr(library, "find_followers") or not hasattr(library, "hide_pattern"):
        return None
    found = {}
    for name, part in zip(*library.find_followers(blueprint)):
        found.setdefault(str(name).lower(), []).append(part)
    return found


# Hides from Unreal that a part is the pattern of others, or shows it again. Returns True when it was one.
def hide_pattern(part, hide):
    return bool(plugin_library().hide_pattern(part, hide))


# True when a live change left the Blueprint to be compiled by the next send.
def needs_compile(blueprint):
    library = plugin_library()
    return library is not None and hasattr(library, "needs_compile") and bool(library.needs_compile(blueprint))


# Has the next run of the plugin leave its meshes loaded and unsaved.
def keep_loaded():
    library = plugin_library()
    if library is not None and hasattr(library, "set_keep_loaded"):
        library.set_keep_loaded(True)


# Returns True when a job mesh entry's file is the link bundle itself: a native export has no mesh files, and the
# plugin builds every mesh of the entry from the bundle.
def is_bundle_file(name):
    return str(name).endswith("_link.json")


# Returns True when the job's meshes come from the link bundle, so a moving piece's mesh sits in Meshes with the rest.
def bundle_job(job):
    return any(is_bundle_file(mesh.get("file", "")) for mesh in job.get("meshes") or [])


# Returns the path of the job's link bundle, or None when the export wrote none. The bundle sits beside the assembly
# file and shares its stem.
def bundle_path(ctx):
    name = ctx.job.get("assembly_file")
    if not name or not name.endswith("_assembly.json"):
        return None
    path = ctx.source(name[:-len("_assembly.json")] + "_link.json")
    return path if os.path.isfile(path) else None


# Reads a JSON file, or returns None when it is missing or broken.
def read_json(path):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            found = json.load(handle)
        return found if isinstance(found, dict) else None
    except (OSError, ValueError):
        return None


# Returns a send's link bundle, read once for as long as its file stays the same.
def read_bundle(ctx, path):
    stat = os.stat(path)
    key = (path, stat.st_size, stat.st_mtime_ns)
    held = getattr(ctx, "link_document", None)
    if held is None or held[0] != key:
        held = ctx.link_document = (key, read_json(path))
    return held[1]


# Returns what tells one build of the plugin from another: the size and change time of its module in the project. A
# loaded module cannot be replaced, so this is the one that runs. None when it is not where Plynth puts it.
def plugin_build():
    try:
        stat = os.stat(os.path.join(ue.project_folder_on_disk(), "Plugins", "PlynthLink", "Binaries", "Win64",
                                    "UnrealEditor-PlynthLink.dll"))
    except Exception:
        return None
    return "%d:%d" % (stat.st_size, stat.st_mtime_ns)


# The note on a mesh that says from what the plugin made it or found it unchanged.
MADE_FROM = "made_from"


# Returns the fingerprint of everything the plugin makes a mesh from: its bundle entry, the bundle's settings and the
# plugin itself. None when the plugin's build is not known. The entry's "changed" word is about the last export, not the mesh.
def made_from(bundle, mesh, build):
    if build is None:
        return None
    from .context import value_hash
    rest = dict((key, value) for key, value in mesh.items() if key != "changed")
    return value_hash("link", build, bundle.get("to_unreal"), bundle.get("settings"), rest)


# True when an earlier send noted that the plugin has made the mesh at a path from the same things, and its file and its
# source tag still say so, so the plugin need not look at it.
def known_unchanged(path, fingerprint, mesh):
    book = facts.book()
    return (fingerprint is not None and book.holds(path, MADE_FROM, fingerprint)
            and book.knows(path, "kind", "slots", facts.TAG_KEY + ue.TAG_SOURCE)
            and book.tag(path, ue.TAG_SOURCE) == mesh.get("hash"))


# Has the plugin build some meshes of a bundle. For a small part of a large bundle it gets a bundle of its own with only
# those, as it reads and checks the whole file on every call. That file is removed again.
def run_part(path, bundle, ids, textures):
    wanted = set(ids)
    if not ids or len(wanted) * 2 > len(bundle.get("meshes", [])):
        return run_plugin(path, ids, textures)
    part = path[:-len("_link.json")] + "_changed_link.json"
    small = dict(bundle, meshes=[mesh for mesh in bundle["meshes"] if mesh.get("id") in wanted])
    if not textures:
        small["textures"] = []
    try:
        with open(part, "w", encoding="utf-8") as handle:
            json.dump(small, handle)
        return run_plugin(part, ids, textures)
    finally:
        for name in (part, result_file(part)):
            try:
                os.remove(name)
            except OSError:
                pass


# Returns the bundle's mesh entries for the wanted asset names that the plugin builds into this building's Meshes
# folder, where every later step looks for them.
def wanted_entries(bundle, names):
    found = []
    for mesh in bundle.get("meshes", []):
        folder = str(mesh.get("folder", "")).strip("/")
        if mesh.get("asset") in names and folder == MESH_FOLDER and "library" not in mesh:
            found.append(mesh)
    return found


# Returns the bundle's mesh entries of the library assets that the plugin builds into the shared library folder, where
# the library steps look for them, with the package path each is built at. items are the library manifest assets.
def library_entries(bundle, items):
    found = []
    by_mesh = {}
    for mesh in bundle.get("meshes", []):
        library = mesh.get("library")
        if library is not None:
            by_mesh[(library.get("asset"), library.get("variant"), mesh.get("asset"))] = mesh
    for item in items:
        for entry in item["meshes"]:
            mesh = by_mesh.get((item["id"], item["variant"], entry["name"]))
            if mesh is not None:
                found.append((item, entry, mesh))
    return found


# Returns the library entries of a bundle that the plugin builds where the library steps look for them.
def library_meshes(ctx, bundle, items):
    return [(item, entry, mesh) for item, entry, mesh in library_entries(bundle, items)
            if library_path(ctx, mesh) == ctx.library_assets_folder + "/" + library_manifest.pascal(item["id"]) + "/" + entry["name"]]


# Returns the package path the plugin builds a library mesh at: the folder under the library folder the bundle names.
def library_path(ctx, mesh):
    return ctx.library_path + "/" + str(mesh.get("folder", "")).strip("/") + "/" + mesh["asset"]


# Runs the plugin for the job when it is loaded and the export wrote a bundle, and keeps what it did on the context.
# names are the building mesh assets the steps want from it, items the library assets. May be called again for more
# meshes. Does nothing when there is no bundle or no plugin; the send checked the plugin before its first step. A bundle
# of another version, a plugin call that fails or writes no result stops the send with import_failed, since a native
# export has no other mesh files.
def prepare(ctx, names, items=()):
    from .errors import LinkError
    path = bundle_path(ctx)
    if path is None or not plugin_ready():
        return getattr(ctx, "link_run", None)
    bundle = read_bundle(ctx, path)
    if bundle is None or bundle.get("format") != BUNDLE_FORMAT or bundle.get("version") != PROTOCOL_VERSION:
        raise LinkError("import_failed", "The link bundle %s is not a version %d bundle. Export the building again."
                        % (os.path.basename(path), PROTOCOL_VERSION))
    entries = wanted_entries(bundle, set(names))
    from . import stand_ins
    boxes = stand_ins.paths(ctx)
    library = [found for found in library_meshes(ctx, bundle, items) if library_path(ctx, found[2]) not in boxes]
    run = getattr(ctx, "link_run", None) or Run()
    with_textures = (bool(ctx.pack) and ctx.job["library"] is None and bool(bundle.get("textures"))
                     and not getattr(ctx, "link_textures_done", False))
    if not entries and not library and not with_textures:
        return getattr(ctx, "link_run", None)
    build = plugin_build()
    places = [(entry, ctx.mesh_path(entry["asset"])) for entry in entries]
    places += [(mesh, library_path(ctx, mesh)) for _, _, mesh in library]
    prints = dict((mesh["id"], made_from(bundle, mesh, build)) for mesh, _ in places)
    same = set(mesh["id"] for mesh, place in places if known_unchanged(place, prints[mesh["id"]], mesh))
    if with_textures and places and len(same) == len(prints):
        same.discard(places[0][0]["id"])  # the plugin takes an empty list of meshes as all of them
    ids = [mesh["id"] for mesh, _ in places if mesh["id"] not in same]
    result = {"format": RESULT_FORMAT}
    try:
        from . import user_slots
        for entry in entries:
            if entry["id"] not in same:
                user_slots.remember(ctx, ctx.mesh_path(entry["asset"]))
        stand_ins.clear([library_path(ctx, mesh) for _, _, mesh in library if mesh["id"] not in same])
        if ids or with_textures:
            expect_materials(ctx, [(item, mesh, library_path(ctx, mesh)) for item, _, mesh in library
                                   if mesh["id"] not in same],
                             [(entry, ctx.mesh_path(entry["asset"])) for entry in entries if entry["id"] not in same])
            result = run_part(path, bundle, ids, with_textures)
    except Exception as error:
        raise LinkError("import_failed", "The Plynth Link plugin failed: %s" % error)
    if result is None or result.get("format") != RESULT_FORMAT:
        raise LinkError("import_failed", "The Plynth Link plugin wrote no result.")
    steps = [(step["step"], int(step["ms"])) for step in result.get("steps", [])]
    run.steps += steps
    for entry in entries:
        run.hashes[entry["asset"]] = entry["hash"]
        if has_pane_marks(entry):
            run.pane_marks.add(entry["asset"])
    by_id = dict((entry["id"], ("building", entry)) for entry in entries)
    by_id.update((mesh["id"], ("library", mesh)) for _, _, mesh in library)
    where = dict((mesh["id"], place) for mesh, place in places)
    unchanged = [{"id": item, "state": "cached"} for item in where if item in same]
    for mesh in unchanged + list(result.get("meshes", [])):
        kind, entry = by_id.get(mesh.get("id"), (None, None))
        if kind is None:
            continue
        if mesh.get("state") == "failed":
            ue.warn("the Plynth Link plugin could not build %s (%s)" % (entry["asset"], mesh.get("message", "no reason given")))
            continue
        if mesh["id"] not in same and prints[mesh["id"]] is not None:
            facts.book().note(where[mesh["id"]], MADE_FROM, prints[mesh["id"]])
        if kind == "building":
            run.meshes[entry["asset"]] = mesh["state"]
        else:
            run.library[library_path(ctx, entry)] = mesh["state"]
    if with_textures:
        ctx.link_textures_done = True
        for texture in bundle.get("textures", []):
            run.textures[texture["file"]] = "T_" + texture["hash"]
    for step, ms in steps:
        ctx.result.step("link_" + step, ms)
    ctx.link_run = run
    return run


# Returns the note for the send report on what the plugin built and skipped, or an empty text.
def summary(ctx):
    run = getattr(ctx, "link_run", None)
    if run is None:
        return ""
    states = list(run.meshes.values()) + list(run.library.values())
    return "The Plynth Link plugin built %d meshes and skipped %d unchanged ones." % (
        sum(1 for state in states if state == "built"), sum(1 for state in states if state == "cached"))


# Returns what the plugin did with a library mesh at a package path, "built" or "cached", or None.
def library_state(ctx, path):
    run = getattr(ctx, "link_run", None)
    return run.library.get(path) if run is not None else None


# Returns what the plugin did with the mesh at a package path, "built" or "cached", or None when it did nothing with it.
# Works for the building's meshes and for library meshes.
def state_of_path(ctx, path):
    run = getattr(ctx, "link_run", None)
    if run is None:
        return None
    if path in run.library:
        return run.library[path]
    folder, _, name = path.rpartition("/")
    return run.meshes.get(name) if folder == ctx.meshes_folder else None


# Returns what the plugin did with a mesh asset, "built" or "cached", or None when it did not build it.
def mesh_state(ctx, name):
    run = getattr(ctx, "link_run", None)
    return run.meshes.get(name) if run is not None else None


# Returns the content hash the bundle gives a mesh asset.
def mesh_hash(ctx, name):
    run = getattr(ctx, "link_run", None)
    return run.hashes.get(name) if run is not None else None


# True when a mesh entry of a bundle carries the marks of its window panes: only the building's glass mesh has a third UV
# set (core BuildingGlass.h).
def has_pane_marks(entry):
    return any(stream.get("name") == "uv%d" % ROOM_UV for stream in entry.get("streams") or [])


# True when the bundle of this send gave a building mesh the marks of its window panes.
def pane_marks(ctx, name):
    run = getattr(ctx, "link_run", None)
    return run is not None and name in run.pane_marks


# Returns the asset name of the texture the plugin imported from a texture file, or None.
def texture_asset(ctx, file):
    run = getattr(ctx, "link_run", None)
    return run.textures.get(file) if run is not None else None


# Returns the result file the plugin writes beside a bundle: <Stem>_link_result.json. The plugin gives its path only when
# nothing failed, so a run with a failed mesh is read from here.
def result_path_of(bundle):
    return bundle[:-len("_link.json")] + "_link_result.json" if bundle.endswith("_link.json") else ""


# Unreal's Python returns a C++ function with a bool result and one out parameter as the out value alone when the
# bool is true and None when it is false; older versions return both as a tuple. Gives the result file path or "".
def bundle_result_path(answer):
    if isinstance(answer, tuple):
        return answer[-1] if answer and answer[-1] else ""
    return answer or ""


# Returns the result file the plugin writes beside a bundle.
def result_file(path):
    stem = path[:-len("_link.json")] if path.endswith("_link.json") else os.path.splitext(path)[0]
    return stem + "_link_result.json"


# Has the plugin build these mesh ids of the bundle and returns its result, or None when it wrote none. The plugin
# writes the result even when a mesh fails, but then Unreal's Python drops the path, so the file is read from its
# known place beside the bundle, and an older result there is removed first so it is never taken for this one.
def run_plugin(path, ids, textures):
    import unreal
    expected = result_file(path)
    try:
        os.remove(expected)
    except OSError:
        pass
    answer = unreal.PlynthLinkLibrary.run_bundle(path, ids, textures)
    return read_json(bundle_result_path(answer) or expected)
