"""Tests of the part model rules and the mesh hash in plain Python, with no Blender: python -I test_part_model_rules.py"""
import importlib.util
import math
import os
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
FOLDER = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting"))


# Loads a module from its file, so the package (which needs Blender) is not imported.
def load_module(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(FOLDER, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module("part_model_rules")
hashing = load_module("mesh_hash")

# A 0.2 by 0.2 by 2.5 column with a notch so it has no turning symmetry.
COLUMN = np.array([[-0.1, -0.1, 0.0], [0.1, -0.1, 0.0], [0.1, 0.1, 0.0], [-0.1, 0.1, 0.0], [-0.1, -0.1, 2.5],
                   [0.1, -0.1, 2.5], [0.1, 0.1, 2.5], [-0.1, 0.1, 2.5], [0.15, 0.0, 1.0]])


# Moves and turns points about Z.
def placed(points, x, y, z, angle):
    c, s = math.cos(angle), math.sin(angle)
    turned = np.stack([c * points[:, 0] - s * points[:, 1], s * points[:, 0] + c * points[:, 1], points[:, 2]], axis=1)
    return turned + np.array([x, y, z])


class MatchTests(unittest.TestCase):
    # A part that is the reference moved and turned matches, and the turn comes back.
    def test_turned_and_moved_copy_matches(self):
        copy = placed(COLUMN, 4.0, -2.0, 0.3, math.radians(75))
        angle = rules.match_turn(placed(COLUMN, 1.0, 1.0, 0.0, 0.0), copy)
        self.assertIsNotNone(angle)
        self.assertAlmostEqual(angle, math.radians(75), places=9)

    # The matrix of the found frame takes the reference's own frame to the copy.
    def test_frame_rows_place_the_model(self):
        reference = placed(COLUMN, 1.0, 1.0, 0.0, 0.0)
        copy = placed(COLUMN, 4.0, -2.0, 0.3, math.radians(75))
        angle = rules.match_turn(reference, copy)
        local = reference - rules.frame_origin(reference)
        rows = np.array(rules.frame_rows(rules.frame_origin(copy), angle))
        moved = (np.c_[local, np.ones(len(local))] @ rows.T)[:, :3]
        self.assertLess(float(np.abs(moved - copy).max()), 1e-9)

    # A part of another size, a tilted one and one with fewer points do not match.
    def test_other_shapes_do_not_match(self):
        reference = placed(COLUMN, 0.0, 0.0, 0.0, 0.0)
        taller = COLUMN.copy()
        taller[4:8, 2] = 3.0
        self.assertIsNone(rules.match_turn(reference, taller))
        tilted = COLUMN.copy()
        tilted[:, 2] += tilted[:, 0] * 0.1
        self.assertIsNone(rules.match_turn(reference, tilted))
        self.assertIsNone(rules.match_turn(reference, COLUMN[:-1]))

    # The tolerance is the limit.
    def test_tolerance(self):
        reference = COLUMN.copy()
        nudged = COLUMN.copy()
        nudged[8, 0] += rules.MATCH_TOLERANCE * 0.5
        self.assertIsNotNone(rules.match_turn(reference, nudged))
        nudged[8, 0] += rules.MATCH_TOLERANCE * 2.0
        self.assertIsNone(rules.match_turn(reference, nudged))


class UvTests(unittest.TestCase):
    # A UV map moved by whole tiles is brought back, one moved by part of a tile is left alone.
    def test_whole_tiles_only(self):
        reference = {"UVMap": np.array([[0.1, 0.2], [0.5, 0.9], [0.3, 0.3]])}
        whole = {"UVMap": reference["UVMap"] + np.array([3.0, -2.0])}
        found = rules.align_uv_layers(reference, whole, ["UVMap"])
        self.assertLess(float(np.abs(found["UVMap"] - reference["UVMap"]).max()), 1e-12)
        part = {"UVMap": reference["UVMap"] + np.array([0.25, 0.0])}
        found = rules.align_uv_layers(reference, part, ["UVMap"])
        self.assertTrue(np.array_equal(found["UVMap"], part["UVMap"]))

    # A layer that is not a UV map is never moved.
    def test_other_layers_stay(self):
        reference = {"Colour": np.array([[0.0, 1.0]])}
        other = {"Colour": np.array([[5.0, 6.0]])}
        self.assertTrue(np.array_equal(rules.align_uv_layers(reference, other, [])["Colour"], other["Colour"]))


class ProjectedUvTests(unittest.TestCase):
    # Six quad faces of a box with the notch moved: corners and face starts of the cube made of COLUMN's first 8 points.
    CORNERS = np.array([0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4, 1, 2, 6, 5, 2, 3, 7, 6, 3, 0, 4, 7])
    STARTS = np.arange(0, 24, 4)

    # Two copies of a part standing elsewhere and turned, with UVs projected on the world planes, get equal UVs once
    # each is projected on its own planes; a face with other UVs keeps them.
    def test_copies_get_equal_uvs(self):
        base = COLUMN[:8]
        found = []
        for x, y, angle in ((1.0, 2.0, 0.0), (7.3, -4.1, math.radians(90)), (3.7, 9.9, math.radians(30))):
            world = placed(base, x, y, 0.0, angle).astype(np.float32).astype(np.float64)
            layer = rules.projected_uv(world, self.CORNERS, self.STARTS)
            local = placed(base, 0.0, 0.0, 0.0, 0.0)
            turn = rules.match_turn(base, world)
            c, s = math.cos(-turn), math.sin(-turn)
            centre = rules.frame_origin(world)
            moved = world - centre
            local = np.stack([c * moved[:, 0] - s * moved[:, 1], s * moved[:, 0] + c * moved[:, 1], moved[:, 2]], axis=1)
            found.append(rules.own_frame_uv(layer, world, local, self.CORNERS, self.STARTS))
        for other in found[1:]:
            self.assertLess(float(np.abs(other - found[0]).max()), 1e-4)

    # A part that stands at the origin has UVs equal to the world projection by chance; its own planes move them by the
    # frame's offset, which is why find_models also compares the UVs as they are.
    def test_part_at_origin_moves_by_the_frame_offset(self):
        world = COLUMN[:8].copy()
        world[0, 0] -= 0.04
        layer = rules.projected_uv(world, self.CORNERS, self.STARTS)
        local = world - rules.frame_origin(world)
        found = rules.own_frame_uv(layer, world, local, self.CORNERS, self.STARTS)
        self.assertFalse(np.array_equal(found, layer))
        self.assertEqual(float(np.abs(found - layer).max()) > 1e-6, True)

    # A face whose UVs are not the world projection keeps them.
    def test_other_uvs_stay(self):
        world = placed(COLUMN[:8], 5.0, 5.0, 0.0, 0.3)
        layer = rules.projected_uv(world, self.CORNERS, self.STARTS)
        layer[0:4] += 0.37
        found = rules.own_frame_uv(layer, world, world - rules.frame_origin(world), self.CORNERS, self.STARTS)
        self.assertTrue(np.array_equal(found[0:4], layer[0:4]))
        self.assertFalse(np.array_equal(found[4:], layer[4:]))


class CollisionTests(unittest.TestCase):
    # Doors and windows are walked through, tiny props get none, the build's hulls are kept.
    def test_words(self):
        self.assertEqual(rules.collision_for("door", [0.9, 0.05, 2.1], True), "none")
        self.assertEqual(rules.collision_for("window", [1.2, 0.1, 1.2], False), "none")
        self.assertEqual(rules.collision_for("column", [0.3, 0.3, 0.4], False), "none")
        self.assertEqual(rules.collision_for("column", [0.2, 0.2, 0.5], False), "none")
        self.assertEqual(rules.collision_for("column", [0.2, 0.2, 2.5], True), "ucx")
        self.assertEqual(rules.collision_for("column", [0.2, 0.2, 2.5], False), "box")
        self.assertEqual(rules.collision_for("sculpture", [1.0, 1.0, 2.0], False), "convex")
        self.assertEqual(rules.collision_for("sculpture", [1.0, 1.0, 2.0], False, fill=0.8), "box")
        self.assertEqual(rules.collision_for("sculpture", [1.0, 1.0, 2.0], False, fill=0.3), "convex")

    # The small size is a parameter.
    def test_small_size(self):
        self.assertEqual(rules.collision_for("sculpture", [0.9, 0.2, 0.2], False, small_size=1.0), "none")
        self.assertEqual(rules.collision_for("sculpture", [0.9, 0.2, 0.2], False, small_size=0.5), "convex")


class NameTests(unittest.TestCase):
    # The name of a model and its asset word.
    def test_names(self):
        self.assertEqual(rules.model_name("SM_", "My_Flat", "column", "a1b2c3d4"), "SM_My_Flat_Column_a1b2c3")
        self.assertEqual(rules.asset_word("Column"), "part_column")
        self.assertEqual(rules.asset_word("wall-art"), "part_wall_art")


class HashTests(unittest.TestCase):
    # Equal data gives an equal hash of 40 digits, any change in the data or the slots gives another.
    def test_hash(self):
        a = [("points", np.round(COLUMN, 5)), ("corners", np.arange(6))]
        first = hashing.digest(a, ["Wall_a"])
        self.assertEqual(len(first), 40)
        self.assertEqual(first, hashing.digest([("points", np.round(COLUMN.copy(), 5)), ("corners", np.arange(6))], ["Wall_a"]))
        moved = COLUMN.copy()
        moved[0, 0] += 0.01
        self.assertNotEqual(first, hashing.digest([("points", np.round(moved, 5)), ("corners", np.arange(6))], ["Wall_a"]))
        self.assertNotEqual(first, hashing.digest(a, ["Wall_b"]))
        self.assertNotEqual(first, hashing.digest(a, ["Wall_a"], version=hashing.MAKER_VERSION + 1))
        self.assertNotEqual(first, hashing.digest([("other", np.round(COLUMN, 5)), ("corners", np.arange(6))], ["Wall_a"]))


if __name__ == "__main__":
    unittest.main()
