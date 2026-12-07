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

    # The variant name is empty for the plain asset and 6 hex digits of the FNV-1a hash of the words core uses.
    def test_variant_name(self):
        self.assertEqual(kinds.variant_name([], []), "")
        name = kinds.variant_name(["sofa_02"], [("Fabric", "oak_planks")])
        self.assertEqual(len(name), 6)
        self.assertEqual(name, kinds.variant_name(["sofa_02"], [("Fabric", "oak_planks")]))
        self.assertNotEqual(name, kinds.variant_name([], [("Fabric", "oak_planks")]))
        value = 14695981039346656037
        for byte in b"hidden|sofa_02|materials|Fabric=oak_planks":
            value = ((value ^ byte) * 1099511628211) % (1 << 64)
        self.assertEqual(name, ("%016x" % value)[:6])
        self.assertEqual(kinds.variant_name(["b", "a"], []), kinds.variant_name(["a", "b"], []))


if __name__ == "__main__":
    unittest.main()
