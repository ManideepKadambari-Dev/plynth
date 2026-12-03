from . import FillEntry
from . import common
from . import glazing
from . import wide
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Door", "door"), ("Glass", "glass"), ("Handle", "handle")]
FRAME_DEPTH = 0.12
PANEL_MOST = 0.9
PANEL_THICKNESS = 0.045
PANEL_GAP = 0.006
HINGE_WIDTH = 0.025
HINGE_HEIGHT = 0.12
HINGES = 3
PULL_WIDTH = 0.02
PULL_HEIGHT = 0.3
PULL_V = 1.0


# Makes one folding door, closed: a frame round the inner outline and a row of narrow glazed panels, an even
# number so the folds pair up, none wider than 0.9 metres, with a hinge strip on each joint and a pull on the far
# edge of the last panel. An opening that is not a rectangle gets a frame band and glass. Returns the list of
# made objects.
def build(ctx, floor, opening):
    place, names, slot, bm = wide.start(ctx, floor, opening, PARTS)
    depth = wide.frame_depth(opening, FRAME_DEPTH)
    if not wide.boxy(opening):
        return [wide.fallback(ctx, floor, opening, bm, place, [slot[0], slot[2]], "Door", "door", names, depth, PANEL_MOST)]
    outline, inner = opening["outline"], opening["inner_outline"]
    wide.add_frame(bm, place, outline, inner, depth, slot[0])
    a, b, bottom, top = glazing.bounds(inner)
    thickness = min(PANEL_THICKNESS, depth - 0.01)
    count = max(2, 2 * wide.count_for((b - a) / 2.0, PANEL_MOST))
    width = (b - a - PANEL_GAP * (count - 1)) / count
    hinge_end = opening.get("hinge") == "end"
    for k in range(count):
        left = b - (k + 1) * width - k * PANEL_GAP if hinge_end else a + k * (width + PANEL_GAP)
        wide.add_leaf(bm, place, left, left + width, bottom, top, 0.0, thickness, slot[1], slot[2])
    span = top - bottom
    for k in range(1, count):
        joint = (b - k * (width + PANEL_GAP) + PANEL_GAP / 2.0) if hinge_end else (a + k * (width + PANEL_GAP) - PANEL_GAP / 2.0)
        for h in range(HINGES):
            v = bottom + span * (h + 0.5) / HINGES
            wide.add_fitting(bm, place, joint, v, HINGE_WIDTH, HINGE_HEIGHT, thickness, depth, slot[3], 0.01)
    far = a + wide.STILE / 2.0 if hinge_end else b - wide.STILE / 2.0
    middle = min(max(PULL_V, bottom + PULL_HEIGHT), top - PULL_HEIGHT)
    wide.add_fitting(bm, place, far, middle, PULL_WIDTH, PULL_HEIGHT, thickness, depth, slot[3])
    return [common.finish(ctx, floor, opening, bm, "Door", "door", names)]


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("bifold_door", FillEntry((), build))
