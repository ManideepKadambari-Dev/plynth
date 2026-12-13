"""Tests of the room switch rules in plain Python, with no Blender: python -I test_room_rules.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
FOLDER = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting"))


# Loads a module from its file, so the package (which needs Blender) is not imported.
def load_module(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(FOLDER, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module("room_rules")
glass = load_module("glass_rules")
far = load_module("far_rules")

SQUARE = [(0.0, 0.0), (4.0, 0.0), (4.0, 3.0), (0.0, 3.0)]
ROOMS = [{"id": "r2", "z": 0.0, "outlines": [SQUARE]},
         {"id": "r1", "z": 0.0, "outlines": [[(4.0, 0.0), (8.0, 0.0), (8.0, 3.0), (4.0, 3.0)]]},
         {"id": "r3", "z": 3.0, "outlines": [SQUARE]}]


class RoomRuleTests(unittest.TestCase):
    # A point inside an outline is found, one outside is not.
    def test_inside(self):
        self.assertTrue(rules.inside((1.0, 1.0), SQUARE))
        self.assertFalse(rules.inside((5.0, 1.0), SQUARE))

    # Rooms are numbered from 1 in the order of their sorted ids.
    def test_order(self):
        self.assertEqual(rules.room_order(["r2", "r1", "r3", "r1", ""]), ["r1", "r2", "r3"])

    # A window lights the room behind its glass on its own storey; one that opens onto no room lights none.
    def test_room_index(self):
        order = rules.room_order(room["id"] for room in ROOMS)
        # A window in the wall at y 0 facing -y, on the ground floor and the floor above, and one at x 8 facing +x.
        self.assertEqual(rules.room_index(ROOMS, order, (2.0, 0.0, 1.5), (0.0, -1.0, 0.0)), 2)
        self.assertEqual(rules.room_index(ROOMS, order, (2.0, 0.0, 4.5), (0.0, -1.0, 0.0)), 3)
        self.assertEqual(rules.room_index(ROOMS, order, (8.0, 1.5, 1.5), (1.0, 0.0, 0.0)), 1)
        self.assertEqual(rules.room_index(ROOMS, order, (2.0, 10.0, 1.5), (0.0, 1.0, 0.0)), 0)
        # A pane turned open out of the wall still finds the room of its window, near its middle.
        self.assertEqual(rules.room_index(ROOMS, order, (2.0, -0.6, 1.5), (1.0, 0.0, 0.0)), 2)
        self.assertEqual(rules.room_index(ROOMS, order, (2.0, 0.0, 1.5), (0.0, 0.0, 1.0)), 2)

    # Rooms switch on by bits of four whole numbers, 24 rooms each.
    def test_room_bits(self):
        self.assertEqual(rules.room_bits([]), [0.0, 0.0, 0.0, 0.0])
        self.assertEqual(rules.room_bits([1, 3]), [5.0, 0.0, 0.0, 0.0])
        self.assertEqual(rules.room_bits([24, 25, 96, 97, 0]), [float(2 ** 23), 1.0, 0.0, float(2 ** 23)])
        self.assertTrue(all(value < 2 ** 24 for value in rules.room_bits(range(1, 97))))

    # The glass keeps the room map third, after the main map and the leaf marks, as the engine reads it.
    def test_glass_map_order(self):
        self.assertEqual(glass.ROOM_UV, rules.ROOM_UV)
        self.assertEqual(rules.ROOM_UV_INDEX, glass.LEAF_UV_INDEX + 1)
        self.assertEqual(glass.glass_uv_order(["LightmapUV", "Plynth_Room", "UVMap", "Plynth_Leaf"], "UVMap"),
                         ["UVMap", "Plynth_Leaf", "Plynth_Room", "LightmapUV"])
        self.assertEqual(glass.glass_uv_order(["UVMap", "LightmapUV"], "UVMap"), ["UVMap", "Plynth_Leaf", "LightmapUV"])

    # The far glow carries a window's room in blue, and both marks come from one window.
    def test_glow_carries_the_room(self):
        self.assertEqual(far.glow_colour(0.5, 3), (0.5, 1.0, 3 / 255.0))
        self.assertEqual(far.glow_colour(None, 3), (0.0, 0.0, 0.0))
        panes = [([(1.0, 0.0, 1.0), (2.0, 0.0, 1.0), (2.0, 0.0, 2.0)], (0.0, -1.0, 0.0))]
        marks = far.window_marks(panes, (2.0, 2.0, 0.0), lambda centre, normal: 7)
        self.assertEqual(marks[0][1], 7)
        self.assertEqual(marks[0][0], far.window_values(panes, (2.0, 2.0, 0.0))[0])


if __name__ == "__main__":
    unittest.main()
