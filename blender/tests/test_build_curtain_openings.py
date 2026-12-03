import copy
import unittest

import bpy

from build_helpers import BuildTest, load_params
from plynth import meshes

SQUARE_VOLUME = (4.2 * 4.2 - 3.8 * 3.8) * 3.0


# Returns the door fixture with its opening marked as standing in a curtain wall's grid, with the bevel off.
def uncut_door():
    params = copy.deepcopy(load_params("door"))
    params["settings"] = dict(params["settings"], bevel_width=0.0)
    params["floors"][0]["openings"][0]["uncut"] = True
    return params


class CurtainOpeningTests(BuildTest):
    # An opening in a curtain wall's grid cuts nothing from the walls, yet gets its fill and its threshold.
    def test_uncut_opening_keeps_walls_whole(self):
        result = self.build(uncut_door())
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        codes = [problem["code"] for problem in result["output"]["problems"]]
        self.assertNotIn("cut_failed", codes)
        self.assertEqual(result["output"]["counts"].get("openings_cut", 0), 0)
        self.assertEqual(result["output"]["counts"]["fills"], 1)
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        walls = bpy.data.objects["f1_Walls"]
        self.assertAlmostEqual(meshes.volume(walls), SQUARE_VOLUME, delta=SQUARE_VOLUME * 0.001)
        self.assertIsNotNone(bpy.data.objects.get("f1_Thresholds"))

    # The same opening without the mark is cut as before.
    def test_marked_false_is_cut(self):
        params = uncut_door()
        del params["floors"][0]["openings"][0]["uncut"]
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(result["output"]["counts"]["openings_cut"], 1)


if __name__ == "__main__":
    unittest.main()
