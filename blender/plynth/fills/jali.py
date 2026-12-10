import math
import os

import bmesh
import bpy

from . import FillEntry
from . import common
from .. import jali as jali_package
from .. import meshes, registry
from ..building import report
from ..jali import CELL, image as image_pattern
from ..registry import JALI_PATTERNS, OPENING_FILLS

PARTS = [("Frame", "frame")]
DEFAULT_PATTERN = "lattice"
DEFAULT_THICKNESS = 0.05
# The room kept between a hole and the edge of the panel, and how much deeper than the panel the frame stands on
# each side.
INSET = 0.035
FRAME_PROUD = 0.01
EPSILON = 1e-9


# Returns true when the point lies inside the polygon.
def inside(point, polygon):
    x, y = point
    found = False
    for i, (x0, y0) in enumerate(polygon):
        x1, y1 = polygon[(i + 1) % len(polygon)]
        if (y0 > y) != (y1 > y) and x < x0 + (x1 - x0) * (y - y0) / (y1 - y0):
            found = not found
    return found


# Returns the distance from a point to the nearest edge of the polygon.
def edge_distance(point, polygon):
    x, y = point
    best = math.inf
    for i, (x0, y0) in enumerate(polygon):
        x1, y1 = polygon[(i + 1) % len(polygon)]
        dx, dy = x1 - x0, y1 - y0
        length = dx * dx + dy * dy
        t = 0.0 if length < EPSILON else max(0.0, min(1.0, ((x - x0) * dx + (y - y0) * dy) / length))
        best = min(best, math.hypot(x - (x0 + dx * t), y - (y0 + dy * t)))
    return best


# Says whether a hole lies wholly inside the panel, at least INSET from its edge.
def fits(hole, panel):
    return all(inside(p, panel) and edge_distance(p, panel) >= INSET - EPSILON for p in hole)


# Returns the jali values of an opening with the defaults filled in.
def values_of(opening):
    given = opening.get("jali") or {}
    thickness = given.get("thickness") or DEFAULT_THICKNESS
    depth = given.get("depth")
    return {"pattern": given.get("pattern") or DEFAULT_PATTERN, "image": given.get("image"), "thickness": thickness,
            "depth": min(thickness, depth if depth else thickness)}


# Returns true when a catalog asset replaces the panel of this opening (the floor's part_assets, role jali).
def swapped(floor, opening):
    return any(a.get("part") == opening["id"] and a.get("role") == "jali" for a in floor.get("part_assets", []))


# Loads the picture of a pattern "image" as a mask, or reports why not and returns None.
def load_mask(ctx, floor, opening, name):
    folder = ctx.params.get("project", {}).get("folder", "")
    path = os.path.normpath(os.path.join(folder, name)) if folder else name
    loaded = None
    try:
        loaded = bpy.data.images.load(path, check_existing=False)
        return image_pattern.mask_of(loaded)
    except Exception as error:
        report(ctx, "jali_image_failed", "warning", "The picture %s of the jali screen could not be read: %s" % (
            name, error), floor["id"], opening["id"])
        return None
    finally:
        if loaded is not None:
            bpy.data.images.remove(loaded)


# Returns the holes of the pattern the opening asks for, over the box. An unknown pattern or a picture that cannot
# be read gives the default pattern and a warning.
def pattern_holes(ctx, floor, opening, wanted, box):
    registry.discover(jali_package)
    entry = JALI_PATTERNS.get(wanted["pattern"])
    if entry is None:
        report(ctx, "jali_pattern_unknown", "warning", "There is no jali pattern %s, so %s is used." % (
            wanted["pattern"], DEFAULT_PATTERN), floor["id"], opening["id"])
        entry = JALI_PATTERNS.get(DEFAULT_PATTERN)
    if entry.needs_image:
        mask = load_mask(ctx, floor, opening, wanted["image"]) if wanted["image"] else None
        if mask is not None:
            return entry.holes(box, mask)
        entry = JALI_PATTERNS.get(DEFAULT_PATTERN)
    return entry.holes(box, CELL)


# Makes one jali screen: the frame band round the inner outline, and inside it a panel with the pattern cut
# through, as real holes. When the cut is shallower than the panel the pattern is a recess and a solid back stays.
# A catalog asset that replaces the panel leaves nothing to build. Returns the made objects.
def build(ctx, floor, opening):
    if swapped(floor, opening):
        return []
    wanted = values_of(opening)
    place = common.placer(floor, opening)
    names, slot = common.part_slots(ctx, opening, PARTS)
    outline, inner = opening["outline"], opening["inner_outline"]
    u0, u1, v0, v1 = (min(p[0] for p in inner), max(p[0] for p in inner), min(p[1] for p in inner),
                      max(p[1] for p in inner))
    box = (u0 + INSET, u1 - INSET, v0 + INSET, v1 - INSET)
    holes = []
    if box[1] - box[0] > CELL / 2.0 and box[3] - box[2] > CELL / 2.0:
        holes = [h for h in pattern_holes(ctx, floor, opening, wanted, box) if fits(h, inner)]
    if not holes:
        report(ctx, "jali_no_holes", "warning", "The opening is too small for the pattern, so the panel is solid.",
               floor["id"], opening["id"])
    rings = [list(reversed(h)) for h in holes]
    bm = bmesh.new()
    ring, band_holes = common.frame_band(outline, inner)
    thickness = wanted["thickness"]
    frame = thickness / 2.0 + FRAME_PROUD
    meshes.add_prism_uv(bm, ring, band_holes, -frame, frame, place, slot[0])
    front = thickness / 2.0
    if wanted["depth"] >= thickness - EPSILON:
        meshes.add_prism_uv(bm, inner, rings, -front, front, place, slot[0])
    else:
        meshes.add_prism_uv(bm, inner, [], -front, front - wanted["depth"], place, slot[0])
        meshes.add_prism_uv(bm, inner, rings, front - wanted["depth"], front, place, slot[0])
    return [common.finish(ctx, floor, opening, bm, "Window", "window", names)]


# Never the own fill of a type: an opening gets it when its fill names it.
OPENING_FILLS.register("jali", FillEntry((), build))
