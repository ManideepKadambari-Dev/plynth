"""Tests that the grid search of the topology check finds every point near an edge that measuring each point
against each edge finds, in plain Python with no Blender: python -I test_near_edges.py"""
import importlib.util
import os
import time
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
ON_EDGE = 1e-5


# Loads a module from its file, so no package that needs Blender is imported.
def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


near = load("near_edges", os.path.join(REPO, "blender", "plynth", "quality", "_near_edges.py"))


# Measures every point against every edge: the pairs within reach, not counting the edge's own ends.
def plain_pairs(points, ends, edges, reach):
    found = set()
    for edge in edges:
        first, second = ends[edge]
        a, b = points[first], points[second]
        d = b - a
        length2 = float(d @ d)
        for index, p in enumerate(points):
            if index in (first, second):
                continue
            t = 0.0 if length2 == 0.0 else min(1.0, max(0.0, float((p - a) @ d) / length2))
            if np.linalg.norm(a + d * t - p) <= reach:
                found.add((int(edge), index))
    return found


# The single precision test of the topology check, worked out with float32 numbers for every point and edge.
# Returns the pairs it passes.
def exact_pairs(points, ends, edges):
    points = points.astype(np.float32)
    found = set()
    for edge in edges:
        first, second = ends[edge]
        a, b = points[first], points[second]
        direction = b - a
        length = float(np.sqrt(np.float64(direction @ direction)))
        if length < ON_EDGE:
            continue
        for index, co in enumerate(points):
            if index in (first, second):
                continue
            t = float((co - a) @ direction) / (length * length)
            if ON_EDGE / length < t < 1.0 - ON_EDGE / length and \
                    np.linalg.norm(a + direction * np.float32(t) - co) <= ON_EDGE:
                found.add((int(edge), index))
    return found


# Makes a grid mesh of quads with a crack: a row of extra points along one open edge, some on it and some just off.
def cracked_grid(size, offset, scale):
    points = []
    ends = []
    for y in range(size + 1):
        for x in range(size + 1):
            points.append((offset[0] + x * scale, offset[1] + y * scale, offset[2]))
    for y in range(size + 1):
        for x in range(size):
            ends.append((y * (size + 1) + x, y * (size + 1) + x + 1))
    for y in range(size):
        for x in range(size + 1):
            ends.append((y * (size + 1) + x, (y + 1) * (size + 1) + x))
    for step, off in ((0.5, 0.0), (0.25, 0.4 * ON_EDGE), (0.75, 3.0 * ON_EDGE), (0.5, 0.9 * ON_EDGE)):
        points.append((offset[0] + step * scale, offset[1] + off, offset[2]))
    return np.array(points, dtype=np.float64), np.array(ends, dtype=np.int64)


class NearEdgesTests(unittest.TestCase):
    def check_same(self, points, ends, edges, reach):
        got = near.near_pairs(points, ends, edges, reach)
        self.assertEqual(set(zip(got[0].tolist(), got[1].tolist())), plain_pairs(points, ends, edges, reach))
        return got

    def test_a_cracked_grid_gives_the_same_pairs_as_the_plain_search(self):
        for offset, scale in (((0.0, 0.0, 0.0), 0.1), ((37.5, -12.25, 4.0), 0.37), ((-150.0, 80.0, 3.0), 2.0)):
            points, ends = cracked_grid(6, offset, scale)
            edges = np.arange(6)
            reach = 2.0 * ON_EDGE + 4e-6 * (float(np.abs(points).max()) + 1.0)
            pairs = self.check_same(points, ends, edges, reach)
            self.assertTrue(len(pairs[0]))

    def test_random_points_and_edges_give_the_same_pairs(self):
        rng = np.random.default_rng(7)
        for count, spread, reach in ((60, 1.0, 0.05), (200, 10.0, 0.4), (120, 0.01, 2e-4), (80, 50.0, 1e-5)):
            points = rng.random((count, 3)) * spread
            ends = rng.integers(0, count, size=(count * 2, 2))
            ends = ends[ends[:, 0] != ends[:, 1]]
            edges = rng.choice(len(ends), size=len(ends) // 3, replace=False)
            self.check_same(points, ends, edges, reach)

    def test_points_on_long_edges_and_in_dense_clusters_are_found(self):
        rng = np.random.default_rng(3)
        cluster = rng.random((300, 3)) * 0.002
        line = np.stack([np.linspace(-5.0, 5.0, 40), np.full(40, 0.001), np.full(40, 0.001)], axis=1)
        points = np.concatenate([cluster, line, [[-5.0, 0.001, 0.001], [5.0, 0.001, 0.001]]])
        ends = np.array([[len(points) - 2, len(points) - 1], [0, 1], [2, 3]], dtype=np.int64)
        pairs = self.check_same(points, ends, np.arange(3), 1e-4)
        self.assertGreaterEqual(int((pairs[0] == 0).sum()), 38)

    def test_every_pair_the_exact_test_passes_is_found(self):
        rng = np.random.default_rng(11)
        for offset, scale in (((0.0, 0.0, 0.0), 0.1), ((95.0, -60.0, 12.0), 0.5)):
            points, ends = cracked_grid(5, offset, scale)
            jitter = rng.normal(0.0, ON_EDGE, size=(4, 3))
            points[-4:] += jitter
            points = points.astype(np.float32).astype(np.float64)
            edges = np.arange(len(ends))
            reach = 2.0 * ON_EDGE + 4e-6 * (float(np.abs(points).max()) + 1.0)
            got = near.near_pairs(points, ends, edges, reach)
            found = set(zip(got[0].tolist(), got[1].tolist()))
            self.assertLessEqual(exact_pairs(points, ends, edges), found)

    def test_nothing_to_look_at_gives_no_pairs(self):
        points, ends = cracked_grid(2, (0.0, 0.0, 0.0), 1.0)
        got = near.near_pairs(points, ends, np.zeros(0, dtype=np.int64), 1e-5)
        self.assertEqual((len(got[0]), len(got[1])), (0, 0))
        got = near.near_pairs(np.zeros((0, 3)), np.zeros((0, 2)), np.zeros(0, dtype=np.int64), 1e-5)
        self.assertEqual(len(got[0]), 0)

    def test_a_large_mesh_with_many_open_edges_is_quick(self):
        points, ends = cracked_grid(400, (3.0, 4.0, 1.0), 0.01)
        edges = np.arange(len(ends) // 4)
        started = time.monotonic()
        near.near_pairs(points, ends, edges, 2.0 * ON_EDGE + 4e-6 * 6.0)
        self.assertLess(time.monotonic() - started, 20.0)


if __name__ == "__main__":
    unittest.main()
