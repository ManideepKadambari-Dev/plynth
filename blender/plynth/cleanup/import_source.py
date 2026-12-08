import os

from . import Step
from .. import registry, scene
from .. import importers as importers_package
from ..jobs import WorkerError
from ..registry import CLEANUP_STEPS

ORDER = 10


# Returns the folders the texture search looks in: the model's own folder, then each folder of the job that
# exists and is not already listed (the sibling textures of Chair/source/chair.fbx sit in Chair/textures).
def search_folders(model_file, extra):
    folders = [os.path.dirname(os.path.abspath(model_file))]
    seen = {os.path.normcase(folders[0])}
    for folder in extra:
        absolute = os.path.abspath(folder)
        if os.path.isdir(absolute) and os.path.normcase(absolute) not in seen:
            seen.add(os.path.normcase(absolute))
            folders.append(absolute)
    return folders


# Empties the scene and reads the model file with the importer of its format.
def run(ctx):
    source = ctx.params["source"]
    path = source["file"]
    registry.discover(importers_package)
    importer = registry.IMPORTERS.get(source["format"])
    if importer is None:
        raise WorkerError("unsupported_format", "The file format '%s' is not supported." % source["format"])
    if not os.path.isfile(path):
        raise WorkerError("import_failed", "The file %s does not exist." % path)
    ctx.state["picked_file"] = None
    ctx.state["search_folders"] = search_folders(path, ctx.params.get("search_folders", []))
    scene.clear_scene()
    try:
        importer.load(ctx, path)
    except WorkerError:
        raise
    except Exception as error:
        raise WorkerError("import_failed", "Blender could not read %s: %s" % (os.path.basename(path), error))


CLEANUP_STEPS.register("import_source", Step(ORDER, "Reading the model", run))
