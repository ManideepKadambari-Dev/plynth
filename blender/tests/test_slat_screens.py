import copy
import unittest

import bpy

from build_helpers import BuildTest, load_params
from plynth import meshes
from schema_check import load_schema, validate

SCREEN = "f1_sl1_SlatScreen"
SLOTS = [{"name": "Deck", "material": None, "surface": "Deck"}]
COUNT = 5
WIDTH = 0.06
DEPTH = 0.04
HEIGHT = 2.5


# Returns the outline of one slat standing outside the room's wall, anticlockwise, starting at x.
def slat_outline(x):
    y = -1.0
    return [[x, y], [x + WIDTH, y], [x + WIDTH, y + DEPTH], [x, y + DEPTH]]


# Returns the part of a screen of vertical slats 0.1 m apart with one collision box over all of them.
def screen_part():
    prisms = [{"outline": slat_outline(1.0 + 0.1 * i), "holes": [], "bottom": 0.0, "top": HEIGHT, "slot": "Deck",
               "side_slot": None} for i in range(COUNT)]
    span = [[1.0, -1.0], [1.0 + 0.1 * (COUNT - 1) + WIDTH, -1.0], [1.0 + 0.1 * (COUNT - 1) + WIDTH, -1.0 + DEPTH],
            [1.0, -1.0 + DEPTH]]
    return {"object": SCREEN, "plynth_kind": "slat_screen", "plynth_id": "sl1", "bevel": False, "uv": "grain",
            "prisms": prisms, "faces": [], "sweeps": [],
            "collision": [{"outline": span, "bottom": 0.0, "top": HEIGHT}], "hulls": []}


# Returns the square room job with the screen part.
def screen_params():
    params = copy.deepcopy(load_params("square_room"))
    params["slots"] = params["slots"] + copy.deepcopy(SLOTS)
    params["floors"][0]["parts"] = [screen_part()]
    return params


class SlatScreenTests(BuildTest):
    # Builds the job with the screen once for the checks.
    def setUp(self):
        super().setUp()
        self.params = screen_params()
        self.result = self.build(self.params, preview_folder="preview")
        self.assertTrue(self.result["ok"], self.result.get("error"))

    # The part matches the parts schema and the build reports no problem.
    def test_job_and_result(self):
        job = {"parts": self.params["floors"][0]["parts"]}
        self.assertEqual(validate(job, load_schema("blender-job-parts")), [])
        self.assert_result_valid(self.result)
        self.assertEqual(self.result["output"]["problems"], [])

    # The screen is one object in its floor's collection holding every slat as a closed box.
    def test_one_object_of_boxes(self):
        screen = bpy.data.objects[SCREEN]
        self.assertEqual((screen["plynth_kind"], screen["plynth_id"]), ("slat_screen", "sl1"))
        self.assertEqual([c.name for c in screen.users_collection], ["f1"])
        self.assertEqual([m.name for m in screen.data.materials], ["Deck"])
        self.assertEqual(len(screen.data.vertices), 8 * COUNT)
        self.assertGreaterEqual(len(screen.data.polygons), 6 * COUNT)
        self.assertTrue(meshes.is_manifold(screen))
        self.assertAlmostEqual(meshes.volume(screen), COUNT * WIDTH * DEPTH * HEIGHT, places=5)

    # The grain UVs run along each slat: on a side face u spans the slat's height and v its width or depth.
    def test_grain_runs_along_the_slat(self):
        screen = bpy.data.objects[SCREEN]
        layer = screen.data.uv_layers["UVMap"].data
        sides = [p for p in screen.data.polygons if abs(p.normal.z) < 0.01]
        self.assertEqual(len(sides), 4 * COUNT)
        for polygon in sides:
            us = [layer[i].uv.x for i in polygon.loop_indices]
            vs = [layer[i].uv.y for i in polygon.loop_indices]
            self.assertAlmostEqual(max(us) - min(us), HEIGHT, places=4)
            self.assertIn(round(max(vs) - min(vs), 4), (WIDTH, DEPTH))

    # The collision is one closed box over the whole screen.
    def test_collision(self):
        box = bpy.data.objects[SCREEN + "_Collision_00"]
        self.assertEqual(box["plynth_collision_for"], SCREEN)
        self.assertTrue(meshes.is_manifold(box))
        self.assertAlmostEqual(meshes.volume(box), (0.1 * (COUNT - 1) + WIDTH) * DEPTH * HEIGHT, places=4)
        self.assertNotIn(SCREEN + "_Collision_01", bpy.data.objects)


if __name__ == "__main__":
    unittest.main()
