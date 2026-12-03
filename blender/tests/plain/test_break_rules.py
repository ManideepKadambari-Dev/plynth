"""Tests of the wall break rules in plain Python, with no Blender: python -I test_break_rules.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "building", "break_rules.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("break_rules", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module()

# A break across a wall along x, 0.2 m thick: the rings stand 0.15 m each side of y = 0.
BREAK = {
    "wall": "w1",
    "right": [[2.0, -0.15, 3.05], [1.0, -0.15, 3.05], [1.0, -0.15, 3.01], [1.5, -0.15, 2.2], [2.0, -0.15, 3.01]],
    "left": [[2.0, 0.15, 3.05], [1.0, 0.15, 3.05], [1.0, 0.15, 3.01], [1.5, 0.15, 2.2], [2.0, 0.15, 3.01]],
}


class BreakRuleTests(unittest.TestCase):
    # The outline and thickness of the job are used as they are.
    def test_job_values(self):
        wall_break = dict(BREAK, outline=[[3.0, 3.05], [2.0, 3.05], [2.0, 3.01], [2.5, 2.2], [3.0, 3.01]], thickness=0.2)
        opening = rules.break_opening(wall_break, "Exterior_Wall")
        self.assertEqual(opening["id"], "w1")
        self.assertEqual(opening["wall"], "w1")
        self.assertEqual(opening["flat"][3], (2.5, 2.2))
        self.assertEqual(opening["outline"], opening["flat"])
        self.assertAlmostEqual(opening["thickness"], 0.2)
        self.assertEqual(opening["slots"]["reveal"], "Exterior_Wall")
        self.assertEqual(opening["cutter"]["right"], BREAK["right"])

    # Without them the flat ring is laid along the wall and the thickness comes from the rings.
    def test_derived_values(self):
        opening = rules.break_opening(BREAK, "Exterior_Wall")
        flat = opening["flat"]
        self.assertEqual(len(flat), len(BREAK["right"]))
        widths = [p[0] for p in flat]
        self.assertAlmostEqual(abs(max(widths) - min(widths)), 1.0)
        self.assertEqual([p[1] for p in flat], [p[2] for p in BREAK["right"]])
        self.assertAlmostEqual(opening["thickness"], 0.2)

    # The slot of the outside faces wins, then the slot most faces show, then the fallback.
    def test_slot(self):
        faces = [(0, -1, 0, "Brick"), (0, 2, 1, "Plaster"), (0, 2, 1, "Plaster"), (1, -1, 0, "Stone"), (0, -1, 4, "Cut")]
        self.assertEqual(rules.break_slot(faces, 0, (3, 4), "Exterior_Wall"), "Brick")
        inside = [(0, 2, 1, "Plaster"), (0, 3, 0, "Wood"), (0, 3, 0, "Wood")]
        self.assertEqual(rules.break_slot(inside, 0, (3, 4), "Exterior_Wall"), "Wood")
        self.assertEqual(rules.break_slot(faces, 5, (3, 4), "Exterior_Wall"), "Exterior_Wall")


if __name__ == "__main__":
    unittest.main()
