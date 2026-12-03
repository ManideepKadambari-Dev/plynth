"""The weathering rules without Blender. Run: python -I blender/tests/plain/run_plain_tests.py test_weathering_rules.py"""
import os
import sys
import unittest

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

from plynth.building import weathering_rules as rules  # noqa: E402

WEATHERING = {"amount": 1.0, "dirt_height": 0.6, "streaks": True, "edge_wear": True, "seed": 3}


# A job floor with one window and one door on a wall along x through the origin.
def floor_with_openings(elevation=0.0):
    window = {"type": "window", "sill": 0.9, "width": 1.2, "height": 1.2, "thickness": 0.2, "centre": [2.0, 0.0],
              "tangent": [1.0, 0.0], "right": [0.0, -1.0]}
    door = dict(window, type="door", sill=0.0, centre=[5.0, 0.0])
    return {"id": "f1", "elevation": elevation, "openings": [window, door]}


class NoiseTests(unittest.TestCase):
    # Noise stays from 0 to 1, is the same for the same seed and differs for another one.
    def test_noise_range_and_seed(self):
        values = [rules.noise(x * 0.37, y * 0.21, z * 0.5, 3) for x in range(10) for y in range(5) for z in range(4)]
        self.assertTrue(all(0.0 <= v <= 1.0 for v in values))
        again = [rules.noise(x * 0.37, y * 0.21, z * 0.5, 3) for x in range(10) for y in range(5) for z in range(4)]
        self.assertEqual(values, again)
        other = [rules.noise(x * 0.37, y * 0.21, z * 0.5, 4) for x in range(10) for y in range(5) for z in range(4)]
        self.assertNotEqual(values, other)
        self.assertGreater(max(values) - min(values), 0.2)

    # Noise is smooth: close points give close values.
    def test_noise_is_smooth(self):
        a = rules.noise(1.0, 2.0, 0.5, 9)
        b = rules.noise(1.001, 2.0, 0.5, 9)
        self.assertLess(abs(a - b), 0.02)


class ChannelTests(unittest.TestCase):
    # Dirt is strongest at the ground, gone at the dirt height and above, and none without a height.
    def test_dirt(self):
        self.assertGreater(rules.dirt(0.0, 0.0, 0.6, 1.0, 0.5), 0.9)
        self.assertGreater(rules.dirt(0.1, 0.0, 0.6, 1.0, 0.5), rules.dirt(0.4, 0.0, 0.6, 1.0, 0.5))
        self.assertEqual(rules.dirt(0.6, 0.0, 0.6, 1.0, 0.5), 0.0)
        self.assertEqual(rules.dirt(2.0, 0.0, 0.6, 1.0, 0.5), 0.0)
        self.assertEqual(rules.dirt(0.0, 0.0, 0.0, 1.0, 0.5), 0.0)
        self.assertLessEqual(rules.dirt(-1.0, 0.0, 0.6, 1.0, 1.0), 1.0)
        self.assertLess(rules.dirt(0.0, 0.0, 0.6, 0.2, 0.5), rules.dirt(0.0, 0.0, 0.6, 1.0, 0.5))

    # Streaks start at the bottom edge, fade down to the length and stay inside the width.
    def test_streak(self):
        self.assertGreater(rules.streak(0.0, 0.0, 0.6, 0.9, 1.0, 1.0), 0.9)
        self.assertGreater(rules.streak(0.0, -0.2, 0.6, 0.9, 1.0, 1.0), rules.streak(0.0, -0.7, 0.6, 0.9, 1.0, 1.0))
        self.assertEqual(rules.streak(0.0, -0.9, 0.6, 0.9, 1.0, 1.0), 0.0)
        self.assertEqual(rules.streak(0.0, 0.1, 0.6, 0.9, 1.0, 1.0), 0.0)
        self.assertEqual(rules.streak(0.7, -0.1, 0.6, 0.9, 1.0, 1.0), 0.0)
        self.assertEqual(rules.streak(0.0, -0.1, 0.6, 0.0, 1.0, 1.0), 0.0)

    # Cut lines cover the width evenly, both edges included, at most the spacing apart.
    def test_streak_cuts(self):
        cuts = rules.streak_cuts(0.6)
        self.assertAlmostEqual(cuts[0], -0.6)
        self.assertAlmostEqual(cuts[-1], 0.6)
        gaps = [b - a for a, b in zip(cuts, cuts[1:])]
        self.assertTrue(all(gap <= rules.STREAK_SPACING + 1e-9 for gap in gaps))
        self.assertEqual(rules.streak_cuts(0.0), [])
        self.assertEqual(len(rules.streak_cuts(0.1)), 2)

    # Streaks never run below the ground.
    def test_streak_length(self):
        self.assertEqual(rules.streak_length(0.9, 0.0), rules.STREAK_LENGTH)
        self.assertAlmostEqual(rules.streak_length(0.3, 0.0), 0.3)
        self.assertEqual(rules.streak_length(-0.5, 0.0), 0.0)


class OpeningTests(unittest.TestCase):
    # Only windows and plain openings with a sill get streaks, at the floor's level plus the sill.
    def test_streak_openings(self):
        found = rules.streak_openings([floor_with_openings(3.0)])
        self.assertEqual(len(found), 1)
        self.assertAlmostEqual(found[0]["bottom"], 3.9)
        self.assertAlmostEqual(found[0]["half_width"], 0.6)
        ruined = floor_with_openings()
        ruined["openings"][0]["ruined"] = True
        self.assertEqual(rules.streak_openings([ruined]), [])

    # A point under the window on the wall gets a streak, one beside it or through the wall's far side does not.
    def test_streak_at(self):
        openings = rules.streak_openings([floor_with_openings()])
        self.assertGreater(rules.streak_at((2.0, -0.1, 0.8), openings, 0.0, 1.0, 1.0), 0.5)
        self.assertEqual(rules.streak_at((3.0, -0.1, 0.8), openings, 0.0, 1.0, 1.0), 0.0)
        self.assertEqual(rules.streak_at((2.0, -2.0, 0.8), openings, 0.0, 1.0, 1.0), 0.0)
        self.assertEqual(rules.streak_at((5.0, -0.1, 0.0), openings, 0.0, 1.0, 1.0), 0.0)

    # The ground is the plan's ground floor, or the first floor.
    def test_ground_level(self):
        floors = [{"id": "b1", "elevation": -3.0}, {"id": "f1", "elevation": 0.0}]
        self.assertEqual(rules.ground_level(floors, "f1"), 0.0)
        self.assertEqual(rules.ground_level(floors, None), -3.0)
        self.assertEqual(rules.ground_level([], None), 0.0)


class CornerTests(unittest.TestCase):
    # Only outside surfaces weather.
    def test_surfaces(self):
        for surface in ("Wall_Outside", "Roof", "Foundation", "Fascia"):
            self.assertTrue(rules.weathers(surface), surface)
        for surface in ("Wall_Inside", "Floor", "Ceiling", "Glass", "Light_Strip", "Trim", "Frame", None, "Unknown"):
            self.assertFalse(rules.weathers(surface), surface)

    # A wall corner at the ground gets dirt, a streak under the window and wear on a corner; switches turn each off.
    def test_corner_colour(self):
        openings = rules.streak_openings([floor_with_openings()])
        red, green, blue, alpha = rules.corner_colour((2.0, -0.1, 0.05), True, True, WEATHERING, openings, 0.0)
        self.assertGreater(red, 0.5)
        self.assertGreater(green, 0.0)
        self.assertGreater(blue, 0.0)
        self.assertEqual(alpha, 1.0)
        quiet = dict(WEATHERING, streaks=False, edge_wear=False)
        red2, green2, blue2, _ = rules.corner_colour((2.0, -0.1, 0.05), True, True, quiet, openings, 0.0)
        self.assertEqual((red2, green2, blue2), (red, 0.0, 0.0))
        flat = rules.corner_colour((2.0, -0.1, 0.05), False, False, WEATHERING, openings, 0.0)
        self.assertEqual(flat, (0.0, 0.0, 0.0, 1.0))
        again = rules.corner_colour((2.0, -0.1, 0.05), True, True, WEATHERING, openings, 0.0)
        self.assertEqual(again, (red, green, blue, alpha))


if __name__ == "__main__":
    unittest.main()
