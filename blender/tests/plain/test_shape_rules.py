"""Tests of the instance and floor split rules in plain Python, with no Blender: python -I test_shape_rules.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting", "shape_rules.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("shape_rules", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module()

FLOORS = [{"id": "f1", "bottom": 0.0, "top": 3.0}, {"id": "f2", "bottom": 3.0, "top": 6.0}]
IDENTITY = [[1.0, 0.0, 0.0, 0.0], [0.0, 1.0, 0.0, 0.0], [0.0, 0.0, 1.0, 0.0], [0.0, 0.0, 0.0, 1.0]]


class InstanceRuleTests(unittest.TestCase):
    # A placement with a negative determinant is mirrored, a turned or scaled one is not.
    def test_mirrored(self):
        self.assertFalse(rules.is_mirrored(IDENTITY))
        flipped = [[-1.0, 0.0, 0.0, 2.0], [0.0, 1.0, 0.0, 0.0], [0.0, 0.0, 1.0, 0.0], [0.0, 0.0, 0.0, 1.0]]
        self.assertTrue(rules.is_mirrored(flipped))
        turned = [[0.0, -1.0, 0.0, 0.0], [1.0, 0.0, 0.0, 0.0], [0.0, 0.0, 1.0, 0.0], [0.0, 0.0, 0.0, 1.0]]
        self.assertFalse(rules.is_mirrored(turned))
        scaled = [[2.0, 0.0, 0.0, 0.0], [0.0, 0.5, 0.0, 0.0], [0.0, 0.0, 1.0, 0.0], [0.0, 0.0, 0.0, 1.0]]
        self.assertFalse(rules.is_mirrored(scaled))
        two_flips = [[-1.0, 0.0, 0.0, 0.0], [0.0, -1.0, 0.0, 0.0], [0.0, 0.0, 1.0, 0.0], [0.0, 0.0, 0.0, 1.0]]
        self.assertFalse(rules.is_mirrored(two_flips))

    # The placement of a mirrored mesh has a positive determinant and keeps where the asset's own origin goes.
    def test_with_mirror_keeps_the_determinant_positive(self):
        flipped = [[-1.0, 0.0, 0.0, 2.0], [0.0, 1.0, 0.0, 0.5], [0.0, 0.0, 1.0, 0.0], [0.0, 0.0, 0.0, 1.0]]
        placed = rules.with_mirror_x(flipped)
        self.assertFalse(rules.is_mirrored(placed))
        self.assertEqual([row[3] for row in placed], [2.0, 0.5, 0.0, 1.0])
        self.assertEqual(rules.with_mirror_x(placed), flipped)

    # A mirrored placement times the mirror takes a point of the mirrored mesh where the original point went.
    def test_mirror_undoes_itself(self):
        flipped = [[-1.0, 0.0, 0.0, 2.0], [0.0, 1.0, 0.0, 0.0], [0.0, 0.0, 1.0, 0.0], [0.0, 0.0, 0.0, 1.0]]
        placed = rules.with_mirror_x(flipped)
        point = [0.3, 0.2, 0.1, 1.0]
        mirrored_point = [-point[0]] + point[1:]
        want = [sum(row[i] * point[i] for i in range(4)) for row in flipped]
        got = [sum(row[i] * mirrored_point[i] for i in range(4)) for row in placed]
        for a, b in zip(want, got):
            self.assertAlmostEqual(a, b)

    # flatten gives 16 numbers row by row, with no negative zero.
    def test_flatten(self):
        flat = rules.flatten([[-0.0, 1.0, 0.0, 0.0]] + IDENTITY[1:])
        self.assertEqual(len(flat), 16)
        self.assertEqual(flat[:4], [0.0, 1.0, 0.0, 0.0])
        self.assertEqual(str(flat[0]), "0.0")

    # Names: the mirrored mesh adds a word, and only the listed kinds are instanced.
    def test_names_and_kinds(self):
        self.assertEqual(rules.mesh_name("ChairOak", False), "ChairOak")
        self.assertEqual(rules.mesh_name("ChairOak", True), "ChairOak_Mirrored")
        for kind in ("item", "door", "window", "dressing", "railing"):
            self.assertEqual(rules.instance_kind(kind), kind)
        for kind in ("walls", "kit", "generator", None):
            self.assertIsNone(rules.instance_kind(kind))
        self.assertTrue(rules.wants_hull("item"))
        self.assertTrue(rules.wants_hull("dressing"))
        for kind in ("door", "window", "railing"):
            self.assertFalse(rules.wants_hull(kind))

    # An asset is taken out from two placements, one stays where it is.
    def test_repeated(self):
        counts = {("chair", "item"): 12, ("lamp", "item"): 1, ("door", "door"): 2}
        self.assertEqual(rules.repeated(counts), [("chair", "item"), ("door", "door")])
        self.assertEqual(rules.repeated({}), [])

    # An asset at most as large as the small size on every side is small.
    def test_small(self):
        self.assertTrue(rules.is_small([0.1, 0.4, 0.5], 0.5))
        self.assertFalse(rules.is_small([0.1, 0.6, 0.2], 0.5))
        self.assertFalse(rules.is_small([], 0.5))


class FloorRuleTests(unittest.TestCase):
    # A height goes to the floor that holds it, and the edges belong to the upper floor.
    def test_floor_of(self):
        self.assertEqual(rules.floor_of(1.5, FLOORS), "f1")
        self.assertEqual(rules.floor_of(3.0, FLOORS), "f2")
        self.assertEqual(rules.floor_of(5.99, FLOORS), "f2")

    # Below the first floor is the first, above the last is the last, a gap between goes to the lower floor.
    def test_floor_of_outside(self):
        self.assertEqual(rules.floor_of(-0.4, FLOORS), "f1")
        self.assertEqual(rules.floor_of(9.0, FLOORS), "f2")
        gap = [{"id": "a", "bottom": 0.0, "top": 2.0}, {"id": "b", "bottom": 2.5, "top": 5.0}]
        self.assertEqual(rules.floor_of(2.2, gap), "a")
        self.assertIsNone(rules.floor_of(1.0, []))

    # Floors out of order still give the right answer.
    def test_floor_of_unsorted(self):
        self.assertEqual(rules.floor_of(4.0, list(reversed(FLOORS))), "f2")

    # Slots are cut in name order into lists of at most the limit; no limit keeps one list.
    def test_chunk_slots(self):
        names = ["c", "a", "e", "b", "d"]
        self.assertEqual(rules.chunk_slots(names, 2), [["a", "b"], ["c", "d"], ["e"]])
        self.assertEqual(rules.chunk_slots(names, 5), [["a", "b", "c", "d", "e"]])
        self.assertEqual(rules.chunk_slots(names, 0), [["a", "b", "c", "d", "e"]])
        self.assertEqual(rules.chunk_slots([], 64), [])
        many = ["s%03d" % i for i in range(130)]
        parts = rules.chunk_slots(many, 64)
        self.assertEqual([len(p) for p in parts], [64, 64, 2])
        self.assertEqual(sum(parts, []), many)

    # The first part keeps the name and the next ones count from 2.
    def test_names_of_parts(self):
        self.assertEqual(rules.part_name("SM_Flat_f1", 1), "SM_Flat_f1")
        self.assertEqual(rules.part_name("SM_Flat_f1", 2), "SM_Flat_f1_2")
        self.assertEqual(rules.part_name("SM_Flat_f1", 3), "SM_Flat_f1_3")

    # Floor, glass and part number build the mesh names of the export.
    def test_floor_mesh_name(self):
        self.assertEqual(rules.floor_mesh_name("SM_Flat", "f1"), "SM_Flat_f1")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", "f1", glass=True), "SM_Flat_f1_Glass")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", "f2", number=2), "SM_Flat_f2_2")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", "f2", glass=True, number=3), "SM_Flat_f2_Glass_3")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", None), "SM_Flat")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", None, glass=True), "SM_Flat_Glass")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", "f1", inside=True), "SM_Flat_f1_Inside")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", "f1", glass=True, inside=True), "SM_Flat_f1_Inside_Glass")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", None, inside=True, number=2), "SM_Flat_Inside_2")

    # The shell is cut by surface: the word sits after the floor and before _Inside, _Glass and the part number; slabs
    # go with floors and roofs with ceilings.
    def test_surface_names(self):
        self.assertEqual(rules.floor_mesh_name("SM_Flat", "f1", surface="Walls"), "SM_Flat_f1_Walls")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", None, surface="Floors"), "SM_Flat_Floors")
        self.assertEqual(rules.floor_mesh_name("SM_Flat", "f1", glass=True, inside=True, surface="Ceilings", number=2),
                         "SM_Flat_f1_Ceilings_Inside_Glass_2")
        self.assertEqual([rules.surface_of(k) for k in ("walls", "floor", "slab", "ceiling", "roof")],
                         ["Walls", "Floors", "Floors", "Ceilings", "Ceilings"])
        self.assertIsNone(rules.surface_of("door"))
        self.assertIsNone(rules.surface_of(None))

    # The one glass mesh of a building has Glass in place of the floor id.
    def test_glass_mesh_name(self):
        self.assertEqual(rules.glass_mesh_name("SM_Flat"), "SM_Flat_Glass")
        self.assertEqual(rules.glass_mesh_name("SM_Flat", inside=True), "SM_Flat_Glass_Inside")


if __name__ == "__main__":
    unittest.main()
