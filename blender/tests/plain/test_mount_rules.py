"""The mount rules of issue 293 on small made up lamps, in plain Python with no Blender: the face each is fixed by and
the turns that put it in place. Run: python -I blender/tests/plain/run_plain_tests.py test_mount_rules.py
"""
import os
import sys
import unittest

try:
    import numpy  # noqa: F401
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
TESTS = os.path.normpath(os.path.join(HERE, ".."))
BLENDER = os.path.normpath(os.path.join(HERE, "..", ".."))
for folder in (TESTS, BLENDER):
    if folder not in sys.path:
        sys.path.insert(0, folder)

import lamp_shapes  # noqa: E402
from plynth import mount_rules  # noqa: E402


# Runs the mount rules on a made up mesh for a kind.
def found(mesh, kind):
    tris, glow = lamp_shapes.triangles(mesh)
    return mount_rules.decide(mount_rules.measure(tris, glow), kind)


class MountRuleTests(unittest.TestCase):
    # Checks the face and turns found for a mesh, and that a proposed turn is sure enough to be made.
    def assert_mount(self, mesh, kind, face, turns):
        result = found(mesh, kind)
        self.assertEqual(result["face"], face, result["reason"])
        self.assertEqual(result["turns"], turns)
        if any(turns):
            self.assertGreaterEqual(result["confidence"], mount_rules.APPLY_CONFIDENCE)
        return result

    # A pendant hangs by the canopy plate at the end of its stem, also when it is stored upside down.
    def test_stem_with_plate(self):
        self.assert_mount(lamp_shapes.stem_with_plate(), "ceiling", "top", [0, 0, 0])
        self.assert_mount(lamp_shapes.upside_down(lamp_shapes.stem_with_plate()), "ceiling", "bottom", [0, 180, 0])

    # A light hung by three cables from three cups to one long LED bar hangs by its cups, not by an end of the bar.
    def test_several_cables(self):
        result = self.assert_mount(lamp_shapes.triple_pendant(), "ceiling", "top", [0, 0, 0])
        self.assertGreaterEqual(result["confidence"], mount_rules.APPLY_CONFIDENCE)
        self.assert_mount(lamp_shapes.upside_down(lamp_shapes.triple_pendant()), "ceiling", "bottom", [0, 180, 0])

    # A light hung by three cables from a plain canopy bar to three glowing cups hangs by the bar, the end of the cables
    # furthest from the glow, also when it is stored with the bar down.
    def test_canopy_bar_and_glowing_cups(self):
        self.assert_mount(lamp_shapes.canopy_pendant(), "ceiling", "top", [0, 0, 0])
        self.assert_mount(lamp_shapes.upside_down(lamp_shapes.canopy_pendant()), "ceiling", "bottom", [0, 180, 0])

    # A wall light is fixed by its back plate, also when that plate lies down.
    def test_wall_plate(self):
        self.assert_mount(lamp_shapes.wall_plate(), "wall", "back", [0, 0, 0])
        self.assert_mount(lamp_shapes.back_down(lamp_shapes.wall_plate()), "wall", "bottom", [90, 0, 0])

    # A wall spot stored with its round base disc down is fixed by that disc, not by the back of its head.
    def test_wall_spot_base_disc(self):
        self.assert_mount(lamp_shapes.wall_spot(), "wall", "bottom", [90, 0, 0])

    # A batten and a downlight without a stem hang by the side their light faces away from.
    def test_flush_lights(self):
        self.assert_mount(lamp_shapes.long_bar(), "ceiling", "top", [0, 0, 0])
        self.assert_mount(lamp_shapes.flat_panel(), "ceiling", "top", [0, 0, 0])

    # A lone round bulb is never sure enough to be turned.
    def test_round_bulb(self):
        result = found(lamp_shapes.sphere_bulb(), "ceiling")
        self.assertTrue(result["face"] is None or result["confidence"] < mount_rules.APPLY_CONFIDENCE)

    # The turns follow the same rule as core: wall items keep their top up, the others their front.
    def test_turn_rule(self):
        self.assertEqual(mount_rules.mount_turns("left", "wall"), [0, 0, 270])
        self.assertEqual(mount_rules.mount_turns("bottom", "wall"), [90, 0, 0])
        self.assertEqual(mount_rules.mount_turns("right", "ceiling"), [0, 270, 0])
        for kind, target in mount_rules.EXPECTED.items():
            for face in mount_rules.FACES:
                turns = mount_rules.mount_turns(face, kind)
                self.assertEqual(lamp_shapes.turned_face(face, turns), target)


if __name__ == "__main__":
    unittest.main()
