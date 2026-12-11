import os
import unittest

import helpers
import test_export_from_core as base

FAR = {"file": "House_Far.fbx", "texture": "House_Far_BaseColor.png", "texture_size": 256, "triangles": 400,
       "distance": 150.0}


class FarInsideTests(helpers.TempFolderTest):
    # Returns the export job of the two floor house with a far version, with or without the inside split.
    def job(self, name, split):
        project, library = base.shared_house()
        job = base.fill(base.load_job("from_core_house_export"), project, library)
        job["params"]["output_folder"] = self.path(name, ".staging")
        job["params"]["write"] = True
        job["params"]["force"] = False
        job["params"]["profile"] = "plain"
        job["params"]["far_proxy"] = dict(FAR)
        job["params"]["shaping"]["split_interior"] = split
        job["result_file"] = self.path(name, "result.json")
        os.makedirs(self.path(name), exist_ok=True)
        return job

    # Runs the export of a job and returns its output.
    def run_job(self, job):
        result = self.run_task("export", job["params"], job_id="export-1")
        self.assertTrue(result["ok"], result["error"])
        return result["output"]

    # The far mesh is made from the outside faces only: its source holds fewer triangles than the building, no more than
    # the outside triangles the inside step counted, and the same whether or not the send splits the inside off.
    def test_far_mesh_has_no_inside_face(self):
        whole = self.run_job(self.job("whole", False))
        split = self.run_job(self.job("split", True))
        for output in (whole, split):
            self.assertIsNotNone(output["far_proxy"], output["checks"])
            report = output["interior_split"]
            self.assertGreater(report["inside_triangles"], 0)
            shell = output["far_proxy"]["source_triangles"]
            self.assertGreater(shell, 0)
            self.assertLessEqual(shell, report["outside_triangles"])
            self.assertLess(shell, report["outside_triangles"] + report["inside_triangles"])
        self.assertEqual(whole["far_proxy"]["source_triangles"], split["far_proxy"]["source_triangles"])


if __name__ == "__main__":
    unittest.main()
