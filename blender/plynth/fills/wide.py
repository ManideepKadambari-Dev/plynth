import math

import bmesh

from . import common
from . import glazing

JAMB = 0.06
FRAME_DEPTH = 0.12
GLASS = 0.008
STILE = 0.05
EPSILON = glazing.EPSILON


# Returns the depth of the frame across the wall: the fill's own depth, kept inside the wall's thickness.
def frame_depth(opening, wanted=FRAME_DEPTH):
    return min(wanted, opening["thickness"] + 0.01)


# Starts a fill: returns the placer, the slot names, the slot index of every part and a new bmesh.
def start(ctx, floor, opening, parts):
    place = common.placer(floor, opening)
    names, slot = common.part_slots(ctx, opening, parts)
    return place, names, slot, bmesh.new()


# Says whether both outlines of an opening are plain rectangles, so the fill can be built from boxes.
def boxy(opening):
    return glazing.is_box(opening["outline"]) and glazing.is_box(opening["inner_outline"])


# Adds the frame of a door: the head and the two jambs between the outline and the inner outline, and a sill
# under the inner outline when it does not reach the bottom of the outline.
def add_frame(bm, place, outline, inner, depth, frame_slot):
    u0, u1, v0, v1 = glazing.bounds(outline)
    a, b, bottom, top = glazing.bounds(inner)
    half = depth / 2.0
    glazing.add_block(bm, place, u0, u1, top, v1, -half, half, frame_slot)
    glazing.add_block(bm, place, u0, a, v0, top, -half, half, frame_slot)
    glazing.add_block(bm, place, b, u1, v0, top, -half, half, frame_slot)
    glazing.add_block(bm, place, a, b, v0, bottom, -half, half, frame_slot)


# Makes the object of a fill that is not built from boxes: the frame band round the inner outline and glass or
# panels across it, split so none is wider than most. Returns the made object.
def fallback(ctx, floor, opening, bm, place, slot, surface, kind, names, depth, most):
    sizes = {"frame_depth": depth, "mullion_width": STILE, "mullion_depth": depth * 0.5, "glass": GLASS, "most": most}
    glazing.add_mullioned(bm, place, opening["outline"], opening["inner_outline"], slot[0], slot[1], sizes)
    return common.finish(ctx, floor, opening, bm, surface, kind, names)


# Adds one framed leaf centred on w: two stiles and two rails round a glass pane, from u0 to u1 and v0 to v1.
# frame_slot takes the stiles and rails, glass_slot the pane.
def add_leaf(bm, place, u0, u1, v0, v1, w, thickness, frame_slot, glass_slot, stile=STILE):
    half = thickness / 2.0
    stile = min(stile, (u1 - u0) / 3.0, (v1 - v0) / 3.0)
    glazing.add_block(bm, place, u0, u0 + stile, v0, v1, w - half, w + half, frame_slot)
    glazing.add_block(bm, place, u1 - stile, u1, v0, v1, w - half, w + half, frame_slot)
    glazing.add_block(bm, place, u0 + stile, u1 - stile, v0, v0 + stile, w - half, w + half, frame_slot)
    glazing.add_block(bm, place, u0 + stile, u1 - stile, v1 - stile, v1, w - half, w + half, frame_slot)
    glass = GLASS / 2.0
    glazing.add_block(bm, place, u0 + stile, u1 - stile, v0 + stile, v1 - stile, w - glass, w + glass, glass_slot)


# Adds a small block on both faces of a leaf of the given thickness, centred on u and v, kept inside the frame's
# depth: a pull, a lock or a hinge. Returns nothing when the depth leaves no room for it.
def add_fitting(bm, place, u, v, width, height, thickness, depth, slot, reach=0.025):
    room = depth / 2.0 - thickness / 2.0
    reach = min(reach, room)
    if reach <= EPSILON:
        return
    half = thickness / 2.0
    u0, u1 = u - width / 2.0, u + width / 2.0
    v0, v1 = v - height / 2.0, v + height / 2.0
    glazing.add_block(bm, place, u0, u1, v0, v1, half, half + reach, slot)
    glazing.add_block(bm, place, u0, u1, v0, v1, -half - reach, -half, slot)


# Returns how many equal parts of at most most a span splits into, at least one.
def count_for(span, most):
    return max(1, int(math.ceil(span / most - EPSILON)))
