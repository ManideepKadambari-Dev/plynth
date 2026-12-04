import copy
import unittest

import bpy

from build_helpers import BuildTest, load_params
from plynth import meshes

SQUARE_VOLUME = (4.2 * 4.2 - 3.8 * 3.8) * 3.0
THICKNESS = 0.2
REACH = THICKNESS / 2 + 0.05
TOP = 3.0

# A top break on w1 (along x at y = 0) from 1.0 to 2.5, dipping to 2.0, and a hole in w3 (along x at y = -4).
TOP_BREAK = [(2.5, TOP + 0.05), (1.0, TOP + 0.05), (1.0, TOP + 0.01), (1.4, 2.3), (1.75, 2.0), (2.1, 2.4),
             (2.5, TOP + 0.01)]
HOLE = [(1.0, 1.0), (2.0, 1.0), (2.1, 1.5), (2.0, 2.0), (1.0, 2.0), (0.9, 1.5)]


# Returns the job entry of a break on a wall along x at y, from its flat ring of (x, z) points.
def wall_break(wall, y, ring, with_outline=True):
    entry = {"wall": wall, "right": [[s, y - REACH, z] for s, z in ring], "left": [[s, y + REACH, z] for s, z in ring]}
    if with_outline:
        entry["outline"] = [[s, z] for s, z in ring]
        entry["thickness"] = THICKNESS
    return entry


# Returns the area of the part of a flat ring below the wall top, for the volume a break takes.
def area_below_top(ring):
    clipped = [(s, min(z, TOP)) for s, z in ring]
    return abs(meshes.polygon_area(clipped))


class RuinBuildTests(BuildTest):
    # Builds params with the bevel off and returns the result.
    def build_plain(self, params):
        params = copy.deepcopy(params)
        params["settings"] = dict(params["settings"], bevel_width=0.0)
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result

    # Each break takes its outline's area below the wall top times the wall's thickness, and its cut faces take the
    # wall's outside slot.
    def test_breaks_cut_the_walls(self):
        for with_outline in (True, False):
            with self.subTest(with_outline=with_outline):
                params = copy.deepcopy(load_params("square_room"))
                floor = params["floors"][0]
                floor["wall_breaks"] = [wall_break("w1", 0.0, TOP_BREAK, with_outline),
                                        wall_break("w3", -4.0, HOLE, with_outline)]
                result = self.build_plain(params)
                self.assertEqual(result["output"]["problems"], [])
                self.assertEqual(result["output"]["counts"]["wall_breaks_cut"], 2)
                bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
                walls = bpy.data.objects["f1_Walls"]
                taken = (area_below_top(TOP_BREAK) + area_below_top(HOLE)) * THICKNESS
                self.assertAlmostEqual(meshes.volume(walls), SQUARE_VOLUME - taken, delta=0.01 * taken)
                names = [m.name for m in walls.data.materials]
                self.assertNotIn("", names)

    # A ruined opening is cut but gets no door or window, and a break that reaches into it still cuts.
    def test_ruined_opening_has_no_fill(self):
        params = copy.deepcopy(load_params("door"))
        floor = params["floors"][0]
        floor["openings"][0]["ruined"] = True
        around = [(1.4, 1.2), (2.6, 1.2), (2.64, 1.8), (2.6, 2.4), (1.4, 2.4), (1.36, 1.8)]
        floor["wall_breaks"] = [wall_break("w1", 0.0, around)]
        result = self.build_plain(params)
        self.assertEqual(result["output"]["problems"], [])
        counts = result["output"]["counts"]
        self.assertEqual(counts["openings_cut"], 1)
        self.assertEqual(counts["wall_breaks_cut"], 1)
        self.assertEqual(counts["fills"], 0)


if __name__ == "__main__":
    unittest.main()
