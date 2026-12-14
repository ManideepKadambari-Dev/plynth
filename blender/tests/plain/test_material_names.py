"""Tests of the asset material name rules in plain Python, with no Blender: python -I test_material_names.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "building", "material_names.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("material_names", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


names = load_module()

# The materials of the concrete planter in the test library: flowerBox and five numbered ones, each with maps of its own.
PLANTER = ["flowerBox", "flowerBox.001", "flowerBox.002", "flowerBox.003", "flowerBox.004", "flowerBox.005",
           "Lawn leaf 01b.001", "trunk"]


class MaterialNameTests(unittest.TestCase):
    # Every numbered material is its own entry of the list, never folded into the one without the number (issue 284).
    def test_numbered_names_keep_their_own_entry(self):
        wanted = set(PLANTER)
        for name in PLANTER:
            self.assertEqual(names.listed(name, wanted), name)

    # A material the list has only without its number, as a list made before 0.6.1 does, still finds that entry.
    def test_older_list_without_the_number(self):
        self.assertEqual(names.listed("Lens T2.001", {"Lens T2"}), "Lens T2")
        self.assertIsNone(names.listed("Glass", {"Lens T2"}))

    # Only three digits after a dot are Blender's number.
    def test_plain_name(self):
        self.assertEqual(names.plain_name("Metal.002"), "Metal")
        self.assertEqual(names.plain_name("AR3DMat Architectural Clear Glass.001"), "AR3DMat Architectural Clear Glass")
        self.assertEqual(names.plain_name("grill tex.01"), "grill tex.01")
        self.assertEqual(names.plain_name("v1.0001"), "v1.0001")

    # A variant's library material goes on the slot of that very name, or on every numbered copy of a name it gives
    # without a number, as core matches it.
    def test_override_of(self):
        self.assertEqual(names.override_of({"flowerBox.002": "oak"}, "flowerBox.002"), "flowerBox.002")
        self.assertIsNone(names.override_of({"flowerBox.002": "oak"}, "flowerBox"))
        self.assertEqual(names.override_of({"Metal": "steel"}, "Metal.001"), "Metal")


if __name__ == "__main__":
    unittest.main()
