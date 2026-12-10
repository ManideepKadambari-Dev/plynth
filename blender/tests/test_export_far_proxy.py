import os
import unittest
from unittest import mock

import bpy

import export_helpers
from export_helpers import ExportTest
from plynth import scene
from plynth.exporting import far_proxy

FAR = {"file": "Square_Far.fbx", "texture": "Square_Far_BaseColor.png", "texture_size": 256, "triangles": 200,
       "distance": 150.0}


class FarProxyTests(ExportTest):
    # Returns the plain export params with the far version asked for.
    def far_params(self, profile=None, **changes):
        params = self.params(clean=True, profile=profile)
        params["far_proxy"] = dict(FAR, **changes)
        return params

    # The job with a far_proxy section matches the job schema.
    def test_job_valid(self):
        self.assert_job_valid(self.far_params())

    # A job without the section writes no far files and no far entry in the result.
    def test_not_asked(self):
        result = self.export(clean=True)
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("far_proxy", result["output"])
        self.assertNotIn("Square_Far.fbx", self.files_under(self.path("export", ".staging")))

    # The far file and its picture are written, within the triangle limit, and the building is left as it was.
    def test_far_proxy_written(self):
        result = self.export(params=self.far_params())
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        far = result["output"]["far_proxy"]
        self.assertIsNotNone(far)
        self.assertEqual(far["file"], "Square_Far.fbx")
        self.assertEqual(far["texture"], "Square_Far_BaseColor.png")
        self.assertEqual(far["texture_size"], 256)
        self.assertGreater(far["triangles"], 0)
        self.assertLessEqual(far["triangles"], FAR["triangles"])
        self.assertGreater(far["source_triangles"], 0)
        self.assertEqual(far["distance"], 150.0)
        files = self.files_under(self.path("export", ".staging"))
        self.assertIn("Square_Far.fbx", files)
        self.assertIn("Textures/Square_Far_BaseColor.png", files)
        self.assertEqual([c["id"] for c in result["output"]["checks"] if c["status"] == "fail"], [])
        self.assertNotIn("far_proxy", [c["id"] for c in result["output"]["checks"]])
        # No object of the far version is left in the scene, and the group files hold what they held.
        after = sorted(o.name for o in scene.scene_objects())
        self.assertEqual([n for n in after if "far" in n.lower()], [])
        names = export_helpers.read_names(self.path("export", ".staging", "Square_Far.fbx"))
        self.assertEqual(names, ["Square_Far"])

    # The unreal profile names the far mesh with the engine prefix.
    def test_far_proxy_unreal(self):
        result = self.export(params=self.far_params(profile="unreal"))
        self.assertTrue(result["ok"], result["error"])
        self.assertIsNotNone(result["output"]["far_proxy"])
        names = export_helpers.read_names(self.path("export", ".staging", "Square_Far.fbx"))
        self.assertEqual(names, ["SM_Square_Far"])

    # A job that only checks writes no far version.
    def test_check_only(self):
        params = self.far_params()
        params["write"] = False
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assertIsNone(result["output"]["far_proxy"])
        self.assertNotIn("Square_Far.fbx", self.files_under(self.path("export", ".staging")))

    # A fault while making the far version leaves it out with a warning and the export still passes.
    def test_fault_is_a_warning(self):
        with mock.patch.object(far_proxy, "bake", side_effect=RuntimeError("no Cycles")):
            result = self.export(params=self.far_params())
        self.assertTrue(result["ok"], result["error"])
        output = result["output"]
        self.assertTrue(output["written"])
        self.assertIsNone(output["far_proxy"])
        warning = [c for c in output["checks"] if c["id"] == "far_proxy"]
        self.assertEqual(len(warning), 1)
        self.assertEqual(warning[0]["status"], "warning")
        self.assertIn("no Cycles", warning[0]["message"])
        self.assertNotIn("Square_Far.fbx", self.files_under(self.path("export", ".staging")))
        self.assertEqual([n for n in (o.name for o in scene.scene_objects()) if "far" in n.lower()], [])


if __name__ == "__main__":
    unittest.main()
