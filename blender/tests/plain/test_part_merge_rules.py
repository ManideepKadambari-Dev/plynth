"""Tests of the merged part rules in plain Python, with no Blender: python -I test_part_merge_rules.py"""
import importlib.util
import os
import re
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
FOLDER = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting"))
UNREAL = os.path.normpath(os.path.join(HERE, "..", "..", "..", "engines", "unreal", "plynth_unreal"))


# Loads a module from its file, so the package (which needs Blender) is not imported.
def load_module(name, folder=FOLDER):
    spec = importlib.util.spec_from_file_location(name, os.path.join(folder, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module("part_merge_rules")
kinds = load_module("part_kinds")


class PartMergeRuleTests(unittest.TestCase):
    # Details join at any length, other parts only when small, and props, stairs, gates, lights and glowing or moving
    # parts never.
    def test_merges(self):
        self.assertTrue(rules.merges("trim", [24.0, 0.2, 0.3]))
        self.assertTrue(rules.merges("railing", [12.0, 0.1, 1.0]))
        self.assertTrue(rules.merges("window", [1.2, 0.1, 1.4]))
        self.assertTrue(rules.merges("awning", [2.0, 1.0, 0.3]))
        self.assertTrue(rules.merges("awning", [4.0, 1.0, 0.3]))
        self.assertFalse(rules.merges("canopy", [6.0, 3.0, 0.3]))
        self.assertFalse(rules.merges("site", [20.0, 10.0, 0.2]))
        for kind in ("item", "dressing", "stair", "gate", "decal", "light", "ceiling_fixture"):
            self.assertFalse(rules.merges(kind, [0.3, 0.3, 0.3]), kind)
        for kind in ("walls", "floor", "ceiling", "slab", "roof", "kit", "instance", "collision", "group", "lod"):
            self.assertFalse(rules.merges(kind, [0.3, 0.3, 0.3]), kind)
        self.assertFalse(rules.merges("trim", [2.0, 0.2, 0.2], glows=True))
        self.assertFalse(rules.merges("frame", [2.0, 0.2, 0.2], moves=True))
        self.assertFalse(rules.merges("", [0.3, 0.3, 0.3]))
        self.assertFalse(rules.merges("awning", []))

    # The kinds that are not parts are the shell and the objects that stand apart, as part_kinds says.
    def test_not_parts_match_part_kinds(self):
        self.assertEqual(set(rules.NOT_PARTS), set(kinds.SHELL_KINDS) | set(kinds.OTHER_KINDS))
        for kind in rules.DETAIL_KINDS:
            self.assertTrue(kinds.is_part(kind), kind)

    # The names of merged meshes and their files follow the floor, and a part on no floor goes to Site.
    def test_names(self):
        self.assertEqual(rules.mesh_name("SM_", "Villa", "f1"), "SM_Villa_Merged_f1")
        self.assertEqual(rules.mesh_name("SM_", "Villa", "f8r2bb73x", 2), "SM_Villa_Merged_f8r2bb73x_2")
        self.assertEqual(rules.mesh_name("SM_", "Villa", None), "SM_Villa_Merged_Site")
        self.assertEqual(rules.file_name("Villa.fbx", "f1"), "Villa_Parts_f1.fbx")
        self.assertEqual(rules.file_name("Villa_Garage.glb", "f-2"), "Villa_Garage_Parts_f_2.glb")
        self.assertEqual(rules.file_name("Villa", None), "Villa_Parts_Site.fbx")
        self.assertRegex(rules.mesh_name("SM_", "Villa", "f1"), re.compile(r"^[A-Za-z0-9_]+$"))

    # A merged mesh sits in the building's frame, and its collision word says whether it carries collision meshes.
    def test_placement_and_collision(self):
        matrix = rules.identity_matrix()
        self.assertEqual(len(matrix), 16)
        self.assertEqual([matrix[i] for i in (0, 5, 10, 15)], [1.0, 1.0, 1.0, 1.0])
        self.assertEqual(sum(abs(v) for v in matrix), 4.0)
        self.assertEqual(rules.collision_word(3), "ucx")
        self.assertEqual(rules.collision_word(0), "none")

    # Walls, corners, openings, floors and ceilings of the kit join the shell; stairs, roofs and railings keep their
    # placements.
    def test_kit_surfaces(self):
        self.assertEqual(rules.kit_surface("wall"), "walls")
        self.assertEqual(rules.kit_surface("corner"), "walls")
        self.assertEqual(rules.kit_surface("opening"), "walls")
        self.assertEqual(rules.kit_surface("floor"), "floor")
        self.assertEqual(rules.kit_surface("ceiling"), "ceiling")
        for kind in ("stair", "roof", "railing", "sloped", None):
            self.assertIsNone(rules.kit_surface(kind), kind)

    # A placement's build slots go on the generic slots in order; an empty one keeps the neutral look.
    def test_kit_slot_map(self):
        self.assertEqual(rules.kit_slot_map(["Wall_Top", "Living_Wall", "Exterior_Wall"]),
                         {"S0": "Wall_Top", "S1": "Living_Wall", "S2": "Exterior_Wall"})
        self.assertEqual(rules.kit_slot_map(["", "Living_Wall"]), {"S1": "Living_Wall"})
        self.assertEqual(rules.kit_slot_map(None), {})

    # A merged mesh holds no more materials than a component has copy lanes in Unreal's master material, so every
    # material keeps its own colour and roughness.
    def test_slots_fit_the_copy_lanes(self):
        path = os.path.join(UNREAL, "parameters.py")
        with open(path, "r", encoding="utf-8") as handle:
            found = re.search(r"^COPY_LANES = (\d+)$", handle.read(), re.MULTILINE)
        self.assertIsNotNone(found)
        self.assertEqual(rules.MAX_SLOTS, int(found.group(1)))


if __name__ == "__main__":
    unittest.main()
