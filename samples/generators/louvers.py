"""plynth-generator
{"format": "plynth-generator", "version": 1, "name": "Louvers",
 "description": "Upright or level fins at a spacing and angle over a rectangle, in front of a wall or window.",
 "addons": [],
 "size": {"width": {"param": "width"}, "depth": {"param": "depth"}, "height": {"param": "height"}},
 "params": [
  {"id": "width", "label": "Width", "type": "number", "unit": "m", "default": 2.0, "min": 0.2, "max": 20},
  {"id": "height", "label": "Height", "type": "number", "unit": "m", "default": "ceiling_height", "min": 0.2, "max": 12},
  {"id": "direction", "label": "Fins", "type": "choice", "default": "vertical",
   "choices": [{"id": "vertical", "label": "Upright"}, {"id": "horizontal", "label": "Level"}]},
  {"id": "spacing", "label": "Spacing", "type": "number", "unit": "m", "default": 0.15, "min": 0.03, "max": 2,
   "help": "The distance from the middle of one fin to the middle of the next."},
  {"id": "angle", "label": "Angle", "type": "number", "unit": "deg", "default": 0, "min": -80, "max": 80,
   "help": "How far each fin is turned from standing straight out of the wall."},
  {"id": "depth", "label": "Depth", "type": "number", "unit": "m", "default": 0.12, "min": 0.02, "max": 0.6,
   "help": "How far the louvers stand out, fins included at any angle."},
  {"id": "thickness", "label": "Fin thickness", "type": "number", "unit": "m", "default": 0.03, "min": 0.005, "max": 0.1},
  {"id": "rails", "label": "Rails", "type": "boolean", "default": true,
   "help": "Rails at the ends of the fins that hold them."},
  {"id": "material", "label": "Material", "type": "material", "default": "oak_planks"}]}
"""
import math

RAIL = 0.04
MOST_FINS = 400
EPSILON = 1e-6
BOX_FACES = ([3, 2, 1, 0], [4, 5, 6, 7], [0, 1, 5, 4], [1, 2, 6, 5], [2, 3, 7, 6], [3, 0, 4, 7])


# Adds a closed block to the vertex and face lists from four corners of its cross section and the two ends of
# its length. point(a, b, c) turns a cross section point (a, b) at length c into x, y, z.
def add_block(verts, faces, section, c0, c1, point):
    start = len(verts)
    verts.extend(point(a, b, c0) for a, b in section)
    verts.extend(point(a, b, c1) for a, b in section)
    outward = turn(section) * handedness(point) * (c1 - c0) > 0.0
    for face in BOX_FACES:
        faces.append([start + i for i in (face if outward else reversed(face))])


# Returns twice the signed area of a cross section, above zero when its corners run anticlockwise.
def turn(section):
    return sum(a0 * b1 - a1 * b0 for (a0, b0), (a1, b1) in zip(section, section[1:] + section[:1]))


# Returns above zero when point keeps the order of the axes, below zero when it mirrors them.
def handedness(point):
    o = point(0.0, 0.0, 0.0)
    a, b, c = (tuple(q - r for q, r in zip(point(*axis), o)) for axis in ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0),
                                                                          (0.0, 0.0, 1.0)))
    return (a[0] * (b[1] * c[2] - b[2] * c[1]) - a[1] * (b[0] * c[2] - b[2] * c[0])
            + a[2] * (b[0] * c[1] - b[1] * c[0]))


# Returns the four corners, anticlockwise, of a fin cross section of the given chord and thickness turned by the
# angle about its middle. The chord runs along the depth when the angle is 0.
def fin_section(chord, thickness, angle):
    c, s = math.cos(angle), math.sin(angle)
    half_t, half_c = thickness / 2.0, chord / 2.0
    corners = [(-half_t, -half_c), (half_t, -half_c), (half_t, half_c), (-half_t, half_c)]
    return [(a * c - b * s, a * s + b * c) for a, b in corners]


# Returns the chord a fin gets so that, turned by the angle, it stays inside the depth.
def fin_chord(depth, thickness, angle):
    c, s = abs(math.cos(angle)), abs(math.sin(angle))
    if c <= EPSILON:
        return depth
    return max(thickness, min(depth, (depth - thickness * s) / c))


# Returns the middles of the fins across a span: at the spacing, centred, the first and last kept inside by half.
# Past the most fins the spacing widens so they still cover the span.
def fin_middles(low, high, half, spacing):
    span = high - low - 2.0 * half
    if span < -EPSILON:
        return []
    count = int(max(span, 0.0) / spacing + EPSILON) + 1
    if count > MOST_FINS:
        count = MOST_FINS
        spacing = span / (count - 1)
    first = (low + high) / 2.0 - spacing * (count - 1) / 2.0
    return [first + spacing * k for k in range(count)]


# Makes the louvers around the origin: bottom centre at (0, 0, 0), width along X, front toward -Y. Upright fins
# stand between a bottom and a top rail; level fins run between a left and a right rail.
def generate(gen):
    p = gen.params
    width, depth, height = p["width"], p["depth"], p["height"]
    thickness = min(p["thickness"], depth)
    angle = math.radians(p["angle"])
    chord = fin_chord(depth, thickness, angle)
    section = fin_section(chord, thickness, angle)
    across = max(abs(a) for a, _ in section)
    rail = RAIL if p["rails"] else 0.0
    half_d = depth / 2.0
    verts = []
    faces = []
    if p["direction"] == "horizontal":
        rail = min(rail, width / 4.0)
        x0, x1 = -width / 2.0 + rail, width / 2.0 - rail
        for z in fin_middles(0.0, height, across, p["spacing"]):
            add_block(verts, faces, section, x0, x1, lambda a, b, c, z=z: (c, b, z + a))
        if rail > 0.0:
            box = [(0.0, -half_d), (0.0, half_d), (height, half_d), (height, -half_d)]
            for c0, c1 in ((-width / 2.0, x0), (x1, width / 2.0)):
                add_block(verts, faces, box, c0, c1, lambda a, b, c: (c, b, a))
    else:
        rail = min(rail, height / 4.0)
        z0, z1 = rail, height - rail
        for x in fin_middles(-width / 2.0, width / 2.0, across, p["spacing"]):
            add_block(verts, faces, section, z0, z1, lambda a, b, c, x=x: (x + a, b, c))
        if rail > 0.0:
            box = [(-width / 2.0, -half_d), (width / 2.0, -half_d), (width / 2.0, half_d), (-width / 2.0, half_d)]
            for c0, c1 in ((0.0, z0), (z1, height)):
                add_block(verts, faces, box, c0, c1, lambda a, b, c: (a, b, c))
    obj = gen.mesh_object("louvers", verts, faces)
    obj.data.materials.append(gen.material("material"))
    return [obj]
