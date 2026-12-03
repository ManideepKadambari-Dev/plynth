from . import FillEntry
from . import common
from . import glazing
from . import wide
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Door", "door"), ("Glass", "glass"), ("Handle", "handle")]
FRAME_DEPTH = 0.12
SECTION = 0.5
GAP = 0.01
THICKNESS = 0.04
WINDOW_WIDTH = 1.8
WINDOW_ROWS = 1
HANDLE_WIDTH = 0.3
HANDLE_HEIGHT = 0.03


# Makes one sectional door, closed: a frame round the inner outline and horizontal panels one above the other,
# each as wide as the opening, with a small gap between them. The top panel is a framed glass strip when the door
# is wide enough. A pull bar on both faces of the lowest panel. An opening that is not a rectangle gets a frame
# band and panels split into leaves. Returns the list of made objects.
def build(ctx, floor, opening):
    place, names, slot, bm = wide.start(ctx, floor, opening, PARTS)
    depth = wide.frame_depth(opening, FRAME_DEPTH)
    if not wide.boxy(opening):
        return [wide.fallback(ctx, floor, opening, bm, place, [slot[0], slot[1]], "Door", "door", names, depth, 2.4)]
    outline, inner = opening["outline"], opening["inner_outline"]
    wide.add_frame(bm, place, outline, inner, depth, slot[0])
    a, b, bottom, top = glazing.bounds(inner)
    thickness = min(THICKNESS, depth / 2.0)
    count = max(2, int(round((top - bottom) / SECTION)))
    height = ((top - bottom) - GAP * (count - 1)) / count
    for k in range(count):
        v0 = bottom + k * (height + GAP)
        v1 = v0 + height
        if k == count - 1 and b - a >= WINDOW_WIDTH and height >= 0.3:
            wide.add_leaf(bm, place, a, b, v0, v1, 0.0, thickness, slot[1], slot[2], 0.06)
        else:
            glazing.add_block(bm, place, a, b, v0, v1, -thickness / 2.0, thickness / 2.0, slot[1])
    middle = bottom + height / 2.0
    wide.add_fitting(bm, place, (a + b) / 2.0, middle, HANDLE_WIDTH, HANDLE_HEIGHT, thickness, depth, slot[3])
    return [common.finish(ctx, floor, opening, bm, "Door", "door", names)]


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("garage_door", FillEntry((), build))
