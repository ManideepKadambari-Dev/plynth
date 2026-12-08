import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402,F401
from plynth_unreal import jobfile  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402


class JobFileTests(unittest.TestCase):
    # Returns the message of the bad_job error a job raises, or None when it is valid.
    def problem(self, **changes):
        with fake_engine.temp_folder() as folder:
            try:
                jobfile.validate(fake_engine.job(folder, **changes))
            except LinkError as error:
                self.assertEqual(error.code, "bad_job")
                return error.message
        return None

    def test_a_version_3_job_is_valid(self):
        self.assertIsNone(self.problem())

    def test_a_job_may_carry_the_quality_switches_of_its_target(self):
        quality = {"target": "mobile", "nanite": False, "lod_count": 3, "collision": "simple", "extras": []}
        self.assertIsNone(self.problem(quality=quality))
        self.assertIn("lod_count", self.problem(quality=dict(quality, lod_count=9)))
        self.assertIn("collision", self.problem(quality=dict(quality, collision="exact")))
        self.assertIn("nanite", self.problem(quality=dict(quality, nanite="no")))
        self.assertIn("unknown field", self.problem(quality=dict(quality, colour=1)))
        self.assertIn("target", self.problem(quality=dict(quality, target="Mobile")))

    def test_the_job_version_is_3(self):
        self.assertEqual(jobfile.JOB_VERSION, 3)
        self.assertIn("version", self.problem(version=2))

    def test_send_is_all_shell_or_parts(self):
        for value in ("all", "shell", "parts"):
            self.assertIsNone(self.problem(send=value))
        self.assertIn("send", self.problem(send="furniture"))

    def test_the_library_entry_is_null_or_the_manifest_of_the_shared_library(self):
        good = {"content_path": "/Game/Plynth/Library", "manifest_file": "House_library.json"}
        self.assertIsNone(self.problem(library=good))
        self.assertIn("content_path", self.problem(library=dict(good, content_path="/Game/Plynth/House")))
        self.assertIn("wrong form", self.problem(library=dict(good, manifest_file="library.json")))
        self.assertIn("unknown field", self.problem(library=dict(good, extra=1)))

    def test_the_parts_entry_is_null_or_a_placements_file_and_parts_meshes(self):
        good = {"placements_file": "House_parts.json",
                "meshes": [{"group": "building", "file": "House_Parts.fbx", "actor": "House_Parts",
                            "assets": [{"asset": "SM_House_Parts_f1", "translucent": False}]}]}
        self.assertIsNone(self.problem(parts=good))
        self.assertIsNone(self.problem(parts=dict(good, meshes=[])))
        self.assertIn("wrong form", self.problem(parts=dict(good, placements_file="House_instances.json")))
        broken = {"placements_file": "House_parts.json", "meshes": [dict(good["meshes"][0], file="House.fbx")]}
        self.assertIn("wrong form", self.problem(parts=broken))
        self.assertIn("at least one mesh", self.problem(parts=dict(good, meshes=[dict(good["meshes"][0], assets=[])])))

    def test_library_and_parts_are_needed(self):
        for name in ("send", "library", "parts"):
            with fake_engine.temp_folder() as folder:
                value = fake_engine.job(folder)
                del value[name]
                with self.assertRaises(LinkError) as caught:
                    jobfile.validate(value)
                self.assertIn(name, caught.exception.message)

    def test_the_old_texture_and_material_lists_are_not_accepted(self):
        message = self.problem(textures=[], materials=[])
        self.assertIn("unknown field", message)

    def test_the_materials_file_is_needed(self):
        with fake_engine.temp_folder() as folder:
            value = fake_engine.job(folder)
            del value["materials_file"]
            with self.assertRaises(LinkError) as caught:
                jobfile.validate(value)
            self.assertIn("materials_file", caught.exception.message)

    def test_the_materials_file_name_has_the_form(self):
        self.assertIsNone(self.problem(materials_file="My_Flat_materials.json"))
        self.assertIn("wrong form", self.problem(materials_file="materials.json"))
        self.assertIn("wrong form", self.problem(materials_file="a/b_materials.json"))

    def test_the_materials_file_is_null_exactly_when_materials_are_not_packed(self):
        self.assertIsNone(self.problem(pack_materials=False, materials_file=None))
        self.assertIn("not null", self.problem(pack_materials=False))
        self.assertIn("null", self.problem(materials_file=None))

    def test_the_swap_probe_is_a_slot_name_or_null(self):
        checks = {"expected_bounds": None, "screenshot": None, "swap_probe": "Wall_w3_Left"}
        self.assertIsNone(self.problem(checks=checks))
        self.assertIsNone(self.problem(checks=dict(checks, swap_probe=None)))
        self.assertIn("wrong form", self.problem(checks=dict(checks, swap_probe="Wall w3")))

    def test_checks_without_the_swap_probe_field_are_refused(self):
        self.assertIn("swap_probe", self.problem(checks={"expected_bounds": None, "screenshot": None}))

    def meshes(self, *files):
        return [{"group": "walls", "file": name, "actor": "House",
                 "assets": [{"asset": asset, "translucent": glass} for asset, glass in pairs]}
                for name, pairs in files]

    def test_a_file_lists_its_meshes_in_assets(self):
        listed = self.meshes(("House.fbx", [("SM_House_f1", False), ("SM_House_f1_Glass", True)]))
        self.assertIsNone(self.problem(meshes=listed))

    def test_the_old_single_asset_field_is_not_accepted(self):
        old = [{"group": "walls", "file": "House.fbx", "asset": "SM_House", "actor": "House"}]
        self.assertIn("assets", self.problem(meshes=old))

    def test_a_file_needs_at_least_one_mesh_and_each_mesh_the_translucent_flag(self):
        self.assertIn("at least one mesh", self.problem(meshes=self.meshes(("House.fbx", []))))
        broken = self.meshes(("House.fbx", [("SM_House", False)]))
        del broken[0]["assets"][0]["translucent"]
        self.assertIn("translucent", self.problem(meshes=broken))
        broken[0]["assets"][0]["translucent"] = "no"
        self.assertIn("true or false", self.problem(meshes=broken))

    def test_a_mesh_name_is_not_listed_twice_even_in_two_files(self):
        listed = self.meshes(("A.fbx", [("SM_House", False)]), ("B.fbx", [("sm_house", False)]))
        self.assertIn("listed twice", self.problem(meshes=listed))

    def test_the_instances_entry_is_null_or_two_files(self):
        good = {"file": "House_Instances.fbx", "placements_file": "House_instances.json"}
        self.assertIsNone(self.problem(instances=good))
        self.assertIn("wrong form", self.problem(instances=dict(good, file="House.fbx")))
        self.assertIn("wrong form", self.problem(instances=dict(good, placements_file="a/b_instances.json")))
        self.assertIn("unknown field", self.problem(instances=dict(good, extra=1)))

    def test_the_instances_field_is_needed(self):
        with fake_engine.temp_folder() as folder:
            value = fake_engine.job(folder)
            del value["instances"]
            with self.assertRaises(LinkError) as caught:
                jobfile.validate(value)
            self.assertIn("instances", caught.exception.message)


if __name__ == "__main__":
    unittest.main()
