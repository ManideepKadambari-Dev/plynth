import contextlib
import os

import unreal

TAG_BUILDING = "PlynthBuilding"
TAG_PROJECT = "PlynthProject"
TAG_JOB = "PlynthJob"
TAG_SOURCE = "PlynthSource"


# Returns the editor's asset subsystem.
def assets():
    return unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)


# Returns the editor's actor subsystem.
def actors():
    return unreal.get_editor_subsystem(unreal.EditorActorSubsystem)


# Returns the static mesh editing subsystem.
def mesh_tools():
    return unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)


# Returns how many collision shapes a static mesh has. The simple count leaves out convex hulls, which is what
# UCX_ meshes become, so both counts are added.
def collision_count(mesh):
    tools = mesh_tools()
    return tools.get_simple_collision_count(mesh) + tools.get_convex_collision_count(mesh)


# Returns the world open in the level editor.
def editor_world():
    return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()


# Writes one line to the editor's output log.
def log(message):
    unreal.log("Plynth: %s" % message)


# Writes one warning line to the editor's output log.
def warn(message):
    unreal.log_warning("Plynth: %s" % message)


# Returns the engine version as major.minor.patch, for example 5.8.0.
def engine_version():
    try:
        full = str(unreal.SystemLibrary.get_engine_version())
    except Exception:
        return ""
    return full.split("-")[0].split("+")[0]


# Returns the name of the open project.
def project_name():
    try:
        name = str(unreal.SystemLibrary.get_game_name())
        if name:
            return name
    except Exception:
        pass
    try:
        return os.path.splitext(os.path.basename(str(unreal.Paths.get_project_file_path())))[0]
    except Exception:
        return ""


# Returns the project's Content folder on disk, with forward slashes and no trailing slash.
def content_folder_on_disk():
    folder = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir())
    return str(folder).replace("\\", "/").rstrip("/")


# Returns the project's own folder on disk, the one that holds Content, with forward slashes and no trailing slash.
def project_folder_on_disk():
    folder = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
    return str(folder).replace("\\", "/").rstrip("/")


# Returns the folder on disk that a /Game path stands for.
def disk_path(game_path):
    relative = game_path[len("/Game"):].lstrip("/")
    return content_folder_on_disk() + ("/" + relative if relative else "")


# Returns the package path of an object path, for example /Game/A/B.B becomes /Game/A/B.
def package_path(path):
    path = str(path)
    tail = path.rsplit("/", 1)[-1]
    if "." in tail:
        path = path[: len(path) - len(tail)] + tail.split(".", 1)[0]
    return path


# Returns True when an asset exists at the package path.
def exists(path):
    return in_memory(path) is not None or bool(assets().does_asset_exist(path))


# Loads the asset at the package path, or returns None.
def load(path):
    found = in_memory(path)
    if found is not None:
        return found
    if not exists(path):
        return None
    return assets().load_asset(path)


# Returns the asset at a path when it is in memory and the plugin can say so, or None, which says nothing.
def in_memory(path):
    library = getattr(unreal, "PlynthLinkLibrary", None)
    find = getattr(library, "find_loaded_asset", None)
    return find(path) if find is not None else None


# Returns the asset at a package path when it is loaded already, or None. Never loads anything.
def loaded(path):
    try:
        return unreal.find_object(None, path + "." + path.rsplit("/", 1)[-1])
    except Exception:
        return None


# Makes a content folder when it is missing.
def make_folder(path):
    tool = assets()
    if not tool.does_directory_exist(path):
        tool.make_directory(path)


# Returns the package paths of every asset under a content folder.
def list_folder(path, recursive=True):
    tool = assets()
    if not tool.does_directory_exist(path):
        return []
    found = tool.list_assets(path, recursive, False)
    return sorted(set(package_path(item) for item in found))


# Deletes the asset at the package path. Returns True when it is gone.
def delete(path):
    if not exists(path):
        return True
    return bool(assets().delete_asset(path))


# Deletes the assets at many package paths and returns the paths that are gone. Unreal looks through everything loaded for
# what uses an asset, and for a list it does so once.
def delete_all(paths):
    paths = list(paths)
    found = [asset for asset in (load(path) for path in paths) if asset is not None] if len(paths) > 1 else []
    if len(found) > 1:
        try:
            assets().delete_loaded_assets(found)
        except Exception as error:
            warn("could not delete %d assets at once: %s" % (len(found), error))
    del found
    return set(path for path in paths if delete(path))


# Moves an asset to another package path. Returns True when it is there afterwards.
def rename(old, new):
    return bool(assets().rename_asset(old, new))


# Deletes a content folder when no asset is left in it.
def delete_folder_if_empty(path):
    tool = assets()
    if tool.does_directory_exist(path) and not list_folder(path):
        tool.delete_directory(path)


# Returns the package paths with unsaved changes in the editor.
def dirty_packages():
    return set(str(package.get_name()) for package in unreal.EditorLoadingAndSavingUtils.get_dirty_content_packages())


# Returns the package paths of the levels with unsaved changes in the editor.
def dirty_maps():
    return set(str(package.get_name()) for package in unreal.EditorLoadingAndSavingUtils.get_dirty_map_packages())


# Returns the size and change time of an asset's saved package file, so an edit saved in the editor is noticed.
# Returns None when the asset has unsaved changes or the file cannot be read. A level's file ends in .umap.
def package_state(path, dirty, ending=".uasset"):
    path = package_path(path)
    if path in dirty or not path.startswith("/Game/"):
        return None
    try:
        stat = os.stat(disk_path(path) + ending)
    except Exception:
        return None
    return "%d:%d" % (stat.st_size, stat.st_mtime_ns)


# Returns the value of a metadata tag on an asset, or an empty text.
def get_tag(asset, tag):
    try:
        return str(assets().get_metadata_tag(asset, tag) or "")
    except Exception:
        return ""


# Sets a metadata tag on an asset.
def set_tag(asset, tag, value):
    assets().set_metadata_tag(asset, tag, value)


# Returns the result's kind for an asset: static_mesh, texture, material, material_instance, blueprint or file.
def kind_of(asset):
    if isinstance(asset, unreal.Blueprint):
        return "blueprint"
    if isinstance(asset, unreal.StaticMesh):
        return "static_mesh"
    if isinstance(asset, unreal.MaterialInstanceConstant):
        return "material_instance"
    if isinstance(asset, unreal.Material):
        return "material"
    if isinstance(asset, unreal.Texture):
        return "texture"
    return "file"


# Saves every changed asset under a content folder.
def save_folder(path):
    tool = assets()
    try:
        tool.save_directory(path, True, True)
        return
    except Exception as error:
        warn("saving the folder at once did not work (%s), saving each asset" % error)
    for item in list_folder(path):
        asset = load(item)
        if asset is not None:
            tool.save_loaded_asset(asset, True)


# How try_set writes right now, see changing_template.
_template_writes = {"skip_equal": False, "quiet": False, "copies": (), "hide": None}


# Values the engine hands out as a struct that never counts as equal to another one, with the list inside that says what
# they hold.
LISTS_INSIDE = {"custom_primitive_data": "data"}


# Says whether a property already holds a value.
def holds(obj, name, value):
    try:
        found = obj.get_editor_property(name)
        inside = LISTS_INSIDE.get(name)
        if inside is not None:
            return list(found.get_editor_property(inside)) == list(value.get_editor_property(inside))
        return bool(found == value)
    except Exception:
        return False


# While this is open, try_set leaves values alone that are already there, and with quiet it does not tell the engine
# about each one. The engine answers every value set on a part of a placed Blueprint by building the whole placed
# building again, which took minutes and gigabytes for a few hundred lights. The Blueprint must be compiled afterwards.
# copies are the same part in the placed buildings. A copy that still holds the old value gets the new one with a quiet
# write, as the engine would do. Without that the compile takes the old value for a change the user made and keeps it.
# hide is given when copies are all the parts that follow this one. It hides a part from the engine's own search for them,
# which goes through every loaded part for every value.
@contextlib.contextmanager
def changing_template(quiet=False, copies=None, hide=None):
    before = dict(_template_writes)
    _template_writes.update(skip_equal=True, quiet=before["quiet"] or
                            (quiet and hasattr(unreal, "PropertyAccessChangeNotifyMode")))
    if copies is not None:
        _template_writes["copies"] = copies
    _template_writes["hide"] = hide if _template_writes["quiet"] else None
    try:
        yield
    finally:
        _template_writes.update(before)


# The engine keeps a copy of these values, which a quiet write would leave as it was, so each goes through its own call.
OWN_CALLS = {"ld_max_draw_distance": "set_cull_distance", "static_mesh": "set_static_mesh"}


# Sets an editor property and returns True, or logs and returns False when this engine has no such property.
def try_set(obj, name, value):
    try:
        set_value(obj, name, value)
        return True
    except Exception as error:
        warn("could not set %s on %s: %s" % (name, type(obj).__name__, error))
        return False


# Sets an editor property the way changing_template asks for, on the copies that follow it too.
def set_value(obj, name, value):
    if _template_writes["skip_equal"] and holds(obj, name, value):
        return
    if not _template_writes["quiet"]:
        obj.set_editor_property(name, value)
        return
    following = []
    if _template_writes["copies"]:
        old = obj.get_editor_property(name)
        following = [copy for copy in _template_writes["copies"] if holds(copy, name, old)]
    for part in [obj] + following:
        set_quietly(part, name, value)


# Sets an editor property without telling the engine about it.
def set_quietly(obj, name, value):
    call = getattr(obj, OWN_CALLS[name], None) if name in OWN_CALLS else None
    if call is not None:
        call(value)
        return
    hide = _template_writes["hide"]
    if hide is not None and hide(obj, True):
        try:
            obj.set_editor_property(name, value, unreal.PropertyAccessChangeNotifyMode.NEVER)
            return
        except Exception:
            pass  # a few values can only be written to a pattern
        finally:
            hide(obj, False)
    obj.set_editor_property(name, value, unreal.PropertyAccessChangeNotifyMode.NEVER)


# Like try_set, but leaves the property alone when it already holds the value. Each set makes the engine rebuild a
# texture, so setting what is already there only costs time.
def try_set_if_changed(obj, name, value):
    try:
        if obj.get_editor_property(name) == value:
            return True
    except Exception:
        pass
    return try_set(obj, name, value)


# Returns an editor property, or the fallback when this engine has no such property.
def try_get(obj, name, fallback=None):
    try:
        return obj.get_editor_property(name)
    except Exception:
        return fallback


# Calls a method of an object and returns what it gives, or None when this engine has no such method or it fails.
def try_call(obj, name, *args):
    method = getattr(obj, name, None)
    if method is None:
        return None
    try:
        return method(*args)
    except Exception:
        return None


# Returns True when an actor carries the tag.
def has_tag(actor, tag):
    try:
        return any(str(item) == tag for item in actor.tags)
    except Exception:
        return False


# Returns an enum value by name, or None when this engine does not have it. When the exact name is missing it
# looks for the same name ignoring case and underscores, and with a plural ending dropped, because engine
# versions spell some of these differently.
def enum_value(enum_name, value_name):
    enum = getattr(unreal, enum_name, None)
    if enum is None:
        return None
    found = getattr(enum, value_name, None)
    if found is not None:
        return found
    wanted = _simple_name(value_name)
    for name in dir(enum):
        if name.startswith("_"):
            continue
        if _simple_name(name) == wanted:
            return getattr(enum, name, None)
    return None


# Returns a name in capitals with no underscores and no plural ending, for loose matching.
def _simple_name(name):
    text = name.replace("_", "").upper()
    return text[:-1] if text.endswith("S") else text
