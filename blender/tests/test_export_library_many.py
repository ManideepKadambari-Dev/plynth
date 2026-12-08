import unittest

import bpy

import helpers
import sameness
import test_export_library as single
from blend_helpers import write_noise_png

BUDGET = single.BUDGET
maps = single.maps


class ExportLibraryManyTest(helpers.TempFolderTest):
    make_asset = single.ExportLibraryTest.make_asset
    asset_params = single.ExportLibraryTest.asset_params

    # Returns the params of the three entries of one send: the asset, the asset with a hidden part and a material,
    # each with its own output folder.
    def entries(self):
        whole = self.asset_params()
        part = dict(whole, variant={"hidden_parts": ["Leg"], "materials": {}}, mesh_name="SM_ChairOak_1a2b3c")
        write_noise_png(self.path("lib", "oak.png"), 16, 5)
        material = {"profile": "unreal", "kind": "material", "id": "oak_planks",
                    "maps": maps(self.path("lib", "oak.png")), "texture_budget": BUDGET, "pack_orm": True}
        out = []
        for index, params in enumerate((whole, part, material)):
            out.append(dict(params, output_folder=self.path("many", str(index))))
        return out

    # Runs each entry as a job of its own from an empty file and returns the outputs and the folders.
    def single_runs(self, entries):
        outputs = []
        for index, params in enumerate(entries):
            bpy.ops.wm.read_factory_settings(use_empty=True)
            folder = self.path("single", str(index))
            result = self.run_task("export_library", dict(params, output_folder=folder), job_id="single-%d" % index)
            self.assertTrue(result["ok"], result.get("error"))
            outputs.append((result["output"], folder))
        return outputs

    # Returns the prints of everything in a folder; an FBX by what it holds, since its header has a time.
    def prints(self, folder):
        found = sameness.file_prints(folder)
        for name, value in found.items():
            if name.lower().endswith(".fbx"):
                value.pop("bytes", None)
        return found

    def test_one_session_gives_the_files_of_one_job_each(self):
        entries = self.entries()
        bpy.ops.wm.read_factory_settings(use_empty=True)
        result = self.run_task("export_library_many", {"entries": entries}, job_id="many-1")
        self.assertTrue(result["ok"], result.get("error"))
        self.assert_result_valid(result)
        many = result["output"]["entries"]
        self.assertEqual([item["id"] for item in many], ["chair_oak", "chair_oak", "oak_planks"])
        many_prints = [self.prints(params["output_folder"]) for params in entries]
        for index, (output, folder) in enumerate(self.single_runs(entries)):
            self.assertTrue(many[index]["ok"], many[index].get("error"))
            self.assertEqual(sameness.json_same(many[index]["output"], output), [], "entry %d" % index)
            self.assertEqual(many_prints[index], self.prints(folder), "entry %d" % index)

    def test_a_failed_entry_does_not_stop_the_others(self):
        entries = self.entries()
        broken = dict(entries[0], blend_file=self.path("lib", "missing.blend"))
        result = self.run_task("export_library_many", {"entries": [broken, entries[2]]})
        self.assertTrue(result["ok"], result.get("error"))
        self.assert_result_valid(result)
        first, second = result["output"]["entries"]
        self.assertFalse(first["ok"])
        self.assertEqual(first["error"]["code"], "import_failed")
        self.assertTrue(second["ok"])
        self.assertEqual([f["file"] for f in second["output"]["texture_files"]], ["T_OakPlanks_BaseColor.png"])

    def test_nothing_of_an_entry_is_left_in_the_session(self):
        entries = self.entries()
        bpy.ops.wm.read_factory_settings(use_empty=True)
        before = (len(bpy.data.objects), len(bpy.data.materials), len(bpy.data.images), len(bpy.data.meshes),
                  len(bpy.data.collections))
        result = self.run_task("export_library_many", {"entries": entries})
        self.assertTrue(result["ok"], result.get("error"))
        after = (len(bpy.data.objects), len(bpy.data.materials), len(bpy.data.images), len(bpy.data.meshes),
                 len(bpy.data.collections))
        self.assertEqual(before, after)

    def test_a_job_without_entries_is_refused(self):
        result = self.run_task("export_library_many", {"entries": []})
        self.assertEqual(result["error"]["code"], "bad_job")

if __name__ == "__main__":
    unittest.main()
