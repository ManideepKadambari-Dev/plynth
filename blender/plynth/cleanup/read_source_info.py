import os

from . import Step
from ..importers import format_for_file, source_info
from ..registry import CLEANUP_STEPS

ORDER = 11


# Returns the documentation, comment and custom data of a USD file's own layer, read with the USD library Blender
# brings. Only the layer is opened, never the whole stage, so a large file costs nothing.
def read_usd_layer(path):
    from pxr import Sdf
    layer = Sdf.Layer.FindOrOpen(path)
    if layer is None:
        return "", "", {}
    return layer.documentation, layer.comment, dict(layer.customLayerData)


# Returns the model file that was read and its format: the one picked inside a zip, else the job's own file.
def model_of(ctx):
    source = ctx.params["source"]
    picked = ctx.state.get("picked_file")
    if source["format"] == "zip" and picked:
        path = os.path.join(ctx.work_folder, "unpacked", *picked.split("/"))
        return path, format_for_file(picked)
    return source["file"], source["format"]


# Notes what the model's own files say about its title, author, license and address, for the result. A zip is
# searched for a license file and a readme, and so is the folder the user picked. A Fab zip is left alone: its
# importer knows its license. Nothing here can fail the job.
def run(ctx):
    if ctx.params["source"]["format"] == "fab":
        return
    try:
        path, model_format = model_of(ctx)
        folders = []
        if ctx.params["source"]["format"] == "zip":
            folders.append(os.path.join(ctx.work_folder, "unpacked"))
        if ctx.params.get("source_folder"):
            folders.append(ctx.params["source_folder"])
        found = source_info.collect(path, model_format, folders, read_usd_layer)
    except Exception as error:
        print("The source's own notes could not be read: %s" % error)
        return
    if found:
        ctx.state["source_info"] = found


CLEANUP_STEPS.register("read_source_info", Step(ORDER, "Reading the model's notes", run))
