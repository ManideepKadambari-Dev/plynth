"""The bulb piece rules of issue 294 on small made up lamp parts (issue 296), and the lamp lab sample files, in plain
Python with no Blender. Run: python -I blender/tests/plain/run_plain_tests.py test_lamp_lab_rules.py
"""
import importlib.util
import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TESTS = os.path.normpath(os.path.join(HERE, ".."))
BLENDER = os.path.normpath(os.path.join(HERE, "..", ".."))
REPO = os.path.normpath(os.path.join(BLENDER, ".."))
for folder in (TESTS, BLENDER):
    if folder not in sys.path:
        sys.path.insert(0, folder)

import lamp_shapes  # noqa: E402
from plynth.cleanup import piece_rules  # noqa: E402

LAB = os.path.join(REPO, "samples", "projects", "lamp-lab")


# Returns the pieces of each material of a made up mesh, as {material: [piece, ...]}.
def pieces_of(mesh):
    faces, points = lamp_shapes.piece_input(mesh)
    return dict((entry["material"], entry["pieces"]) for entry in piece_rules.material_pieces(faces, points))


# Loads the script that writes the lamp lab.
def lamp_lab_script():
    spec = importlib.util.spec_from_file_location("make_lamp_lab", os.path.join(REPO, "samples", "tools", "make_lamp_lab.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class BulbPieceTests(unittest.TestCase):
    # Checks three numbers against three others to a millimetre.
    def assert_close(self, found, wanted):
        for a, b in zip(found, wanted):
            self.assertAlmostEqual(a, b, delta=0.001)

    # A round bulb is one piece as wide as it is round, at its middle.
    def test_round_bulb(self):
        pieces = pieces_of(lamp_shapes.sphere_bulb())
        self.assertEqual(len(pieces["Bulb"]), 1)
        self.assert_close(pieces["Bulb"][0]["centre"], (0.0, 0.0, 0.05))
        self.assert_close(pieces["Bulb"][0]["size"], (0.1, 0.1, 0.1))
        # A 0.05 m ball has 4 pi r squared, about 0.031 square metres; twelve sides give a little less.
        self.assertAlmostEqual(pieces["Bulb"][0]["area"], 0.0314, delta=0.003)

    # The stem and its canopy plate touch, so the metal is one piece, and the bulb is its own.
    def test_stem_with_plate(self):
        pieces = pieces_of(lamp_shapes.stem_with_plate())
        self.assertEqual(len(pieces["Metal"]), 1)
        self.assertEqual(len(pieces["Bulb"]), 1)
        self.assert_close(pieces["Metal"][0]["size"], (0.12, 0.12, 0.80))
        self.assert_close(pieces["Bulb"][0]["centre"], (0.0, 0.0, 0.05))

    # A long bar is one long thin piece.
    def test_long_bar(self):
        pieces = pieces_of(lamp_shapes.long_bar())
        self.assertEqual(len(pieces["Bulb"]), 1)
        self.assert_close(pieces["Bulb"][0]["size"], (1.16, 0.03, 0.03))

    # A flat panel is one flat piece.
    def test_flat_panel(self):
        pieces = pieces_of(lamp_shapes.flat_panel())
        self.assertEqual(len(pieces["Bulb"]), 1)
        self.assert_close(pieces["Bulb"][0]["size"], (0.1, 0.1, 0.005))
        self.assert_close(pieces["Bulb"][0]["centre"], (0.0, 0.0, 0.0025))

    # The bulb of a wall light sits in front of its plate.
    def test_wall_plate(self):
        pieces = pieces_of(lamp_shapes.wall_plate())
        self.assertEqual(len(pieces["Bulb"]), 1)
        self.assertLess(pieces["Bulb"][0]["centre"][1], 0.0)

    # Three bulbs apart from each other are three pieces, sorted by their middles.
    def test_three_bulbs(self):
        pieces = pieces_of(lamp_shapes.three_bulbs())
        self.assertEqual(len(pieces["Bulb"]), 3)
        self.assertEqual([round(p["centre"][0], 3) for p in pieces["Bulb"]], [-0.25, 0.0, 0.25])

    # Two halves of a bulb made as separate islands that touch are one piece.
    def test_touching_halves(self):
        mesh = lamp_shapes.Mesh().box((-0.04, -0.04, 0.0), (0.0, 0.04, 0.08), "Bulb").box((0.0, -0.04, 0.0), (0.04, 0.04, 0.08), "Bulb")
        pieces = pieces_of(mesh)
        self.assertEqual(len(pieces["Bulb"]), 1)
        self.assert_close(pieces["Bulb"][0]["size"], (0.08, 0.08, 0.08))

    # A material of more separate pieces than the rules keep is listed as one piece for all.
    def test_too_many_pieces(self):
        mesh = lamp_shapes.Mesh()
        for i in range(piece_rules.MAX_PIECES + 1):
            mesh.box((i * 0.1, 0.0, 0.0), (i * 0.1 + 0.02, 0.02, 0.02), "Bulb")
        pieces = pieces_of(mesh)
        self.assertEqual(len(pieces["Bulb"]), 1)

    # Turned upside down, a pendant's bulb is at the top and its plate at the bottom.
    def test_upside_down(self):
        pieces = pieces_of(lamp_shapes.upside_down(lamp_shapes.stem_with_plate()))
        self.assertLess(pieces["Metal"][0]["centre"][2], pieces["Bulb"][0]["centre"][2])

    # The turns the lamp lab expects put each stored face where its kind needs it.
    def test_turned_faces(self):
        self.assertEqual(lamp_shapes.turned_face("bottom", (0, 180, 0)), "top")
        self.assertEqual(lamp_shapes.turned_face("front", (0, 180, 0)), "front")
        self.assertEqual(lamp_shapes.turned_face("bottom", (90, 0, 0)), "back")
        self.assertEqual(lamp_shapes.turned_face("top", (0, 0, 90)), "top")


class LampLabFileTests(unittest.TestCase):
    # The files of the lamp lab are what make_lamp_lab.py writes now.
    def test_files_are_current(self):
        script = lamp_lab_script()
        wanted = {
            "plan.json": script.json_text(script.plan()),
            "lamps.json": script.json_text(script.lamps_file()),
            "project.json": script.json_text(script.project()),
            os.path.join("plans", "lamp-lab-01.png"): script.picture(),
        }
        for name, data in wanted.items():
            with open(os.path.join(LAB, name), "rb") as handle:
                written = handle.read()
            if not name.endswith(".png"):
                written = written.replace(b"\r\n", b"\n")
            self.assertEqual(written, data, name)

    # Every lamp has its bulbs, a known kind and light, and a camera that is not at its bulb.
    def test_lamps_file(self):
        with open(os.path.join(LAB, "lamps.json"), "r", encoding="utf-8") as handle:
            lab = json.load(handle)
        self.assertEqual(lab["format"], "plynth-lamp-lab")
        self.assertGreaterEqual(len(lab["lamps"]), 10)
        kinds = set()
        for lamp in lab["lamps"]:
            with self.subTest(lamp=lamp["item"]):
                self.assertIn(lamp["kind"], lamp_shapes.EXPECTED_FACE)
                self.assertIn(lamp["light"], ("point", "tube", "rect"))
                self.assertTrue(lamp["bulbs"])
                self.assertEqual(len(lamp["bulbs"]), len(lamp["asset_bulbs"]))
                self.assertGreater(sum(v * v for v in lamp["camera"]), 0.25)
                kinds.add(lamp["kind"])
        self.assertEqual(kinds, {"ceiling", "wall", "stand"})
        stored = [lamp for lamp in lab["lamps"] if lamp["stored_face"] != lamp_shapes.EXPECTED_FACE[lamp["kind"]]]
        self.assertEqual(sorted(lamp["item"] for lamp in stored), ["pendant_upside_down", "sconce_plate_down"])
        self.assertTrue(any(len(lamp["bulbs"]) == 3 for lamp in lab["lamps"]))
        self.assertTrue(any(lamp["light"] == "tube" for lamp in lab["lamps"]))


if __name__ == "__main__":
    unittest.main()
