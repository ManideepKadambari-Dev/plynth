"""The number rules of the import maps (EXR height ranges, emission peaks, specular levels, UV maps, tiled bakes,
UDIM layouts, LOD and UDIM names, Megascans heights), checked without Blender. Run:
python -I blender/tests/plain/run_plain_tests.py test_import_map_math.py
"""
import os
import sys
import unittest
from unittest import mock

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

ADDED = [name for name in ("bpy", "bmesh", "bpy_extras", "bpy_extras.image_utils") if name not in sys.modules]
for stand_in in ADDED:
    sys.modules[stand_in] = mock.MagicMock()
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))

from plynth.materials import map_math, names  # noqa: E402
from plynth.materials.sources import fab as fab_source  # noqa: E402
from plynth.stores import fab_materials, fab_names  # noqa: E402

# Other test files must see no stand-in bpy.
for stand_in in ADDED:
    sys.modules.pop(stand_in, None)


class HeightTests(unittest.TestCase):
    # A plane inside 0 to 1 is left alone.
    def test_inside(self):
        plane = np.linspace(0.0, 1.0, 12).reshape(3, 4)
        made, low, high = map_math.normalise_height(plane)
        self.assertIsNone(low)
        self.assertIsNone(high)
        np.testing.assert_array_equal(made, plane)

    # A plane from -0.5 to 1.5 is brought into 0 to 1, and its numbers keep the depth in metres at every pixel.
    def test_outside_keeps_depth(self):
        plane = np.linspace(-0.5, 1.5, 20).reshape(4, 5)
        made, low, high = map_math.normalise_height(plane)
        self.assertEqual((low, high), (-0.5, 1.5))
        self.assertGreaterEqual(float(made.min()), 0.0)
        self.assertLessEqual(float(made.max()), 1.0)
        numbers = {"height_scale": 0.02, "height_midlevel": 0.5, "displacement": "both"}
        self.assertTrue(map_math.apply_change(numbers, ("height", low, high)))
        before = (plane - 0.5) * 0.02
        after = (made - numbers["height_midlevel"]) * numbers["height_scale"]
        np.testing.assert_allclose(after, before, atol=1e-12)
        self.assertEqual(numbers["displacement"], "both")

    # A plane above 1 only keeps 0 in its range, so any midlevel stays inside 0 to 1.
    def test_range_holds_zero_and_one(self):
        made, low, high = map_math.normalise_height(np.array([[1.2, 1.4]]))
        self.assertEqual((low, high), (0.0, 1.4))
        numbers = {"height_scale": 1.0, "height_midlevel": 0.0}
        map_math.apply_change(numbers, ("height", low, high))
        self.assertEqual(numbers["height_midlevel"], 0.0)

    # A scale that would pass core's limit is cut to it and the change says it is not exact.
    def test_scale_cut(self):
        numbers = {"height_scale": 80.0, "height_midlevel": 0.5}
        self.assertFalse(map_math.apply_change(numbers, ("height", -1.0, 2.0)))
        self.assertEqual(numbers["height_scale"], map_math.MAX_HEIGHT_SCALE)


class EmissionTests(unittest.TestCase):
    # A bright emission is divided by its peak and its strength multiplied by it.
    def test_peak(self):
        values, peak = map_math.normalise_peak(np.array([[[4.0, 2.0, 0.0]]]))
        self.assertEqual(peak, 4.0)
        self.assertEqual(float(values.max()), 1.0)
        numbers = {"emission_strength": 2.0}
        self.assertTrue(map_math.apply_change(numbers, ("emission", peak)))
        self.assertEqual(numbers["emission_strength"], 8.0)
        self.assertEqual(map_math.normalise_peak(np.array([0.5]))[1], None)


class SpecularTests(unittest.TestCase):
    # A grey F0 of 0.04 is level 0.5 at IOR 1.5; a coloured one is not exact.
    def test_levels(self):
        levels, exact = map_math.specular_levels(np.full((2, 2, 3), 0.04), 1.5)
        np.testing.assert_allclose(levels, 0.5, atol=1e-6)
        self.assertTrue(exact)
        coloured = np.zeros((1, 1, 3))
        coloured[..., 0], coloured[..., 1], coloured[..., 2] = 0.9, 0.6, 0.3
        levels, exact = map_math.specular_levels(coloured, 1.5)
        self.assertFalse(exact)
        self.assertLessEqual(float(levels.max()), 1.0)

    # The level follows the IOR it is read for.
    def test_ior(self):
        f0 = ((1.45 - 1.0) / (1.45 + 1.0)) ** 2
        levels, _ = map_math.specular_levels(np.full((1, 1, 3), f0), 1.45)
        self.assertAlmostEqual(float(levels[0, 0]), 0.5, places=6)


class NormalLookTests(unittest.TestCase):
    # A flat blue normal map looks like one; a grey height does not.
    def test_looks(self):
        normal = np.zeros((4, 4, 3))
        normal[..., 0], normal[..., 1], normal[..., 2] = 0.5, 0.5, 1.0
        self.assertTrue(map_math.looks_like_normal(normal))
        self.assertFalse(map_math.looks_like_normal(np.full((4, 4, 3), 0.5)))


class UvAndTileTests(unittest.TestCase):
    # One other UV map is kept; several are mixed; none means the mesh's own.
    def test_uv_choice(self):
        self.assertEqual(map_math.choose_uv_map([None, None]), (None, False))
        self.assertEqual(map_math.choose_uv_map(["UVMap.001", "UVMap.001"]), ("UVMap.001", False))
        self.assertEqual(map_math.choose_uv_map([None, "UVMap.001"]), (None, True))
        self.assertEqual(map_math.choose_uv_map([]), (None, False))

    # A 4K image tiled four times bakes at 8192 at most; untiled sizes are as before.
    def test_tiled_size(self):
        self.assertEqual(map_math.tiled_size([(4096, 1.0)]), 4096)
        self.assertEqual(map_math.tiled_size([(1024, 4.0)]), 4096)
        self.assertEqual(map_math.tiled_size([(4096, 4.0)]), map_math.MAX_BAKE_SIZE)
        self.assertEqual(map_math.tiled_size([(1000, 0.5)]), 1024)
        self.assertEqual(map_math.tiled_size([]), 0)


class UdimTests(unittest.TestCase):
    # Tiles 1001, 1002 and 1011 make two columns and two rows.
    def test_grid(self):
        columns, rows, places = map_math.udim_grid([1002, 1001, 1011])
        self.assertEqual((columns, rows), (2, 2))
        self.assertEqual(places, {1001: (0, 0), 1002: (1, 0), 1011: (0, 1)})

    # Each tile lands in its place of the picture, row 0 at the bottom, full size.
    def test_layout(self):
        tiles = {1001: np.full((2, 3, 1), 1, dtype=np.uint16), 1002: np.full((2, 3, 1), 2, dtype=np.uint16),
                 1011: np.full((2, 3, 1), 3, dtype=np.uint16)}
        picture = map_math.layout_tiles(tiles)
        self.assertEqual(picture.shape, (4, 6, 1))
        self.assertEqual(picture.dtype, np.uint16)
        self.assertEqual(int(picture[3, 0, 0]), 1)
        self.assertEqual(int(picture[3, 5, 0]), 2)
        self.assertEqual(int(picture[0, 0, 0]), 3)
        self.assertEqual(int(picture[0, 5, 0]), 0)
        self.assertIsNone(map_math.layout_tiles({1001: np.zeros((2, 2, 1)), 1002: np.zeros((3, 2, 1))}))

    # UVs move into the picture, and faces in a tile it lacks are found.
    def test_uvs(self):
        columns, rows, places = map_math.udim_grid([1001, 1002])
        moved = map_math.move_udim_uvs(np.array([[0.5, 0.5], [1.5, 0.25]]), columns, rows)
        np.testing.assert_allclose(moved, [[0.25, 0.5], [0.75, 0.25]])
        tiles = map_math.face_tiles([np.array([[1.1, 0.1], [1.9, 0.9]]), np.array([[0.2, 0.2], [0.4, 0.4]])])
        self.assertTrue(map_math.tiles_held(tiles, places))
        self.assertFalse(map_math.tiles_held(map_math.face_tiles([np.array([[0.5, 1.5]])]), places))

    # Tile files come from the <UDIM> token or the last 1001.
    def test_tile_path(self):
        self.assertEqual(map_math.udim_tile_path("C:/a/Wood_<UDIM>.png", 1002), "C:/a/Wood_1002.png")
        self.assertEqual(map_math.udim_tile_path("C:/1001/Wood.1001.png", 1011), "C:/1001/Wood.1011.png")

    # Names say their tile; the first tile ranks above the others.
    def test_names(self):
        self.assertEqual(names.udim_of("Wood_BaseColor.1002.png"), 1002)
        self.assertIsNone(names.udim_of("Wood_BaseColor_4K.png"))
        self.assertEqual(names.classify("Wood_BaseColor.1002.png")[0], "base_color")
        self.assertEqual(names.udim_rank("Wood_BaseColor.1001.png"), 1)
        self.assertEqual(names.udim_rank("Wood_BaseColor.png"), 1)
        self.assertEqual(names.udim_rank("Wood_BaseColor.1002.png"), 0)


class FabTests(unittest.TestCase):
    # LOD numbers are read from map and model names, and the LOD0 map ranks first for a LOD0 mesh.
    def test_lod(self):
        self.assertEqual(fab_names.lod_of("Rock_Normal_LOD5.png"), 5)
        self.assertEqual(fab_names.lod_of("Chair_LOD_2.fbx"), 2)
        self.assertIsNone(fab_names.lod_of("Rock_Normal.png"))
        self.assertGreater(fab_materials.lod_rank("Rock_Normal_LOD0.png"), fab_materials.lod_rank("Rock_Normal_LOD5.png"))
        self.assertEqual(fab_materials.lod_rank("Rock_Normal.png"), 0)
        self.assertGreater(fab_materials.lod_rank("Rock_Normal_LOD2.png", 2), fab_materials.lod_rank("Rock_Normal.png", 2))

    # A Megascans JSON height is read in metres from its meta list.
    def test_megascans_height(self):
        self.assertEqual(fab_source.find_height({"meta": [{"key": "height", "value": "2 cm"}]}), 0.02)
        self.assertEqual(fab_source.find_height({"meta": [{"key": "height", "value": "0.05 m"}]}), 0.05)
        self.assertIsNone(fab_source.find_height({"meta": [{"key": "scanArea", "value": "2x2 m"}]}))
        self.assertIsNone(fab_source.parse_length("none"))

    # material.json's displacement mode and IOR reach the numbers of the maps they go with.
    def test_surface_node(self):
        node = fab_materials.surface_node("height", "x_height.png", {"displacement": "displacement", "height_scale": 0.1})
        self.assertEqual(node, {"height_scale": 0.1, "height_midlevel": 0.5, "displacement": "displacement"})
        self.assertEqual(fab_materials.surface_node("specular", "x_spec.png", {"ior": 1.6}), {"ior": 1.6})
        self.assertIsNone(fab_materials.surface_node("specular", "x_spec.png"))
        self.assertEqual(fab_materials.packed_node("occlusion", 0, "x_ORDp.png"), 0)
        packed = fab_materials.packed_node("height", 2, "x_ORDp.png")
        self.assertEqual(packed["index"], 2)
        self.assertEqual(packed["height_scale"], fab_materials.DEFAULT_HEIGHT_SCALE)


class NormalConventionTests(unittest.TestCase):
    # Returns a bumpy height plane and the OpenGL normal map of it, top row first.
    @staticmethod
    def surface(size=64):
        rows, columns = np.mgrid[0:size, 0:size] / float(size)
        height = 0.5 + 0.25 * np.sin(rows * 12.0) * np.cos(columns * 9.0) + 0.1 * np.sin(columns * 31.0 + rows * 5.0)
        down, across = np.gradient(height)
        strength = 8.0
        x, y, z = -across * strength, down * strength, np.ones_like(height)
        length = np.sqrt(x * x + y * y + z * z)
        normal = np.stack([x / length, y / length, z / length], axis=2) * 0.5 + 0.5
        return height, normal

    # A normal map made from the height reads as OpenGL, and as DirectX once its green is flipped.
    def test_told_from_the_height(self):
        height, normal = self.surface()
        self.assertEqual(map_math.normal_convention(normal, height), "opengl")
        flipped = normal.copy()
        flipped[:, :, 1] = 1.0 - flipped[:, :, 1]
        self.assertEqual(map_math.normal_convention(flipped, height), "directx")

    # A flat map, a height of another surface and planes of other sizes decide nothing.
    def test_nothing_to_tell(self):
        height, normal = self.surface()
        flat = np.zeros_like(normal) + (0.5, 0.5, 1.0)
        self.assertIsNone(map_math.normal_convention(flat, height))
        self.assertIsNone(map_math.normal_convention(normal, np.full_like(height, 0.5)))
        other = np.random.default_rng(7).random(height.shape)
        self.assertIsNone(map_math.normal_convention(normal, other))
        self.assertIsNone(map_math.normal_convention(normal, height[:32, :32]))


if __name__ == "__main__":
    unittest.main()
