import unreal

from . import ue
from .errors import LinkError


# The most files one import call takes, so a large send does not hold every source file in memory at once.
BATCH_FILES = 32


# Makes one import task of a file into a content folder, over the same asset paths when they exist.
def make_task(filename, folder, name, options=None, factory=None):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", filename)
    task.set_editor_property("destination_path", folder)
    task.set_editor_property("destination_name", name or "")
    task.set_editor_property("replace_existing", True)
    ue.try_set(task, "replace_existing_settings", True)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", False)
    if options is not None:
        task.set_editor_property("options", options)
    if factory is not None:
        task.set_editor_property("factory", factory)
    return task


# Runs several import tasks in one call and returns, for each task, the package paths it made or updated.
def run_tasks(tasks):
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    return [[ue.package_path(path) for path in (ue.try_get(task, "imported_object_paths", []) or [])] for task in tasks]


# Runs one import task into a content folder and returns the package paths it made or updated.
def run_task(filename, folder, name, options=None, factory=None):
    return run_tasks([make_task(filename, folder, name, options, factory)])[0]


# Splits a list into runs of at most BATCH_FILES items.
def batches(items):
    return [items[start:start + BATCH_FILES] for start in range(0, len(items), BATCH_FILES)]


# Deletes what an import made beside the expected assets (materials or textures it brought from the file),
# leaving anything that was there before it.
def drop_side_products(made, expected, existed_before):
    for path in made:
        if path not in expected and path not in existed_before:
            if not ue.delete(path):
                ue.warn("could not delete %s, which the import made beside the meshes" % path)


# Imports one image as a texture asset over the same path when it exists, and returns the texture.
def import_texture(filename, folder, name):
    ue.make_folder(folder)
    path = folder + "/" + name
    existed_before = set(ue.list_folder(folder, False))
    # No factory is set, so the engine picks its texture importer, which handles every image format.
    made = run_task(filename, folder, name)
    drop_side_products(made, {path}, existed_before)
    texture = ue.load(path)
    if not isinstance(texture, unreal.Texture):
        raise LinkError("material_failed", "Unreal Engine could not import the texture %s." % filename)
    return texture


# Imports several images as texture assets of one folder, over the same paths when they exist, with one import call
# for each batch. files is a list of (filename, name). A batch call that fails, or a texture missing after it, is
# imported again on its own with import_texture, which says so. Returns the textures in order.
def import_textures(folder, files):
    out = []
    for batch in batches(list(files)):
        out += import_texture_batch(folder, batch)
    return out


# Imports one batch of images in one call. See import_textures.
def import_texture_batch(folder, files):
    if len(files) <= 1:
        return [import_texture(filename, folder, name) for filename, name in files]
    ue.make_folder(folder)
    existed_before = set(ue.list_folder(folder, False))
    expected = set(folder + "/" + name for _, name in files)
    try:
        made = run_tasks([make_task(filename, folder, name) for filename, name in files])
    except Exception as error:
        ue.warn("importing %d textures in one call did not work (%s), so each is imported on its own" % (len(files), error))
        return [import_texture(filename, folder, name) for filename, name in files]
    drop_side_products([path for paths in made for path in paths], expected, existed_before)
    out = []
    for filename, name in files:
        texture = ue.load(folder + "/" + name)
        if not isinstance(texture, unreal.Texture):
            ue.warn("%s was not there after the import of several textures at once, so it is imported on its own"
                    % filename)
            texture = import_texture(filename, folder, name)
        out.append(texture)
    return out
