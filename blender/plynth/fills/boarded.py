import zlib

import bmesh

from . import FillEntry
from . import common
from . import glazing
from .. import meshes
from ..registry import OPENING_FILLS

PARTS = [("Frame", "frame")]
FRAME_DEPTH = 0.07
THICKNESS = 0.025
GAP = 0.03
OVERLAP = 0.05
SMALLEST = 0.04
HEIGHTS = (0.12, 0.15, 0.18, 0.13, 0.16, 0.11)


# Returns the widest u range that lies inside a polygon at every height from v0 to v1, or None.
def span_between(points, v0, v1):
    low = common.span_at(points, v0)
    high = common.span_at(points, v1)
    if low is None or high is None:
        return None
    a = max(low[0], high[0])
    b = min(low[1], high[1])
    return (a, b) if b - a > glazing.EPSILON else None


# Makes one boarded window: the frame band round the inner outline and rough boards nailed across it on the right
# face of the wall, of mixed widths with gaps between, each reaching over the frame on both sides but never past the
# opening. The board widths follow the opening id, so a rebuild gives the same boards. Returns the made objects.
def build(ctx, floor, opening):
    place = common.placer(floor, opening)
    names, slot = common.part_slots(ctx, opening, PARTS)
    bm = bmesh.new()
    outline, inner = opening["outline"], opening["inner_outline"]
    ring, holes = common.frame_band(outline, inner)
    half = FRAME_DEPTH / 2.0
    meshes.add_prism_uv(bm, ring, holes, -half, half, place, slot[0])
    _, _, bottom, top = glazing.bounds(inner)
    start = zlib.crc32(opening["id"].encode("utf-8"))
    v0 = bottom + GAP / 2.0
    k = 0
    while top - v0 >= SMALLEST:
        v1 = min(v0 + HEIGHTS[(start + k) % len(HEIGHTS)], top)
        inside = span_between(inner, v0 + glazing.EPSILON, v1 - glazing.EPSILON)
        limit = span_between(outline, v0 + glazing.EPSILON, v1 - glazing.EPSILON)
        if inside is not None and limit is not None:
            u0 = max(inside[0] - OVERLAP, limit[0])
            u1 = min(inside[1] + OVERLAP, limit[1])
            glazing.add_block(bm, place, u0, u1, v0, v1, half, half + THICKNESS, slot[0])
        v0 = v1 + GAP
        k += 1
    return [common.finish(ctx, floor, opening, bm, "Window", "window", names)]


# Never the own fill of a type: a window gets it when its fill names it, as the shack interior style does.
OPENING_FILLS.register("boarded", FillEntry((), build))
