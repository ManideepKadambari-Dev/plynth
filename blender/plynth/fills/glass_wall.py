import bmesh

from . import FillEntry
from . import common
from . import glazing
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Glass", "glass")]
FRAME_WIDTH = 0.04
FRAME_DEPTH = 0.09
MULLION_WIDTH = 0.035
GLASS = 0.01
SPACING = 1.2
SIZES = {"frame_depth": FRAME_DEPTH, "mullion_width": MULLION_WIDTH, "mullion_depth": FRAME_DEPTH, "glass": GLASS,
         "most": SPACING}


# Makes one glass wall: a slim frame round the opening, slim upright mullions so no pane is wider than the
# spacing, and the glass between them. At a corner jamb (the opening's corner field) the post is left out and
# the glass, head and sill run on to the joint with the other wall's glass. An opening that is not a rectangle
# gets the frame band and mullions without corner glass. Returns the list of made objects.
def build(ctx, floor, opening):
    place = common.placer(floor, opening)
    names, slot = common.part_slots(ctx, opening, PARTS)
    bm = bmesh.new()
    if glazing.is_box(opening["outline"]):
        add_box_wall(bm, place, opening["outline"], glazing.corner_ends(floor, opening), slot[0], slot[1])
    else:
        glazing.add_mullioned(bm, place, opening["outline"], opening["inner_outline"], slot[0], slot[1], SIZES)
    return [common.finish(ctx, floor, opening, bm, "Window", "window", names)]


# Adds the frame, mullions and glass of a rectangular glass wall. corners holds the joint functions of the start
# and the end, None where the end has its own post.
def add_box_wall(bm, place, outline, corners, frame_slot, glass_slot):
    u0, u1, v0, v1 = glazing.bounds(outline)
    start, end = corners
    frame = FRAME_DEPTH / 2.0
    glazing.add_block(bm, place, u0, u1, v1 - FRAME_WIDTH, v1, -frame, frame, frame_slot, start, end)
    glazing.add_block(bm, place, u0, u1, v0, v0 + FRAME_WIDTH, -frame, frame, frame_slot, start, end)
    low, high = v0 + FRAME_WIDTH, v1 - FRAME_WIDTH
    if start is None:
        glazing.add_block(bm, place, u0, u0 + FRAME_WIDTH, low, high, -frame, frame, frame_slot)
    if end is None:
        glazing.add_block(bm, place, u1 - FRAME_WIDTH, u1, low, high, -frame, frame, frame_slot)
    a = start(0.0) if start else u0 + FRAME_WIDTH
    b = end(0.0) if end else u1 - FRAME_WIDTH
    lines = glazing.divisions(a, b, glazing.part_count(b - a, SPACING))
    bar = MULLION_WIDTH / 2.0
    for u in lines:
        glazing.add_block(bm, place, u - bar, u + bar, low, high, -frame, frame, frame_slot)
    edges = [a] + lines + [b]
    glass = GLASS / 2.0
    for k in range(len(edges) - 1):
        first, last = k == 0, k == len(edges) - 2
        left = edges[k] + (0.0 if first else bar)
        right = edges[k + 1] - (0.0 if last else bar)
        glazing.add_block(bm, place, left, right, low, high, -glass, glass, glass_slot,
                          start if first else None, end if last else None)


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("glass_wall", FillEntry((), build))
