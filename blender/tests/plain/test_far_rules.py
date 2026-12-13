"""Tests of the far version rules in plain Python, with no Blender: python -I test_far_rules.py"""
import importlib.util
import math
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting", "far_rules.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("far_rules", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module()


class FarRuleTests(unittest.TestCase):
    # Only the shell and the facade pieces make the far mesh.
    def test_source_kinds(self):
        for kind in ("walls", "floor", "ceiling", "slab", "roof", "door", "window"):
            self.assertTrue(rules.is_source_kind(kind), kind)
        for kind in ("item", "dressing", "light", "collision", "railing", "stair", None):
            self.assertFalse(rules.is_source_kind(kind), kind)

    # The ratio is wanted over source, 1 when nothing needs cutting, and never zero.
    def test_target_ratio(self):
        self.assertEqual(rules.target_ratio(1000, 250), 0.25)
        self.assertEqual(rules.target_ratio(100, 300), 1.0)
        self.assertEqual(rules.target_ratio(0, 300), 1.0)
        self.assertEqual(rules.target_ratio(10000000, 1), 0.001)

    # A second try aims under the limit; a result within the limit keeps the ratio.
    def test_next_ratio(self):
        self.assertEqual(rules.next_ratio(0.5, 90, 100), 0.5)
        self.assertAlmostEqual(rules.next_ratio(0.5, 200, 100), 0.5 * 0.5 * 0.95)
        self.assertEqual(rules.next_ratio(0.002, 100000, 1), 0.001)

    # The names follow the job's file name and the profile's prefix.
    def test_names(self):
        self.assertEqual(rules.stem_of("My_Flat_Far.fbx"), "My_Flat")
        self.assertEqual(rules.mesh_name("My_Flat_Far.fbx"), "My_Flat_Far")
        self.assertEqual(rules.mesh_name("My_Flat_Far.fbx", "SM_"), "SM_My_Flat_Far")
        self.assertEqual(rules.material_name("My_Flat_Far.fbx"), "My_Flat_Far")

    # Margin and ray distance stay in sensible bounds.
    def test_margin_and_distance(self):
        self.assertEqual(rules.island_margin(1024), 4.0 / 1024)
        self.assertEqual(rules.ray_distance(1.0), 0.1)
        self.assertEqual(rules.ray_distance(20.0), 0.4)
        self.assertEqual(rules.ray_distance(1000.0), 3.0)

    # Inside objects and faces are dropped by the zone word and the face tags, and a mesh without tags keeps all.
    def test_inside_rules(self):
        self.assertTrue(rules.is_inside_object("inside"))
        self.assertFalse(rules.is_inside_object("outside"))
        self.assertFalse(rules.is_inside_object(None))
        self.assertEqual(rules.inside_faces([0, 1, 1, 0]), [1, 2])
        self.assertEqual(rules.inside_faces([0, 0]), [])
        self.assertEqual(rules.inside_faces(None), [])
        self.assertEqual(rules.INSIDE_ATTRIBUTE, "plynth_inside")

    # The far step runs after the step that tells inside from outside (order 28), before the names are given (30).
    def test_step_order(self):
        self.assertEqual(rules.step_order(28), 28.5)

    # The glow picture is named from the far picture.
    def test_glow_texture_name(self):
        self.assertEqual(rules.glow_texture_name("House_Far_BaseColor.png"), "House_Far_Glow.png")
        self.assertEqual(rules.glow_texture_name("Odd.png"), "Odd_Glow.png")

    # Glass is told by the mark or the name.
    def test_glass_material(self):
        self.assertTrue(rules.is_glass_material("Window Glass"))
        self.assertTrue(rules.is_glass_material("Pane", True))
        self.assertFalse(rules.is_glass_material("Brick"))
        self.assertFalse(rules.is_glass_material(None))

    # A window gets the same value however often it is asked, a value under 1, and roofs and floors get none.
    def test_window_value(self):
        a = rules.window_value((1.0, 5.0, 1.5), (0.0, 1.0, 0.0))
        self.assertEqual(a, rules.window_value((1.0, 5.0, 1.5), (0.0, 1.0, 0.0)))
        self.assertTrue(0.0 <= a < 1.0)
        self.assertIsNone(rules.window_value((1.0, 5.0, 1.5), (0.0, 0.0, 1.0)))
        self.assertIsNone(rules.window_value((1.0, 5.0, 1.5), (0.1, 0.1, 0.99)))

    # Windows in one room cell and side share a value; the next cell along or up, or the other side, differs.
    def test_window_value_by_place(self):
        base = rules.window_value((0.5, 5.0, 0.5), (0.0, 1.0, 0.0))
        self.assertEqual(base, rules.window_value((1.5, 5.0, 2.0), (0.0, 1.0, 0.0)))
        self.assertNotEqual(base, rules.window_value((4.5, 5.0, 0.5), (0.0, 1.0, 0.0)))
        self.assertNotEqual(base, rules.window_value((0.5, 5.0, 3.5), (0.0, 1.0, 0.0)))
        self.assertNotEqual(base, rules.window_value((0.5, 5.0, 0.5), (0.0, -1.0, 0.0)))

    # About the share of windows are lit over many places, and a window with no value is never lit.
    def test_lit_share(self):
        values = [rules.window_value((x * 4.0 + 1.0, 5.0, z * 3.0 + 1.0), (0.0, 1.0, 0.0))
                  for x in range(30) for z in range(10)]
        lit = sum(1 for v in values if rules.is_lit(v)) / float(len(values))
        self.assertTrue(0.45 < lit < 0.75, lit)
        self.assertFalse(rules.is_lit(None))
        self.assertFalse(rules.is_lit(0.7, 0.6))
        self.assertTrue(rules.is_lit(0.5, 0.6))

    # The glow colour holds the value and the glass flag.
    def test_glow_colour(self):
        self.assertEqual(rules.glow_colour(0.25), (0.25, 1.0, 0.0))
        self.assertEqual(rules.glow_colour(None), (0.0, 0.0, 0.0))

    # Faces that share a point are one window.
    def test_face_groups(self):
        self.assertEqual(rules.face_groups([[0, 1, 2], [2, 3, 4], [10, 11, 12]]), [[0, 1], [2]])
        self.assertEqual(rules.face_groups([]), [])

    # A normal is turned to point away from the middle of the building.
    def test_outward(self):
        self.assertEqual(rules.outward((0.0, 1.0, 0.0), (0.0, 5.0, 1.0), (0.0, 0.0, 0.0)), (0.0, 1.0, 0.0))
        self.assertEqual(rules.outward((0.0, 1.0, 0.0), (0.0, -5.0, 1.0), (0.0, 0.0, 0.0)), (0.0, -1.0, -0.0))

    # The numbers are the ones the master's night code uses, so a window is lit the same near and far.
    def test_matches_the_master(self):
        master = os.path.join(HERE, "..", "..", "..", "engines", "unreal", "plynth_unreal", "master.py")
        with open(master, encoding="utf8") as handle:
            text = handle.read()
        night = text[text.index("NIGHT_CODE = "):]
        night = night[:night.index('"""', 20)]
        for number in ("65536", "73856093u", "19349663u", "83492791u", "1540483477u", ">> 13", ">> 15", "16777215u",
                       "16777216.0", "% 64", "10.18591636", "0.09817477", "7.31, 3.77", "0.3 * len", "h < Share"):
            self.assertIn(number, night)
        self.assertEqual((rules.HASH_OFFSET, rules.HASH_PRIMES, rules.HASH_MIX, rules.HASH_BITS, rules.DIRECTIONS,
                          rules.SEED_DOT, rules.MIN_SIDEWAYS),
                         (65536, (73856093, 19349663, 83492791), 1540483477, 24, 64, (7.31, 3.77), 0.3))
        self.assertAlmostEqual(rules.DIRECTIONS / (2.0 * math.pi), 10.18591636, places=7)
        self.assertAlmostEqual(2.0 * math.pi / rules.DIRECTIONS, 0.09817477, places=7)

    # A fixed pane and a sash beside it on one side are one window with one value even across a room cell's edge; a
    # window on another side or far away keeps its own, and glass facing no wall gets none.
    def test_window_values(self):
        def pane(x0, x1, z0=1.0, z1=2.0, y=5.0, normal=(0.0, 1.0, 0.0)):
            return ([(x0, y, z0), (x1, y, z0), (x1, y, z1), (x0, y, z1)], normal)
        middle = (0.0, 0.0, 0.0)
        values = rules.window_values([pane(3.2, 3.95), pane(4.05, 4.8), pane(9.0, 10.0),
                                      pane(3.2, 4.8, y=-5.0, normal=(0.0, 1.0, 0.0)),
                                      ([(0.0, 0.0, 3.0), (1.0, 0.0, 3.0), (1.0, 1.0, 3.0)], (0.0, 0.0, 1.0))], middle)
        self.assertEqual(values[0], values[1])
        self.assertEqual(values[0], rules.window_value((4.0, 5.0, 1.5), (0.0, 1.0, 0.0)))
        self.assertEqual(values[2], rules.window_value((9.5, 5.0, 1.5), (0.0, 1.0, 0.0)))
        self.assertEqual(values[3], rules.window_value((4.0, -5.0, 1.5), (0.0, -1.0, 0.0)))
        self.assertNotEqual(values[3], values[0])
        self.assertIsNone(values[4])

    # A pane seen a little off its true direction, as a smoothed or rounded normal gives, keeps its value.
    def test_value_is_steady(self):
        base = rules.window_value((1.0, 5.0, 1.5), (0.0, 1.0, 0.0))
        self.assertEqual(base, rules.window_value((1.0, 5.0, 1.5), (0.02, 0.9998, 0.0)))
        self.assertEqual(base, rules.window_value((1.0, 5.0, 1.5), (0.0, 0.99, 0.1)))
        parameters = os.path.join(HERE, "..", "..", "..", "engines", "unreal", "plynth_unreal", "parameters.py")
        with open(parameters, encoding="utf8") as handle:
            self.assertIn("(400.0, 300.0, 400.0, 0.0)", handle.read())
        self.assertEqual((rules.ROOM_WIDTH, rules.ROOM_HEIGHT), (4.0, 3.0))


if __name__ == "__main__":
    unittest.main()
