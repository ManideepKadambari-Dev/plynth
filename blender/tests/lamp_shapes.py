"""Small made up lamp parts for the mount and bulb tests (issue 296), in plain Python so the Blender tests and the plain
tests share them: a stem with a canopy plate, a round bulb, a long bar, a flat panel, a wall plate and lights hung by
several cables. Positions are in Blender's frame (x right, y back, z up) in metres. A mesh is written as an OBJ file
for the cleanup job, or handed to the piece rules as faces and points.
"""
import math

# The way each face of an asset points, and the face each mount kind is fixed by.
FACES = {"top": (0, 0, 1), "bottom": (0, 0, -1), "back": (0, 1, 0), "front": (0, -1, 0), "left": (-1, 0, 0),
         "right": (1, 0, 0)}
EXPECTED_FACE = {"ceiling": "top", "wall": "back", "stand": "bottom"}


class Mesh:
    # Starts an empty mesh: points as (x, y, z) and faces as (point indices, material).
    def __init__(self):
        self.points = []
        self.faces = []

    # Adds a point and returns its index.
    def point(self, p):
        self.points.append(tuple(float(v) for v in p))
        return len(self.points) - 1

    # Adds a box between two corners, its faces seen from outside in counter clockwise order.
    def box(self, low, high, material):
        ids = [self.point((high[0] if i & 1 else low[0], high[1] if i & 2 else low[1], high[2] if i & 4 else low[2]))
               for i in range(8)]
        for face in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
            self.faces.append(([ids[i] for i in face], material))
        return self

    # Adds a round ball of rings and segments, with a point at each pole.
    def sphere(self, centre, radius, material, segments=12, rings=6):
        top = self.point((centre[0], centre[1], centre[2] + radius))
        bottom = self.point((centre[0], centre[1], centre[2] - radius))
        circles = []
        for ring in range(1, rings):
            polar = math.pi * ring / rings
            circle = []
            for segment in range(segments):
                around = 2.0 * math.pi * segment / segments
                circle.append(self.point((centre[0] + radius * math.sin(polar) * math.cos(around),
                                          centre[1] + radius * math.sin(polar) * math.sin(around),
                                          centre[2] + radius * math.cos(polar))))
            circles.append(circle)
        for segment in range(segments):
            following = (segment + 1) % segments
            self.faces.append(([top, circles[0][segment], circles[0][following]], material))
            self.faces.append(([bottom, circles[-1][following], circles[-1][segment]], material))
            for ring in range(len(circles) - 1):
                upper, lower = circles[ring], circles[ring + 1]
                self.faces.append(([upper[segment], lower[segment], lower[following], upper[following]], material))
        return self

    # Adds an upright round stem from z0 to z1 with closed ends.
    def stem(self, x, y, z0, z1, radius, material, segments=12):
        lower = [self.point((x + radius * math.cos(2.0 * math.pi * s / segments),
                             y + radius * math.sin(2.0 * math.pi * s / segments), z0)) for s in range(segments)]
        upper = [self.point((x + radius * math.cos(2.0 * math.pi * s / segments),
                             y + radius * math.sin(2.0 * math.pi * s / segments), z1)) for s in range(segments)]
        for s in range(segments):
            n = (s + 1) % segments
            self.faces.append(([lower[s], lower[n], upper[n], upper[s]], material))
        self.faces.append((list(reversed(lower)), material))
        self.faces.append((list(upper), material))
        return self

    # Returns a copy with every point moved by a function.
    def moved(self, change):
        other = Mesh()
        other.points = [tuple(change(p)) for p in self.points]
        other.faces = [(list(ids), material) for ids, material in self.faces]
        return other

    # Returns the materials of the mesh in the order they first appear.
    def materials(self):
        found = []
        for _, material in self.faces:
            if material not in found:
                found.append(material)
        return found


# Returns the area of a flat face given by its corner points.
def face_area(corners):
    total = [0.0, 0.0, 0.0]
    first = corners[0]
    for a, b in zip(corners[1:-1], corners[2:]):
        u = [a[k] - first[k] for k in range(3)]
        v = [b[k] - first[k] for k in range(3)]
        total[0] += u[1] * v[2] - u[2] * v[1]
        total[1] += u[2] * v[0] - u[0] * v[2]
        total[2] += u[0] * v[1] - u[1] * v[0]
    return 0.5 * math.sqrt(sum(t * t for t in total))


# Returns a mesh as the piece rules take it: faces as {material: [(point ids, area), ...]} and points as {id: point}.
def piece_input(mesh):
    faces = {}
    for ids, material in mesh.faces:
        faces.setdefault(material, []).append((list(ids), face_area([mesh.points[i] for i in ids])))
    return faces, dict(enumerate(mesh.points))


# Returns the text of an OBJ file of the mesh and its MTL file name. OBJ is Y up, so Blender's (x, y, z) is written as
# (x, z, -y), which Blender's default OBJ import turns back.
def obj_text(mesh, mtl_name):
    lines = ["mtllib " + mtl_name, "o Lamp"]
    lines += ["v %.6f %.6f %.6f" % (p[0], p[2], -p[1]) for p in mesh.points]
    current = None
    for ids, material in mesh.faces:
        if material != current:
            lines.append("usemtl " + material)
            current = material
        lines.append("f " + " ".join(str(i + 1) for i in ids))
    return "\n".join(lines) + "\n"


# Returns the text of the MTL file of a mesh: grey for every material, near white for Bulb.
def mtl_text(mesh):
    lines = []
    for material in mesh.materials():
        colour = (1.0, 0.97, 0.9) if material == "Bulb" else (0.5, 0.5, 0.52)
        lines += ["newmtl " + material, "Kd %.3f %.3f %.3f" % colour, ""]
    return "\n".join(lines)


# A pendant: a canopy plate on top, a thin stem and a round bulb at its foot.
def stem_with_plate():
    return (Mesh().box((-0.06, -0.06, 0.87), (0.06, 0.06, 0.90), "Metal")
            .stem(0.0, 0.0, 0.10, 0.87, 0.005, "Metal")
            .sphere((0.0, 0.0, 0.05), 0.05, "Bulb"))


# A round bulb on its own.
def sphere_bulb():
    return Mesh().sphere((0.0, 0.0, 0.05), 0.05, "Bulb")


# A ceiling tube: a batten fixed by its top with a long thin bar under it.
def long_bar():
    return (Mesh().box((-0.6, -0.03, 0.03), (0.6, 0.03, 0.06), "Metal")
            .box((-0.58, -0.015, 0.0), (0.58, 0.015, 0.03), "Bulb"))


# A downlight: a thin trim fixed by its top with a flat square panel under it.
def flat_panel():
    return (Mesh().box((-0.07, -0.07, 0.005), (0.07, 0.07, 0.015), "Metal")
            .box((-0.05, -0.05, 0.0), (0.05, 0.05, 0.005), "Bulb"))


# A wall light: a plate at the back (+y), an arm and a round bulb in front.
def wall_plate():
    return (Mesh().box((-0.06, 0.10, 0.0), (0.06, 0.12, 0.20), "Metal")
            .box((-0.01, 0.0, 0.09), (0.01, 0.10, 0.11), "Metal")
            .sphere((0.0, -0.04, 0.10), 0.04, "Bulb"))


# Three round bulbs under a bar, each its own piece.
def three_bulbs():
    mesh = Mesh().box((-0.30, -0.02, 0.28), (0.30, 0.02, 0.30), "Metal")
    for x in (-0.25, 0.0, 0.25):
        mesh.sphere((x, 0.0, 0.24), 0.04, "Bulb")
    return mesh


# A ceiling light of three cups on the ceiling, each with a thin cable down to one long LED bar along x.
def triple_pendant():
    mesh = Mesh()
    for x in (-0.25, 0.0, 0.25):
        mesh.stem(x, 0.0, 0.96, 1.0, 0.06, "Metal")
        mesh.stem(x, 0.0, 0.04, 0.96, 0.002, "Metal")
    return (mesh.box((-0.31, -0.02, 0.01), (0.31, 0.02, 0.04), "Metal")
            .box((-0.30, -0.015, 0.0), (0.30, 0.015, 0.01), "Bulb"))


# A ceiling light shaped like a real one: a plain canopy bar on the ceiling, three thin cables down from it and a cup
# at the foot of each cable with its glowing light inside.
def canopy_pendant():
    mesh = Mesh().box((-0.29, -0.025, 0.993), (0.29, 0.025, 1.028), "Metal")
    for x in (-0.25, 0.0, 0.25):
        mesh.stem(x, 0.0, 0.18, 0.993, 0.003, "Metal")
        mesh.stem(x, 0.0, 0.0, 0.18, 0.062, "Metal")
        mesh.stem(x, 0.0, 0.035, 0.105, 0.032, "Bulb")
    return mesh


# A small wall spot lying with its round base down: a shallow base open underneath as wall bases are, a short arm up
# from it and a round head along y whose lens at the front glows.
def wall_spot():
    head = Mesh().stem(0.0, 0.0, -0.065, 0.045, 0.04, "Metal").stem(0.0, 0.0, -0.068, -0.065, 0.035, "Bulb")
    head = head.moved(lambda p: (p[0], p[2], p[1] + 0.085))
    mesh = Mesh().stem(0.0, 0.015, 0.0, 0.03, 0.05, "Metal")
    del mesh.faces[-2]
    mesh.stem(0.0, 0.015, 0.03, 0.045, 0.008, "Metal")
    offset = len(mesh.points)
    mesh.points += head.points
    mesh.faces += [([i + offset for i in ids], material) for ids, material in head.faces]
    return mesh


# Returns the triangles of a mesh as the mount rules take them: corners as a list of (3, 3) and whether each glows,
# which here means it is of the Bulb material.
def triangles(mesh):
    import numpy as np
    corners, glows = [], []
    for ids, material in mesh.faces:
        for a, b in zip(ids[1:-1], ids[2:]):
            corners.append([mesh.points[ids[0]], mesh.points[a], mesh.points[b]])
            glows.append(material == "Bulb")
    return np.array(corners, dtype=np.float64), np.array(glows, dtype=bool)


# A mesh turned half a turn about Y: what was on top is at the bottom.
def upside_down(mesh):
    return mesh.moved(lambda p: (-p[0], p[1], -p[2]))


# A mesh turned a quarter turn about X so its back faces down.
def back_down(mesh):
    return mesh.moved(lambda p: (p[0], p[2], -p[1]))


# Returns the matrix of quarter turns about X, then Y, then Z, in degrees, in the order the cleanup job and
# "assets orient" apply them.
def turn_matrix(turns):
    def cos_sin(degrees):
        return {0: (1, 0), 90: (0, 1), 180: (-1, 0), 270: (0, -1)}[degrees % 360]

    cx, sx = cos_sin(turns[0])
    cy, sy = cos_sin(turns[1])
    cz, sz = cos_sin(turns[2])
    x = [[1, 0, 0], [0, cx, -sx], [0, sx, cx]]
    y = [[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]]
    z = [[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]

    def times(a, b):
        return [[sum(a[r][k] * b[k][c] for k in range(3)) for c in range(3)] for r in range(3)]

    return times(z, times(y, x))


# Returns the face a face becomes after quarter turns.
def turned_face(face, turns):
    m = turn_matrix(turns)
    d = FACES[face]
    turned = tuple(sum(m[r][k] * d[k] for k in range(3)) for r in range(3))
    return next(name for name, direction in FACES.items() if direction == turned)
