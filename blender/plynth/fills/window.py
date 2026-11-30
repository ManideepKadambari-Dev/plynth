import bmesh

from . import FillEntry
from . import common
from .. import meshes
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Glass", "glass")]
FRAME_DEPTH = 0.07
GLASS_THICKNESS = 0.006


# Makes one window: a frame band seven centimetres deep and a thin glass pane inside the inner outline. The pane
# is marked so the export can make it a sash that swings on its hinge side. Returns the list of made objects.
def build(ctx, floor, opening):
    place = common.placer(floor, opening)
    names, slot = common.part_slots(ctx, opening, PARTS)
    bm = bmesh.new()
    common.new_leaf_layer(bm)
    ring, holes = common.frame_band(opening["outline"], opening["inner_outline"])
    meshes.add_prism_uv(bm, ring, holes, -FRAME_DEPTH / 2.0, FRAME_DEPTH / 2.0, place, slot[0])
    pane = meshes.add_prism_uv(bm, opening["inner_outline"], [], -GLASS_THICKNESS / 2.0, GLASS_THICKNESS / 2.0, place, slot[1])
    common.mark_leaf(bm, pane)
    obj = common.finish(ctx, floor, opening, bm, "Window", "window", names)
    common.set_hinge(obj, floor, opening, place, opening["inner_outline"], common.SASH_OPEN_ANGLE)
    return [obj]


OPENING_FILLS.register("window", FillEntry(("window",), build))
