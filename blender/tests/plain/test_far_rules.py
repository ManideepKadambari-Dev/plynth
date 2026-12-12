"""Tests of the far version rules in plain Python, with no Blender: python -I test_far_rules.py"""
import importlib.util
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


if __name__ == "__main__":
    unittest.main()
