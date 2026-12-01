import os

import bpy

from . import Step, count, opening_fills, report
from ..registry import BUILD_STEPS

ORDER = 65


# Places the catalog door or window of every opening that names one, as an instance of the asset's collection
# at the placement core worked out. An asset that did not load gives a warning and gets the fill Plynth builds,
# unless the fills step already made one because the asset file was missing.
def run(ctx):
    loaded = ctx.state.get("asset_collections", {})
    for floor in ctx.params["floors"]:
        for opening in floor.get("openings", []):
            asset = opening.get("asset")
            if not asset:
                continue
            collection = loaded.get(asset["id"])
            if collection is None:
                report(ctx, "fill_asset_failed", "warning",
                       "The %s asset %s could not be loaded, so the built fill is used." % (opening.get("type", "opening"),
                                                                                           asset["id"]),
                       floor["id"], opening["id"])
                fill_after_all(ctx, floor, opening)
                continue
            try:
                place(ctx, floor, opening, asset, collection)
            except Exception as error:
                report(ctx, "fill_asset_failed", "warning", "The asset of opening %s could not be placed: %s" % (
                    opening["id"], error), floor["id"], opening["id"])
                continue
            count(ctx, "opening_assets")
            place_repeats(ctx, floor, opening, loaded)
            if opening.get("plynth_frame"):
                opening_fills.build_frame(ctx, floor, opening)


# Places the other copies of a repeat fit, each like the first, one instance empty each, left to right. A copy
# that cannot be placed gives a warning and the others carry on.
def place_repeats(ctx, floor, opening, loaded):
    for k, asset in enumerate(opening.get("asset_repeats") or []):
        collection = loaded.get(asset["id"])
        try:
            if collection is None:
                raise ValueError("it did not load")
            place(ctx, floor, opening, asset, collection, k + 2)
        except Exception as error:
            report(ctx, "fill_asset_failed", "warning", "Copy %d of the asset of opening %s could not be placed: %s" % (
                k + 2, opening["id"], error), floor["id"], opening["id"])
            continue
        count(ctx, "opening_assets")


# Builds the fill of an opening whose asset did not load, when the fills step left it out for the asset.
def fill_after_all(ctx, floor, opening):
    if "settings" not in ctx.params or not ctx.params["settings"].get("fill_openings"):
        return
    asset_files = {a["id"]: a.get("blend_file") for a in ctx.params.get("assets", [])}
    path = asset_files.get(opening["asset"]["id"])
    if path and os.path.isfile(path):
        opening_fills.build_fill(ctx, floor, opening)


# Makes the instance empty of one opening's asset: location, turn about Z and scale from the job. A negative x
# scale mirrors a door that hangs on the other jamb. Copy 1 is the opening's asset, the later copies are its
# repeats; the depth across the wall is already in the location.
def place(ctx, floor, opening, asset, collection, copy=1):
    name = "%s_%s" % (asset["id"], opening["id"])
    empty = bpy.data.objects.new(name if copy == 1 else "%s_%d" % (name, copy), None)
    empty.empty_display_type = "PLAIN_AXES"
    empty.empty_display_size = 0.1
    empty.instance_type = "COLLECTION"
    empty.instance_collection = collection
    empty.location = tuple(asset["location"])
    empty.rotation_euler = (0.0, 0.0, asset["rotation_z"])
    empty.scale = tuple(asset["scale"])
    empty["plynth_id"] = opening["id"]
    empty["plynth_kind"] = "window" if opening.get("type") == "window" else "door"
    empty["plynth_asset"] = asset["id"]
    ctx.state["collections"][floor["id"]].objects.link(empty)
    if copy == 1:
        ctx.state.setdefault("opening_assets", {})[opening["id"]] = empty.name
    else:
        ctx.state.setdefault("opening_asset_repeats", {}).setdefault(opening["id"], []).append(empty.name)


BUILD_STEPS.register("opening_assets", Step(ORDER, "Fitting catalog doors and windows", run))
