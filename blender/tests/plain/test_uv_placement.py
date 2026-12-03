"""Tests of the texture placement numbers in plain Python, with no Blender: python -I test_uv_placement.py"""
import importlib.util
import math
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "building", "uv_placement.py"))


# Loads the module from its file, so the package (which needs Blender) is not imported.
def load_module():
    spec = importlib.util.spec_from_file_location("uv_placement", MODULE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


placing = load_module()


class PlacementTests(unittest.TestCase):
    # A material or surface entry that moves nothing gives no placement, so the build keeps its plain path.
    def test_nothing_moves_nothing(self):
        self.assertIsNone(placing.material_placement(None))
        self.assertIsNone(placing.material_placement({"id": "oak", "tile_size": {"width": 1, "height": 1}}))
        self.assertIsNone(placing.material_placement({"uv_offset": [0, 0], "uv_rotation": 0}))
        self.assertEqual(placing.material_placement({"uv_offset": [0.5, 0]}), (0.5, 0.0, 0.0))
        self.assertEqual(placing.surface_change({"offset": [0, 0], "rotation": 0, "tile_size": None}), (None, None))
        self.assertEqual(placing.surface_change({"offset": [0, 0], "rotation": 90, "tile_size": 0.5}), ((0.0, 0.0, 90.0), 0.5))

    # With no placement a point is only divided by the tile size, as before.
    def test_plain_division(self):
        self.assertEqual(placing.place(3.0, 1.5, (2.0, 0.5)), (1.5, 3.0))

    # An offset moves the texture: the point that was at the texture's origin is now at the offset.
    def test_offset_moves_the_texture(self):
        u, v = placing.place(0.25, -0.5, (1.0, 1.0), material=(0.25, -0.5, 0.0))
        self.assertAlmostEqual(u, 0.0)
        self.assertAlmostEqual(v, 0.0)
        u, v = placing.place(1.0, 1.0, (2.0, 2.0), surface=(0.5, 0.0, 0.0))
        self.assertAlmostEqual(u, 0.25)
        self.assertAlmostEqual(v, 0.5)

    # A quarter turn counter clockwise brings the texture's U direction onto the surface's V direction.
    def test_rotation_turns_counter_clockwise(self):
        u, v = placing.place(0.0, 1.0, (1.0, 1.0), surface=(0.0, 0.0, 90.0))
        self.assertAlmostEqual(u, 1.0)
        self.assertAlmostEqual(v, 0.0)

    # The material's placement comes first and the surface's second, so the surface's turn also turns the
    # material's offset.
    def test_material_then_surface(self):
        material = (1.0, 0.0, 0.0)
        surface = (0.0, 0.0, 90.0)
        u, v = placing.place(0.0, 1.0, (1.0, 1.0), material=material, surface=surface)
        self.assertAlmostEqual(u, 0.0)
        self.assertAlmostEqual(v, 0.0)

    # Turning and moving back gives every point of a grid its place again.
    def test_undo_is_exact_inverse(self):
        for degrees in (0.0, 30.0, -45.0, 90.0, 360.0):
            du, dv = 0.3, -1.7
            for x in (-2.0, 0.0, 1.25):
                for y in (-1.0, 0.5, 3.0):
                    angle = math.radians(degrees)
                    su = x * math.cos(angle) - y * math.sin(angle) + du
                    sv = x * math.sin(angle) + y * math.cos(angle) + dv
                    u, v = placing.undo_placement(su, sv, (du, dv, degrees))
                    self.assertAlmostEqual(u, x)
                    self.assertAlmostEqual(v, y)

    # A surface tile size replaces the width and keeps the material's proportion.
    def test_surface_tile_keeps_proportion(self):
        self.assertEqual(placing.face_tile((2.0, 1.0), None), (2.0, 1.0))
        self.assertEqual(placing.face_tile((2.0, 1.0), 0.5), (0.5, 0.25))


if __name__ == "__main__":
    unittest.main()
