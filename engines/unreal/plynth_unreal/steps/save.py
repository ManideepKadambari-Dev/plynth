from .. import kit_shared, shared_content, ue
from ..registry import step

# Plynth's own door, window and light classes, shared by every building of the project.
CLASSES_PATH = "/Game/Plynth/Classes"


# Saves the changed assets of the building and of the shared folders the send writes into: the library with the
# master material, the shared kit, Plynth's classes and the materials and textures buildings share. Assets made or
# updated there are otherwise only in memory, and a building whose library meshes or kit pieces were never saved
# shows holes after the editor starts again.
# Only assets with changes are written. The level is left unsaved.
@step("save", 120, "import_failed")
def run(ctx):
    for folder in saved_folders(ctx):
        ue.save_folder(folder)


# Returns the content folders the save step writes: the building's, then each shared one that is there.
def saved_folders(ctx):
    folders = [ctx.content_path]
    for folder in (ctx.library_path, ctx.kit_folder or kit_shared.KIT_PATH, CLASSES_PATH, shared_content.SHARED_PATH):
        if folder not in folders and ue.assets().does_directory_exist(folder):
            folders.append(folder)
    return folders
