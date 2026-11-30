"""Tests of the plain number work of the surface bake, with no Blender: python -I test_surface_math.py"""
import importlib.util
import os
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "materials", "surface_math.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("surface_math", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


surface_math = load_module()


class DilateTests(unittest.TestCase):
    # One covered pixel grows to the pixels around it, one step at a time.
    def test_grows_one_step_per_round(self):
        rgb = np.zeros((7, 7, 3), dtype=np.float32)
        mask = np.zeros((7, 7), dtype=bool)
        rgb[3, 3] = (1.0, 0.5, 0.25)
        mask[3, 3] = True
        grown, covered = surface_math.dilate(rgb, mask, 2)
        self.assertEqual(int(covered.sum()), 25)
        self.assertTrue(covered[1:6, 1:6].all())
        self.assertFalse(covered[0].any())
        np.testing.assert_allclose(grown[1, 1], (1.0, 0.5, 0.25))

    # What is already covered is never changed, and an empty mask stays empty.
    def test_keeps_covered_pixels(self):
        rgb = np.random.RandomState(1).rand(5, 5, 3).astype(np.float32)
        mask = np.zeros((5, 5), dtype=bool)
        mask[:, :2] = True
        grown, covered = surface_math.dilate(rgb, mask, 3)
        np.testing.assert_array_equal(grown[:, :2], rgb[:, :2])
        self.assertTrue(covered.all())
        none, still = surface_math.dilate(rgb, np.zeros((5, 5), dtype=bool), 3)
        self.assertFalse(still.any())

    # A gap between two islands that is as wide as the margin is closed.
    def test_closes_the_margin(self):
        rgb = np.zeros((4, 12, 3), dtype=np.float32)
        mask = np.zeros((4, 12), dtype=bool)
        mask[:, :4] = True
        mask[:, 8:] = True
        rgb[:, :4] = 0.2
        rgb[:, 8:] = 0.8
        grown, covered = surface_math.dilate(rgb, mask, 2)
        self.assertTrue(covered.all())
        self.assertAlmostEqual(float(grown[0, 4, 0]), 0.2, places=5)
        self.assertAlmostEqual(float(grown[0, 7, 0]), 0.8, places=5)

    # What dilating did not reach gets the flat value, or the average of the covered pixels.
    def test_fill_rest(self):
        rgb = np.zeros((2, 2, 3), dtype=np.float32)
        rgb[0, 0] = (0.2, 0.4, 0.6)
        mask = np.array([[True, False], [False, False]])
        np.testing.assert_allclose(surface_math.fill_rest(rgb, mask)[1, 1], (0.2, 0.4, 0.6))
        np.testing.assert_allclose(surface_math.fill_rest(rgb, mask, (0.5, 0.5, 1.0))[1, 1], (0.5, 0.5, 1.0))


class CoordinateTests(unittest.TestCase):
    # Generated coordinates run from 0 at the low corner of the box to 1 at the high corner.
    def test_generated(self):
        points = np.array([[0.0, -1.0, 2.0], [1.0, 1.0, 4.0], [0.5, 0.0, 3.0]])
        found = surface_math.generated_coordinates(points, (0.0, -1.0, 2.0), (1.0, 1.0, 4.0))
        np.testing.assert_allclose(found, [[0, 0, 0], [1, 1, 1], [0.5, 0.5, 0.5]])

    # A flat box does not divide by zero.
    def test_generated_flat(self):
        found = surface_math.generated_coordinates(np.array([[1.0, 2.0, 0.0]]), (0, 0, 0), (2.0, 4.0, 0.0))
        self.assertTrue(np.isfinite(found).all())

    # The loops of chosen faces come out in face order.
    def test_loops_of(self):
        starts = np.array([0, 4, 7, 11])
        totals = np.array([4, 3, 4, 3])
        found = surface_math.loops_of(starts, totals, np.array([1, 3]))
        self.assertEqual(found.tolist(), [4, 5, 6, 11, 12, 13])


class FitTests(unittest.TestCase):
    # UV points inside the unit square need no change.
    def test_inside(self):
        self.assertIsNone(surface_math.fit_into_square(np.array([[0.1, 0.1], [0.9, 0.8]]), 0.02))

    # Points outside are scaled and moved to sit inside with the margin.
    def test_outside(self):
        uv = np.array([[-1.0, 0.0], [3.0, 2.0]])
        scale, shift = surface_math.fit_into_square(uv, 0.02)
        moved = uv * scale + shift
        self.assertGreaterEqual(float(moved.min()), 0.02 - 1e-6)
        self.assertLessEqual(float(moved.max()), 0.98 + 1e-6)


if __name__ == "__main__":
    unittest.main()
