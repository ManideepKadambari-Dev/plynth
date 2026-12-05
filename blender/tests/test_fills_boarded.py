import unittest

import bpy

import helpers  # noqa: F401
from opening_helpers import round_arch
from plynth.building import opening_fills
from plynth.registry import OPENING_FILLS
from test_fills_facade import FacadeFillTest, islands, opening


class BoardedFillTests(FacadeFillTest):
    # The boarded fill is registered by the id core gives and never replaces a window's own fill.
    def test_registered(self):
        entry = OPENING_FILLS.get("boarded")
        self.assertIsNotNone(entry)
        self.assertEqual(tuple(entry.types), ())

    # A boarded window is a closed solid in the frame slot alone: the frame and boards across it, with gaps between.
    def test_default(self):
        obj = self.make("boarded", [opening("window", "boarded", 1.2, 1.2, sill=0.9)])
        self.assert_solid(obj, ["Frame"])
        self.assert_no_collision(obj)
        self.assertEqual(obj.name, "f1_o1_Window")
        self.assertGreaterEqual(len(islands(obj, "Frame")), 1 + 5)

    # The same opening gives the same boards each time.
    def test_same_each_time(self):
        first = self.make("boarded", [opening("window", "boarded", 1.0, 1.4, sill=0.8)])
        count = len(first.data.vertices)
        self.setUp()
        again = self.make("boarded", [opening("window", "boarded", 1.0, 1.4, sill=0.8)])
        self.assertEqual(len(again.data.vertices), count)

    # An arched window is boarded inside its outline too, through the build step.
    def test_arch_through_build_step(self):
        found = opening("window", "boarded", 1.0, 1.6, sill=0.8, outline=round_arch(1.0, 1.6), shape="round_arch")
        floor = {"id": "f1", "elevation": 0.0, "openings": [found]}
        self.assertTrue(opening_fills.build_fill(self.ctx, floor, found))
        made = bpy.data.objects["f1_o1_Window"]
        self.assertEqual([m.name for m in made.data.materials], ["Frame"])


if __name__ == "__main__":
    unittest.main()
