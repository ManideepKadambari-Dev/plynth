import os
import unittest

import bpy

import helpers
from blend_helpers import plain_material, write_noise_png
from export_helpers import read_names

BUDGET = {"max_size": None, "small_item_max_size": None, "small_item_size": 0.5}


# The six maps of a job: the base colour only, the rest empty.
def maps(path):
    return {"base_color": path, "normal": None, "roughness": None, "metallic": None, "opacity": None, "occlusion": None}


class ExportLibraryTest(helpers.TempFolderTest):
    # Makes asset.blend with a collection of two cubes, Seat on Fabric and Leg on Wood, and returns its path.
    def make_asset(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        collection = bpy.data.collections.new("chair_oak")
        bpy.context.scene.collection.children.link(collection)
        for name, material, x in (("Seat", "Fabric", 0.0), ("Leg", "Wood", 1.0)):
            bpy.ops.mesh.primitive_cube_add(size=0.3, location=(x, 0, 0.2))
            obj = bpy.context.active_object
            obj.name = name
            obj.data.materials.append(plain_material(material))
            for owner in list(obj.users_collection):
                owner.objects.unlink(obj)
            collection.objects.link(obj)
        path = self.path("lib", "asset.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, compress=False)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return path

    # Returns the params of an asset export, with the variant given.
    def asset_params(self, hidden=(), materials=None, pack_orm=False):
        blend = self.make_asset()
        fabric = write_noise_png(self.path("lib", "textures", "maps", "fabric.png"), 16, 1) is not None
        self.assertTrue(fabric)
        write_noise_png(self.path("lib", "textures", "maps", "wood.png"), 16, 2)
        return {"profile": "unreal", "output_folder": self.path("out"), "kind": "asset", "id": "chair_oak",
                "blend_file": blend, "collection": "chair_oak",
                "materials": [{"name": "Fabric", "maps": maps(self.path("lib", "textures", "maps", "fabric.png"))},
                              {"name": "Wood", "maps": maps(self.path("lib", "textures", "maps", "wood.png"))}],
                "variant": {"hidden_parts": list(hidden), "materials": materials or {}},
                "mesh_name": "SM_ChairOak", "texture_prefix": "T_", "texture_budget": BUDGET, "pack_orm": pack_orm}

    def test_an_asset_gives_one_mesh_at_its_origin_with_one_hull(self):
        result = self.run_task("export_library", self.asset_params())
        self.assertTrue(result["ok"], result.get("error"))
        self.assert_result_valid(result)
        output = result["output"]
        self.assertEqual(output["mesh_file"], "SM_ChairOak.fbx")
        self.assertEqual([m["name"] for m in output["meshes"]], ["SM_ChairOak"])
        names = read_names(self.path("out", "SM_ChairOak.fbx"))
        self.assertIn("SM_ChairOak", names)
        self.assertTrue(any(n.startswith("UCX_SM_ChairOak") for n in names))

    def test_the_textures_are_named_after_the_asset_material(self):
        result = self.run_task("export_library", self.asset_params())
        files = sorted(f["file"] for f in result["output"]["texture_files"])
        self.assertEqual(files, ["T_ChairOak_Fabric_BaseColor.png", "T_ChairOak_Wood_BaseColor.png"])
        for name in files:
            self.assertTrue(os.path.isfile(self.path("out", "Textures", name)))

    def test_a_hidden_part_is_left_out(self):
        whole = self.run_task("export_library", self.asset_params())
        part = self.run_task("export_library", self.asset_params(hidden=["Leg"]), job_id="test-2")
        self.assertLess(part["output"]["meshes"][0]["triangles"], whole["output"]["meshes"][0]["triangles"])

    def test_a_library_material_replaces_a_slot_and_names_its_textures_after_itself(self):
        write_noise_png(self.path("lib", "oak.png"), 16, 5)
        variant = {"Fabric": {"id": "oak_planks", "maps": maps(self.path("lib", "oak.png"))}}
        result = self.run_task("export_library", self.asset_params(materials=variant))
        self.assertTrue(result["ok"], result.get("error"))
        files = sorted(f["file"] for f in result["output"]["texture_files"])
        self.assertEqual(files, ["T_ChairOak_Wood_BaseColor.png", "T_OakPlanks_BaseColor.png"])

    def test_a_library_material_gives_only_textures(self):
        write_noise_png(self.path("lib", "oak.png"), 16, 5)
        params = {"profile": "unreal", "output_folder": self.path("out"), "kind": "material", "id": "oak_planks",
                  "maps": maps(self.path("lib", "oak.png")), "texture_budget": BUDGET, "pack_orm": False}
        result = self.run_task("export_library", params)
        self.assertTrue(result["ok"], result.get("error"))
        self.assertIsNone(result["output"]["mesh_file"])
        self.assertEqual(result["output"]["meshes"], [])
        self.assertEqual([f["file"] for f in result["output"]["texture_files"]], ["T_OakPlanks_BaseColor.png"])

    def test_a_missing_image_is_an_error(self):
        params = self.asset_params()
        os.remove(self.path("lib", "textures", "maps", "wood.png"))
        result = self.run_task("export_library", params)
        self.assertFalse(result["ok"])

    def test_a_job_without_a_variant_is_refused(self):
        params = self.asset_params()
        del params["variant"]
        result = self.run_task("export_library", params)
        self.assertEqual(result["error"]["code"], "bad_job")


if __name__ == "__main__":
    unittest.main()
