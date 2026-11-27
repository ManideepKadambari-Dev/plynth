import math

import bmesh

from . import FillEntry
from . import common
from . import glazing
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Door", "door"), ("Glass", "glass"), ("Handle", "handle")]
FRAME_DEPTH = 0.12
TRACK_HEIGHT = 0.02
RAIL_HEIGHT = 0.01
RAIL_WIDTH = 0.008
PANEL_FRAME = 0.05
PANEL_THICKNESS = 0.035
PANEL_MOST = 1.5
OVERLAP = 0.05
GLASS = 0.008
HANDLE_WIDTH = 0.02
HANDLE_LENGTH = 0.3
HANDLE_V = 1.0
HANDLE_INSET = 0.025
SIZES = {"frame_depth": FRAME_DEPTH, "mullion_width": PANEL_FRAME, "mullion_depth": PANEL_THICKNESS, "glass": GLASS,
         "most": PANEL_MOST}


# Makes one sliding door, closed: a thin frame between the outline and the inner outline with a track along the
# bottom, and glass leaves inside the inner outline on two lanes, each overlapping the next. The leaf at the
# hinge jamb is fixed on the lane away from the swing side, the next one slides on the swing side, and a wider
# door gets more leaves so none is wider than 1.5 metres. The leaf farthest from the hinge has a pull handle on
# both faces. An opening that is not a rectangle gets a frame band and glass. Returns the list of made objects.
def build(ctx, floor, opening):
    place = common.placer(floor, opening)
    names, slot = common.part_slots(ctx, opening, PARTS)
    bm = bmesh.new()
    depth = min(FRAME_DEPTH, opening["thickness"] + 0.01)
    outline, inner = opening["outline"], opening["inner_outline"]
    if glazing.is_box(outline) and glazing.is_box(inner):
        add_frame(bm, place, outline, inner, depth, slot[0])
        add_leaves(bm, place, inner, depth, opening.get("hinge") == "end", opening.get("swing") == "right", slot)
    else:
        sizes = dict(SIZES, frame_depth=depth)
        glazing.add_mullioned(bm, place, outline, inner, slot[0], slot[2], sizes)
    return [common.finish(ctx, floor, opening, bm, "Door", "door", names)]


# Returns the w of the middle of the lane on the swing side and of the other lane.
def lanes(depth, swing_right):
    side = depth / 4.0 if swing_right else -depth / 4.0
    return side, -side


# Adds the head, the two jambs and any sill between the outline and the inner outline, the track plate along the
# bottom of the inner outline and one low rail under each lane.
def add_frame(bm, place, outline, inner, depth, frame_slot):
    u0, u1, v0, v1 = glazing.bounds(outline)
    a, b, bottom, top = glazing.bounds(inner)
    half = depth / 2.0
    glazing.add_block(bm, place, u0, u1, top, v1, -half, half, frame_slot)
    glazing.add_block(bm, place, u0, a, v0, top, -half, half, frame_slot)
    glazing.add_block(bm, place, b, u1, v0, top, -half, half, frame_slot)
    glazing.add_block(bm, place, a, b, v0, bottom, -half, half, frame_slot)
    glazing.add_block(bm, place, a, b, bottom, bottom + TRACK_HEIGHT, -half, half, frame_slot)
    rail = bottom + TRACK_HEIGHT
    for w in lanes(depth, True):
        glazing.add_block(bm, place, a, b, rail, rail + RAIL_HEIGHT, w - RAIL_WIDTH / 2.0, w + RAIL_WIDTH / 2.0,
                          frame_slot)


# Returns how many leaves a door of this clear width gets: two, more so none is wider than the most.
def leaf_count(span):
    return max(2, int(math.ceil((span + OVERLAP) / PANEL_MOST - glazing.EPSILON)))


# Adds the leaves inside the inner outline, from the rails up to its top. Counted from the hinge jamb, the first
# leaf runs on the lane away from the swing side and the lanes then take turns, so two leaves that overlap never
# touch.
def add_leaves(bm, place, inner, depth, hinge_end, swing_right, slot):
    a, b, bottom, top = glazing.bounds(inner)
    bottom += TRACK_HEIGHT + RAIL_HEIGHT
    count = leaf_count(b - a)
    width = (b - a + OVERLAP * (count - 1)) / count
    thickness = min(PANEL_THICKNESS, depth / 2.0 - 0.005)
    sliding, fixed = lanes(depth, swing_right)
    for k in range(count):
        left = b - width - k * (width - OVERLAP) if hinge_end else a + k * (width - OVERLAP)
        w = fixed if k % 2 == 0 else sliding
        add_leaf(bm, place, left, left + width, bottom, top, w, thickness, slot)
    far = a + PANEL_FRAME / 2.0 if hinge_end else b - PANEL_FRAME / 2.0
    last = fixed if (count - 1) % 2 == 0 else sliding
    add_handle(bm, place, far, bottom, top, last, thickness, depth, slot[3])


# Adds one leaf: two stiles and two rails round a glass pane, centred on w.
def add_leaf(bm, place, u0, u1, v0, v1, w, thickness, slot):
    half = thickness / 2.0
    frame = min(PANEL_FRAME, (u1 - u0) / 3.0, (v1 - v0) / 3.0)
    glazing.add_block(bm, place, u0, u0 + frame, v0, v1, w - half, w + half, slot[1])
    glazing.add_block(bm, place, u1 - frame, u1, v0, v1, w - half, w + half, slot[1])
    glazing.add_block(bm, place, u0 + frame, u1 - frame, v0, v0 + frame, w - half, w + half, slot[1])
    glazing.add_block(bm, place, u0 + frame, u1 - frame, v1 - frame, v1, w - half, w + half, slot[1])
    glass = GLASS / 2.0
    glazing.add_block(bm, place, u0 + frame, u1 - frame, v0 + frame, v1 - frame, w - glass, w + glass, slot[2])


# Adds an upright pull handle on both faces of a leaf's stile at u, kept inside the frame's depth.
def add_handle(bm, place, u, bottom, top, w, thickness, depth, handle_slot):
    middle = min(max(HANDLE_V, bottom + HANDLE_LENGTH), top - HANDLE_LENGTH)
    v0, v1 = middle - HANDLE_LENGTH / 2.0, middle + HANDLE_LENGTH / 2.0
    if v0 < bottom or v1 > top:
        return
    half = thickness / 2.0
    reach = min(HANDLE_INSET, depth / 2.0 - abs(w) - half)
    if reach <= glazing.EPSILON:
        return
    u0, u1 = u - HANDLE_WIDTH / 2.0, u + HANDLE_WIDTH / 2.0
    glazing.add_block(bm, place, u0, u1, v0, v1, w + half, w + half + reach, handle_slot)
    glazing.add_block(bm, place, u0, u1, v0, v1, w - half - reach, w - half, handle_slot)


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("sliding_door", FillEntry((), build))
