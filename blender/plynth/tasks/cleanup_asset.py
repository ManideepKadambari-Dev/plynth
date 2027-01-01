import os

import bpy

from .. import cleanup as cleanup_package
from .. import mounts
from .. import registry
from ..jobs import WorkerError, progress
from ..registry import TASKS

BAKE_SIZES = (0, 256, 512, 1024, 2048, 4096, 8192)
NORMAL_CHOICES = ("auto", "opengl", "directx")


# Checks the params of the job and fills in nothing: a missing or wrong field is a bad_job.
def check_params(params):
    source = params.get("source")
    if not isinstance(source, dict) or not isinstance(source.get("file"), str) or not source.get("file"):
        raise WorkerError("bad_job", "The job has no source file.")
    if not isinstance(source.get("format"), str):
        raise WorkerError("bad_job", "The job has no source format.")
    for key in ("asset_id", "output_folder"):
        if not isinstance(params.get(key), str) or not params[key]:
            raise WorkerError("bad_job", "The job has no %s." % key)
    scale = params.get("scale", 1.0)
    if isinstance(scale, bool) or not isinstance(scale, (int, float)) or scale <= 0:
        raise WorkerError("bad_job", "The scale must be above zero.")
    for key in ("rotate_x", "rotate_y", "rotate_z"):
        if params.get(key, 0) not in (0, 90, 180, 270):
            raise WorkerError("bad_job", "The rotation must be 0, 90, 180 or 270.")
    if not isinstance(params.get("surface_bake", False), bool):
        raise WorkerError("bad_job", "surface_bake must be true or false.")
    if not isinstance(params.get("convert_glb", False), bool):
        raise WorkerError("bad_job", "convert_glb must be true or false.")
    if not isinstance(params.get("triangle_warning"), int):
        raise WorkerError("bad_job", "The job has no triangle warning limit.")
    if params.get("bake_size", 0) not in BAKE_SIZES:
        raise WorkerError("bad_job", "The bake size must be 0 (match the source), 256, 512, 1024, 2048, 4096 or "
                          "8192.")
    if params.get("normal", "auto") not in NORMAL_CHOICES:
        raise WorkerError("bad_job", "normal must be auto, opengl or directx.")
    if params.get("missing_images", "neutral") != "neutral":
        raise WorkerError("bad_job", "missing_images must be neutral when it is given.")
    folders = params.get("search_folders", [])
    if not isinstance(folders, list) or not all(isinstance(f, str) and f for f in folders):
        raise WorkerError("bad_job", "search_folders must be a list of folder paths.")
    if not isinstance(params.get("source_folder", ""), str):
        raise WorkerError("bad_job", "source_folder must be a folder path.")
    if not isinstance(params.get("thumbnail"), dict):
        raise WorkerError("bad_job", "The job has no thumbnail settings.")
    mounts.check_request(params.get("mount"), True)


# Writes asset.glb, asset-glb.json and textures/ beside the saved asset.blend in this same Blender session, with the
# maps the cleanup just made. It runs last because it empties the session. A failure is the warning glb_failed: the
# asset still imports and is converted later.
def convert_to_glb(ctx):
    from ..jobs import Context
    from . import convert_asset_glb
    output = ctx.params["output_folder"]
    materials = []
    for entry in ctx.state.get("material_maps", []):
        maps = {channel: item["file"] for channel, item in entry["maps"].items() if item.get("file")}
        listed = {"name": entry["name"], "maps": maps}
        if entry.get("uv_map"):
            listed["uv_map"] = entry["uv_map"]
        if entry.get("surface"):
            listed["surface"] = entry["surface"]
        for said in ("two_sided", "alpha_mode", "alpha_cutoff"):
            if said in entry:
                listed[said] = entry[said]
        materials.append(listed)
    inner = Context(ctx.job)
    inner.warnings = ctx.warnings
    inner.params = {"asset_id": ctx.params["asset_id"], "asset_folder": output,
                    "source_file": os.path.join(output, "asset.blend"), "collection": ctx.params["asset_id"],
                    "output_folder": output, "materials": materials, "glows": []}
    try:
        # The asset is appended from asset.blend, which cannot be done while it is the open file, so the session
        # starts again empty first.
        bpy.ops.wm.read_factory_settings(use_empty=True)
        convert_asset_glb.run(inner)
    except Exception as error:
        ctx.warn("glb_failed", "asset.glb could not be written: %s" % error)
        return None
    return inner.output


# Cleans a model to the asset conventions, saves it, measures it and renders its thumbnail.
def run(ctx):
    check_params(ctx.params)
    registry.discover(cleanup_package)
    steps = sorted(registry.CLEANUP_STEPS.all(), key=lambda pair: pair[1].order)
    ctx.state["thumbnail"] = {"file": None, "engine": None, "error": None}
    wants_thumbnail = bool(ctx.params["thumbnail"].get("render", True))
    if wants_thumbnail and registry.CLEANUP_STEPS.get("render_thumbnail") is None:
        ctx.state["thumbnail"]["error"] = "Thumbnail step not installed"

    for index, (step_id, step) in enumerate(steps, start=1):
        progress(step_id, index, len(steps), step.message)
        step.run(ctx)

    ctx.output = {
        "blend_file": "asset.blend",
        "fbx_file": ctx.state.get("fbx_file"),
        "picked_file": ctx.state.get("picked_file"),
        "size": ctx.state["size"],
        "triangles": ctx.state["triangles"],
        "objects": ctx.state["objects"],
        "materials": ctx.state["materials"],
        "textures": ctx.state["textures"],
        "missing_textures": ctx.state["missing_textures"],
        "material_maps": ctx.state.get("material_maps", []),
        "thumbnail": ctx.state["thumbnail"],
        "supports": ctx.state.get("supports", []),
        "parts": ctx.state.get("parts", []),
    }
    if "pieces" in ctx.state:
        ctx.output["pieces"] = ctx.state["pieces"]
    if "look" in ctx.state:
        ctx.output["look"] = ctx.state["look"]
    if ctx.state.get("collision_hulls"):
        ctx.output["collision_hulls"] = ctx.state["collision_hulls"]
    if "mount" in ctx.state:
        ctx.output["mount"] = ctx.state["mount"]
    if ctx.state.get("source_info"):
        ctx.output["source_info"] = ctx.state["source_info"]
    if ctx.params.get("convert_glb"):
        made = convert_to_glb(ctx)
        if made:
            ctx.output["glb_file"] = made["glb_file"]
            ctx.output["glb_manifest_file"] = made["manifest_file"]


TASKS.register("cleanup_asset", run)
