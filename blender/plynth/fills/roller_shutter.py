from . import FillEntry
from . import common
from . import glazing
from . import wide
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Door", "door"), ("Handle", "handle")]
FRAME_DEPTH = 0.14
BOX_HEIGHT = 0.3
BOX_SHARE = 0.2
GUIDE_WIDTH = 0.05
SLAT = 0.055
SLAT_GAP = 0.005
SLAT_THICKNESS = 0.02
BAR_HEIGHT = 0.07
BAR_THICKNESS = 0.04
LOCK_WIDTH = 0.1
LOCK_HEIGHT = 0.05


# Makes one roll-up door, closed: a frame round the inner outline, a box across the head, a guide rail down each
# side, horizontal slats from the box down to a bottom bar, and a lock on both faces of the bar. An opening that
# is not a rectangle gets a frame band and panels. Returns the list of made objects.
def build(ctx, floor, opening):
    place, names, slot, bm = wide.start(ctx, floor, opening, PARTS)
    depth = wide.frame_depth(opening, FRAME_DEPTH)
    if not wide.boxy(opening):
        return [wide.fallback(ctx, floor, opening, bm, place, [slot[0], slot[1]], "Door", "door", names, depth, 2.4)]
    outline, inner = opening["outline"], opening["inner_outline"]
    wide.add_frame(bm, place, outline, inner, depth, slot[0])
    a, b, bottom, top = glazing.bounds(inner)
    half = depth / 2.0
    box = min(BOX_HEIGHT, (top - bottom) * BOX_SHARE)
    guide = min(GUIDE_WIDTH, (b - a) / 4.0)
    glazing.add_block(bm, place, a, b, top - box, top, -half, half, slot[0])
    glazing.add_block(bm, place, a, a + guide, bottom, top - box, -half, half, slot[0])
    glazing.add_block(bm, place, b - guide, b, bottom, top - box, -half, half, slot[0])
    bar = min(BAR_HEIGHT, (top - bottom) / 4.0)
    thick = min(BAR_THICKNESS, depth - 0.01)
    glazing.add_block(bm, place, a + guide, b - guide, bottom, bottom + bar, -thick / 2.0, thick / 2.0, slot[1])
    low, high = bottom + bar, top - box
    count = max(1, int((high - low) / (SLAT + SLAT_GAP)))
    pitch = (high - low) / count
    slat = pitch - SLAT_GAP
    thin = min(SLAT_THICKNESS, depth - 0.01)
    for k in range(count):
        v0 = low + k * pitch + SLAT_GAP / 2.0
        glazing.add_block(bm, place, a + guide, b - guide, v0, v0 + slat, -thin / 2.0, thin / 2.0, slot[1])
    wide.add_fitting(bm, place, (a + b) / 2.0, bottom + bar / 2.0, LOCK_WIDTH, LOCK_HEIGHT, thick, depth, slot[2], 0.02)
    return [common.finish(ctx, floor, opening, bm, "Door", "door", names)]


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("roller_shutter", FillEntry((), build))
