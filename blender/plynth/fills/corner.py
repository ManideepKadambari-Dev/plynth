import bmesh

from . import common
from . import corner_geometry as geometry
from . import glazing

PARTS = [("Frame", "frame"), ("Glass", "glass")]
SIDES = (("start", -1.0), ("end", 1.0))


# Adds what a window of a corner pair needs at each corner jamb, after the fill itself is built: the head rail,
# sill rail and pane out to the corner (not for glass_wall, which already runs its glass there), and the corner
# post when the corner has one, no catalog asset replaces it, and this opening has the lower id of the pair.
# opening is the opening as the fill was built (moved by its depth), depth is that move. Returns the made
# objects, an empty list when there is no corner or nothing to add.
def build(ctx, floor, opening, depth=0.0):
    corner = opening.get("corner") or {}
    sides = [(side, sign, corner[side]) for side, sign in SIDES if corner.get(side)]
    if not sides or not opening.get("inner_outline"):
        return []
    others = {other.get("id"): other for other in floor.get("openings", [])}
    place = common.placer(floor, opening)
    names, slot = common.part_slots(ctx, opening, PARTS)
    slots = {"frame": slot[0], "glass": slot[1]}
    u0, u1, v0, v1 = glazing.bounds(opening["outline"])
    bm = bmesh.new()
    made = 0
    for side, sign, found in sides:
        other = others.get(found.get("opening"))
        if opening.get("fill") != "glass_wall":
            joint = glazing.joint(opening, found, other, sign)
            post = found.get("post") or 0.0
            pieces = geometry.light_pieces(side, u0 if side == "start" else u1, (v0, v1), found["u"], joint,
                                           geometry.frame_depth_of(opening), geometry.glass_of(opening),
                                           post)
            for piece in pieces:
                faces = glazing.add_block(bm, place, piece["u0"], piece["u1"], piece["v0"], piece["v1"],
                                          piece["w0"], piece["w1"], slots[piece["slot"]], piece["start"],
                                          piece["end"])
                made += len(faces)
        if geometry.builds_post(opening["id"], found.get("opening"), found.get("post") or 0.0,
                                floor.get("part_assets")):
            box = geometry.post_box(found["u"], found["post"], v0, v1, depth)
            made += len(glazing.add_block(bm, place, *box[:4], box[4], box[5], slots["frame"]))
    if not made:
        bm.free()
        return []
    names = used_names(bm, names)
    kind = "door" if opening.get("type") == "door" else "window"
    return [common.finish(ctx, floor, opening, bm, "Corner", kind, names)]



# Drops the slots no face uses and renumbers the faces to match. Returns the names kept.
def used_names(bm, names):
    used = sorted({face.material_index for face in bm.faces})
    for face in bm.faces:
        face.material_index = used.index(face.material_index)
    return [names[i] for i in used]
