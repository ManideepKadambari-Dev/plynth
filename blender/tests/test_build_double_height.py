import unittest

import bpy

from build_helpers import BuildTest
from double_height_helpers import REACH, RAIL_HEIGHT, STOREY, UPPER, double_height_params
from schema_check import load_schema, validate
from plynth import scene


class DoubleHeightBuildTests(BuildTest):
    # Builds the double height living room under the loft once for every check.
    def setUp(self):
        super().setUp()
        self.params = double_height_params()
        self.result = self.build(self.params)
        self.assertTrue(self.result["ok"], self.result.get("error"))

    # The job matches the schema, including the rail part.
    def test_job_valid(self):
        job = {"format": "plynth-blender-job", "version": 1, "task": "build", "job_id": "x", "result_file": "r.json",
               "params": self.params}
        self.assertEqual(validate(job, load_schema("blender-job")), [])

    # The living room's ceiling is at the real ceiling, two storeys up, and the kitchen's at the storey.
    def test_ceilings(self):
        for rid, z in (("r1", REACH), ("r2", STOREY)):
            obj = bpy.data.objects["f1_%s_Ceiling" % rid]
            low, high = scene.world_bounds([obj])
            self.assertAlmostEqual(low[2], z, delta=0.01)
            self.assertAlmostEqual(high[2], z, delta=0.01)

    # The loft floor does not cover the living room: it starts at the opening's edge.
    def test_loft_floor_is_cut(self):
        obj = bpy.data.objects["f2_r3_Floor"]
        low, high = scene.world_bounds([obj])
        self.assertAlmostEqual(low[0], 4.9, delta=0.01)
        self.assertAlmostEqual(low[2], UPPER, delta=0.01)

    # The slab between the floors has the opening: nothing of it lies over the middle of the living room.
    def test_slab_is_cut(self):
        obj = bpy.data.objects["f1_Slab"]
        # The bevel rounds the upright corners with narrow strips, so only the wide side faces are counted; the covers
        # on the walls lie flat.
        self.assertEqual(len([p for p in obj.data.polygons if p.area > 0.05 and abs(p.normal.z) < 1e-3]), 8)
        for face in obj.data.polygons:
            centre = face.center
            if 0.5 < centre.x < 4.5 and -5.5 < centre.y < -0.5:
                self.fail("a slab face over the opening at %s" % (tuple(centre),))

    # The gallery rail stands on the loft floor at the edge of the opening, a metre high.
    def test_gallery_rail(self):
        obj = bpy.data.objects["f2_dh_r1_VoidRailing"]
        low, high = scene.world_bounds([obj])
        self.assertAlmostEqual(low[2], UPPER, delta=0.02)
        self.assertAlmostEqual(high[2], UPPER + RAIL_HEIGHT, delta=0.02)
        self.assertAlmostEqual(low[0], 4.9, delta=0.1)
        self.assertAlmostEqual(high[0], 5.0, delta=0.1)

    # The walls of both floors are built: the ground walls reach the storey and the loft walls the top.
    def test_walls(self):
        low, high = scene.world_bounds([bpy.data.objects["f1_Walls"]])
        self.assertAlmostEqual(high[2], STOREY, delta=0.01)
        low, high = scene.world_bounds([bpy.data.objects["f2_Walls"]])
        self.assertAlmostEqual(low[2], UPPER, delta=0.01)
        self.assertAlmostEqual(high[2], UPPER + STOREY, delta=0.01)


if __name__ == "__main__":
    unittest.main()
