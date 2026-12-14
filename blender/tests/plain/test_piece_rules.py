"""Tests that the pieces of each material are found as the lights of lamp assets need them (issue 294), in plain Python
with no Blender: python -I blender/tests/plain/run_plain_tests.py test_piece_rules.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SPEC = importlib.util.spec_from_file_location(
    "piece_rules", os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "cleanup", "piece_rules.py")))
piece_rules = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(piece_rules)


# Adds a box of six square faces, its points under the given name, to faces and points. Returns nothing.
def add_box(faces, points, material, name, low, high):
    corners = {}
    for index in range(8):
        corner = tuple(high[axis] if index >> axis & 1 else low[axis] for axis in range(3))
        corners[index] = (name, index)
        points[(name, index)] = corner
    quads = ((0, 1, 3, 2), (4, 5, 7, 6), (0, 1, 5, 4), (2, 3, 7, 6), (0, 2, 6, 4), (1, 3, 7, 5))
    size = [high[axis] - low[axis] for axis in range(3)]
    areas = (size[0] * size[1], size[0] * size[1], size[0] * size[2], size[0] * size[2], size[1] * size[2],
             size[1] * size[2])
    for quad, area in zip(quads, areas):
        faces.setdefault(material, []).append(([corners[i] for i in quad], area))


class PieceRulesTests(unittest.TestCase):
    def test_separate_bulbs_are_separate_pieces(self):
        faces, points = {}, {}
        for number, x in enumerate((-0.3, 0.0, 0.3)):
            add_box(faces, points, "Bulb", "b%d" % number, (x - 0.04, -0.04, 0.45), (x + 0.04, 0.04, 0.55))
        found = piece_rules.material_pieces(faces, points)
        self.assertEqual([entry["material"] for entry in found], ["Bulb"])
        pieces = found[0]["pieces"]
        self.assertEqual(len(pieces), 3)
        self.assertEqual([piece["centre"][0] for piece in pieces], [-0.3, 0.0, 0.3])
        self.assertEqual(pieces[0]["size"], [0.08, 0.08, 0.1])
        self.assertAlmostEqual(pieces[0]["area"], 2 * (0.0064 + 0.008 + 0.008))

    def test_touching_islands_are_one_piece(self):
        faces, points = {}, {}
        add_box(faces, points, "Glass", "outer", (-0.05, -0.05, 0.0), (0.05, 0.05, 0.1))
        add_box(faces, points, "Glass", "inner", (-0.02, -0.02, 0.02), (0.02, 0.02, 0.08))
        pieces = piece_rules.material_pieces(faces, points)[0]["pieces"]
        self.assertEqual(len(pieces), 1)
        self.assertEqual(pieces[0]["centre"], [0.0, 0.0, 0.05])

    def test_too_many_pieces_are_one(self):
        faces, points = {}, {}
        for number in range(piece_rules.MAX_PIECES + 1):
            x = number * 0.2
            add_box(faces, points, "Leds", "l%d" % number, (x, 0.0, 0.0), (x + 0.01, 0.01, 0.01))
        pieces = piece_rules.material_pieces(faces, points)[0]["pieces"]
        self.assertEqual(len(pieces), 1)
        self.assertAlmostEqual(pieces[0]["size"][0], piece_rules.MAX_PIECES * 0.2 + 0.01)
        self.assertAlmostEqual(pieces[0]["area"], (piece_rules.MAX_PIECES + 1) * 6 * 0.0001)

    def test_materials_are_sorted_and_kept_apart(self):
        faces, points = {}, {}
        add_box(faces, points, "Shade", "s", (0.0, 0.0, 0.0), (1.0, 1.0, 1.0))
        add_box(faces, points, "Bulb", "b", (0.0, 0.0, 0.0), (1.0, 1.0, 1.0))
        found = piece_rules.material_pieces(faces, points)
        self.assertEqual([entry["material"] for entry in found], ["Bulb", "Shade"])


if __name__ == "__main__":
    unittest.main()
