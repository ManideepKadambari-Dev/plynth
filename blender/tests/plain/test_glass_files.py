"""Tests of the building glass file names in plain Python, with no Blender: python -I test_glass_files.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting", "glass_rules.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("glass_rules", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module()


class GlassFileTests(unittest.TestCase):
    # The building glass goes to a file named after its mesh, with its group file's extension (issue 285).
    def test_name_from_the_mesh(self):
        taken = {"modern_villa.fbx"}
        self.assertEqual(rules.glass_file_name("Modern_Villa.fbx", "SM_Modern_Villa_Glass", taken),
                         "Modern_Villa_Glass.fbx")
        self.assertIn("modern_villa_glass.fbx", taken)
        self.assertEqual(rules.glass_file_name("House.glb", "SM_House_Inside_Glass", set()), "House_Inside_Glass.glb")

    # A name another file has already gets a number, compared without case.
    def test_taken_names_get_a_number(self):
        taken = {"house_glass.fbx"}
        self.assertEqual(rules.glass_file_name("House.fbx", "SM_House_Glass", taken), "House_Glass_2.fbx")
        self.assertEqual(rules.glass_file_name("House.fbx", "SM_House_Glass", taken), "House_Glass_3.fbx")


if __name__ == "__main__":
    unittest.main()
