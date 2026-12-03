from . import FillEntry
from . import common
from . import glazing
from . import wide
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame"), ("Glass", "glass")]
FRAME_WIDTH = 0.06
FRAME_DEPTH = 0.1
MULLION_WIDTH = 0.05
GLASS = 0.012
SPACING = 1.5
RISER = 0.45
RISER_MIN_HEIGHT = 1.4
TRANSOM_FROM = 2.4
TRANSOM_BELOW_TOP = 0.55
TRANSOM_WIDTH = 0.05


# Makes one shop front: a frame round the opening, a low solid riser along the bottom when the front is tall
# enough, upright mullions so no pane is wider than the spacing, a transom bar below the top when the front is
# taller than 2.4 metres, and glass in every pane. An opening that is not a rectangle gets the frame band, mullions
# and glass. Returns the list of made objects.
def build(ctx, floor, opening):
    place, names, slot, bm = wide.start(ctx, floor, opening, PARTS)
    if glazing.is_box(opening["outline"]):
        add_front(bm, place, opening["outline"], slot[0], slot[1])
        return [common.finish(ctx, floor, opening, bm, "Window", "window", names)]
    sizes = {"frame_depth": FRAME_DEPTH, "mullion_width": MULLION_WIDTH, "mullion_depth": FRAME_DEPTH, "glass": GLASS,
             "most": SPACING}
    glazing.add_mullioned(bm, place, opening["outline"], opening["inner_outline"], slot[0], slot[1], sizes)
    return [common.finish(ctx, floor, opening, bm, "Window", "window", names)]


# Adds the frame, riser, mullions, transom and glass of a rectangular shop front.
def add_front(bm, place, outline, frame_slot, glass_slot):
    u0, u1, v0, v1 = glazing.bounds(outline)
    half = FRAME_DEPTH / 2.0
    glazing.add_block(bm, place, u0, u1, v1 - FRAME_WIDTH, v1, -half, half, frame_slot)
    glazing.add_block(bm, place, u0, u1, v0, v0 + FRAME_WIDTH, -half, half, frame_slot)
    low, high = v0 + FRAME_WIDTH, v1 - FRAME_WIDTH
    glazing.add_block(bm, place, u0, u0 + FRAME_WIDTH, low, high, -half, half, frame_slot)
    glazing.add_block(bm, place, u1 - FRAME_WIDTH, u1, low, high, -half, half, frame_slot)
    a, b = u0 + FRAME_WIDTH, u1 - FRAME_WIDTH
    glass_low = low
    if high - low >= RISER_MIN_HEIGHT:
        glazing.add_block(bm, place, a, b, low, low + RISER, -half, half, frame_slot)
        glass_low = low + RISER
    bands = [(glass_low, high)]
    if v1 - v0 >= TRANSOM_FROM:
        at = high - TRANSOM_BELOW_TOP
        bar = TRANSOM_WIDTH / 2.0
        glazing.add_block(bm, place, a, b, at - bar, at + bar, -half, half, frame_slot)
        bands = [(glass_low, at - bar), (at + bar, high)]
    lines = glazing.divisions(a, b, glazing.part_count(b - a, SPACING))
    bar = MULLION_WIDTH / 2.0
    for u in lines:
        for bottom, top in bands:
            glazing.add_block(bm, place, u - bar, u + bar, bottom, top, -half, half, frame_slot)
    edges = [a] + lines + [b]
    glass = GLASS / 2.0
    for k in range(len(edges) - 1):
        left = edges[k] + (bar if k > 0 else 0.0)
        right = edges[k + 1] - (bar if k + 1 < len(edges) - 1 else 0.0)
        for bottom, top in bands:
            glazing.add_block(bm, place, left, right, bottom, top, -glass, glass, glass_slot)


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("shop_front", FillEntry((), build))
