from .. import kit_shared, shared_content, ue
from ..registry import step
from . import starter_level

# Plynth's own door, window and light classes, shared by every building of the project.
CLASSES_PATH = "/Game/Plynth/Classes"


# Saves the changed assets of the building and of the shared folders the send writes into: the library with the
# master material, the shared kit, Plynth's classes and the materials and textures buildings share. Assets made or
# updated there are otherwise only in memory, and a building whose library meshes or kit pieces were never saved
# shows holes after the editor starts again.
# Only assets with changes are written. The level is left unsaved, except the building's own when this send made it or found it with no unsaved changes.
@step("save", 120, "import_failed")
def run(ctx):
    folders = saved_folders(ctx)
    if not save_dirty(folders):
        for folder in folders:
            ue.save_folder(folder)
    starter_level.save_made(ctx)


# Saves the changed packages under the folders in one call and returns True. Asking the engine for the changed packages
# costs time for each changed one, where saving a folder looks at every asset in it, which for a building with its
# library is over a thousand. Returns False when this engine cannot list them, and the folders are saved the long way.
def save_dirty(folders):
    try:
        import unreal
        utils = unreal.EditorLoadingAndSavingUtils
        wanted = [package for package in utils.get_dirty_content_packages()
                  if any(package.get_name() == folder or package.get_name().startswith(folder + "/") for folder in folders)]
        if wanted:
            utils.save_packages(wanted, True)
        return True
    except Exception as error:
        ue.warn("could not list the changed packages (%s), saving the folders instead" % error)
        return False


# Returns the content folders the save step writes: the building's, then each shared one that is there.
def saved_folders(ctx):
    folders = [ctx.content_path]
    for folder in (ctx.library_path, ctx.kit_folder or kit_shared.KIT_PATH, CLASSES_PATH, shared_content.SHARED_PATH):
        if folder not in folders and ue.assets().does_directory_exist(folder):
            folders.append(folder)
    return folders
