"""The numbers of the fake interiors of issue 257 without Blender: which rooms are pictured, the one point view of a
room, the atlas grid and the interiors file. Run: python -I blender/tests/plain/run_plain_tests.py
test_fake_interior_rules.py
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

from plynth.exporting import fake_interior_rules as rules  # noqa: E402


# Returns a room box of the given size with its floor at height z.
def room(name, x, y, z=0.0, ceiling=None):
    return {"id": name, "min": [0.0, 0.0, z], "max": [x, y, z], "ceiling": ceiling}


class Rooms(unittest.TestCase):
    # The largest rooms come first, tiny ones are left out and no more than eight are kept.
    def test_pick(self):
        rooms = [room("hall", 1.0, 6.0), room("bed", 3.0, 4.0), room("living", 6.0, 5.0)]
        rooms += [room("r%d" % i, 2.0, 2.0) for i in range(10)]
        picked = [found["id"] for found in rules.pick_rooms(rooms)]
        self.assertEqual(picked[:2], ["living", "bed"])
        self.assertNotIn("hall", picked)
        self.assertEqual(len(picked), rules.MAX_ROOMS)

    # The camera stands in front of the long wall as far out as the room is deep, so the back wall is half the
    # picture: the frame at the window wall is the wall itself and at the back wall twice as wide.
    def test_view(self):
        view = rules.view_of(room("living", 6.0, 4.0, z=3.0, ceiling=5.8))
        self.assertEqual(view["width"], 6.0)
        self.assertEqual(view["depth"], 4.0)
        self.assertAlmostEqual(view["height"], 2.8)
        self.assertAlmostEqual(view["distance"], 4.0)
        self.assertEqual(view["direction"], (0.0, 1.0, 0.0))
        self.assertAlmostEqual(view["camera"][1], -4.0)
        self.assertAlmostEqual(view["camera"][2], 4.4)
        frame_at = lambda distance: 2.0 * distance * math.tan(view["fov"] / 2.0)
        self.assertAlmostEqual(frame_at(view["distance"]), 6.0)
        self.assertAlmostEqual(6.0 / frame_at(view["distance"] + view["depth"]), rules.FAR_FRACTION)
        turned = rules.view_of(room("deep", 3.0, 7.0))
        self.assertEqual(turned["direction"], (1.0, 0.0, 0.0))
        self.assertEqual(turned["width"], 7.0)
        self.assertAlmostEqual(turned["height"], rules.DEFAULT_HEIGHT)

    # The render keeps the window wall's shape at CELL pixels across its longer side.
    def test_render_size(self):
        self.assertEqual(rules.render_size({"width": 6.0, "height": 3.0}, 1024), (1024, 512))
        self.assertEqual(rules.render_size({"width": 2.0, "height": 3.0}, 1024), (683, 1024))


class Atlas(unittest.TestCase):
    # Four pictures to a row, and a grid place without a picture repeats the first.
    def test_grid(self):
        self.assertEqual(rules.grid(1), (1, 1))
        self.assertEqual(rules.grid(4), (4, 1))
        self.assertEqual(rules.grid(5), (4, 2))
        cells = [np.full((4, 4, 3), value, dtype=np.float64) for value in (0.1, 0.2, 0.3, 0.4, 0.5)]
        found = rules.atlas(cells, 4)
        self.assertEqual(found.shape, (8, 16, 3))
        self.assertAlmostEqual(found[0, 0, 0], 0.1)
        self.assertAlmostEqual(found[0, 12, 0], 0.4)
        self.assertAlmostEqual(found[4, 0, 0], 0.5)
        self.assertAlmostEqual(found[4, 4, 0], 0.1)

    # A large picture is averaged down to a cell, a small one keeps its pixels.
    def test_to_cell(self):
        big = np.zeros((8, 8, 3))
        big[:, 4:] = 1.0
        cell = rules.to_cell(big, 2)
        self.assertTrue(np.allclose(cell[:, 0], 0.0))
        self.assertTrue(np.allclose(cell[:, 1], 1.0))
        small = np.arange(4 * 3, dtype=np.float64).reshape(2, 2, 3)
        grown = rules.to_cell(small, 4)
        self.assertEqual(grown.shape, (4, 4, 3))
        self.assertTrue(np.array_equal(grown[0, 0], small[0, 0]))
        self.assertTrue(np.array_equal(grown[3, 3], small[1, 1]))
        wide = rules.to_cell(np.ones((3, 9, 3)), 6)
        self.assertTrue(np.allclose(wide, 1.0))

    # The interiors file has what the engine reads, with the middle room size.
    def test_doc(self):
        views = [{"width": 4.0, "height": 2.7, "depth": 3.0}, {"width": 6.0, "height": 3.0, "depth": 5.0},
                 {"width": 5.0, "height": 2.8, "depth": 4.0}]
        size = rules.room_size(views)
        self.assertEqual(size, [5.0, 2.8, 4.0])
        doc = rules.interiors_doc("Textures/T_A_Interiors.png", 3, size, [])
        self.assertEqual(doc["format"], "plynth-interiors")
        self.assertEqual((doc["columns"], doc["rows"], doc["rooms"]), (3, 1, 3))
        self.assertEqual(doc["far_fraction"], 0.5)
        self.assertEqual(rules.room_size([]), [4.0, rules.DEFAULT_HEIGHT, 4.0])


if __name__ == "__main__":
    unittest.main()
