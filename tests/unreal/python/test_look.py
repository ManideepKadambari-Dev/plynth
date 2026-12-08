import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import (Material, MaterialInstanceConstant, StaticMesh, Store, Texture, document, engine,  # noqa: E402
                         material, temp_folder)
from plynth_unreal import library_manifest, ue, user_slots  # noqa: E402
from plynth_unreal.checks import material_slots, material_textures  # noqa: E402
from plynth_unreal.steps import instances, slots  # noqa: E402

MESHES = "/Game/Plynth/House/Meshes"
SHARED = "/Game/Plynth/Library/Materials"
TEXTURES = "/Game/Plynth/Library/Textures"
MASTER = "/Game/Plynth/Library/Master"
PARTS = {"file": "House_Parts.fbx", "assets": [{"asset": "SM_House_Parts_f1", "translucent": False}]}
DOC = document([material("PaintedWood"), material("RedBrick")],
               [("Wall_w1_Left", "RedBrick"), ("Casing_f1", "PaintedWood"), ("Sill_f1", "PaintedWood")])


class PartSlotTests(unittest.TestCase):
    # Starts a pretend project with a shell mesh, a Plynth-made parts mesh with the engine's grid material on its
    # slots, and the shared library instances of the two materials.
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.shell = self.store.add(StaticMesh(MESHES + "/SM_House", ["Wall_w1_Left"]))
        self.parts = self.store.add(StaticMesh(MESHES + "/SM_House_Parts_f1", ["Casing_f1", "Sill_f1"]))
        grid = self.store.add(Material("/Engine/EngineMaterials/WorldGridMaterial"))
        for index in range(2):
            self.parts.set_material(index, grid)
        self.shared = {}
        for key in ("PaintedWood", "RedBrick"):
            instance = self.store.add(MaterialInstanceConstant(SHARED + "/MI_%s_abc123" % key))
            instance.tags[library_manifest.TAG_LIBRARY] = "material:" + key.lower()
            self.shared[key] = instance

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Returns a context of a send with parts whose parts step has run, with the shared instances registered.
    def context(self):
        ctx = fake_engine.context(self.folder, DOC, parts={"meshes": [PARTS], "placements_file": "House_parts.json"})
        ctx.instances = dict(self.shared)
        ctx.mesh_assets["SM_House_Parts_f1"] = MESHES + "/SM_House_Parts_f1"
        return ctx

    # The parts meshes are among the meshes whose slots the send sets, so they never keep the grid material.
    def test_parts_meshes_get_their_instances(self):
        ctx = self.context()
        self.assertIn(MESHES + "/SM_House_Parts_f1", ctx.all_mesh_paths())
        self.assertNotIn(MESHES + "/SM_House_Parts_f1", ctx.all_mesh_paths(False))
        slots.run(ctx)
        held = [user_slots.material_path(slot.props["material_interface"])
                for slot in self.parts.props["static_materials"]]
        self.assertEqual(held, [SHARED + "/MI_PaintedWood_abc123"] * 2)
        self.assertEqual(user_slots.material_path(self.shell.props["static_materials"][0].props["material_interface"]),
                         SHARED + "/MI_RedBrick_abc123")

    # A parts mesh the project does not hold yet, as in a shell send, is left out.
    def test_parts_not_in_the_project_are_left_out(self):
        ctx = fake_engine.context(self.folder, DOC, parts={"meshes": [PARTS], "placements_file": "House_parts.json"})
        self.assertNotIn(MESHES + "/SM_House_Parts_f1", ctx.all_mesh_paths())

    # The slot check fails on a parts mesh that still shows the grid material.
    def test_the_slot_check_sees_the_grid_on_parts(self):
        ctx = self.context()
        status, message = material_slots.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("WorldGridMaterial", message)
        slots.run(ctx)
        self.assertEqual(material_slots.run(ctx)[0], "pass")

    # A shared library instance is Plynth's, not the user's, so a later send may replace it.
    def test_a_library_instance_is_not_the_users(self):
        self.assertFalse(user_slots.is_user_material(self.context(), self.shared["RedBrick"]))
        mine = self.store.add(Material("/Game/Mine/M_Brick"))
        self.assertTrue(user_slots.is_user_material(self.context(), mine))


class TextureBindingTests(unittest.TestCase):
    # Starts a pretend project with the master, its default textures and the brick textures in the library.
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.master = self.store.add(Material(MASTER + "/M_Plynth_Master"))
        for name, compression, srgb in (("T_RedBrick_BaseColor", "TC_DEFAULT", True),
                                        ("T_RedBrick_ORM", "TC_MASKS", False)):
            self.store.add(Texture(TEXTURES + "/" + name, srgb=srgb,
                                   compression_settings=ue.enum_value("TextureCompressionSettings", compression)))
        self.default = self.store.add(Texture(MASTER + "/T_Plynth_Default_Color"))

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Runs the instance step for a brick material with a colour map and a packed map, and returns the context.
    def send(self):
        entry = material("RedBrick", textures={"base_color": "Textures/T_RedBrick_BaseColor.jpg",
                                               "orm": "Textures/T_RedBrick_ORM.png"})
        ctx = fake_engine.context(self.folder, document([entry], []))
        ctx.texture_folder = TEXTURES
        ctx.texture_assets = {"Textures/T_RedBrick_BaseColor.jpg": "T_RedBrick_BaseColor",
                              "Textures/T_RedBrick_ORM.png": "T_RedBrick_ORM"}
        ctx.parents = {"master": self.master}
        instances.run(ctx)
        return ctx

    def test_a_correct_instance_passes(self):
        ctx = self.send()
        status, message = material_textures.run(ctx)
        self.assertEqual(status, "pass", message)

    # A map whose binding is lost shows the master's default, which the check names.
    def test_a_lost_binding_fails(self):
        ctx = self.send()
        instance = self.store.assets["/Game/Plynth/House/Materials/MI_RedBrick"]
        instance.props["texture_parameter_values"] = [
            value for value in instance.props["texture_parameter_values"]
            if value.props["parameter_info"].props["name"] != "BaseColorMap"]
        status, message = material_textures.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("BaseColorMap is not bound", message)

    # A map bound to a master default texture where a real texture belongs fails.
    def test_a_default_texture_fails(self):
        ctx = self.send()
        instance = self.store.assets["/Game/Plynth/House/Materials/MI_RedBrick"]
        fake_engine.Library.set_material_instance_texture_parameter_value(instance, "BaseColorMap", self.default)
        fake_engine.Library.set_material_instance_texture_parameter_value(instance, "NormalMap", self.default)
        status, message = material_textures.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("instead of", message)
        self.assertIn("NormalMap shows the default texture", message)


if __name__ == "__main__":
    unittest.main()
