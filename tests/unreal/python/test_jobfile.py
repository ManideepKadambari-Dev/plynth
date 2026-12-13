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

    def test_a_version_4_job_is_valid(self):
        self.assertIsNone(self.problem())

    def test_a_job_may_carry_the_quality_switches_of_its_target(self):
        quality = {"target": "mobile", "nanite": False, "lod_count": 3, "collision": "simple", "extras": []}
        self.assertIsNone(self.problem(quality=quality))
        self.assertIn("lod_count", self.problem(quality=dict(quality, lod_count=9)))
        self.assertIn("collision", self.problem(quality=dict(quality, collision="exact")))
        self.assertIn("nanite", self.problem(quality=dict(quality, nanite="no")))
        self.assertIn("unknown field", self.problem(quality=dict(quality, colour=1)))
        self.assertIn("target", self.problem(quality=dict(quality, target="Mobile")))

    def test_the_changed_section_is_optional_and_lists_flags_by_name(self):
        changed = {"everything": False, "meshes": {"SM_Flat_Walls_f1": True, "SM_Flat_Walls_f2": False},
                   "materials": {"brick": False}, "textures": {"T_brick_C.png": False}}
        self.assertIsNone(self.problem(changed=changed))
        self.assertIn("changed.everything", self.problem(changed=dict(changed, everything="no")))
        self.assertIn("changed.meshes", self.problem(changed=dict(changed, meshes=["SM_A"])))
        self.assertIn("changed.materials.brick", self.problem(changed=dict(changed, materials={"brick": 1})))
        self.assertIn("unknown field", self.problem(changed=dict(changed, extra={})))
        self.assertIn("no field textures", self.problem(changed={"everything": True, "meshes": {}, "materials": {}}))

    # A building named like a shared folder of /Game/Plynth, in any case, is refused; core sends it with _Building.
    def test_a_building_named_like_a_shared_folder_is_refused(self):
        for name in ("Library", "kit", "SHARED", "Classes", "DataLayers"):
            problem = self.problem(building=name, content_path="/Game/Plynth/" + name)
            self.assertIn("folder Plynth keeps", problem, name)
        self.assertIsNone(self.problem(building="Kit_Building", content_path="/Game/Plynth/Kit_Building"))
        self.assertIsNone(self.problem(building="Kitchen", content_path="/Game/Plynth/Kitchen"))

    def test_the_job_version_is_4(self):
        self.assertEqual(jobfile.JOB_VERSION, 4)
        self.assertIn("version", self.problem(version=5))

    def test_an_older_job_is_refused_with_a_sentence_asking_to_update_plynth(self):
        message = self.problem(version=3)
        self.assertIn("version 3", message)
        self.assertIn("Update Plynth", message)

    def test_the_action_is_send_or_remove(self):
        self.assertIsNone(self.problem(action="remove"))
        self.assertIn("action", self.problem(action="update"))

    def test_send_is_the_three_parts_each_on_or_off(self):
        self.assertIsNone(self.problem(send={"shell": True, "openings": False, "props": False}))
        self.assertIn("send", self.problem(send="all"))
        self.assertIn("props", self.problem(send={"shell": True, "openings": True}))
        self.assertIn("not true or false", self.problem(send={"shell": True, "openings": True, "props": "yes"}))
        self.assertIn("unknown field", self.problem(send={"shell": True, "openings": True, "props": True, "roof": True}))

    def test_the_grouped_switch_is_gone(self):
        self.assertIn("unknown field grouped", self.problem(grouped=False))

    def test_the_blueprint_object(self):
        good = {"name": "BP_House", "route": "blueprint", "upgrade_old": True,
                "classes": {"door": "/Game/Gameplay/BP_MyDoor", "window": None, "light": None}}
        self.assertIsNone(self.problem(blueprint=good))
        self.assertIsNone(self.problem(blueprint=dict(good, route="level_instance")))
        self.assertIn("route", self.problem(blueprint=dict(good, route="level")))
        self.assertIn("name", self.problem(blueprint=dict(good, name="House")))
        self.assertIn("upgrade_old", self.problem(blueprint=dict(good, upgrade_old="yes")))
        self.assertIn("door", self.problem(blueprint=dict(good, classes={"door": "BP_Door", "window": None, "light": None})))
        self.assertIn("light", self.problem(blueprint=dict(good, classes={"door": None, "window": None})))

    def test_the_assembly_file_is_null_or_a_name(self):
        self.assertIsNone(self.problem(assembly_file="House_assembly.json"))
        self.assertIsNone(self.problem(assembly_file=None))
        self.assertIn("wrong form", self.problem(assembly_file="assembly.json"))
        self.assertIn("wrong form", self.problem(assembly_file="a/b_assembly.json"))

    def test_the_world_object(self):
        self.assertIsNone(self.problem(world={"spatially_loaded": False, "hlod_layer": "/Game/Plynth/HLOD_Plynth_Buildings"}))
        self.assertIn("spatially_loaded", self.problem(world={"spatially_loaded": "no", "hlod_layer": None}))
        self.assertIn("hlod_layer", self.problem(world={"spatially_loaded": True, "hlod_layer": "HLOD"}))
        self.assertIn("hlod_layer", self.problem(world={"spatially_loaded": True}))

    def test_the_kit_is_null_or_the_shared_kit_path(self):
        self.assertIsNone(self.problem(kit={"content_path": "/Game/Plynth/Kit"}))
        self.assertIsNone(self.problem(kit={"content_path": "/Game/Plynth/Kit", "file": "House_Kit.fbx",
                                            "pieces": ["SM_Kit_Wall_300x300x20_a1b2c3d4e5f6"]}))
        self.assertIn("content_path", self.problem(kit={"content_path": "/Game/Plynth/House"}))
        self.assertIn("pieces", self.problem(kit={"content_path": "/Game/Plynth/Kit", "file": "House_Kit.fbx"}))
        self.assertIn("content_path", self.problem(kit={"file": "House_Kit.fbx", "pieces": []}))

    def test_the_perf_check_is_null_or_a_number_of_seconds(self):
        checks = {"expected_bounds": None, "screenshot": None, "swap_probe": None, "perf": {"seconds": 10}}
        self.assertIsNone(self.problem(checks=checks))
        self.assertIsNone(self.problem(checks=dict(checks, perf=None)))
        self.assertIn("seconds", self.problem(checks=dict(checks, perf={"seconds": 0})))
        self.assertIn("perf", self.problem(checks={"expected_bounds": None, "screenshot": None, "swap_probe": None}))

    def test_the_meshes_instances_and_parts_sections_are_optional(self):
        for name in ("meshes", "instances", "parts"):
            with fake_engine.temp_folder() as folder:
                value = fake_engine.job(folder)
                del value[name]
                jobfile.validate(value)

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

    # The merged parts of each floor come in a parts file of their own, <Stem>_Parts_<floor>.fbx, as a real export writes.
    def test_each_floor_has_a_parts_file_of_its_own(self):
        def floor(stem, tag):
            return {"group": "building", "file": "%s_Parts_%s.fbx" % (stem, tag), "actor": "%s_Parts_%s" % (stem, tag),
                    "assets": [{"asset": "SM_%s_Merged_%s" % (stem, tag), "translucent": False},
                               {"asset": "SM_%s_Merged_%s_2" % (stem, tag), "translucent": False}]}
        house = {"placements_file": "House_parts.json",
                 "meshes": [{"group": "building", "file": "House_Parts.fbx", "actor": "House_Parts",
                             "assets": [{"asset": "SM_House_Overhang_3213ae", "translucent": False}]},
                            floor("House", "f1"), floor("House", "f008ep585")]}
        self.assertIsNone(self.problem(parts=house))
        apartment = {"placements_file": "Apartment_parts.json", "meshes": [floor("Apartment", "f1")]}
        self.assertIsNone(self.problem(parts=apartment))
        self.assertIsNone(self.problem(parts=dict(apartment, meshes=[floor("Villa_Garage", "f_2")])))
        self.assertIsNone(self.problem(parts=dict(apartment, meshes=[floor("Villa", "Site")])))
        for bad in ("House_Parts_.fbx", "House_Parts_f1.glb", "House_Parts_f.1.fbx", "House_f1.fbx"):
            broken = dict(apartment, meshes=[dict(floor("House", "f1"), file=bad)])
            self.assertIn("wrong form", self.problem(parts=broken), bad)

    def test_the_building_sections_are_needed(self):
        for name in ("send", "library", "blueprint", "assembly_file", "world", "action", "kit"):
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
        checks = {"expected_bounds": None, "screenshot": None, "swap_probe": "Wall_w3_Left", "perf": None}
        self.assertIsNone(self.problem(checks=checks))
        self.assertIsNone(self.problem(checks=dict(checks, swap_probe=None)))
        self.assertIn("wrong form", self.problem(checks=dict(checks, swap_probe="Wall w3")))

    def test_checks_without_the_swap_probe_field_are_refused(self):
        self.assertIn("swap_probe", self.problem(checks={"expected_bounds": None, "screenshot": None, "perf": None}))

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


if __name__ == "__main__":
    unittest.main()
