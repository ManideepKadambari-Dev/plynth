"""Tests of the rules that tell engine helpers in a model file by name, in plain Python, with no Blender:
python -I test_helper_names.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
FILE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "importers", "helper_names.py"))
SPEC = importlib.util.spec_from_file_location("helper_names", FILE)
rules = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(rules)


class HelperNameTests(unittest.TestCase):
    # The finest level of each model stays and its other levels go, however the level is written.
    def test_lower_levels(self):
        names = ["Chair_LOD0", "Chair_LOD1", "Chair_LOD2", "Table.lod1", "Table.lod3", "LampLOD0", "LampLOD1.001",
                 "Vase"]
        lods, collisions = rules.helpers(names)
        self.assertEqual(lods, ["Chair_LOD1", "Chair_LOD2", "LampLOD1.001", "Table.lod3"])
        self.assertEqual(collisions, [])

    # One level alone, the same level twice and a name that only holds the letters are kept.
    def test_kept_names(self):
        for names in (["Chair_LOD2"], ["Chair_LOD0", "Chair_LOD0.001"], ["Lodge", "Lodge2"], ["Melody1", "Melody2"]):
            self.assertEqual(rules.helpers(names), ([], []), names)

    # Collision shapes are told by the engine prefixes and endings, in any letter case.
    def test_collision_shapes(self):
        names = ["Chair", "UCX_Chair", "ucx_chair_01", "UBX_Chair.001", "USP_Chair", "UCP_Chair", "Wall-colonly",
                 "Wall-convcolonly", "Wall-col", "Succulent"]
        lods, collisions = rules.helpers(names)
        self.assertEqual(lods, [])
        self.assertEqual(collisions, ["UBX_Chair.001", "UCP_Chair", "UCX_Chair", "USP_Chair", "Wall-colonly",
                                      "Wall-convcolonly", "ucx_chair_01"])

    # Shapes with volume can be kept as hulls; a hollow triangle shape cannot, and only the drawn convex ones must
    # be convex themselves.
    def test_shape_kinds(self):
        for name in ("UCX_Chair", "ucx_chair_01", "UBX_Chair.001", "USP_Chair", "UCP_Chair", "MCDCX_Chair",
                     "Wall-convcolonly"):
            self.assertTrue(rules.is_solid_shape(name), name)
        for name in ("Wall-colonly", "Chair", "Succulent"):
            self.assertFalse(rules.is_solid_shape(name), name)
        for name in ("UCX_Chair", "mcdcx_chair", "Wall-convcolonly"):
            self.assertTrue(rules.is_drawn_convex(name), name)
        for name in ("UBX_Chair", "USP_Chair", "UCP_Chair", "Wall-colonly"):
            self.assertFalse(rules.is_drawn_convex(name), name)

    # A file of collision shapes alone keeps them, and their levels are still sorted out.
    def test_shapes_alone(self):
        self.assertEqual(rules.helpers(["UCX_A", "UCX_B"]), ([], []))
        self.assertEqual(rules.helpers(["UCX_A_LOD0", "UCX_A_LOD1"]), (["UCX_A_LOD1"], []))


if __name__ == "__main__":
    unittest.main()
