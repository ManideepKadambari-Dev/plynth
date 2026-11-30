import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import (Material, MaterialInstanceConstant, StaticMesh, Store, document, engine,  # noqa: E402
                         material, temp_folder)
from plynth_unreal import ue, user_slots  # noqa: E402
from plynth_unreal.checks import material_slots, user_slots as user_slots_check  # noqa: E402
from plynth_unreal.steps import meshes, slots  # noqa: E402

MATERIALS = "/Game/Plynth/House/Materials"
MESH = "/Game/Plynth/House/Meshes/SM_House"
PROBE = "/Engine/BasicShapes/BasicShapeMaterial"
SLOT_NAMES = ["Wall_w1_Left", "Wall_w1_Right", "Floor_f1"]
DOC = document([material("Plaster", klass="plaster"), material("OakPlanks")],
               [("Wall_w1_Left", "Plaster"), ("Wall_w1_Right", "Plaster"), ("Floor_f1", "OakPlanks")])


class SlotTests(unittest.TestCase):
    # Starts a pretend project with a mesh with three slots and the two instances a send would have made.
    # A part slot the file does not list shows what its base name shows.
    def test_slot_key_falls_back_to_the_base_name(self):
        ctx = fake_engine.context(self.folder, DOC)
        self.assertEqual(ctx.slot_key("Wall_w1_Left"), "Plaster")
        self.assertEqual(ctx.slot_key("Floor_f1_extra"), "OakPlanks")
        self.assertIsNone(ctx.slot_key("Roof_f1"))

    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.mesh = self.store.add(StaticMesh(MESH, SLOT_NAMES))
        self.instances = {}
        for key in ("Plaster", "OakPlanks"):
            instance = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_" + key))
            instance.tags[ue.TAG_BUILDING] = "House"
            self.instances[key] = instance
        self.user = self.store.add(Material("/Game/Mine/M_Brick"))
        self.probe = self.store.add(Material(PROBE))

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Returns a context with the instances registered, as the instance step leaves it.
    def context(self, doc=DOC, **changes):
        ctx = fake_engine.context(self.folder, doc, **changes)
        ctx.instances = dict(self.instances)
        return ctx

    # What each slot of the mesh holds, by slot name, as a package path or an empty text.
    def held(self):
        held = {}
        for slot in self.mesh.props["static_materials"]:
            material_now = slot.props["material_interface"]
            held[slot.props["material_slot_name"]] = user_slots.material_path(material_now)
        return held

    # Imports the mesh again: the slots come back from the file with no material.
    def reimport(self, names=SLOT_NAMES):
        self.mesh = self.store.add(StaticMesh(MESH, names))

    def put(self, name, material_now):
        index = SLOT_NAMES.index(name)
        self.mesh.set_material(index, material_now)

    def test_each_slot_gets_the_instance_of_its_material(self):
        ctx = self.context()
        ctx.result.asset(MESH, "static_mesh", "unchanged")
        slots.run(ctx)
        self.assertEqual(self.held(), {"Wall_w1_Left": MATERIALS + "/MI_Plaster",
                                       "Wall_w1_Right": MATERIALS + "/MI_Plaster",
                                       "Floor_f1": MATERIALS + "/MI_OakPlanks"})
        self.assertEqual(ctx.result.user_slots, [])
        self.assertEqual(ctx.result.asset_action(MESH), "updated")

    def test_the_users_own_material_is_never_replaced(self):
        self.put("Wall_w1_Left", self.user)
        ctx = self.context()
        slots.run(ctx)
        self.assertEqual(self.held()["Wall_w1_Left"], "/Game/Mine/M_Brick")
        self.assertEqual(self.held()["Wall_w1_Right"], MATERIALS + "/MI_Plaster")
        self.assertEqual(ctx.result.user_slots, [{"mesh": MESH, "slot": "Wall_w1_Left",
                                                  "material": "/Game/Mine/M_Brick", "state": "kept"}])

    def test_a_material_of_this_building_in_a_slot_is_not_the_users(self):
        self.put("Floor_f1", self.instances["Plaster"])
        ctx = self.context()
        slots.run(ctx)
        self.assertEqual(self.held()["Floor_f1"], MATERIALS + "/MI_OakPlanks")
        self.assertEqual(ctx.result.user_slots, [])

    def test_the_engine_default_is_not_the_users(self):
        default = self.store.add(Material("/Engine/EngineMaterials/WorldGridMaterial"))
        self.put("Floor_f1", default)
        self.assertFalse(user_slots.is_user_material(self.context(), default))
        self.assertFalse(user_slots.is_user_material(self.context(), None))
        self.assertTrue(user_slots.is_user_material(self.context(), self.user))

    def test_the_users_material_comes_back_after_the_mesh_is_imported_again(self):
        self.put("Wall_w1_Right", self.user)
        ctx = self.context()
        user_slots.remember(ctx, MESH)
        self.reimport()
        slots.run(ctx)
        self.assertEqual(self.held()["Wall_w1_Right"], "/Game/Mine/M_Brick")
        self.assertEqual(self.held()["Wall_w1_Left"], MATERIALS + "/MI_Plaster")
        self.assertEqual(ctx.result.user_slots, [{"mesh": MESH, "slot": "Wall_w1_Right",
                                                  "material": "/Game/Mine/M_Brick", "state": "kept"}])

    def test_the_material_goes_to_whichever_mesh_has_the_slot_now(self):
        other = "/Game/Plynth/House/Meshes/SM_Other"
        self.put("Floor_f1", self.user)
        ctx = self.context(meshes=[
            {"group": "a", "file": "a.fbx", "actor": "A", "assets": [{"asset": "SM_House", "translucent": False}]},
            {"group": "b", "file": "b.fbx", "actor": "B", "assets": [{"asset": "SM_Other", "translucent": False}]}])
        user_slots.remember(ctx, MESH)
        self.reimport(["Wall_w1_Left", "Wall_w1_Right"])
        self.store.add(StaticMesh(other, ["Floor_f1"]))
        slots.run(ctx)
        self.assertEqual(ctx.result.user_slots, [{"mesh": other, "slot": "Floor_f1",
                                                  "material": "/Game/Mine/M_Brick", "state": "kept"}])
        moved = self.store.assets[other].props["static_materials"][0].props["material_interface"]
        self.assertIs(moved, self.user)

    def test_a_slot_that_is_gone_is_reported_gone(self):
        self.put("Floor_f1", self.user)
        ctx = self.context()
        user_slots.remember(ctx, MESH)
        self.reimport(["Wall_w1_Left", "Wall_w1_Right"])
        slots.run(ctx)
        self.assertEqual(ctx.result.user_slots, [{"mesh": MESH, "slot": "Floor_f1",
                                                  "material": "/Game/Mine/M_Brick", "state": "gone"}])

    def test_a_material_asset_the_user_deleted_is_reported_gone(self):
        self.put("Floor_f1", self.user)
        ctx = self.context()
        user_slots.remember(ctx, MESH)
        self.store.delete("/Game/Mine/M_Brick")
        self.reimport()
        slots.run(ctx)
        self.assertEqual([entry["state"] for entry in ctx.result.user_slots], ["gone"])
        self.assertEqual(self.held()["Floor_f1"], MATERIALS + "/MI_OakPlanks")

    def test_nothing_is_remembered_from_a_mesh_without_the_users_materials(self):
        self.put("Floor_f1", self.instances["OakPlanks"])
        ctx = self.context()
        user_slots.remember(ctx, MESH)
        self.assertEqual(ctx.remembered, [])

    def test_the_meshes_step_remembers_before_it_imports_and_skips_nothing_else(self):
        with fake_engine.temp_folder() as source:
            with open(source + "/House.fbx", "wb") as handle:
                handle.write(b"mesh")
            self.put("Wall_w1_Left", self.user)
            ctx = fake_engine.context(source, DOC)
            seen = []

            def import_again(filename, folder, name, expected):
                seen.append(list(ctx.remembered))
                self.reimport()

            from unittest import mock
            from plynth_unreal import importing
            with mock.patch.object(importing, "import_fbx", import_again):
                meshes.run(ctx)
        self.assertEqual(seen, [[{"mesh": MESH, "slot": "Wall_w1_Left", "material": "/Game/Mine/M_Brick"}]])

    def test_without_pack_with_materials_the_slots_go_back_to_the_default_and_the_users_stay(self):
        self.put("Wall_w1_Left", self.user)
        self.put("Wall_w1_Right", self.instances["Plaster"])
        ctx = self.context(pack_materials=False, materials_file=None)
        ctx.pack = False
        slots.run(ctx)
        self.assertEqual(self.held(), {"Wall_w1_Left": "/Game/Mine/M_Brick", "Wall_w1_Right": "", "Floor_f1": ""})

    def test_a_slot_the_file_does_not_name_is_left_with_a_warning(self):
        self.reimport(SLOT_NAMES + ["Mystery"])
        ctx = self.context()
        slots.run(ctx)
        self.assertEqual(self.held()["Mystery"], "")
        self.assertTrue(any("Mystery" in message for message in self.store.warnings))

    def test_the_slot_check_accepts_the_users_material_and_fails_on_a_wrong_instance(self):
        self.put("Wall_w1_Left", self.user)
        ctx = self.context()
        slots.run(ctx)
        self.assertEqual(material_slots.run(ctx)[0], "pass")
        self.put("Floor_f1", self.instances["Plaster"])
        self.assertEqual(material_slots.run(ctx)[0], "fail")

    def test_the_slot_check_warns_about_changed_instances(self):
        ctx = self.context()
        slots.run(ctx)
        ctx.edited.append(MATERIALS + "/MI_Plaster")
        status, message = material_slots.run(ctx)
        self.assertEqual(status, "warning")
        self.assertIn("MI_Plaster", message)


class SwapProbeTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.mesh = self.store.add(StaticMesh(MESH, SLOT_NAMES))
        self.store.add(Material(PROBE))
        for key in ("Plaster", "OakPlanks"):
            instance = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_" + key))
            instance.tags[ue.TAG_BUILDING] = "House"

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Runs the probe, the mesh step's remembering, a fresh import and the slots step, as a second send does.
    def second_send(self, probe, imported=True):
        checks = {"expected_bounds": None, "screenshot": None, "swap_probe": probe}
        ctx = fake_engine.context(self.folder, DOC, checks=checks)
        for key in ("Plaster", "OakPlanks"):
            ctx.instances[key] = self.store.assets[MATERIALS + "/MI_" + key]
        slots.swap_probe(ctx)
        if imported and ctx.probe is not None:
            user_slots.remember(ctx, MESH)
            self.mesh = self.store.add(StaticMesh(MESH, SLOT_NAMES))
        slots.run(ctx)
        return ctx

    def test_the_probe_swaps_a_slot_forces_the_import_and_the_slot_keeps_it(self):
        ctx = self.second_send("Wall_w1_Left")
        self.assertEqual(ctx.probe, {"slot": "Wall_w1_Left", "mesh": MESH, "material": PROBE})
        self.assertEqual(ctx.force_meshes, {MESH})
        self.assertEqual(user_slots_check.run(ctx)[0], "pass")
        self.assertEqual(ctx.result.user_slots[0]["state"], "kept")
        self.assertEqual(ctx.result.user_slots[0]["material"], PROBE)

    def test_the_check_fails_when_the_material_is_lost(self):
        ctx = self.second_send("Wall_w1_Left")
        self.mesh.set_material(0, self.store.assets[MATERIALS + "/MI_Plaster"])
        status, message = user_slots_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("lost", message)

    def test_a_probe_on_a_slot_no_mesh_has_does_nothing_and_the_check_says_so(self):
        ctx = self.second_send("Nothing_Here")
        self.assertIsNone(ctx.probe)
        self.assertEqual(user_slots_check.run(ctx)[0], "fail")

    def test_without_a_probe_the_check_passes(self):
        ctx = fake_engine.context(self.folder, DOC)
        self.assertEqual(user_slots_check.run(ctx)[0], "pass")
        ctx = fake_engine.context(self.folder, DOC, checks={"expected_bounds": None, "screenshot": None,
                                                            "swap_probe": None})
        self.assertEqual(user_slots_check.run(ctx)[0], "pass")


if __name__ == "__main__":
    unittest.main()
