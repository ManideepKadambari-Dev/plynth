import bmesh

from . import FillEntry
from . import common
from . import glazing
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Glass", "glass")]
SIZES = {"frame_depth": 0.07, "mullion_width": 0.04, "mullion_depth": 0.05, "glass": 0.006, "most": 1.2}


# Makes one fixed window: the frame band, upright mullions so no pane is wider than 1.2 metres and a fixed pane
# of glass between them. Returns the list of made objects.
def build(ctx, floor, opening):
    place = common.placer(floor, opening)
    names, slot = common.part_slots(ctx, opening, PARTS)
    bm = bmesh.new()
    glazing.add_mullioned(bm, place, opening["outline"], opening["inner_outline"], slot[0], slot[1], SIZES)
    return [common.finish(ctx, floor, opening, bm, "Window", "window", names)]


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("fixed_window", FillEntry((), build))
