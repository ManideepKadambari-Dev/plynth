import unittest

import bpy

from build_helpers import BuildTest
from schema_check import load_schema, validate
from split_level_helpers import HIGH, LOW, STUDY_CEILING, split_level_params
from plynth import scene


class SplitLevelBuildTests(BuildTest):
    # Builds the sunken living room and raised study once for every check.
    def setUp(self):
        super().setUp()
        self.params = split_level_params()
        self.result = self.build(self.params)
        self.assertTrue(self.result["ok"], self.result.get("error"))

    # The job matches the schema, including the wall bottom and the sill above the plan's.
    def test_job_valid(self):
        job = {"format": "plynth-blender-job", "version": 1, "task": "build", "job_id": "x", "result_file": "r.json",
               "params": self.params}
        self.assertEqual(validate(job, load_schema("blender-job")), [])

    # The walls go down to the sunken floor.
    def test_walls_reach_the_lowest_floor(self):
        walls = bpy.data.objects["f1_Walls"]
        low, high = scene.world_bounds([walls])
        self.assertAlmostEqual(low[2], LOW, delta=0.01)
        self.assertAlmostEqual(high[2], 3.0, delta=0.01)

    # Each room's floor and ceiling are at the room's own height.
    def test_floors_and_ceilings(self):
        for rid, floor_z, ceiling_z in (("ra", LOW, 3.0), ("rb", HIGH, HIGH + 2.5)):
            for kind, z in (("Floor", floor_z), ("Ceiling", ceiling_z)):
                obj = bpy.data.objects["f1_%s_%s" % (rid, kind)]
                low, high = scene.world_bounds([obj])
                self.assertAlmostEqual(low[2], z, delta=0.01)
                self.assertAlmostEqual(high[2], z, delta=0.01)

    # The steps stand on the sunken floor and top out under the door's level.
    def test_steps(self):
        steps = bpy.data.objects["f1_o1_Steps"]
        low, high = scene.world_bounds([steps])
        self.assertAlmostEqual(low[2], LOW, delta=0.01)
        self.assertLess(high[2], HIGH)
        self.assertGreater(high[2], LOW + 0.3)
        self.assertLess(high[0], 4.0)

    # The doorway's floor plate is at the door's level.
    def test_threshold_level(self):
        obj = bpy.data.objects["f1_Thresholds"]
        low, high = scene.world_bounds([obj])
        self.assertAlmostEqual(low[2], HIGH, delta=0.01)
        self.assertAlmostEqual(high[2], HIGH, delta=0.01)


if __name__ == "__main__":
    unittest.main()
