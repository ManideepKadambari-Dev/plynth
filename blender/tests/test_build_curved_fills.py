import copy
import math

import bpy

from build_helpers import BuildTest, load_params


# Returns the door of o6 on the curved wall w3 of the core fixture as world points, with its hinge point.
def door_points(test, folder):
    bpy.ops.wm.open_mainfile(filepath=test.path(folder, "building.blend"))
    door = bpy.data.objects["f1_o6_Door"]
    points = [door.matrix_world @ v.co for v in door.data.vertices]
    return points, list(door["plynth_hinge"])


class CurvedFillTests(BuildTest):
    # The door on the curved wall is bent along the wall's circle: it keeps the depth it has on a flat wall,
    # where an unbent door would stand out of the wall at its jambs, and gets the cuts the wall's hole has.
    def test_door_follows_the_curve(self):
        params = copy.deepcopy(load_params("from_core"))
        params["settings"]["bevel_width"] = 0.0
        opening = next(o for o in params["floors"][0]["openings"] if o["id"] == "o6")
        self.assertIn("curve", opening)
        ox, oy = opening["curve"]["centre"]
        radius = opening["curve"]["radius"]
        cx, cy = opening["centre"]
        tx, ty = opening["tangent"]
        rx, ry = opening["right"]

        bent = self.build(params)
        self.assertTrue(bent["ok"], bent.get("error"))
        self.assertEqual(bent["output"]["problems"], [])
        bent_points, hinge = door_points(self, "build")

        flat_params = copy.deepcopy(params)
        del next(o for o in flat_params["floors"][0]["openings"] if o["id"] == "o6")["curve"]
        flat = self.build(flat_params, output_folder=self.path("flat"))
        self.assertTrue(flat["ok"], flat.get("error"))
        flat_points, _ = door_points(self, "flat")

        across = [(p.x - cx) * rx + (p.y - cy) * ry for p in flat_points]
        out = [math.hypot(p.x - ox, p.y - oy) for p in bent_points]
        self.assertAlmostEqual(max(out) - min(out), max(across) - min(across), delta=1e-4)
        at = math.hypot(cx - ox, cy - oy)
        outward = 1.0 if rx * (cx - ox) + ry * (cy - oy) > 0.0 else -1.0
        stand_out = max(abs(math.hypot(p.x - ox, p.y - oy) - (at + outward * w)) for p, w in zip(flat_points, across))
        self.assertGreater(stand_out, 0.01)

        self.assertGreater(len(bent_points), len(flat_points))
        half = opening["width"] / 2.0
        middle = math.atan2(cy - oy, cx - ox)
        for p in bent_points:
            along = abs(math.remainder(math.atan2(p.y - oy, p.x - ox) - middle, 2.0 * math.pi)) * radius
            self.assertLessEqual(along, half + 0.05)
        self.assertAlmostEqual(math.hypot(hinge[0] - ox, hinge[1] - oy), radius, delta=1e-5)
        along_flat = [(p.x - cx) * tx + (p.y - cy) * ty for p in flat_points]
        self.assertLessEqual(max(along_flat), half + 0.05)
