"""The hidden face rules without Blender: boxes as parts, a brute force ray caster in place of Blender's BVH
tree. Run: python -I blender/tests/plain/run_plain_tests.py test_hidden_face_rules.py
"""
import os
import sys
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

from plynth.exporting import hidden_faces as hf  # noqa: E402

# The six quads of a box, corners counter clockwise seen from outside, as indexes into its eight corners.
BOX_FACES = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (2, 3, 7, 6), (1, 2, 6, 5), (3, 0, 4, 7)]
BOX_NAMES = ["bottom", "top", "front", "back", "right", "left"]


# Returns a part holding the polygons given as lists of corner positions index lists over vertices.
def make_part(vertices, polygons, kind, eligible=None):
    loop_vertices = [v for polygon in polygons for v in polygon]
    totals = [len(polygon) for polygon in polygons]
    starts = [sum(totals[:i]) for i in range(len(totals))]
    tris = []
    tri_poly = []
    for number, polygon in enumerate(polygons):
        for k in range(1, len(polygon) - 1):
            tris.append((polygon[0], polygon[k], polygon[k + 1]))
            tri_poly.append(number)
    return {"vertices": np.array(vertices, dtype=float), "loop_vertices": loop_vertices, "starts": starts,
            "totals": totals, "tris": tris, "tri_poly": tri_poly,
            "eligible": eligible if eligible is not None else [True] * len(polygons), "kind": kind}


# Returns a box part from its low and high corners.
def box(low, high, kind, eligible=None):
    x0, y0, z0 = low
    x1, y1, z1 = high
    vertices = [(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]
    return make_part(vertices, BOX_FACES, kind, eligible)


# Runs the rules over the parts and returns the names of the hidden faces as (part number, face name).
def hidden_of(parts, gap=0.02):
    world = hf.build_world(parts)
    caster = hf.BruteCaster(world.cast_tris, world.tri_face)
    hidden = hf.find_hidden(world, caster, gap)
    return sorted((int(world.part[i]), BOX_NAMES[int(world.polygon[i])]) for i in np.flatnonzero(hidden))


class HiddenFaceTests(unittest.TestCase):
    # A lone box has no hidden face.
    def test_lone_box(self):
        self.assertEqual(hidden_of([box((0, 0, 0), (2, 0.2, 3), "walls")]), [])

    # One wall ends inside another: only the end face buried in the other goes. The side faces that stick out
    # of it stay whole, as do the faces of the other wall.
    def test_end_inside_wall(self):
        along = box((0.0, -0.1, 0.0), (2.0, 0.1, 3.0), "walls")
        across = box((1.9, -2.0, 0.0), (2.1, 2.0, 3.0), "walls")
        self.assertEqual(hidden_of([along, across]), [(0, "right")])

    # The same two walls in one object, as two islands: still only the buried end goes.
    def test_two_islands_one_object(self):
        along = box((0.0, -0.1, 0.0), (2.0, 0.1, 3.0), "walls")
        across = box((1.9, -2.0, 0.0), (2.1, 2.0, 3.0), "walls")
        vertices = np.vstack([along["vertices"], across["vertices"]])
        polygons = [list(map(int, BOX_FACES[i])) for i in range(6)] + [[v + 8 for v in f] for f in BOX_FACES]
        joined = make_part(vertices, polygons, "walls")
        world = hf.build_world([joined])
        self.assertEqual(len(set(world.island.tolist())), 2)
        caster = hf.BruteCaster(world.cast_tris, world.tri_face)
        hidden = np.flatnonzero(hf.find_hidden(world, caster, 0.02))
        self.assertEqual([int(world.polygon[i]) for i in hidden], [4])

    # The floor's underside lies on a slab that is larger: the underside goes, the slab's top stays whole.
    def test_floor_on_slab(self):
        slab = box((-1, -1, -0.2), (5, 5, 0.0), "slab")
        floor = box((0, 0, 0.0), (4, 4, 0.02), "floor")
        self.assertEqual(hidden_of([slab, floor]), [(1, "bottom")])

    # A floor that overhangs the slab is only partly covered underneath, so it stays, and the slab's top, which
    # the floor covers entirely, goes.
    def test_floor_overhang(self):
        slab = box((0, 0, -0.2), (3, 4, 0.0), "slab")
        floor = box((0, 0, 0.0), (4, 4, 0.02), "floor")
        self.assertEqual(hidden_of([slab, floor]), [(0, "top")])

    # The top of a wall under the next floor's slab stays, so the walls stay closed along the floor line.
    def test_wall_under_slab(self):
        wall = box((0, 0, 0), (4, 0.2, 3.0), "walls")
        slab = box((-0.5, -0.5, 3.0), (4.5, 4.5, 3.2), "slab")
        self.assertEqual(hidden_of([wall, slab]), [])

    # A slab's cover that lies exactly on a wall top and the wall top both stay, as does the bottom of the wall above
    # on the slab's top. Another kind on the same wall top still goes.
    def test_slab_cover_on_wall(self):
        wall = box((0, 0, 0), (4, 0.2, 3.0), "walls")
        cover = box((0, 0, 3.0), (4, 0.2, 3.2), "slab")
        upper = box((0, 0, 3.2), (4, 0.2, 6.0), "walls")
        self.assertEqual(hidden_of([wall, cover, upper]), [])
        roof = box((0, 0, 3.0), (4, 0.2, 3.2), "roof")
        self.assertEqual(hidden_of([wall, roof]), [(0, "top"), (1, "bottom")])

    # A gap bigger than the limit between the faces keeps them both.
    def test_gap(self):
        slab = box((-1, -1, -0.2), (5, 5, 0.0), "slab")
        floor = box((0, 0, 0.05), (4, 4, 0.07), "floor")
        self.assertEqual(hidden_of([slab, floor]), [])
        self.assertEqual(hidden_of([slab, floor], gap=0.06), [(1, "bottom")])

    # A face behind glass or in a kind that is not a building part is never hidden, nor does it hide others.
    def test_other_kinds(self):
        slab = box((-1, -1, -0.2), (5, 5, 0.0), "slab")
        item = box((0, 0, 0.0), (4, 4, 0.02), "item")
        glass = box((0, 0, 0.0), (4, 4, 0.02), "window")
        self.assertEqual(hidden_of([slab, item]), [])
        self.assertEqual(hidden_of([slab, glass]), [])
        floor = box((0, 0, 0.0), (4, 4, 0.02), "floor")
        self.assertEqual(hidden_of([item, floor]), [])

    # A translucent face does not hide anything and is not hidden.
    def test_translucent_face(self):
        slab = box((-1, -1, -0.2), (5, 5, 0.0), "slab", eligible=[True] * 6)
        floor = box((0, 0, 0.0), (4, 4, 0.02), "floor", eligible=[False, True, True, True, True, True])
        self.assertEqual(hidden_of([slab, floor]), [])

    # A wall with a window opening keeps its four reveal faces and both wall faces: nothing in the opening or
    # beyond it covers them, and the wall is one island.
    def test_reveal_stays(self):
        z = 3.0
        vertices = []
        for y in (-0.1, 0.1):
            vertices += [(0, y, 0), (4, y, 0), (4, y, z), (0, y, z)]
            vertices += [(1.5, y, 1.0), (2.5, y, 1.0), (2.5, y, 2.0), (1.5, y, 2.0)]
        f, b = 0, 8
        polygons = []
        ring = [(0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
        for a, c, d, e in ring:
            polygons.append([f + a, f + c, f + d, f + e])
            polygons.append([b + a, b + e, b + d, b + c])
        around = [(0, 1), (1, 2), (2, 3), (3, 0)]
        for p, q in around:
            polygons.append([b + p, b + q, f + q, f + p])
        hole_ring = [(4, 5), (5, 6), (6, 7), (7, 4)]
        for p, q in hole_ring:
            polygons.append([f + p, f + q, b + q, b + p])
        part = make_part(vertices, polygons, "walls")
        world = hf.build_world([part])
        self.assertEqual(len(set(world.island.tolist())), 1)
        caster = hf.BruteCaster(world.cast_tris, world.tri_face)
        self.assertFalse(hf.find_hidden(world, caster, 0.02).any())

    # A mesh that is not a closed surface does not count as a solid a face can be buried in.
    def test_open_surface(self):
        slab = box((-1, -1, -0.2), (5, 5, 0.0), "slab")
        open_wall = make_part([(0, 0, 0), (4, 0, 0), (4, 0, 3), (0, 0, 3)], [[0, 1, 2, 3]], "walls")
        world = hf.build_world([open_wall, slab])
        self.assertFalse(world.solid[0])
        self.assertTrue(world.solid[1])

    # Sample points: the centre and corners moved inward lie in the face, and a large face gets a grid with
    # cells no wider than the step.
    def test_samples(self):
        corners = np.array([(0, 0, 0), (4, 0, 0), (4, 3, 0), (0, 3, 0)], dtype=float)
        tris = np.array([[corners[0], corners[1], corners[2]], [corners[0], corners[2], corners[3]]])
        first = hf.first_samples(corners, tris)
        self.assertEqual(len(first), 5)
        self.assertTrue(np.allclose(first[0], (2, 1.5, 0), atol=1e-9))
        self.assertTrue(hf.inside_triangles(first, tris).all())
        self.assertTrue(np.all(np.linalg.norm(first[1:] - corners, axis=1) <= 0.0101))
        grid = hf.grid_samples(corners, tris, np.array([0.0, 0.0, 1.0]))
        self.assertEqual(len(grid), 16 * 12)
        small = hf.grid_samples(corners[:3] * 0.05, tris[:1] * 0.05, np.array([0.0, 0.0, 1.0]))
        self.assertEqual(len(small), 0)

    # A face with a hole in it has its centre in the face, not in the hole.
    def test_centre_in_concave_face(self):
        corners = np.array([(0, 0, 0), (3, 0, 0), (3, 3, 0), (2, 3, 0), (2, 1, 0), (1, 1, 0), (1, 3, 0), (0, 3, 0)],
                           dtype=float)
        tris = np.array([[corners[i] for i in t] for t in
                         [(0, 1, 5), (1, 4, 5), (1, 2, 4), (2, 3, 4), (0, 5, 6), (0, 6, 7)]])
        first = hf.first_samples(corners, tris)
        self.assertTrue(hf.inside_triangles(first[:1], tris)[0])
        self.assertTrue(first[0][0] < 1.0 or first[0][0] > 2.0 or first[0][1] < 1.0)


if __name__ == "__main__":
    unittest.main()
