"""Tests of the lightmap and distance version rules in plain Python, with no Blender: python -I test_lightmap_lod_rules.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
FOLDER = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting"))


# Loads one module of the exporting folder from its file, so the package (which needs Blender) is not imported.
def load_module(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(FOLDER, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


lightmap = load_module("lightmap_rules")
lods = load_module("lod_rules")


class LightmapRuleTests(unittest.TestCase):
    # A cup gets the smallest map and a building a large one, always a power of two in range.
    def test_resolution_by_size(self):
        self.assertEqual(lightmap.lightmap_resolution([0.1, 0.1, 0.1]), 32)
        self.assertEqual(lightmap.lightmap_resolution([1.0, 1.0, 1.0]), 64)
        self.assertEqual(lightmap.lightmap_resolution([10.0, 8.0, 6.0]), 512)
        self.assertEqual(lightmap.lightmap_resolution([200.0, 200.0, 50.0]), 2048)
        for size in ([0.0, 0.0, 0.0], [3.0, 0.5, 2.0], [40.0, 30.0, 9.0]):
            resolution = lightmap.lightmap_resolution(size)
            self.assertTrue(32 <= resolution <= 2048)
            self.assertEqual(resolution & (resolution - 1), 0)

    # The gap is two texels, so a smaller map leaves a wider share of the square.
    def test_margin_by_resolution(self):
        self.assertAlmostEqual(lightmap.island_margin(64), 2 / 64)
        self.assertAlmostEqual(lightmap.island_margin(1024), 2 / 1024)
        self.assertGreater(lightmap.island_margin(64), lightmap.island_margin(512))

    # Points inside the square pass, a point outside does not.
    def test_inside_square(self):
        self.assertTrue(lightmap.inside_unit_square([(0.0, 0.0), (1.0, 1.0), (0.5, 0.2)]))
        self.assertFalse(lightmap.inside_unit_square([(0.5, 1.2)]))
        self.assertFalse(lightmap.inside_unit_square([(-0.2, 0.5)]))


class LodRuleTests(unittest.TestCase):
    # Small meshes get none, larger ones one, two or three, each simpler than the one before.
    def test_ratios(self):
        self.assertEqual(lods.lod_ratios(10), [])
        self.assertEqual(lods.lod_ratios(59), [])
        self.assertEqual(len(lods.lod_ratios(60)), 1)
        self.assertEqual(len(lods.lod_ratios(499)), 1)
        self.assertEqual(len(lods.lod_ratios(500)), 2)
        self.assertEqual(len(lods.lod_ratios(2000)), 3)
        self.assertEqual(len(lods.lod_ratios(500000)), 3)
        for triangles in (60, 500, 2000):
            ratios = lods.lod_ratios(triangles)
            self.assertEqual(ratios, sorted(ratios, reverse=True))
            self.assertTrue(all(0 < r < 1 for r in ratios))

    # A version that kept almost all its triangles is not worth writing.
    def test_worth_keeping(self):
        self.assertTrue(lods.worth_keeping(1000, 500))
        self.assertTrue(lods.worth_keeping(1000, 850))
        self.assertFalse(lods.worth_keeping(1000, 900))
        self.assertFalse(lods.worth_keeping(1000, 0))

    # Names count from 1.
    def test_names(self):
        self.assertEqual(lods.lod_name("SM_Square_Furniture", 1), "SM_Square_Furniture_LOD1")
        self.assertEqual(lods.lod_name("SM_Glass", 3), "SM_Glass_LOD3")

    # Furniture only, see-through only, mixed and everything else.
    def test_classes(self):
        self.assertEqual(lods.lod_class(["item"], 100, 0), "furniture")
        self.assertEqual(lods.lod_class(["item", "dressing"], 100, 0), "furniture")
        self.assertEqual(lods.lod_class(["item", "walls"], 100, 0), None)
        self.assertEqual(lods.lod_class(["walls", "floor"], 100, 0), None)
        self.assertEqual(lods.lod_class(["walls"], 100, 100), "translucent")
        self.assertEqual(lods.lod_class(["walls", "window"], 100, 12), "mixed")
        self.assertEqual(lods.lod_class(["item"], 100, 5), "mixed")
        self.assertEqual(lods.lod_class([], 100, 0), None)
        self.assertEqual(lods.lod_class(["item"], 0, 0), None)

    # The quality target's count cuts the versions, 0 gives none, and no count keeps the rule's own.
    def test_ratios_limited(self):
        self.assertEqual(lods.lod_ratios(5000, 1), [0.5])
        self.assertEqual(lods.lod_ratios(5000, 0), [])
        self.assertEqual(lods.lod_ratios(5000, 7), lods.lod_ratios(5000))
        self.assertEqual(lods.lod_ratios(100, 3), [0.5])

    # With Nanite on only see-through meshes get versions; with it off every mesh but a mixed one does.
    def test_wants_versions(self):
        self.assertTrue(lods.wants_versions("translucent"))
        for kind in ("furniture", None, "mixed"):
            self.assertFalse(lods.wants_versions(kind))
        for kind in ("translucent", "furniture", None):
            self.assertTrue(lods.wants_versions(kind, nanite=False))
        self.assertFalse(lods.wants_versions("mixed", nanite=False))


if __name__ == "__main__":
    unittest.main()
