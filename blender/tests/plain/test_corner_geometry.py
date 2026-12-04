"""The corner light and corner post geometry without Blender.
Run: python -I blender/tests/plain/run_plain_tests.py test_corner_geometry.py
"""
import importlib.util
import os
import unittest

PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "plynth", "fills",
                    "corner_geometry.py")
spec = importlib.util.spec_from_file_location("corner_geometry", PATH)
geo = importlib.util.module_from_spec(spec)
spec.loader.exec_module(geo)


class CornerGeometryTests(unittest.TestCase):
    # The start jamb light runs from the joint at the corner to the jamb, as head rail, sill rail and pane.
    def test_start_light(self):
        pieces = geo.light_pieces("start", -0.5, (0.9, 2.1), -0.8, lambda w: -0.8 - w, 0.07, 0.006)
        self.assertEqual([p["slot"] for p in pieces], ["frame", "frame", "glass"])
        for piece in pieces:
            self.assertEqual(piece["u1"], -0.5)
            self.assertAlmostEqual(piece["u0"], -0.8)
            self.assertIsNotNone(piece["start"])
            self.assertIsNone(piece["end"])
        glass = pieces[2]
        self.assertAlmostEqual(glass["v0"], 0.95)
        self.assertAlmostEqual(glass["v1"], 2.05)

    # The end jamb light runs from the jamb out to the corner.
    def test_end_light(self):
        pieces = geo.light_pieces("end", 0.5, (0.0, 1.0), 0.8, lambda w: 0.8, 0.07, 0.006)
        for piece in pieces:
            self.assertEqual(piece["u0"], 0.5)
            self.assertAlmostEqual(piece["u1"], 0.8)
            self.assertIsNone(piece["start"])

    # With a post the light stops at the face of the post on its own side.
    def test_light_stops_at_post(self):
        start = geo.light_pieces("start", -0.5, (0.0, 1.0), -0.8, lambda w: -0.8 - w, 0.07, 0.006, 0.1)
        self.assertAlmostEqual(start[0]["u0"], -0.75)
        self.assertAlmostEqual(start[0]["start"](0.03), -0.75)
        end = geo.light_pieces("end", 0.5, (0.0, 1.0), 0.8, lambda w: 0.8, 0.07, 0.006, 0.1)
        self.assertAlmostEqual(end[0]["u1"], 0.75)

    # No light when the corner is at the jamb or inside the post's reach.
    def test_no_light_without_gap(self):
        self.assertEqual(geo.light_pieces("start", -0.5, (0.0, 1.0), -0.5, lambda w: -0.5, 0.07, 0.006), [])
        self.assertEqual(geo.light_pieces("end", 0.5, (0.0, 1.0), 0.55, lambda w: 0.55, 0.07, 0.006, 0.2), [])

    # The post stands on the corner point, square, sill to head, moved back by the depth.
    def test_post_box(self):
        box = geo.post_box(0.8, 0.12, 0.0, 2.1, 0.05)
        self.assertEqual(box[:4], (0.8 - 0.06, 0.8 + 0.06, 0.0, 2.1))
        self.assertAlmostEqual(box[4], -0.11)
        self.assertAlmostEqual(box[5], 0.01)

    # Only the lower id builds the post, and a corner post asset on either opening skips it.
    def test_who_builds_post(self):
        self.assertTrue(geo.builds_post("a", "b", 0.1, None))
        self.assertFalse(geo.builds_post("b", "a", 0.1, None))
        self.assertFalse(geo.builds_post("a", "b", 0.0, None))
        self.assertFalse(geo.builds_post("a", "b", None, []))
        asset = [{"part": "b", "role": "corner_post"}]
        self.assertFalse(geo.builds_post("a", "b", 0.1, asset))
        self.assertFalse(geo.builds_post("b", "a", 0.1, asset))
        other = [{"part": "b", "role": "column"}, {"part": "z", "role": "corner_post"}]
        self.assertTrue(geo.builds_post("a", "b", 0.1, other))

    # Frame depth and glass follow the fill.
    def test_fill_sizes(self):
        self.assertEqual(geo.frame_depth_of({"fill": "shop_front"}), 0.1)
        self.assertEqual(geo.frame_depth_of({"type": "window"}), 0.07)
        self.assertEqual(geo.glass_of({"fill": "glass_wall"}), 0.01)


if __name__ == "__main__":
    unittest.main()
