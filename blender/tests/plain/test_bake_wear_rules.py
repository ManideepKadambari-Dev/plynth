"""The numbers of the baked wear layer of issue 161 without Blender: directions, occlusion, thickness and the edge
value. Run: python -I blender/tests/plain/run_plain_tests.py test_bake_wear_rules.py
"""
import math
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

from plynth.exporting import bake_wear_rules as rules  # noqa: E402


class Numbers(unittest.TestCase):
    # Every direction is a unit vector in the upper half, and the same each time.
    def test_hemisphere(self):
        found = rules.hemisphere(24)
        self.assertTrue(np.allclose(np.linalg.norm(found, axis=1), 1.0))
        self.assertTrue(np.all(found[:, 2] >= 0.0))
        self.assertTrue(np.array_equal(found, rules.hemisphere(24)))

    # Turned around a normal, every direction stays in that normal's half space.
    def test_directions_follow_the_normal(self):
        normals = np.array([[0.0, 0.0, 1.0], [1.0, 0.0, 0.0], [0.0, -1.0, 0.0], [0.577, 0.577, 0.577]])
        normals /= np.linalg.norm(normals, axis=1, keepdims=True)
        around = rules.directions_around(normals, 16)
        self.assertEqual(around.shape, (4, 16, 3))
        self.assertTrue(np.all(np.einsum("nkc,nc->nk", around, normals) >= -1e-9))
        self.assertTrue(np.allclose(np.linalg.norm(around, axis=2), 1.0))

    # Free rays give 1, every ray hitting at once gives 0, and a nearer hit darkens more than a far one.
    def test_occlusion(self):
        free = np.full((1, 8), np.inf)
        shut = np.zeros((1, 8))
        near = np.full((1, 8), 0.1)
        far = np.full((1, 8), 0.9)
        self.assertAlmostEqual(float(rules.occlusion(free)[0]), 1.0)
        self.assertAlmostEqual(float(rules.occlusion(shut)[0]), 0.0)
        self.assertLess(float(rules.occlusion(near)[0]), float(rules.occlusion(far)[0]))

    # A thin part reads low, a thick one or one with nothing behind it reads 1.
    def test_thickness(self):
        values = rules.thickness(np.array([0.05, 0.25, 0.5, 2.0, np.inf]))
        self.assertTrue(np.allclose(values, [0.1, 0.5, 1.0, 1.0, 1.0]))

    # A flat vertex is 0.5, a convex edge goes up to 1, a concave corner down to 0.
    def test_edge_value(self):
        values = rules.edge_value(np.array([0.0, math.radians(2), math.pi / 2, -math.pi / 2, math.pi]))
        self.assertTrue(np.allclose(values, [0.5, 0.5, 1.0, 0.0, 1.0]))

    # A vertex takes the signed angle of its sharpest edge.
    def test_sharpest_angles(self):
        edges = np.array([[0, 1], [1, 2], [2, 3]])
        angles = np.array([0.2, -1.0, 0.5])
        found = rules.sharpest_angles(edges, angles, 5)
        self.assertTrue(np.allclose(found, [0.2, -1.0, -1.0, 0.5, 0.0]))


if __name__ == "__main__":
    unittest.main()
