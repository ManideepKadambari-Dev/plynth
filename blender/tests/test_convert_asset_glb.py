import json
import os
import unittest

import bpy

import helpers
from blend_helpers import gate_material, plain_material, write_noise_png
from glb_helpers import GLB_MAGIC
from plynth.tasks import convert_asset_glb
from schema_check import load_schema, validate

MAP_NAMES = ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")


# The six maps of a library material: the base colour only, the rest empty.
def maps(path):
    return {name: (path if name == "base_color" else None) for name in MAP_NAMES}


class ConvertAssetGlbTest(helpers.TempFolderTest):
    # Makes a library asset folder with asset.blend: a collection of two cubes, Seat on Fabric and Leg on Wood, and a
    # third on a procedural material when asked. Returns the blend file.
    def make_asset(self, procedural=False):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        collection = bpy.data.collections.new("chair_oak")
        bpy.context.scene.collection.children.link(collection)
        parts = [("Seat", plain_material("Fabric"), 0.0), ("Leg", plain_material("Wood"), 1.0)]
        if procedural:
            parts.append(("Lamp", gate_material("Glow"), 2.0))
        for name, material, x in parts:
            bpy.ops.mesh.primitive_cube_add(size=0.3, location=(x, 0, 0.2))
            obj = bpy.context.active_object
            obj.name = name
            obj.data.materials.append(material)
            for owner in list(obj.users_collection):
                owner.objects.unlink(obj)
            collection.objects.link(obj)
        path = self.path("lib", "chair_oak", "asset.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, compress=False)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return path

    # Returns the params of a conversion with a map for Fabric and Wood.
    def params(self, procedural=False):
        blend = self.make_asset(procedural)
        folder = self.path("lib", "chair_oak")
        write_noise_png(self.path("lib", "chair_oak", "textures", "maps", "fabric", "base_color.png"), 16, 1)
        write_noise_png(self.path("lib", "chair_oak", "textures", "maps", "wood", "base_color.png"), 16, 2)
        listed = [{"name": "Fabric", "maps": maps("textures/maps/fabric/base_color.png")},
                  {"name": "Wood", "maps": maps("textures/maps/wood/base_color.png")}]
        return {"asset_id": "chair_oak", "asset_folder": folder, "source_file": blend, "collection": "chair_oak",
                "output_folder": self.path("out"), "materials": listed}

    def test_an_asset_gives_a_glb_with_one_node_per_part_and_a_manifest(self):
        result = self.run_task("convert_asset_glb", self.params())
        self.assertTrue(result["ok"], result.get("error"))
        self.assert_result_valid(result)
        with open(self.path("out", "asset.glb"), "rb") as handle:
            self.assertEqual(int.from_bytes(handle.read(4), "little"), GLB_MAGIC)
        document, _blob = convert_asset_glb.read_glb(self.path("out", "asset.glb"))
        self.assertEqual(sorted(n["name"] for n in document["nodes"]), ["Leg", "Seat"])
        with open(self.path("out", "asset-glb.json"), "r", encoding="utf-8") as handle:
            manifest = json.load(handle)
        self.assertEqual(validate(manifest, load_schema("asset-glb")), [])
        self.assertEqual(sorted(m["name"] for m in manifest["meshes"]), ["Leg", "Seat"])
        self.assertEqual({m["triangles"] for m in manifest["meshes"]}, {12})
        self.assertEqual(manifest["source_file"], "asset.blend")

    def test_the_pictures_stay_files_with_the_bytes_of_the_maps(self):
        params = self.params()
        result = self.run_task("convert_asset_glb", params)
        self.assertTrue(result["ok"], result.get("error"))
        manifest = result["output"]["manifest"]
        files = sorted(t["file"] for t in manifest["textures"])
        self.assertEqual(files, ["textures/maps/fabric/base_color.png", "textures/maps/wood/base_color.png"])
        for entry in manifest["textures"]:
            written = self.path("out", *entry["file"].split("/"))
            with open(written, "rb") as a, open(self.path("lib", "chair_oak", *entry["file"].split("/")), "rb") as b:
                self.assertEqual(a.read(), b.read())
            self.assertEqual((entry["role"], entry["colour_space"], entry["bits"]), ("base_color", "srgb", 8))
            self.assertEqual((entry["width"], entry["height"]), (16, 16))
        document, blob = convert_asset_glb.read_glb(self.path("out", "asset.glb"))
        self.assertTrue(all("uri" in image and "bufferView" not in image for image in document["images"]))
        for accessor in document["accessors"]:
            self.assertLess(accessor["bufferView"], len(document["bufferViews"]))
        self.assertEqual(document["buffers"][0]["byteLength"], len(blob))

    def test_the_source_blend_is_kept(self):
        params = self.params()
        before = os.path.getsize(params["source_file"])
        result = self.run_task("convert_asset_glb", params)
        self.assertTrue(result["ok"], result.get("error"))
        self.assertTrue(os.path.isfile(params["source_file"]))
        self.assertEqual(os.path.getsize(params["source_file"]), before)
        self.assertEqual(sorted(os.listdir(self.path("lib", "chair_oak"))), ["asset.blend", "textures"])

    def test_the_bounds_are_in_the_assets_own_frame(self):
        result = self.run_task("convert_asset_glb", self.params())
        bounds = result["output"]["manifest"]["bounds"]
        self.assertAlmostEqual(bounds["min"][0], -0.15, places=3)
        self.assertAlmostEqual(bounds["max"][0], 1.15, places=3)
        self.assertAlmostEqual(bounds["max"][2] - bounds["min"][2], 0.3, places=3)

    def test_a_material_without_maps_is_baked_to_a_picture(self):
        result = self.run_task("convert_asset_glb", self.params(procedural=True))
        self.assertTrue(result["ok"], result.get("error"))
        manifest = result["output"]["manifest"]
        self.assertEqual(sorted(m["name"] for m in manifest["meshes"]), ["Lamp", "Leg", "Seat"])
        lamp = next(m for m in manifest["meshes"] if m["name"] == "Lamp")
        self.assertEqual(lamp["slots"], ["Glow"])
        self.assertTrue(any(t["file"].startswith("textures/maps/glow/") for t in manifest["textures"]),
                        [t["file"] for t in manifest["textures"]])

    def test_a_missing_collection_is_an_import_failure(self):
        params = self.params()
        params["collection"] = "nothing"
        result = self.run_task("convert_asset_glb", params)
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "import_failed")

    def test_a_job_without_an_output_folder_is_a_bad_job(self):
        params = self.params()
        del params["output_folder"]
        result = self.run_task("convert_asset_glb", params)
        self.assertEqual(result["error"]["code"], "bad_job")


if __name__ == "__main__":
    unittest.main()
