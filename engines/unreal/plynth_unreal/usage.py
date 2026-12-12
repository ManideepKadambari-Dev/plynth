import unreal

from . import ue

EXTERNAL_ACTORS = "/__ExternalActors__/"
EXTERNAL_OBJECTS = "/__ExternalObjects__/"


# Returns the package path of the level open in the editor, or an empty text when none is.
def open_level():
    try:
        return ue.package_path(ue.editor_world().get_path_name())
    except Exception:
        return ""


# Returns the packages that refer to the asset at a package path, as the asset registry knows them from the files on
# disk. An asset whose referencers cannot be read counts as used by an unknown package, so it is never deleted, and so
# does one nothing refers to while the registry is still finding the project's files.
def referencers(path):
    try:
        found = unreal.EditorAssetLibrary.find_package_referencers_for_asset(path, False)
        return answer(found)
    except Exception as error:
        ue.warn("could not ask what uses %s: %s" % (path, error))
    try:
        registry = unreal.AssetRegistryHelpers.get_asset_registry()
        found = registry.get_referencers(unreal.Name(path), unreal.AssetRegistryDependencyOptions())
        return answer(found)
    except Exception as error:
        ue.warn("the asset registry could not say what uses %s either: %s" % (path, error))
    return ["?"]


# Returns the packages that refer to the asset like referencers, and also the ones that hold it only in memory, such as
# an actor of the open level that got the material since the last save. Used before a delete that cannot be undone.
def referencers_in_memory(path):
    try:
        found = unreal.EditorAssetLibrary.find_package_referencers_for_asset(path, True)
        return answer(found)
    except Exception as error:
        ue.warn("could not ask what holds %s in memory: %s" % (path, error))
    return referencers(path)


# Returns the package paths of a referencer answer, or the unknown user when the answer is empty while the asset
# registry is still finding the project's files: then an empty answer does not mean nothing uses the asset.
def answer(found):
    packages = sorted(set(ue.package_path(str(item)) for item in found or []))
    if not packages and registry_loading():
        return ["?"]
    return packages


# Says whether the asset registry is still finding the project's files, True when it cannot say.
def registry_loading():
    try:
        return bool(unreal.AssetRegistryHelpers.get_asset_registry().is_loading_assets())
    except Exception:
        return True


# Returns the levels and assets with unsaved changes in the editor, whose references the asset registry does not know.
def unsaved_packages():
    found = set()
    utils = getattr(unreal, "EditorLoadingAndSavingUtils", None)
    for name in ("get_dirty_map_packages", "get_dirty_content_packages"):
        call = getattr(utils, name, None)
        if call is None:
            continue
        try:
            found.update(str(package.get_name()) for package in call() or [])
        except Exception as error:
            ue.warn("could not list the unsaved packages: %s" % error)
    return sorted(found)


# Returns the level a package belongs to: the package itself for a level, the level whose actor or object it holds
# for a World Partition actor file, or None for any other package.
def level_of(package):
    if package == "?":
        return None
    for marker in (EXTERNAL_ACTORS, EXTERNAL_OBJECTS):
        if marker in package:
            head, tail = package.split(marker, 1)
            parts = tail.split("/")
            # The engine keeps each actor file two folders below the level's own folder, under a hashed name.
            if len(parts) > 3:
                return head + "/" + "/".join(parts[:-3])
            return None
    return package if is_level(package) else None


# Says whether a package holds a level, from the asset registry.
def is_level(package):
    try:
        registry = unreal.AssetRegistryHelpers.get_asset_registry()
        for data in registry.get_assets_by_package_name(unreal.Name(package)) or []:
            if asset_class_name(data) == "World":
                return True
    except Exception as error:
        ue.warn("could not tell whether %s is a level: %s" % (package, error))
    return False


# Returns the class name an asset registry entry names, in either form the engine versions give.
def asset_class_name(data):
    path = ue.try_get(data, "asset_class_path")
    if path is not None:
        name = ue.try_get(path, "asset_name")
        if name is not None:
            return str(name)
    return str(ue.try_get(data, "asset_class", ""))


# Returns who uses an asset outside the given content folders and outside the level that is open, whose state on
# disk is behind what the editor holds: (levels, other packages). The open level and every package in the folders
# are left out, as their copy in the editor is the one that counts.
def users_outside(path, folders):
    level = open_level()
    levels = set()
    others = set()
    for package in referencers(path):
        if package == path or any(package == folder or package.startswith(folder + "/") for folder in folders):
            continue
        owner = level_of(package)
        if owner is not None:
            if owner != level:
                levels.add(owner)
            continue
        others.add(package)
    return sorted(levels), sorted(others)


# Returns a level's name for a sentence: the last part of its package path.
def short_level(path):
    return path.rsplit("/", 1)[-1]
