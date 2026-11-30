"""Tests of the part slot rules in plain Python, with no Blender: python -I test_part_rules.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting", "part_rules.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("part_rules", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module()

WALL_ENTRIES = [
    {"name": "Wall_w1_Left", "match": {"wall": "w1", "side": "left"}},
    {"name": "Wall_w1_Right", "match": {"wall": "w1", "side": "right"}},
    {"name": "Wall_w2_Left", "match": {"wall": "w2", "side": "left"}},
    {"name": "WallTop_f1", "match": {"top": True}},
]


class PartRuleTests(unittest.TestCase):
    # Left, right and top faces keep their side, and an end face or a reveal takes the side that looks into the
    # same room, else left.
    def test_effective_sides(self):
        walls = ["w1", "w1", "w1", "w1", "w1", None, "w2"]
        codes = [rules.LEFT, rules.RIGHT, rules.END, rules.CUT, rules.END, rules.TOP, rules.END]
        rooms = ["r1", None, None, None, "r1", None, "r2"]
        found = rules.effective_sides(walls, codes, rooms)
        self.assertEqual(found, ["left", "right", "left", "left", "left", "top", "left"])
        rooms = ["r1", "r2", "r2", None, "r2", None, None]
        found = rules.effective_sides(["w1"] * 5 + [None], [rules.LEFT, rules.RIGHT, rules.END, rules.CUT, rules.END,
                                                         rules.TOP], rooms)
        self.assertEqual(found, ["left", "right", "right", "left", "right", "top"])

    # Faces with no wall (an older building.blend, or a floor) get no side.
    def test_no_wall(self):
        self.assertEqual(rules.effective_sides([None, None], [-1, -1], [None, None]), [None, None])

    # Walls and tops pick their entry, and a face no entry takes gets -1.
    def test_pick_walls(self):
        lookup = rules.index_entries(WALL_ENTRIES)
        self.assertEqual(rules.pick(lookup, "w1", "left", None, None, "Living_Wall"), 0)
        self.assertEqual(rules.pick(lookup, "w1", "right", None, None, "Exterior_Wall"), 1)
        self.assertEqual(rules.pick(lookup, None, "top", None, None, "Wall_Top"), 3)
        self.assertEqual(rules.pick(lookup, "w9", "left", None, None, "Living_Wall"), -1)
        self.assertEqual(rules.pick(lookup, None, None, None, None, "Living_Wall"), -1)

    # The order is wall, opening, roof face, shared slot, whole object.
    def test_pick_order(self):
        entries = [
            {"name": "all", "match": {}},
            {"name": "slot", "match": {"slot": "Roof_Tiles"}},
            {"name": "plane", "match": {"roof_face": 1}},
            {"name": "door", "match": {"opening": "o1"}},
            {"name": "wall", "match": {"wall": "w1", "side": "right"}},
        ]
        lookup = rules.index_entries(entries)
        self.assertEqual(rules.pick(lookup, "w1", "right", "o1", 1, "Roof_Tiles"), 4)
        self.assertEqual(rules.pick(lookup, None, None, "o1", 1, "Roof_Tiles"), 3)
        self.assertEqual(rules.pick(lookup, None, None, None, 1, "Roof_Tiles"), 2)
        self.assertEqual(rules.pick(lookup, None, None, None, 0, "Roof_Tiles"), 1)
        self.assertEqual(rules.pick(lookup, None, None, None, None, "Roof_Tiles.001"), 1)
        self.assertEqual(rules.pick(lookup, None, None, None, 7, "Fascia"), 0)

    # A roof face index of 0 is a real index.
    def test_roof_face_zero(self):
        lookup = rules.index_entries([{"name": "plane", "match": {"roof_face": 0}}])
        self.assertEqual(rules.pick(lookup, None, None, None, 0, "Roof"), 0)
        self.assertEqual(rules.pick(lookup, None, None, None, None, "Roof"), -1)

    # The first entry of a match wins.
    def test_first_entry(self):
        lookup = rules.index_entries([{"name": "a", "match": {}}, {"name": "b", "match": {}}])
        self.assertEqual(rules.pick(lookup, None, None, None, None, "X"), 0)

    # Attributes the entries need and the mesh lacks are named.
    def test_missing_attributes(self):
        roof = [{"name": "plane", "match": {"roof_face": 0}}, {"name": "rest", "match": {"slot": "Roof"}}]
        self.assertEqual(rules.missing_attributes(roof, {"plynth_wall"}), ["roof_face"])
        self.assertEqual(rules.missing_attributes(roof, {"plynth_roof_face"}), [])
        thresholds = [{"name": "t", "match": {"opening": "o1"}}, {"name": "u", "match": {}}]
        self.assertEqual(rules.missing_attributes(thresholds, set()), ["opening"])
        self.assertEqual(rules.missing_attributes(WALL_ENTRIES, {"plynth_wall"}), ["side"])
        self.assertEqual(rules.missing_attributes(WALL_ENTRIES, {"plynth_wall", "plynth_side"}), [])
        self.assertEqual(rules.missing_attributes([{"name": "f", "match": {}}], set()), [])

    # The shared slot with the most area wins, the first name on a tie.
    def test_dominant_slot(self):
        self.assertEqual(rules.dominant_slot(["A", "B", "B"], [5.0, 1.0, 2.0]), "A")
        self.assertEqual(rules.dominant_slot(["A", "B", "B"], [1.0, 1.0, 2.0]), "B")
        self.assertEqual(rules.dominant_slot(["B", "A"], [1.0, 1.0]), "A")

    # Blender's repeat number is taken off a name.
    def test_strip_suffix(self):
        self.assertEqual(rules.strip_suffix("Wall.001"), "Wall")
        self.assertEqual(rules.strip_suffix("Wall.1"), "Wall.1")


if __name__ == "__main__":
    unittest.main()
