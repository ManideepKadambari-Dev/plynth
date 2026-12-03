"""Tests of the plain number work that bends fills on curved walls, with no Blender: python -I test_curve_rules.py"""
import importlib.util
import math
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "fills", "curve.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("curve", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


curve = load_module()


# An opening on a circle round the origin, its centre at an angle, its right side pointing out or in.
def opening_on(radius, angle, width=1.0, outward=True, forward=True, depth=0.0):
    cx, cy = math.cos(angle), math.sin(angle)
    tangent = (-cy, cx) if forward else (cy, -cx)
    right = (cx, cy) if outward else (-cx, -cy)
    at = radius + (depth if outward else -depth)
    return {"centre": [cx * at, cy * at], "tangent": list(tangent), "right": list(right), "width": width,
            "curve": {"centre": [0.0, 0.0], "radius": radius}}


# The world point of (u, w) in an opening's flat box.
def flat(opening, u, w):
    cx, cy = opening["centre"]
    tx, ty = opening["tangent"]
    rx, ry = opening["right"]
    return cx + tx * u + rx * w, cy + ty * u + ry * w


class ArcSegmentTests(unittest.TestCase):
    # The count keeps every segment within 7.5 degrees and 5 mm of the arc, and one fewer would not.
    def test_count_is_the_smallest_within_the_limits(self):
        for radius in (0.5, 1.0, 3.0, 9.0, 50.0):
            for sweep in (0.05, 0.3, 1.0, math.pi / 2.0, math.pi):
                count = curve.arc_segment_count(radius, sweep)
                self.assertGreaterEqual(count, 2)
                self.assertLessEqual(sweep / count, curve.ARC_MAX_SEGMENT_ANGLE + 1e-12)
                self.assertLessEqual(radius * (1.0 - math.cos(sweep / count / 2.0)), curve.ARC_MAX_DEVIATION * (1 + 1e-12))
                if count > 2:
                    fewer = count - 1
                    self.assertTrue(sweep / fewer > curve.ARC_MAX_SEGMENT_ANGLE or
                                    radius * (1.0 - math.cos(sweep / fewer / 2.0)) > curve.ARC_MAX_DEVIATION)

    # A sweep of nothing or a radius that is not a number gives the least count.
    def test_degenerate_arcs_give_two(self):
        self.assertEqual(curve.arc_segment_count(3.0, 0.0), 2)
        self.assertEqual(curve.arc_segment_count(0.0, 1.0), 2)
        self.assertEqual(curve.arc_segment_count(float("nan"), 1.0), 2)


class BendTests(unittest.TestCase):
    # Along the box's middle a point goes the same length round the circle, either way round and on either side.
    def test_u_becomes_length_along_the_circle(self):
        for outward in (True, False):
            for forward in (True, False):
                opening = opening_on(3.0, 0.7, outward=outward, forward=forward)
                bend = curve.bender(opening)
                cx, cy = opening["centre"]
                for u in (-0.6, -0.2, 0.0, 0.35, 0.5):
                    x, y = bend(*flat(opening, u, 0.0))
                    self.assertAlmostEqual(math.hypot(x, y), 3.0, places=12)
                    between = math.atan2(cx * y - cy * x, cx * x + cy * y)
                    self.assertAlmostEqual(abs(between) * 3.0, abs(u), places=12)
                    tx, ty = opening["tangent"]
                    if abs(u) > 0.0:
                        self.assertGreater((x - cx) * tx * u + (y - cy) * ty * u, 0.0)

    # Across the box a point stays the same distance from the wall's centre line, out or in as right points.
    def test_w_stays_the_distance_from_the_circle(self):
        for outward in (True, False):
            opening = opening_on(2.0, -1.2, outward=outward)
            bend = curve.bender(opening)
            for w in (-0.1, 0.0, 0.07):
                x, y = bend(*flat(opening, 0.4, w))
                self.assertAlmostEqual(math.hypot(x, y), 2.0 + (w if outward else -w), places=12)

    # The middle of the box stays where it is.
    def test_the_centre_stays(self):
        opening = opening_on(4.0, 2.0)
        x, y = curve.bender(opening)(*opening["centre"])
        self.assertAlmostEqual(x, opening["centre"][0], places=12)
        self.assertAlmostEqual(y, opening["centre"][1], places=12)

    # A fill moved across the wall by its depth bends round the circle at that distance.
    def test_a_moved_centre_keeps_its_depth(self):
        opening = opening_on(3.0, 0.3, depth=0.05)
        x, y = curve.bender(opening)(*flat(opening, 0.45, 0.0))
        self.assertAlmostEqual(math.hypot(x, y), 3.05, places=12)

    # An opening on a straight wall is not bent.
    def test_straight_walls_stay_flat(self):
        opening = {"centre": [1.0, 2.0], "tangent": [1.0, 0.0], "right": [0.0, -1.0], "width": 1.0}
        self.assertIsNone(curve.bender(opening))
        self.assertEqual(curve.bend_point(opening, (1.5, 2.0, 0.3)), (1.5, 2.0, 0.3))
        self.assertEqual(curve.cut_positions(opening, -0.5, 0.5), [])

    # A bent point keeps its height.
    def test_bend_point_keeps_the_height(self):
        opening = opening_on(3.0, 0.0)
        x, y, z = curve.bend_point(opening, (3.0, 0.5, 1.25))
        self.assertAlmostEqual(math.hypot(x, y), 3.0, places=12)
        self.assertEqual(z, 1.25)


class CutTests(unittest.TestCase):
    # Inside the opening the cuts are where core breaks the hole's outline.
    def test_cuts_match_the_hole(self):
        opening = opening_on(3.0, 0.0, width=1.0)
        count = curve.arc_segment_count(3.0, 1.0 / 3.0)
        wanted = [-0.5 + k / count for k in range(1, count)]
        got = curve.cut_positions(opening, -0.5, 0.5)
        self.assertEqual(len(got), len(wanted))
        for a, b in zip(got, wanted):
            self.assertAlmostEqual(a, b, places=12)

    # A fill reaching past the opening is cut on at the same spacing, and never at its own ends.
    def test_cuts_carry_on_past_the_opening(self):
        opening = opening_on(3.0, 0.0, width=1.0)
        step = 1.0 / curve.arc_segment_count(3.0, 1.0 / 3.0)
        got = curve.cut_positions(opening, -0.5 - 1.5 * step, 0.5 + 0.2 * step)
        self.assertAlmostEqual(got[0], -0.5 - step, places=12)
        self.assertAlmostEqual(got[-1], 0.5, places=12)
        self.assertNotIn(-0.5 - 1.5 * step, got)
        self.assertEqual(curve.cut_positions(opening, 0.5, 0.5), [])


if __name__ == "__main__":
    unittest.main()
