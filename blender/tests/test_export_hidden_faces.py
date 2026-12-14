import copy
import os
import unittest

import bpy

import budget_helpers as scenes
from export_helpers import ExportTest


class HiddenFaceTests(ExportTest):
    # Saves the scene as a building.blend of its own and returns the export job params for it, with hidden face
    # removal on unless the shaping is changed.
    def scene_params(self, shaping=None, **kwargs):
        path = self.path("scene", "building.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=True, **kwargs)
        params["materials"] = []
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), **(shaping or {}))
        params["limits"]["hidden_face_gap"] = 0.02
        return params

    # Runs the export on the scene and returns the output.
    def run_scene(self, shaping=None, **kwargs):
        result = self.export(params=self.scene_params(shaping, **kwargs))
        self.assertTrue(result["ok"], result["error"])
        return result["output"]

    # Returns the number of faces of an object after the export.
    def faces(self, name):
        return len(bpy.data.objects[name].data.polygons)

    # The step runs between prepare and part_slots and the output says how many faces went.
    def test_step_and_output(self):
        scenes.empty_scene()
        scenes.add_box("Wall_A", (0, 0, 0), (2, 0.2, 3), "walls")
        output = self.run_scene()
        steps = [s["step"] for s in output["steps"]]
        self.assertLess(steps.index("prepare"), steps.index("hidden_faces"))
        self.assertLess(steps.index("hidden_faces"), steps.index("part_slots"))
        self.assertEqual(output["hidden_faces_removed"], 0)

    # Two walls meet with one end inside the other: that end face goes, nothing else of either wall.
    def test_wall_end_inside_wall(self):
        scenes.empty_scene()
        scenes.add_box("Wall_A", (0.0, -0.1, 0.0), (2.0, 0.1, 3.0), "walls")
        scenes.add_box("Wall_B", (1.9, -2.0, 0.0), (2.1, 2.0, 3.0), "walls")
        output = self.run_scene()
        self.assertEqual(output["hidden_faces_removed"], 1)
        self.assertEqual(self.faces("Wall_A"), 5)
        self.assertEqual(self.faces("Wall_B"), 6)

    # The underside of a floor on a larger slab goes and the slab's top stays whole.
    def test_floor_on_slab(self):
        scenes.empty_scene()
        scenes.add_box("Slab", (-1, -1, -0.2), (5, 5, 0.0), "slab")
        scenes.add_box("Floor", (0, 0, 0.0), (4, 4, 0.02), "floor")
        output = self.run_scene()
        self.assertEqual(output["hidden_faces_removed"], 1)
        self.assertEqual(self.faces("Floor"), 5)
        self.assertEqual(self.faces("Slab"), 6)

    # The top of a wall under the next floor's slab stays, so the walls stay closed along the floor line (issue 287).
    def test_wall_under_slab(self):
        scenes.empty_scene()
        scenes.add_box("Wall", (0, 0, 0), (4, 0.2, 3.0), "walls")
        scenes.add_box("Upper_Slab", (-0.5, -0.5, 3.0), (4.5, 4.5, 3.2), "slab")
        output = self.run_scene()
        self.assertEqual(output["hidden_faces_removed"], 0)
        self.assertEqual(self.faces("Wall"), 6)
        self.assertEqual(self.faces("Upper_Slab"), 6)

    # The reveal faces of a window opening stay, and so do both faces of the wall.
    def test_reveal_stays(self):
        scenes.empty_scene()
        vertices, faces = scenes.wall_with_opening()
        scenes.add_polygons("Wall", vertices, faces, "walls")
        output = self.run_scene()
        self.assertEqual(output["hidden_faces_removed"], 0)
        self.assertEqual(self.faces("Wall"), len(faces))

    # Glass and other parts are never hidden and never hide a building face. An item on the slab loses only its
    # underside.
    def test_other_kinds_stay(self):
        scenes.empty_scene()
        scenes.add_box("Slab", (-1, -1, -0.2), (5, 5, 0.0), "slab")
        scenes.add_box("Pane", (0, 0, 0.0), (4, 4, 0.02), "window")
        scenes.add_box("Table", (0, 0, 0.0), (4, 4, 0.02), "item", asset="table")
        output = self.run_scene()
        self.assertEqual(output["hidden_faces_removed"], 1)
        self.assertEqual(output["hidden_triangles_removed"], 2)
        self.assertEqual(self.faces("Pane"), 6)
        self.assertEqual(self.faces("Table"), 5)
        self.assertEqual(self.faces("Slab"), 6)

    # The underside of an item on a floor goes; one hovering a centimetre above, one half over the edge and an open
    # model keep every face.
    def test_item_undersides(self):
        scenes.empty_scene()
        scenes.add_box("Slab", (-1, -1, -0.2), (3, 3, 0.0), "slab")
        scenes.add_box("Stand", (0, 0, 0.0), (1, 1, 1), "item", asset="a")
        scenes.add_box("Hover", (1.2, 0, 0.01), (2.2, 1, 1.01), "item", asset="b")
        scenes.add_box("Edge", (2.5, 0, 0.0), (3.5, 1, 1), "item", asset="c")
        vertices = [(0, 2, 0), (1, 2, 0), (1, 3, 0), (0, 3, 0)]
        scenes.add_polygons("Rug", vertices, [[0, 3, 2, 1]], "item", asset="d")
        output = self.run_scene()
        self.assertEqual(output["hidden_faces_removed"], 1)
        self.assertEqual(self.faces("Stand"), 5)
        self.assertEqual(self.faces("Hover"), 6)
        self.assertEqual(self.faces("Edge"), 6)
        self.assertEqual(self.faces("Rug"), 1)

    # The back of a picture on a wall goes when it stands on solid wall, and stays over a window opening.
    def test_item_back_on_wall(self):
        scenes.empty_scene()
        vertices, faces = scenes.wall_with_opening()
        scenes.add_polygons("Wall", vertices, faces, "walls")
        scenes.add_box("Solid", (0.2, -0.15, 1.0), (1.0, -0.1, 2.0), "item", asset="a")
        scenes.add_box("Over", (1.2, -0.15, 1.2), (1.8, -0.1, 1.8), "item", asset="b")
        output = self.run_scene()
        self.assertEqual(self.faces("Solid"), 5)
        self.assertEqual(self.faces("Over"), 6)
        self.assertEqual(output["hidden_faces_removed"], 1)

    # The switch off keeps the faces of items too.
    def test_items_kept_when_off(self):
        scenes.empty_scene()
        scenes.add_box("Slab", (-1, -1, -0.2), (3, 3, 0.0), "slab")
        scenes.add_box("Stand", (0, 0, 0.0), (1, 1, 1), "item", asset="a")
        output = self.run_scene({"remove_hidden_faces": False})
        self.assertEqual(output["hidden_faces_removed"], 0)
        self.assertEqual(output["hidden_triangles_removed"], 0)
        self.assertEqual(self.faces("Stand"), 6)

    # A stair made from a catalog asset keeps every face where a plain stair under the same slab loses one.
    def test_asset_stair_keeps_faces(self):
        for asset in (None, "straight_stair"):
            scenes.empty_scene()
            scenes.add_box("Slab", (-1, -1, -0.2), (5, 5, 0.0), "slab")
            scenes.add_box("Stair", (0, 0, 0.0), (4, 4, 0.5), "stair", asset=asset)
            output = self.run_scene()
            if asset:
                self.assertEqual(output["hidden_faces_removed"], 0)
                self.assertEqual(self.faces("Stair"), 6)
            else:
                self.assertGreater(output["hidden_faces_removed"], 0)
                self.assertLess(self.faces("Stair"), 6)

    # A face whose material the job lists as translucent is neither hidden nor hiding.
    def test_translucent_slot(self):
        scenes.empty_scene()
        glass = bpy.data.materials.new("Glass_o1")
        scenes.add_box("Slab", (-1, -1, -0.2), (5, 5, 0.0), "slab")
        scenes.add_box("Floor", (0, 0, 0.0), (4, 4, 0.02), "floor", material=glass)
        output = self.run_scene({"translucent_slots": ["Glass_o1"]})
        self.assertEqual(output["hidden_faces_removed"], 0)
        self.assertEqual(self.faces("Floor"), 6)

    # A material in the plain opaque mode does not stop the removal, a blended one does. Blender reports the old
    # blend_method of every opaque material as hashed, so only surface_render_method may decide.
    def test_material_modes(self):
        for mode, removed in (("DITHERED", 1), ("BLENDED", 0)):
            scenes.empty_scene()
            material = bpy.data.materials.new("Look_" + mode)
            material.surface_render_method = mode
            scenes.add_box("Slab", (-1, -1, -0.2), (5, 5, 0.0), "slab")
            scenes.add_box("Floor", (0, 0, 0.0), (4, 4, 0.02), "floor", material=material)
            output = self.run_scene()
            self.assertEqual(output["hidden_faces_removed"], removed, mode)

    # With the shaping switch off, or no shaping in the job, nothing is removed.
    def test_off(self):
        scenes.empty_scene()
        scenes.add_box("Slab", (-1, -1, -0.2), (5, 5, 0.0), "slab")
        scenes.add_box("Floor", (0, 0, 0.0), (4, 4, 0.02), "floor")
        params = self.scene_params({"remove_hidden_faces": False})
        output = self.export(params=params)["output"]
        self.assertEqual(output["hidden_faces_removed"], 0)
        self.assertEqual(self.faces("Floor"), 6)
        del params["shaping"]
        output = self.export(params=params)["output"]
        self.assertEqual(output["hidden_faces_removed"], 0)

    # Both profiles remove the same faces, and a check only job removes them too, so its counts match.
    def test_profiles_and_check_only(self):
        scenes.empty_scene()
        scenes.add_box("Slab", (-1, -1, -0.2), (5, 5, 0.0), "slab")
        scenes.add_box("Floor", (0, 0, 0.0), (4, 4, 0.02), "floor")
        path = self.scene_params()
        for profile in ("plain", "unreal"):
            params = copy.deepcopy(path)
            params["profile"] = profile
            output = self.export(params=params)["output"]
            self.assertEqual(output["hidden_faces_removed"], 1, profile)
        params = copy.deepcopy(path)
        params["write"] = False
        self.assertEqual(self.export(params=params)["output"]["hidden_faces_removed"], 1)


if __name__ == "__main__":
    unittest.main()
