from .. import meshes
from . import curve
from ..building import slot_name

EPSILON = 1e-6
LEAF_ATTRIBUTE = "plynth_leaf"
HINGE_POINT = "plynth_hinge"
HINGE_OPEN = "plynth_hinge_open"
DOOR_OPEN_ANGLE = 90.0
SASH_OPEN_ANGLE = 70.0


# Returns a function place(u, v, w) that gives the world point of a point in the opening box.
def placer(floor, opening):
    cx, cy = opening["centre"]
    tx, ty = opening["tangent"]
    rx, ry = opening["right"]
    z0 = floor["elevation"] + opening["sill"]
    shear = opening.get("shear") or 0.0

    def place(u, v, w):
        across = w + shear * (opening["sill"] + v)
        return (cx + tx * u + rx * across, cy + ty * u + ry * across, z0 + v)

    return place


# Returns the smallest and largest u of the polygon at height v.
def span_at(points, v):
    found = []
    for i, (u0, v0) in enumerate(points):
        u1, v1 = points[(i + 1) % len(points)]
        if (v0 - v) * (v1 - v) <= 0 and abs(v1 - v0) > EPSILON:
            found.append(u0 + (u1 - u0) * (v - v0) / (v1 - v0))
    if not found:
        return None
    return min(found), max(found)


# Returns the band between the outline and the inner outline as one polygon. When the inner outline stands on
# the bottom of the outline (a door) the band is open at the bottom, so it is one U shaped ring; otherwise the
# inner outline is a hole. Returns (ring, holes).
def frame_band(outline, inner):
    bottom = min(v for _, v in outline)
    touches = min(v for _, v in inner) <= bottom + EPSILON
    if not touches:
        return outline, [list(reversed(inner))]
    start = min(range(len(inner)), key=lambda i: (inner[i][1] > bottom + EPSILON, inner[i][0]))
    rotated = inner[start:] + inner[:start]
    bottom_right = 1
    while bottom_right + 1 < len(rotated) and rotated[bottom_right + 1][1] <= bottom + EPSILON:
        bottom_right += 1
    left_start = min(range(len(outline)), key=lambda i: (outline[i][1] > bottom + EPSILON, outline[i][0]))
    ring_outline = outline[left_start:] + outline[:left_start]
    right_end = 1
    while right_end + 1 < len(ring_outline) and ring_outline[right_end + 1][1] <= bottom + EPSILON:
        right_end += 1
    path = [rotated[0]] + list(reversed(rotated[bottom_right:]))
    return ring_outline[:1] + path + ring_outline[right_end:], []


# Adds an axis aligned box in the opening box, from (u0, v0, w0) to (u1, v1, w1).
def add_box(bm, place, u0, v0, w0, u1, v1, w1, slot):
    outline = [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
    return meshes.add_prism_uv(bm, outline, [], w0, w1, place, slot)


# Works out the slots of a fill from its parts, each a (surface, key) pair: the key picks the opening's slot.
# Returns the unique slot names in order and the slot index of every part. Parts with the same slot share
# one material.
def part_slots(ctx, opening, parts):
    names = []
    indices = []
    for _, key in parts:
        name = slot_name(ctx, opening["slots"][key])
        if name not in names:
            names.append(name)
        indices.append(names.index(name))
    return names, indices


# Makes the object of one opening from a bmesh and the names of its slots. On a curved wall the mesh is bent along
# the wall first.
def finish(ctx, floor, opening, bm, suffix, kind, surface_names):
    curve.bend_mesh(bm, opening)
    collection = ctx.state["collections"][floor["id"]]
    name = "%s_%s_%s" % (floor["id"], opening["id"], suffix)
    obj = meshes.make_object(name, bm, collection, opening["id"], kind)
    meshes.add_slots(obj, surface_names)
    return obj


# Adds the layer that marks the moving part. It must be made before any face, as a new layer moves the faces.
def new_leaf_layer(bm):
    bm.faces.layers.int.new(LEAF_ATTRIBUTE)


# Marks faces as the part of a fill that swings open (a door leaf with its handle, a window sash), so the export
# can make it a piece of its own.
def mark_leaf(bm, faces):
    layer = bm.faces.layers.int.get(LEAF_ATTRIBUTE)
    for face in faces:
        face[layer] = 1


# Keeps on the made object where its moving part hangs: the hinge point at the bottom of the hinge side in world
# metres, and the angle it opens by in degrees, positive when the free edge turns counter clockwise seen from
# above. The hinge side and the side it swings toward come from the opening.
def set_hinge(obj, floor, opening, place, inner, angle):
    start = opening["hinge"] == "start"
    us = [u for u, _ in inner]
    u = min(us) if start else max(us)
    point = curve.bend_point(opening, place(u, min(v for _, v in inner), 0.0))
    free = 1.0 if start else -1.0
    toward = 1.0 if opening["swing"] == "right" else -1.0
    t, r = opening["tangent"], opening["right"]
    turn = (free * t[0]) * (toward * r[1]) - (free * t[1]) * (toward * r[0])
    obj[HINGE_POINT] = [float(c) for c in point]
    obj[HINGE_OPEN] = float(angle if turn > 0.0 else -angle)
