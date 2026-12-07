"""Tests of the fair triangle split in plain Python, with no Blender: python -I test_fair_triangles.py"""
import importlib.util
import math
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PLYNTH = os.path.normpath(os.path.join(HERE, "..", "..", "plynth"))


# Loads a module from its file, so the package (which needs Blender) is not imported.
def load_module(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(PLYNTH, name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


fair_triangles = load_module("fair_triangles")
sweep_mesh = load_module("sweep_mesh")

# The profile of a window sill: a 4 cm by 3 cm block with its front top corner rounded by 1.5 cm in many steps.
SILL = [(0.0, 0.0), (0.04, 0.0), (0.04, 0.015)] + [
    (0.025 + 0.015 * math.cos(math.radians(a)), 0.015 + 0.015 * math.sin(math.radians(a))) for a in range(15, 90, 15)
] + [(0.025, 0.03), (0.0, 0.03)]


# The area of a flat polygon in the x, y plane.
def plan_area(points):
    return 0.5 * sum(points[i][0] * points[(i + 1) % len(points)][1] - points[(i + 1) % len(points)][0] *
                     points[i][1] for i in range(len(points)))


# The area of a triangle of three points.
def triangle_area(a, b, c):
    return 0.5 * abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]))


class FairTrianglesTests(unittest.TestCase):
    # The split covers the face exactly once: n - 2 triangles, turning as the face does, whose areas add up.
    def assert_covers(self, points, tris):
        self.assertEqual(len(tris), len(points) - 2)
        flat = [(p[0], p[1]) for p in points]
        total = sum(triangle_area(flat[a], flat[b], flat[c]) for a, b, c in tris)
        self.assertAlmostEqual(total, plan_area(flat), places=12)
        for a, b, c in tris:
            self.assertGreater(fair_triangles.thinness(flat[a], flat[b], flat[c]), 0.0)
            self.assertNotEqual(fair_triangles.thinness(flat[a], flat[b], flat[c]), math.inf)

    # The end of a sill with a finely rounded corner splits with no sliver.
    def test_sill_end_has_no_sliver(self):
        points = [(x, y, 0.0) for x, y in SILL]
        tris = fair_triangles.triangles(points)
        self.assertIsNotNone(tris)
        self.assert_covers(points, tris)
        self.assertLess(fair_triangles.worst(points, tris), sweep_mesh.SLIVER_RATIO)

    # A face that turns in (an L) splits without any triangle outside it.
    def test_concave_face(self):
        points = [(0, 0, 0), (2, 0, 0), (2, 1, 0), (1, 1, 0), (1, 2, 0), (0, 2, 0)]
        tris = fair_triangles.triangles(points)
        self.assert_covers(points, tris)
        self.assertNotIn((0, 3, 4), [tuple(sorted(t)) for t in tris])

    # Points on a straight edge never end as the tip of a triangle with no area.
    def test_points_on_a_straight_edge(self):
        points = [(0, 0, 0), (1, 0, 0), (2, 0, 0), (3, 0, 0), (3, 1, 0), (0, 1, 0)]
        tris = fair_triangles.triangles(points)
        self.assert_covers(points, tris)

    # A face standing upright splits the same way, in its own plane.
    def test_upright_face(self):
        points = [(5.0, y, z) for y, z in SILL]
        tris = fair_triangles.triangles(points)
        self.assertIsNotNone(tris)
        self.assertLess(fair_triangles.worst(points, tris), sweep_mesh.SLIVER_RATIO)

    # Faces with too many corners or no area are left to other methods.
    def test_refuses_what_it_cannot_split(self):
        many = [(math.cos(i * 0.1), math.sin(i * 0.1), 0.0) for i in range(fair_triangles.MAX_CORNERS + 1)]
        self.assertIsNone(fair_triangles.triangles(many))
        self.assertIsNone(fair_triangles.triangles([(0, 0, 0), (1, 0, 0), (2, 0, 0), (3, 0, 0)]))


class FairSweepTests(unittest.TestCase):
    # A short stretch of a profile with millimetre steps is cut along the path so no side face splits into slivers,
    # and the shape (volume) stays the same.
    def test_short_stretch_is_cut(self):
        profile = [(0.0, 0.0), (0.015, 0.0), (0.015, 0.065)] + [
            (0.0075 + 0.0075 * math.cos(math.radians(a)), 0.065 + 0.0075 * math.sin(math.radians(a)))
            for a in range(10, 180, 10)] + [(0.0, 0.065)]
        sections = [[(x, 0.0, y) for x, y in profile], [(x, 0.12, y) for x, y in profile]]
        mesh = sweep_mesh.sweep_mesh(sections, False)
        vertices = mesh["vertices"]
        self.assertGreater(len(vertices), 2 * len(profile))
        for face in mesh["faces"]:
            if len(face) == 4:
                a, b, c, d = (vertices[i] for i in face)
                self.assertFalse(sweep_mesh._sliver(a, b, c) or sweep_mesh._sliver(a, c, d))
        area = abs(plan_area(profile))
        self.assertAlmostEqual(sweep_mesh.signed_volume(vertices, mesh["faces"]), area * 0.12, places=12)

    # A long stretch, whose side faces are large enough, is not cut.
    def test_long_stretch_is_not_cut(self):
        profile = [(0.0, 0.0), (0.015, 0.0), (0.015, 0.065), (0.0, 0.065)]
        sections = [[(x, 0.0, y) for x, y in profile], [(x, 2.0, y) for x, y in profile]]
        self.assertEqual(len(sweep_mesh.sweep_mesh(sections, False)["vertices"]), 8)


if __name__ == "__main__":
    unittest.main()
