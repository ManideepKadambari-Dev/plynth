import os

import bmesh

from . import Step, count, report
from .. import fills as fills_package
from ..fills import common, corner
from .. import meshes, registry
from ..registry import BUILD_STEPS, OPENING_FILLS

ORDER = 26
FRAME_PROUD = 0.005
FRAME_DEPTH = 0.07
FRAME_DEPTHS = {"fixed_window": 0.07, "window": 0.07, "glass_wall": 0.09, "sliding_door": 0.12, "garage_door": 0.12,
                "roller_shutter": 0.14, "bifold_door": 0.12, "double_door": 0.12, "shop_front": 0.1}
KEPT_IN_WALL = ("sliding_door", "garage_door", "roller_shutter", "bifold_door", "double_door")


# Returns the fill entry that serves an opening type, or None.
def entry_for(opening_type):
    for _, entry in OPENING_FILLS.all():
        if opening_type in entry.types:
            return entry
    return None


# Returns the fill entry of an opening: the one its fill names when that is registered, otherwise its type's own.
def entry_of(opening):
    fill = opening.get("fill")
    entry = OPENING_FILLS.get(fill) if fill else None
    return entry or entry_for(opening["type"])


# Fits a door or a window into every opening of that type. Skipped when the settings say not to fill openings.
# An opening whose catalog asset file is there is left for the opening_assets step, which builds this fill after
# all when the asset does not load. A ruined opening (core Ruins.h) gets no fill.
def run(ctx):
    registry.discover(fills_package)
    if not ctx.params["settings"]["fill_openings"]:
        return
    asset_files = {a["id"]: a.get("blend_file") for a in ctx.params.get("assets", [])}
    for floor in ctx.params["floors"]:
        for opening in floor["openings"]:
            if opening.get("ruined"):
                continue
            asset = opening.get("asset")
            if asset and asset_files.get(asset["id"]) and os.path.isfile(asset_files[asset["id"]]):
                continue
            build_fill(ctx, floor, opening)


# Builds the fill of one opening and counts it. Returns true when a fill was made.
def build_fill(ctx, floor, opening):
    entry = entry_of(opening)
    if entry is None:
        return False
    if not opening["inner_outline"]:
        report(ctx, "fill_failed", "warning", "The opening is too small for a frame.", floor["id"], opening["id"])
        return False
    try:
        moved = at_depth(opening)
        made = list(entry.build(ctx, floor, moved))
        if opening.get("corner"):
            made += corner.build(ctx, floor, moved, opening.get("depth") or 0.0)
    except Exception as error:
        report(ctx, "fill_failed", "warning", "The fill could not be made: %s" % error, floor["id"], opening["id"])
        return False
    if made:
        count(ctx, "fills", floor=floor["id"])
    return bool(made)


# Returns the opening with its middle moved across the wall by its depth (metres along "right" from the centre
# line), which is where a fill or a frame is built. An opening with no depth is returned as it is.
def at_depth(opening):
    depth = opening.get("depth") or 0.0
    if not depth:
        return opening
    moved = dict(opening)
    moved["centre"] = [opening["centre"][0] + opening["right"][0] * depth,
                       opening["centre"][1] + opening["right"][1] * depth]
    return moved


# Returns how deep, across the wall, the frame of an opening is: the door frame stands a little proud of the
# wall, the others have the depth their fill gives its frame.
def frame_depth(opening):
    key = opening.get("fill") or opening.get("type")
    if key == "door":
        return opening["thickness"] + 2.0 * FRAME_PROUD
    if key in KEPT_IN_WALL:
        return min(FRAME_DEPTHS[key], opening["thickness"] + 0.01)
    return FRAME_DEPTHS.get(key, FRAME_DEPTH)


# Builds only the frame of an opening, the band between its outline and its inner outline in the frame slot, at
# its depth, for the opening of a catalog asset that Plynth frames. Returns true when the frame was made.
def build_frame(ctx, floor, opening):
    if not opening.get("inner_outline"):
        report(ctx, "fill_failed", "warning", "The opening is too small for a frame.", floor["id"], opening["id"])
        return False
    try:
        moved = at_depth(opening)
        place = common.placer(floor, moved)
        names, slot = common.part_slots(ctx, moved, [("Frame", "frame")])
        bm = bmesh.new()
        ring, holes = common.frame_band(moved["outline"], moved["inner_outline"])
        half = frame_depth(moved) / 2.0
        meshes.add_prism_uv(bm, ring, holes, -half, half, place, slot[0])
        kind = "door" if moved.get("type") == "door" else "window"
        common.finish(ctx, floor, moved, bm, "Frame", kind, names)
    except Exception as error:
        report(ctx, "fill_failed", "warning", "The frame could not be made: %s" % error, floor["id"], opening["id"])
        return False
    return True


BUILD_STEPS.register("opening_fills", Step(ORDER, "Fitting doors and windows", run))
