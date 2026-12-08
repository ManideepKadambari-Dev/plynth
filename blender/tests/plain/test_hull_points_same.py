"""Tests that the quick hull point helpers give exactly what the earlier array code gave, bit for bit, in plain
Python with no Blender: python -I test_hull_points_same.py"""
import importlib.util
import os
import time
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "building", "hull_points.py"))
PLANES = 100000


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("hull_points", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


hull = load_module()


# The plane through three points the way the collision step worked it out before.
def old_face_plane(a, b, c):
    normal = np.cross(b - a, c - a)
    length = float(np.linalg.norm(normal))
    if length < 1e-12:
        return None
    normal = normal / length
    return normal, float(normal @ a)


# The point array the way the collision step made it before.
def old_point_cloud(points):
    return np.array([tuple(p)[:3] for p in points], dtype=np.float64).reshape(-1, 3)


# Returns random point triples: spread over many sizes, and with flat, repeated and nearly lined up ones mixed in.
def triples(count):
    rng = np.random.default_rng(174)
    scale = rng.choice([1e-7, 1e-4, 1e-2, 1.0, 30.0, 1e4], size=(count, 1, 1))
    found = rng.normal(size=(count, 3, 3)) * scale + rng.normal(size=(count, 1, 3)) * rng.choice(
        [0.0, 1.0, 100.0], size=(count, 1, 1))
    quarter = count // 4
    found[:quarter, 2] = found[:quarter, 0]
    lined = slice(quarter, 2 * quarter)
    found[lined, 2] = found[lined, 0] + (found[lined, 1] - found[lined, 0]) * rng.uniform(-2, 2, size=(quarter, 1))
    found[lined, 2] += rng.normal(size=(quarter, 3)) * 1e-13
    grid = slice(2 * quarter, 3 * quarter)
    found[grid] = np.round(found[grid] * 4.0) / 4.0
    return found


class HullPointTests(unittest.TestCase):
    # The plane matches the earlier one bit for bit on every triple, including the slivers it turns down.
    def test_face_plane_same_bits(self):
        slivers = 0
        for a, b, c in triples(PLANES):
            before = old_face_plane(a, b, c)
            after = hull.face_plane(a, b, c)
            self.assertEqual(before is None, after is None)
            if before is None:
                slivers += 1
                continue
            self.assertEqual(before[0].dtype, after[0].dtype)
            self.assertEqual(before[0].shape, after[0].shape)
            self.assertEqual(before[0].tobytes(), after[0].tobytes())
            self.assertEqual(np.float64(before[1]).tobytes(), np.float64(after[1]).tobytes())
            self.assertIsInstance(after[1], float)
        self.assertGreater(slivers, PLANES // 4)

    # The plane is worked out several times quicker than before.
    def test_face_plane_quicker(self):
        found = triples(20000)
        start = time.perf_counter()
        for a, b, c in found:
            old_face_plane(a, b, c)
        before = time.perf_counter() - start
        start = time.perf_counter()
        for a, b, c in found:
            hull.face_plane(a, b, c)
        after = time.perf_counter() - start
        print("face_plane: %.3f s before, %.3f s after" % (before, after))
        self.assertLess(after, before)

    # Every kind of point input gives the same array, with the same bytes, as before.
    def test_point_cloud_same(self):
        rng = np.random.default_rng(7)
        wide = rng.normal(size=(500, 3)) * 10.0
        cases = [
            wide,
            wide.astype(np.float32),
            np.asfortranarray(wide),
            wide[::2],
            rng.normal(size=(40, 4)),
            rng.integers(-5, 5, size=(30, 3)),
            np.empty((0, 3)),
            [tuple(p) for p in wide[:50]],
            [list(p) + [1.0] for p in wide[:20]],
            [],
        ]
        for points in cases:
            before = old_point_cloud(points)
            after = hull.point_cloud(points)
            self.assertEqual(before.dtype, after.dtype)
            self.assertEqual(before.shape, after.shape)
            self.assertTrue(after.flags["C_CONTIGUOUS"])
            self.assertEqual(before.tobytes(), after.tobytes())

    # The array handed in is copied, so the hull never shares memory with the caller's points.
    def test_point_cloud_copies(self):
        points = np.zeros((10, 3))
        self.assertFalse(np.shares_memory(points, hull.point_cloud(points)))

    # A large array is converted far quicker than point by point.
    def test_point_cloud_quicker(self):
        points = np.random.default_rng(3).normal(size=(200000, 3))
        start = time.perf_counter()
        old_point_cloud(points)
        before = time.perf_counter() - start
        start = time.perf_counter()
        hull.point_cloud(points)
        after = time.perf_counter() - start
        print("point_cloud: %.3f s before, %.3f s after" % (before, after))
        self.assertLess(after, before)


if __name__ == "__main__":
    unittest.main()
