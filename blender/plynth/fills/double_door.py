from . import FillEntry
from . import common
from . import glazing
from . import wide
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Door", "door"), ("Glass", "glass"), ("Handle", "handle")]
FRAME_DEPTH = 0.12
LEAF_THICKNESS = 0.045
PANEL_THICKNESS = 0.025
MEETING = 0.01
STILE = 0.1
RAIL = 0.12
MIDDLE_RAIL = 0.14
LOWER_SHARE = 0.4
PULL_WIDTH = 0.02
PULL_HEIGHT = 0.3
PULL_V = 1.0
PULL_INSET = 0.04


# Makes one double door, closed: a frame round the inner outline and two leaves that meet in the middle. Each
# leaf has stiles, a top and bottom rail, a middle rail, a solid panel below it and glass above, and a pull on
# both faces at the meeting stile. An opening that is not a rectangle gets a frame band and glass. Returns the
# list of made objects.
def build(ctx, floor, opening):
    place, names, slot, bm = wide.start(ctx, floor, opening, PARTS)
    depth = wide.frame_depth(opening, FRAME_DEPTH)
    if not wide.boxy(opening):
        return [wide.fallback(ctx, floor, opening, bm, place, [slot[0], slot[2]], "Door", "door", names, depth, 1.6)]
    outline, inner = opening["outline"], opening["inner_outline"]
    wide.add_frame(bm, place, outline, inner, depth, slot[0])
    a, b, bottom, top = glazing.bounds(inner)
    thickness = min(LEAF_THICKNESS, depth - 0.01)
    middle = (a + b) / 2.0
    for u0, u1 in ((a, middle - MEETING / 2.0), (middle + MEETING / 2.0, b)):
        add_leaf(bm, place, u0, u1, bottom, top, thickness, slot)
    height = min(max(PULL_V, bottom + PULL_HEIGHT), top - PULL_HEIGHT)
    for u in (middle - MEETING / 2.0 - PULL_INSET, middle + MEETING / 2.0 + PULL_INSET):
        wide.add_fitting(bm, place, u, height, PULL_WIDTH, PULL_HEIGHT, thickness, depth, slot[3])
    return [common.finish(ctx, floor, opening, bm, "Door", "door", names)]


# Adds one leaf from u0 to u1 and from v0 to v1: stiles, rails, a middle rail, the lower panel and the glass.
def add_leaf(bm, place, u0, u1, v0, v1, thickness, slot):
    half = thickness / 2.0
    stile = min(STILE, (u1 - u0) / 3.0)
    rail = min(RAIL, (v1 - v0) / 6.0)
    mid = v0 + (v1 - v0) * LOWER_SHARE
    mid_rail = min(MIDDLE_RAIL, (v1 - v0) / 6.0)
    glazing.add_block(bm, place, u0, u0 + stile, v0, v1, -half, half, slot[1])
    glazing.add_block(bm, place, u1 - stile, u1, v0, v1, -half, half, slot[1])
    glazing.add_block(bm, place, u0 + stile, u1 - stile, v0, v0 + rail, -half, half, slot[1])
    glazing.add_block(bm, place, u0 + stile, u1 - stile, v1 - rail, v1, -half, half, slot[1])
    glazing.add_block(bm, place, u0 + stile, u1 - stile, mid - mid_rail / 2.0, mid + mid_rail / 2.0, -half, half, slot[1])
    panel = min(PANEL_THICKNESS, thickness) / 2.0
    glazing.add_block(bm, place, u0 + stile, u1 - stile, v0 + rail, mid - mid_rail / 2.0, -panel, panel, slot[1])
    glass = wide.GLASS / 2.0
    glazing.add_block(bm, place, u0 + stile, u1 - stile, mid + mid_rail / 2.0, v1 - rail, -glass, glass, slot[2])


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("double_door", FillEntry((), build))
