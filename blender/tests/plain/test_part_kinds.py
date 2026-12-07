"""Tests of which kinds are shell and which are parts, in plain Python with no Blender: python -I test_part_kinds.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting", "part_kinds.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("part_kinds", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


kinds = load_module()


class PartKindTests(unittest.TestCase):
    # The shell is walls, floors, slabs, ceilings and roofs.
    def test_shell(self):
        for kind in ("walls", "floor", "ceiling", "slab", "roof"):
            self.assertTrue(kinds.is_shell(kind))
            self.assertFalse(kinds.is_part(kind))

    # Every other built kind is a part, also one nobody listed.
    def test_parts(self):
        for kind in ("item", "dressing", "door", "window", "stair", "railing", "column", "pergola", "a_new_kind"):
            self.assertTrue(kinds.is_part(kind))
            self.assertFalse(kinds.is_shell(kind))

    # Kit pieces, instances, collision, lights and empty kinds are neither.
    def test_others(self):
        for kind in ("kit", "instance", "collision", "light", "sun", "group", "lod", "", None):
            self.assertFalse(kinds.is_part(kind))
            self.assertFalse(kinds.is_shell(kind))

    # The parts file names the known kinds and calls the rest "part".
    def test_parts_file_kind(self):
        self.assertEqual(kinds.parts_file_kind("door"), "door")
        self.assertEqual(kinds.parts_file_kind("column"), "part")


if __name__ == "__main__":
    unittest.main()
