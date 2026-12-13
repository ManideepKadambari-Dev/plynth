import copy
import math
import unittest

import bmesh
import bpy
from mathutils import Vector

from build_helpers import BuildTest
from low_wall_helpers import FULL, floor, room, solid, tag, tagged_ring
from opening_helpers import SETTINGS, job, ring
from plynth import meshes
from plynth.building import slabs, walls
from test_build_wall_joins import inward_faces, shared_area, upright_faces

MIDDLE = 2.4
SHARE = 1e-4


# Returns the area of a list of rectangles (s0, s1, z0, z1).
def total_area(pieces):
    return sum((s1 - s0) * (z1 - z0) for s0, s1, z0, z1 in pieces)


class SubtractRectTests(unittest.TestCase):
    # A cut that misses the rectangle leaves it whole; it used to give pieces of negative width.
    def test_miss_returns_the_rectangle(self):
        rect = (0.0, 1.0, 0.0, 3.0)
        for cut in ((2.0, 3.0, 0.0, 3.0), (-3.0, -2.0, 0.0, 3.0), (0.0, 1.0, 4.0, 5.0), (0.0, 1.0, -2.0, -1.0)):
            self.assertEqual(walls.subtract_rect(rect, cut), [rect], cut)

    # A cut that only touches an edge removes nothing.
    def test_touch_returns_the_rectangle(self):
        rect = (0.0, 1.0, 0.0, 3.0)
        self.assertEqual(walls.subtract_rect(rect, (1.0, 2.0, 0.0, 3.0)), [rect])

    # Two cuts on one face, the second beyond the first piece, leave pieces that add up to the face minus both cuts and
    # never overlap.
    def test_two_cuts_keep_the_area(self):
        pieces = [(0.0, 6.0, 0.0, 3.0)]
        cuts = [(1.4, 1.6, 0.0, 2.4), (4.4, 4.6, 0.0, 2.4)]
        for cut in cuts:
            pieces = [part for piece in pieces for part in walls.subtract_rect(piece, cut)]
        self.assertAlmostEqual(total_area(pieces), 6.0 * 3.0 - 2 * 0.2 * 2.4, places=9)
        for piece in pieces:
            self.assertGreater(piece[1] - piece[0], 0.0)
            self.assertGreater(piece[3] - piece[2], 0.0)
        for i, a in enumerate(pieces):
            for b in pieces[i + 1:]:
                across = min(a[1], b[1]) - max(a[0], b[0])
                height = min(a[3], b[3]) - max(a[2], b[2])
                self.assertFalse(across > 1e-9 and height > 1e-9, (a, b))

    # A cut that covers the whole rectangle removes it.
    def test_cover_removes_it(self):
        self.assertEqual(walls.subtract_rect((0.0, 1.0, 0.0, 1.0), (-1.0, 2.0, -1.0, 2.0)), [])


# Returns the room of two low walls leaning on the inner face of one tall wall, the second one past the first.
def two_t_junctions():
    tall = solid(FULL, tagged_ring([(-0.1, -0.1), (6.1, -0.1), (6.1, 4.1), (-0.1, 4.1)],
                                   lambda p, q: tag("w1", "right")),
                 [tagged_ring([(0.1, 0.1), (0.1, 3.9), (5.9, 3.9), (5.9, 0.1)], lambda p, q: tag("w1", "left", "r1"))])
    lows = []
    for number, x in enumerate((1.5, 4.5)):
        name = "w%d" % (number + 5)
        lows.append(solid(MIDDLE, ring([(x - 0.1, 0.1), (x + 0.1, 0.1), (x + 0.1, 2.5), (x - 0.1, 2.5)],
                                       [tag(name), tag(name, "right", "r1"), tag(name), tag(name, "left", "r1")])))
    inside = [(0.1, 0.1), (5.9, 0.1), (5.9, 3.9), (0.1, 3.9)]
    return job([floor([tall] + lows, [], [room(inside, 5.8 * 3.8)])])


# Returns the job of one 4 m by 0.2 m wall whose outline runs the way round given, with the edge names and "u" values
# the job would give the edges of the anticlockwise ring.
def one_wall(clockwise):
    points = [(0.0, 0.0), (4.0, 0.0), (4.0, 0.2), (0.0, 0.2)]
    edges = [dict(tag("wa", "right"), u=0.0), dict(tag("wb", "right"), u=4.0), dict(tag("wc", "left"), u=4.2),
             dict(tag("wd", "left"), u=8.2)]
    lengths = [4.0, 0.2, 4.0, 0.2]
    if clockwise:
        count = len(points)
        points = points[::-1]
        edges = [edges[(count - 2 - i) % count] for i in range(count)]
    del lengths
    return job([floor([solid(FULL, ring(points, edges))], [], [])])


class WallBuildTests(BuildTest):
    # Builds a job with the bevel off, opens the saved building and returns its walls object.
    def build_walls(self, data):
        params = copy.deepcopy(data["params"])
        params["settings"] = dict(SETTINGS, bevel_width=0.0)
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        return bpy.data.objects["f1_Walls"]

    # Two low walls on one face of a tall wall join it without overlap or inverted faces, and the volume is the sum.
    def test_two_cuts_on_one_face_join(self):
        walls_object = self.build_walls(two_t_junctions())
        self.assertTrue(meshes.is_manifold(walls_object))
        faces = upright_faces(walls_object)
        total = sum(shared_area(a, b) for i, a in enumerate(faces) for b in faces[i + 1:])
        self.assertLess(total, SHARE)
        self.assertEqual(inward_faces(walls_object), 0)
        expected = (6.2 * 4.2 - 5.8 * 3.8) * FULL + 2 * 0.2 * 2.4 * 2.4
        self.assertAlmostEqual(meshes.volume(walls_object), expected, delta=0.001)

    # Returns what a wall's faces say: the wall name, centre and u range of each upright face.
    def summary(self, obj):
        mesh = obj.data
        names = list(obj["plynth_walls"])
        wall_layer = mesh.attributes["plynth_wall"].data
        uv = mesh.uv_layers.active.data
        found = set()
        for polygon in mesh.polygons:
            if abs(polygon.normal.z) > 1e-6:
                continue
            us = [uv[i].uv[0] for i in polygon.loop_indices]
            found.add((names[wall_layer[polygon.index].value], tuple(round(c, 4) for c in polygon.center),
                       round(min(us), 4), round(max(us), 4), tuple(round(c, 4) for c in polygon.normal)))
        return found

    # A ring given clockwise (an outline) builds the same walls as the anticlockwise one: closed, outward facing, the
    # same wall on every face and the same u range on it.
    def test_ring_winding_does_not_matter(self):
        built = []
        for clockwise in (False, True):
            obj = self.build_walls(one_wall(clockwise))
            self.assertTrue(meshes.is_manifold(obj))
            self.assertAlmostEqual(meshes.volume(obj), 4.0 * 0.2 * FULL, delta=1e-4)
            self.assertEqual(inward_faces(obj), 0)
            built.append(self.summary(obj))
        self.assertEqual(built[0], built[1])


class OrientedRingTests(unittest.TestCase):
    # An anticlockwise outline and a clockwise hole stay as they are.
    def test_right_way_round_is_kept(self):
        data = one_wall(False)["params"]["floors"][0]["wall_solids"][0]
        found = walls.oriented_rings(data)
        self.assertIs(found[0], data["outline"])

    # A turned outline gets its points reversed, its edges in the order sides_for gives and its edges marked down.
    def test_turned_outline(self):
        data = one_wall(True)["params"]["floors"][0]["wall_solids"][0]
        found = walls.oriented_rings(data)[0]
        self.assertGreater(meshes.polygon_area([tuple(p) for p in found["points"]]), 0.0)
        self.assertEqual([e["wall"] for e in found["edges"]], ["wa", "wb", "wc", "wd"])
        self.assertTrue(all(e.get("down") for e in found["edges"]))


class SlabSideUvTests(unittest.TestCase):
    # Adds the side faces of a 2 m square ring and returns the u of the first two corners of each face.
    def sides(self, starts, turned):
        bm = bmesh.new()
        try:
            slabs.add_sides(bm, [(0.0, 0.0), (2.0, 0.0), (2.0, 2.0), (0.0, 2.0)], 0.0, 0.2, [0, 0, 0, 0], None, starts,
                            turned)
            layer = meshes.uv_layer(bm)
            return [[round(loop[layer].uv[0], 6) for loop in face.loops] for face in bm.faces]
        finally:
            bm.free()

    # On a ring that was turned round the faces run against the wall's u, so u counts down along them.
    def test_turned_ring_counts_down(self):
        found = self.sides([0.0, 2.0, 4.0, 6.0], True)
        self.assertEqual(found[0], [2.0, 0.0, 0.0, 2.0])
        self.assertEqual(found[3], [8.0, 6.0, 6.0, 8.0])

    def test_plain_ring_counts_up(self):
        found = self.sides([0.0, 2.0, 4.0, 6.0], False)
        self.assertEqual(found[0], [0.0, 2.0, 2.0, 0.0])

    # Without a u from the job the distance along the ring is used either way.
    def test_no_u_counts_along_the_ring(self):
        found = self.sides(None, True)
        self.assertEqual(found[1], [2.0, 4.0, 4.0, 2.0])

    def test_is_turned(self):
        square = [(0.0, 0.0), (2.0, 0.0), (2.0, 2.0), (0.0, 2.0)]
        self.assertFalse(slabs.is_turned(square, True))
        self.assertTrue(slabs.is_turned(square[::-1], True))
        self.assertTrue(slabs.is_turned(square, False))


class ProjectFaceTests(unittest.TestCase):
    # Makes one upright face of a given width and height standing on a line at an angle to the X axis and returns it with
    # the bmesh and the UV layer.
    def make_face(self, degrees, width=1.0, height=2.0):
        bm = bmesh.new()
        along = Vector((math.cos(math.radians(degrees)), math.sin(math.radians(degrees)), 0.0))
        low = [bm.verts.new(along * s) for s in (0.0, width)]
        high = [bm.verts.new(along * s + Vector((0.0, 0.0, height))) for s in (0.0, width)]
        face = bm.faces.new([low[0], low[1], high[1], high[0]])
        face.normal_update()
        return bm, face, meshes.uv_layer(bm), along

    # A face on a 45 degree wall keeps its true width in UV (it was squeezed to 0.71 of it before).
    def test_diagonal_face_keeps_its_size(self):
        for degrees in (45.0, 30.0, 135.0, 200.0):
            for known in (False, True):
                bm, face, layer, along = self.make_face(degrees)
                meshes.project_face(face, layer, along if known else None)
                uvs = [Vector(loop[layer].uv) for loop in face.loops]
                self.assertAlmostEqual((uvs[1] - uvs[0]).length, 1.0, places=6, msg=str(degrees))
                self.assertAlmostEqual((uvs[3] - uvs[0]).length, 2.0, places=6, msg=str(degrees))
                bm.free()

    # A face square to an axis is laid as before: u is world Y for a face that looks along X.
    def test_axis_face_is_unchanged(self):
        bm, face, layer, _ = self.make_face(90.0)
        meshes.project_face(face, layer)
        for loop in face.loops:
            self.assertAlmostEqual(loop[layer].uv[0], loop.vert.co.y, places=6)
            self.assertAlmostEqual(loop[layer].uv[1], loop.vert.co.z, places=6)
        bm.free()

    # The level direction of a frame is read from the place function, or None when u does not run level.
    def test_frame_along(self):
        slant = math.sqrt(0.5)
        along = meshes.frame_along(lambda u, v, w: (u * slant, u * slant, v))
        self.assertAlmostEqual(along.x, slant, places=6)
        self.assertAlmostEqual(along.y, slant, places=6)
        self.assertIsNone(meshes.frame_along(lambda u, v, w: (0.0, 0.0, u)))


if __name__ == "__main__":
    unittest.main()
