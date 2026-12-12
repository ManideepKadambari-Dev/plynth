"""Tests of the rules for the LOD groups of a plain export, in plain Python with numpy and no Blender:
python -I test_lod_group_rules.py"""
import importlib.util
import os
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
FOLDER = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting"))


# Loads one module of the exporting folder from its file, so the package (which needs Blender) is not imported.
def load_module(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(FOLDER, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module("lod_group_rules")


# Returns the arrays pinned_points takes for a flat grid of n by n squares, each made of one quad, with a UV that
# runs over the whole grid and no seams: (point count, edges, loop edges, loop faces, loop points, normals, seams, uv).
def grid(n, bend=None):
    points = [(x, y) for y in range(n + 1) for x in range(n + 1)]
    index = lambda x, y: y * (n + 1) + x
    edge_of = {}
    edges = []
    loop_edges, loop_faces, loop_points, uv = [], [], [], []
    for y in range(n):
        for x in range(n):
            ring = [index(x, y), index(x + 1, y), index(x + 1, y + 1), index(x, y + 1)]
            for i in range(4):
                a, b = ring[i], ring[(i + 1) % 4]
                key = (min(a, b), max(a, b))
                if key not in edge_of:
                    edge_of[key] = len(edges)
                    edges.append(key)
                loop_edges.append(edge_of[key])
                loop_faces.append(y * n + x)
                loop_points.append(ring[i])
                uv.append((points[ring[i]][0] / n, points[ring[i]][1] / n))
    normals = np.tile([0.0, 0.0, 1.0], (n * n, 1))
    if bend is not None:
        normals[bend] = [0.0, 1.0, 0.0]
    return (len(points), np.array(edges), np.array(loop_edges), np.array(loop_faces), np.array(loop_points), normals,
            np.zeros(len(edges), dtype=bool), np.array(uv))


class RatioTests(unittest.TestCase):
    # A mesh under the threshold gets nothing; above it gets a half and a quarter; limit caps the count.
    def test_ratios_and_threshold(self):
        self.assertEqual(rules.level_ratios(199), [])
        self.assertEqual(rules.level_ratios(200), [0.5, 0.25])
        self.assertEqual(rules.level_ratios(100000), [0.5, 0.25])
        self.assertEqual(rules.level_ratios(5000, 1), [0.5])
        self.assertEqual(rules.level_ratios(5000, 0), [])

    # A level is kept only when it is at most 85 percent of the one before and not empty.
    def test_worth_keeping(self):
        self.assertTrue(rules.worth_keeping(100, 85))
        self.assertFalse(rules.worth_keeping(100, 86))
        self.assertFalse(rules.worth_keeping(100, 0))

    # Names add _LOD and the level, level 0 being the full mesh.
    def test_names(self):
        self.assertEqual(rules.level_name("Wall_1", 0), "Wall_1_LOD0")
        self.assertEqual(rules.level_name("Wall_1", 2), "Wall_1_LOD2")

    # Totals count each level over the meshes that have it.
    def test_totals(self):
        entries = [{"triangles": [100, 50, 25]}, {"triangles": [40, 20]}]
        self.assertEqual(rules.level_totals(entries), [140, 70, 25])
        self.assertEqual(rules.level_totals([]), [])


class SkipTests(unittest.TestCase):
    # Decals, glass, collision, lights and mixed meshes get no levels; walls, items and parts do.
    def test_skip_rules(self):
        for kind in ("decal", "collision", "light", "sun", "kit", "instance", "lod", "lodgroup"):
            self.assertFalse(rules.wants_levels(kind), kind)
        self.assertFalse(rules.wants_levels("window", "translucent"))
        self.assertFalse(rules.wants_levels("window", "mixed"))
        for kind, klass in (("walls", None), ("item", "furniture"), ("roof", None), ("column", None), (None, None)):
            self.assertTrue(rules.wants_levels(kind, klass), kind)


class PinnedPointTests(unittest.TestCase):
    # On a flat grid with one UV run only the border points are held, so the inside can be merged.
    def test_flat_grid_pins_only_the_border(self):
        arrays = grid(4)
        pinned = rules.pinned_points(*arrays)
        for y in range(5):
            for x in range(5):
                border = x in (0, 4) or y in (0, 4)
                self.assertEqual(bool(pinned[y * 5 + x]), border, (x, y))

    # A seam edge holds both its points.
    def test_seam_pins_its_points(self):
        arrays = list(grid(4))
        edges = arrays[1]
        inner = next(i for i, (a, b) in enumerate(edges) if a == 12 and b == 13)
        arrays[6][inner] = True
        pinned = rules.pinned_points(*arrays)
        self.assertTrue(pinned[12] and pinned[13])
        self.assertFalse(pinned[6])

    # Faces that turn by more than 30 degrees make their shared edge sharp, so its points are held.
    def test_sharp_edge_pins_its_points(self):
        arrays = grid(4, bend=5)
        pinned = rules.pinned_points(*arrays)
        self.assertTrue(pinned[6] and pinned[7] and pinned[11] and pinned[12])

    # A point whose corners have different UV places is on the edge of an island and is held.
    def test_uv_island_pins_a_point(self):
        arrays = list(grid(4))
        uv = arrays[7].copy()
        loop_points = arrays[4]
        first = int(np.nonzero(loop_points == 12)[0][0])
        uv[first] += 0.5
        arrays[7] = uv
        pinned = rules.pinned_points(*arrays)
        self.assertTrue(pinned[12])
        self.assertFalse(pinned[6])

    # Without a UV map nothing is held for it, and a mesh with no faces holds every point of its edges.
    def test_no_uv_and_no_faces(self):
        arrays = list(grid(3))
        arrays[7] = None
        self.assertEqual(int(rules.pinned_points(*arrays).sum()), 12)
        empty = rules.pinned_points(3, np.array([[0, 1], [1, 2]]), np.zeros(0, dtype=np.int64), np.zeros(0, dtype=np.int64),
                                    np.zeros(0, dtype=np.int64), np.zeros((0, 3)), np.zeros(2, dtype=bool), None)
        self.assertTrue(empty.all())


if __name__ == "__main__":
    unittest.main()
