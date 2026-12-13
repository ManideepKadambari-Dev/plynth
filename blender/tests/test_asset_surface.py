"""Turning an asset upright and baking materials over the model's own surface. Every source is made by
fixtures/surface_fixtures.py."""
import os
import sys
import unittest

import bpy
import numpy as np

from cleanup_helpers import CleanupTest
from plynth.materials import read_pixels

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures"))
import surface_fixtures as fixtures  # noqa: E402

BAKE_SIZE = 256


class SurfaceTest(CleanupTest):
    # Makes one fixture and cleans it into an output folder of its own. Returns the result, which must be ok.
    def clean(self, kind, **overrides):
        source = self.path("in", kind, "model.blend")
        fixtures.KINDS[kind](source)
        overrides.setdefault("bake_size", BAKE_SIZE)
        result = self.cleanup(source, "blend", output_folder=self.path("item_" + kind), **overrides)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result

    # Returns the material_maps entry of a material by name.
    def entry(self, result, name):
        return next(e for e in result["output"]["material_maps"] if e["name"] == name)

    # Returns the size of a result as (width, depth, height).
    def size(self, result):
        size = result["output"]["size"]
        return size["width"], size["depth"], size["height"]

    # Returns a map of an output folder as floats, top row first.
    def pixels(self, kind, entry):
        return read_pixels(self.path("item_" + kind, *entry["file"].split("/")))


class UprightTests(SurfaceTest):
    # The chair made with Y up lies on its back until it is turned a quarter about X.
    def test_turn_about_x_stands_it_up(self):
        lying = self.clean("lying_chair", rotate_x=0)
        np.testing.assert_allclose(self.size(lying), (0.5, 1.1, 0.4), atol=1e-3)
        upright = self.clean("lying_chair", rotate_x=90)
        np.testing.assert_allclose(self.size(upright), (0.5, 0.4, fixtures.CHAIR_HEIGHT), atol=1e-3)

    # The turns are made about X first, then Y, then Z, before the pivot: the bottom is at the floor.
    def test_turn_order_and_pivot(self):
        result = self.clean("lying_chair", rotate_x=90, rotate_y=90)
        np.testing.assert_allclose(self.size(result), (1.1, 0.4, 0.5), atol=1e-3)
        bpy.ops.wm.open_mainfile(filepath=self.path("item_lying_chair", "asset.blend"))
        low = min(v.co.z for obj in bpy.data.objects if obj.type == "MESH" for v in obj.data.vertices)
        self.assertAlmostEqual(low, 0.0, places=4)
        result = self.clean("lying_chair", rotate_x=90, rotate_z=90)
        np.testing.assert_allclose(self.size(result), (0.4, 0.5, fixtures.CHAIR_HEIGHT), atol=1e-3)

    # A turn that is not a quarter is a bad job.
    def test_bad_turn(self):
        source = self.path("in", "lying_chair", "model.blend")
        fixtures.make_lying_chair(source)
        for key in ("rotate_x", "rotate_y"):
            result = self.cleanup(source, "blend", output_folder=self.path("item_bad"), **{key: 45})
            self.assertFalse(result["ok"])
            self.assertEqual(result["error"]["code"], "bad_job")

    # The result lists every mesh object as a part with its materials and triangles.
    def test_parts(self):
        result = self.clean("lying_chair")
        parts = result["output"]["parts"]
        self.assertEqual([p["name"] for p in parts], ["chair_01", "chair_02"])
        self.assertTrue(all(p["materials"] == ["Paint"] for p in parts))
        self.assertTrue(all(p["triangles"] == 12 for p in parts))


class SurfaceBakeTests(SurfaceTest):
    # Returns the UV layer names of the first mesh of the cleaned asset.
    def uv_names(self, kind):
        bpy.ops.wm.open_mainfile(filepath=self.path("item_" + kind, "asset.blend"))
        mesh = next(obj for obj in bpy.data.objects if obj.type == "MESH").data
        return [layer.name for layer in mesh.uv_layers]

    # A brick on generated coordinates is baked over the cube's surface, in a UV map of its own, which is the
    # cube's first, so the material names no UV map. The bake keeps the pattern only down to BAKE_SIZE texels, so
    # the look check warns about the softer mortar lines, and there is no material_approximated warning.
    def test_brick_cube(self):
        result = self.clean("brick_cube", surface_bake=True)
        self.assertEqual(self.codes(result), ["look_changed"])
        entry = self.entry(result, "Brick")
        self.assertNotIn("uv_map", entry)
        self.assertEqual(self.uv_names("brick_cube"), ["PlynthBake"])
        for channel in ("base_color", "roughness"):
            self.assertEqual(entry["maps"][channel]["from"], "baked")
            pixels = self.pixels("brick_cube", entry["maps"][channel])
            self.assertEqual(pixels.shape[:2], (BAKE_SIZE, BAKE_SIZE))
            self.assertGreater(float(pixels[:, :, 0].std()), 0.05, channel + " is flat")

    # The same brick with surface_bake off keeps the old bake over the UV square, with its warning.
    def test_surface_bake_off(self):
        result = self.clean("brick_cube", surface_bake=False)
        self.assertEqual(self.codes(result), ["look_changed", "material_approximated"])
        self.assertNotIn("uv_map", self.entry(result, "Brick"))
        self.assertEqual(self.uv_names("brick_cube"), [])

    # A job that does not mention surface_bake behaves as before.
    def test_surface_bake_left_out(self):
        result = self.clean("brick_cube")
        self.assertEqual(self.codes(result), ["look_changed", "material_approximated"])

    # The curved bench with the brick on object coordinates: the islands lie inside the unit square, the maps are
    # filled out past them, and the layout of the bake is moved into the first UV map, which every engine reads, so
    # the material names no UV map.
    def test_brick_bench(self):
        result = self.clean("brick_bench", surface_bake=True)
        self.assertEqual(self.codes(result), ["look_changed"])
        entry = self.entry(result, "BenchBrick")
        self.assertNotIn("uv_map", entry)
        pixels = self.pixels("brick_bench", entry["maps"]["base_color"])
        dark = (pixels[:, :, :3].max(axis=2) < 0.02).mean()
        self.assertLess(float(dark), 0.02, "the map is not filled out past its islands")
        bpy.ops.wm.open_mainfile(filepath=self.path("item_brick_bench", "asset.blend"))
        mesh = next(obj for obj in bpy.data.objects if obj.type == "MESH").data
        uv = np.zeros(len(mesh.loops) * 2, dtype=np.float32)
        mesh.uv_layers["PlynthBake"].data.foreach_get("uv", uv)
        self.assertGreaterEqual(float(uv.min()), -1e-3)
        self.assertLessEqual(float(uv.max()), 1.0 + 1e-3)
        first = np.zeros(len(mesh.loops) * 2, dtype=np.float32)
        mesh.uv_layers[0].data.foreach_get("uv", first)
        self.assertTrue(np.array_equal(first, uv), "the first UV map does not hold the layout of the bake")
        material = bpy.data.materials["BenchBrick"]
        names = {n.uv_map for n in material.node_tree.nodes if n.bl_idname == "ShaderNodeUVMap"}
        self.assertEqual(names, set())

    # A colour that mixes by a Fresnel depends on the view, so it keeps the warning and is not unwrapped.
    def test_fresnel_keeps_warning(self):
        result = self.clean("fresnel_cube", surface_bake=True)
        self.assertEqual(self.codes(result), ["look_changed", "material_approximated"])
        self.assertNotIn("uv_map", self.entry(result, "Glow"))
        self.assertNotIn("PlynthBake", self.uv_names("fresnel_cube"))


if __name__ == "__main__":
    unittest.main()
