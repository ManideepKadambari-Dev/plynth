"""Tests of the inside and outside rules in plain Python, with no Blender: python -I test_zone_rules.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "exporting", "zone_rules.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("zone_rules", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_module()


class WallFaceTests(unittest.TestCase):
    # Faces of one outside wall and one inside wall, a top, and the cut faces of an opening in each.
    def test_wall_faces(self):
        walls = ["w1", "w1", "w1", "w1", "w2", "w2", "w2", None, None, "w1"]
        sides = [0, 1, 2, 4, 0, 1, 4, 3, 3, 3]
        rooms = ["r1", None, None, None, "r1", "r2", None, None, None, None]
        near = [[], [], [], [], [], [], [], ["w1"], ["w2"], ["w1", "w2"]]
        inside, interior = rules.wall_faces(walls, sides, rooms, near)
        self.assertEqual(interior, {"w2"})
        # w1: room side inside, the street side and its end and cut face outside.
        self.assertEqual(inside[:4], [True, False, False, False])
        # w2 looks into rooms on both sides: all of it is inside, the cut face too.
        self.assertEqual(inside[4:7], [True, True, True])
        # A top is inside only when every wall it touches is an inside wall.
        self.assertEqual(inside[7:], [False, True, False])

    # A wall with no room on either side is an outside wall, and a top with no neighbour is outside.
    def test_no_rooms(self):
        inside, interior = rules.wall_faces(["a", "a", None], [0, 1, 3], [None, None, None], [[], [], []])
        self.assertEqual(inside, [False, False, False])
        self.assertEqual(interior, set())

    # An end face that looks into a room counts as inside on an outside wall.
    def test_end_into_room(self):
        inside, _ = rules.wall_faces(["a", "a", "a"], [0, 1, 2], ["r1", None, "r1"], [[], [], []])
        self.assertEqual(inside, [True, False, True])


class ObjectRuleTests(unittest.TestCase):
    # An object is inside, outside, or mixed.
    def test_object_zone(self):
        self.assertEqual(rules.object_zone([1, 1]), "inside")
        self.assertEqual(rules.object_zone([0, 0]), "outside")
        self.assertIsNone(rules.object_zone([0, 1]))
        self.assertIsNone(rules.object_zone([]))

    # Items are inside, a door follows its opening, a column is outside.
    def test_part_inside(self):
        self.assertTrue(rules.part_inside("item", False))
        self.assertTrue(rules.part_inside("dressing", False))
        self.assertTrue(rules.part_inside("door", True))
        self.assertFalse(rules.part_inside("door", False))
        self.assertFalse(rules.part_inside("window", False))
        self.assertFalse(rules.part_inside("column", True))

    # A face is enclosed only when no ray got out.
    def test_enclosed(self):
        self.assertTrue(rules.enclosed([False, False, False]))
        self.assertFalse(rules.enclosed([False, True]))

    # The inside piece of a cut object has the suffix.
    def test_names(self):
        self.assertEqual(rules.inside_name("f1_Walls"), "f1_Walls_Inside")
        self.assertEqual(rules.zone_word(True), "inside")
        self.assertEqual(rules.zone_word(False), "outside")


class BackPlaneTests(unittest.TestCase):
    # A window in a wall along X, facing +Y: the plane spans the points sideways and up, lies at their depth and
    # runs counter clockwise seen from the street.
    def test_window_facing_y(self):
        points = [(1.0, 0.1, 1.0), (2.0, 0.1, 1.0), (2.0, 0.1, 2.2), (1.0, 0.1, 2.2)]
        corners = rules.back_plane(points, (0.0, 1.0))
        for x, y, z in corners:
            self.assertAlmostEqual(y, 0.1)
        self.assertEqual(sorted({round(c[0], 6) for c in corners}), [1.0, 2.0])
        self.assertEqual(sorted({round(c[2], 6) for c in corners}), [1.0, 2.2])
        # The normal of the first three corners points along the direction out.
        a, b, c = corners[0], corners[1], corners[2]
        u = [b[i] - a[i] for i in range(3)]
        v = [c[i] - a[i] for i in range(3)]
        normal = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        self.assertGreater(normal[1], 0.0)
        self.assertAlmostEqual(normal[0], 0.0)

    # The same window turned to face -X.
    def test_window_facing_minus_x(self):
        points = [(0.2, 1.0, 1.0), (0.2, 2.0, 1.0), (0.2, 2.0, 2.0)]
        corners = rules.back_plane(points, (-1.0, 0.0))
        a, b, c = corners[0], corners[1], corners[2]
        u = [b[i] - a[i] for i in range(3)]
        v = [c[i] - a[i] for i in range(3)]
        normal = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        self.assertLess(normal[0], 0.0)

    # The axis of a tunnel is flat to its side faces: sideways normals leave the way through as the axis.
    def test_tunnel_axis(self):
        axis = rules.tunnel_axis([(1.0, 0.0, 0.0), (-1.0, 0.0, 0.0), (0.0, 0.0, 1.0), (0.0, 0.0, -1.0)])
        self.assertAlmostEqual(abs(axis[1]), 1.0)
        self.assertAlmostEqual(axis[0], 0.0)
        slanted = rules.tunnel_axis([(0.6, 0.8, 0.0), (-0.6, -0.8, 0.0)])
        self.assertAlmostEqual(abs(slanted[0] * 0.6 + slanted[1] * 0.8), 0.0)
        self.assertIsNone(rules.tunnel_axis([(0.0, 0.0, 1.0)]))


if __name__ == "__main__":
    unittest.main()
