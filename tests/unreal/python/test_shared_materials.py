import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Library, Material, Store, Texture, document, engine, material, temp_folder  # noqa: E402
from plynth_unreal import instance_plan, ue  # noqa: E402
from plynth_unreal.checks import library as library_check  # noqa: E402
from plynth_unreal.steps import instances, library_instances, slots  # noqa: E402

SHARED = "/Game/Plynth/Library/Materials"
TEXTURES = "/Game/Plynth/Library/Textures"
MASTER = "/Game/Plynth/Library/Master"
KEY = "0123456789abcdef"


def manifest():
    return {"format": "plynth-library-manifest", "version": 1, "assets": [], "materials": [], "textures": []}


def entries(tint=None):
    oak = material("Oak_Planks", textures={"base_color": "Textures/Oak_BaseColor.png"},
                   library={"kind": "material", "id": "oak-planks", "key": KEY})
    if tint is not None:
        oak["settings"] = dict(oak["settings"], tint=tint)
    return [oak, material("Plaster", klass="plaster", values={"roughness": 0.9})]


class SharedMaterialTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.master = self.store.add(Material(MASTER + "/M_Plynth_Master"))
        texture = self.store.add(Texture(TEXTURES + "/T_Oak_BaseColor_aaaaaa"))
        texture.tags[ue.TAG_SOURCE] = "texture:aaaa:base_color"

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Sends one building with the oak material from the library and returns its context.
    def send(self, building, items=None, slot_list=None):
        doc = document(items or entries(), slot_list or [("Floor_f1", "Oak_Planks"), ("Wall_w1", "Plaster")])
        ctx = fake_engine.context(self.folder, doc, building=building, content_path="/Game/Plynth/" + building,
                                  library={"content_path": "/Game/Plynth/Library", "manifest_file": "x.json"})
        ctx.library = manifest()
        ctx.texture_assets = {"Textures/Oak_BaseColor.png": "T_Oak_BaseColor_aaaaaa"}
        ctx.texture_folder = TEXTURES
        ctx.parents = {"master": self.master}
        instances.run(ctx)
        return ctx

    def shared(self):
        return sorted(path for path in self.store.assets if path.startswith(SHARED + "/"))

    def test_the_library_material_has_one_shared_instance_named_by_content(self):
        ctx = self.send("HouseA")
        found = self.shared()
        self.assertEqual(len(found), 1)
        name = found[0].rsplit("/", 1)[-1]
        self.assertRegex(name, r"^MI_OakPlanks_[0-9a-f]{6}$")
        self.assertIs(ctx.instances["Oak_Planks"], self.store.assets[found[0]])
        self.assertIs(self.store.assets[found[0]].props["parent"], self.master)

    def test_two_buildings_share_the_one_instance(self):
        first = self.send("HouseA")
        second = self.send("HouseB")
        self.assertEqual(len(self.shared()), 1)
        self.assertIs(first.instances["Oak_Planks"], second.instances["Oak_Planks"])
        action = dict((entry["path"], entry["action"]) for entry in second.result.assets)
        self.assertEqual(action[self.shared()[0]], "unchanged")

    def test_the_shared_instance_is_a_library_asset_not_a_building_one(self):
        self.send("HouseA")
        asset = self.store.assets[self.shared()[0]]
        self.assertEqual(asset.tags["PlynthLibrary"], "material:oak-planks")
        self.assertNotIn(ue.TAG_BUILDING, asset.tags)

    def test_a_material_that_is_not_the_librarys_goes_to_the_buildings_shared_folder(self):
        self.send("HouseA")
        self.assertEqual([path for path in self.store.assets if "MI_Plaster" in path and
                          path.startswith("/Game/Plynth/Shared/Materials/")], [path for path in self.store.assets
                                                                                if "MI_Plaster" in path])
        self.assertFalse([path for path in self.store.assets if path.startswith("/Game/Plynth/HouseA/")])

    def test_a_building_that_shows_the_material_differently_gets_its_own_instance(self):
        self.send("HouseA")
        self.send("HouseB", entries(tint=[0.5, 0.5, 0.5]))
        self.assertEqual(len(self.shared()), 2)

    def test_the_slots_of_every_building_point_at_the_shared_instance(self):
        first = self.send("HouseA")
        second = self.send("HouseB")
        for ctx in (first, second):
            slot = fake_engine.Slot(material_slot_name="Floor_f1", imported_material_slot_name="Floor_f1",
                                    material_interface=None)
            self.assertIs(slots.instance_for(ctx, slot), self.store.assets[self.shared()[0]])

    def test_an_instance_the_user_changed_is_left_as_it_is(self):
        self.send("HouseA")
        path = self.shared()[0]
        Library.set_material_instance_scalar_parameter_value(self.store.assets[path], "RoughnessScale", 3.0)
        ctx = self.send("HouseB")
        self.assertEqual(ctx.edited, [path])
        names = [item.props["parameter_info"].props["name"] for item in self.store.assets[path].props["scalar_parameter_values"]]
        self.assertEqual(names, ["RoughnessScale"])

    def test_the_library_check_fails_when_a_slot_has_a_building_instance(self):
        ctx = self.send("HouseA")
        ctx.instances["Oak_Planks"] = ctx.instances["Plaster"]
        status, message = library_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("Oak_Planks", message)

    def test_without_a_library_no_material_goes_to_the_library(self):
        doc = document(entries(), [])
        ctx = fake_engine.context(self.folder, doc)
        ctx.parents = {"master": self.master}
        ctx.texture_assets = {"Textures/Oak_BaseColor.png": "T_Oak_BaseColor_aaaaaa"}
        ctx.texture_folder = TEXTURES
        instances.run(ctx)
        self.assertEqual(self.shared(), [])
        self.assertRegex(ctx.instances["Oak_Planks"].path, r"^/Game/Plynth/Shared/Materials/MI_Oak_Planks_[0-9a-f]{8}$")

    def test_the_shared_name_comes_from_the_id_and_content(self):
        reference = {"kind": "material", "id": "oak-planks", "key": KEY}
        self.assertEqual(instance_plan.shared_name(reference, "abcdef123"), "MI_OakPlanks_abcdef")


class AssetInstanceTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.master = self.store.add(Material(MASTER + "/M_Plynth_Master"))

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Runs the library instances step for one chair whose seat shows a library material.
    def send(self, building):
        item = {"id": "chair", "key": "ffffffffffffffff", "variant": "", "folder": "x", "materials_file": "m.json",
                "mesh_file": "c.fbx", "meshes": [{"name": "SM_Chair", "translucent": False, "triangles": 10}]}
        seat = material("Chair_Seat", library={"kind": "material", "id": "oak-planks", "key": KEY})
        frame = material("Chair_Frame", asset="chair", library={"kind": "asset", "id": "chair", "key": "ffffffffffffffff"})
        doc = document([seat, frame], [("Seat", "Chair_Seat"), ("Frame", "Chair_Frame")])
        ctx = fake_engine.context(self.folder, None, building=building, content_path="/Game/Plynth/" + building,
                                  library={"content_path": "/Game/Plynth/Library", "manifest_file": "x.json"})
        ctx.library = dict(manifest(), assets=[item])
        ctx.library_docs = [{"item": item, "doc": doc, "texture_assets": {}}]
        path = "/Game/Plynth/Library/Assets/Chair/SM_Chair"
        if path not in self.store.assets:
            self.store.add(fake_engine.StaticMesh(path, ["Seat", "Frame"]))
        ctx.library_meshes = {("chair", "", "SM_Chair"): path}
        ctx.parents = {"master": self.master}
        library_instances.run(ctx)
        return ctx

    def test_the_asset_instances_use_the_master_and_the_library_material_is_shared(self):
        self.send("HouseA")
        frame = self.store.assets["/Game/Plynth/Library/Assets/Chair/MI_Chair_Frame"]
        self.assertIs(frame.props["parent"], self.master)
        self.assertEqual(frame.tags["PlynthLibrary"], "asset:chair")
        shared = [path for path in self.store.assets if path.startswith(SHARED + "/")]
        self.assertEqual(len(shared), 1)
        mesh = self.store.assets["/Game/Plynth/Library/Assets/Chair/SM_Chair"]
        slots_now = mesh.get_editor_property("static_materials")
        self.assertIs(slots_now[0].get_editor_property("material_interface"), self.store.assets[shared[0]])
        self.assertIs(slots_now[1].get_editor_property("material_interface"), frame)

    def test_a_second_building_makes_nothing_new(self):
        self.send("HouseA")
        before = set(self.store.assets)
        ctx = self.send("HouseB")
        self.assertEqual(set(self.store.assets), before)
        self.assertEqual(set(entry["action"] for entry in ctx.result.assets), {"unchanged"})


if __name__ == "__main__":
    unittest.main()
