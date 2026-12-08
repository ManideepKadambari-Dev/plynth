import copy
import json
import os
import struct
import unittest

import bpy
import numpy as np

import budget_helpers as scenes
from export_helpers import ExportTest
from plynth import scene, shading
from plynth.exporters import glb_read
from plynth.exporting import texture_budget

# Issue 184. The GLB exporter: one file per group with its pictures inside and no Textures folder, every object by
# its plain name with its plynth extras, the sofas sharing one mesh, and read back by Blender's glTF importer with
# the same objects and their pictures. Occlusion maps reach the file as occlusionTexture, and with ORM packing the
# one ORM picture carries occlusion in red, roughness in green and metallic in blue.


class GlbTests(ExportTest):
    # Exports the clean fixture as GLB and returns the output and the staging folder.
    def export_glb(self):
        params = self.params(clean=True)
        params["format"] = "glb"
        params["embed_textures"] = True
        for group in params["groups"]:
            group["file"] = os.path.splitext(group["file"])[0] + ".glb"
        self.assert_job_valid(params)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result["output"], params["output_folder"]

    # The GLB holds every exported mesh with its plynth extras and its triangles, and the Textures folder is gone.
    def test_glb_written(self):
        output, staging = self.export_glb()
        self.assertEqual([f["file"] for f in output["files"]], ["Square.glb"])
        self.assertEqual(sorted(os.listdir(staging)), ["Square.glb"])
        names = sorted(o.name for o in scene.scene_objects() if o.type == "MESH")
        found = glb_read.inspect(os.path.join(staging, "Square.glb"))
        self.assertIsNotNone(found)
        self.assertEqual(sorted(entry["name"] for entry in found), names)
        sofa = next(entry for entry in found if entry["name"] == "sofa_i1")
        self.assertEqual(sofa["kind"], "item")
        self.assertEqual(sum(entry["triangles"] for entry in found), output["triangles"])

    # Blender's glTF importer reads the file back with every object, the sofas on one mesh, and every material's
    # pictures inside the file.
    def test_reads_back(self):
        _, staging = self.export_glb()
        names = sorted(o.name for o in scene.scene_objects() if o.type == "MESH")
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=os.path.join(staging, "Square.glb"))
        meshes = [o for o in bpy.data.objects if o.type == "MESH"]
        self.assertEqual(sorted(o.name for o in meshes), names)
        self.assertIs(bpy.data.objects["sofa_i1"].data, bpy.data.objects["sofa_i2"].data)
        images = [i for i in bpy.data.images if i.type == "IMAGE"]
        self.assertTrue(images)
        for image in images:
            self.assertIsNotNone(image.packed_file, image.name)


# Reads a GLB file and returns its JSON document and its binary chunk.
def read_glb(path):
    with open(path, "rb") as handle:
        data = handle.read()
    length = struct.unpack("<I", data[12:16])[0]
    document = json.loads(data[20:20 + length].decode("utf-8"))
    start = 20 + length
    binary_length = struct.unpack("<I", data[start:start + 4])[0]
    return document, data[start + 8:start + 8 + binary_length]


class GlbOcclusionTests(ExportTest):
    # Writes the maps of one material as {channel: path}: red holds the value and green has stripes a few steps
    # lighter, so no map is one colour or grey and the export keeps each as a picture.
    def make_maps(self, values, size=64):
        maps = {}
        for index, (channel, value) in enumerate(values.items()):
            path = self.path("maps", channel + ".png")
            os.makedirs(os.path.dirname(path), exist_ok=True)
            level = int(round(value * 255))
            samples = np.full((size, size, 3), level, dtype=np.uint8)
            stripes = (np.arange(size) // (index + 1)) % 2 == 1
            samples[:, stripes, 1] = level + 16 if level < 240 else level - 16
            texture_budget.write_png(path, samples)
            maps[channel] = path
        return maps

    # Builds one wall with a material of base colour, roughness 0.6, metallic 0.9 and occlusion 0.2 maps, exports
    # it as GLB with the shaping given and returns the file's document and binary chunk.
    def export_wall(self, shaping):
        scenes.empty_scene()
        maps = self.make_maps({"base_color": 0.5, "roughness": 0.6, "metallic": 0.9, "occlusion": 0.2})
        material = bpy.data.materials.new("Steel")
        shading.apply_maps(material, maps)
        scenes.add_box("Wall", (0, 0, 0), (2, 0.2, 3), "walls", material=material)
        path = self.path("scene", "building.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=True)
        params["materials"] = [{"name": "Steel"}]
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), remove_hidden_faces=False, **shaping)
        params["texture_budget"] = dict(scenes.TEXTURE_BUDGET)
        params["format"] = "glb"
        params["embed_textures"] = True
        for group in params["groups"]:
            group["file"] = os.path.splitext(group["file"])[0] + ".glb"
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_scene_unchanged()
        return read_glb(os.path.join(params["output_folder"], params["groups"][0]["file"]))

    # The settings nodes the GLB exporter adds for occlusion are gone again after the export.
    def assert_scene_unchanged(self):
        self.assertEqual([g.name for g in bpy.data.node_groups if g.name.lower().startswith("gltf")], [])
        for material in bpy.data.materials:
            if material.node_tree is not None:
                self.assertEqual([n.name for n in material.node_tree.nodes if n.type == "GROUP"], [], material.name)

    # Returns the pixels of the picture a texture index of the document points at, as rows by RGBA.
    def texture_pixels(self, document, binary, texture):
        image = document["images"][document["textures"][texture]["source"]]
        view = document["bufferViews"][image["bufferView"]]
        start = view.get("byteOffset", 0)
        path = self.path("read", "texture%d.png" % texture)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as handle:
            handle.write(binary[start:start + view["byteLength"]])
        return scenes.read_picture(path)[1]

    # Returns the one material of the file named Steel.
    def steel(self, document):
        found = [m for m in document["materials"] if m["name"] == "Steel"]
        self.assertEqual(len(found), 1)
        return found[0]

    # Without ORM packing the loose occlusion map becomes occlusionTexture, read from its red channel.
    def test_occlusion_map(self):
        document, binary = self.export_wall({"pack_orm": False})
        material = self.steel(document)
        self.assertIn("occlusionTexture", material)
        pixels = self.texture_pixels(document, binary, material["occlusionTexture"]["index"])
        self.assertTrue(np.allclose(pixels[:, :, 0], 0.2, atol=0.01), pixels[0, 0])
        rough = material["pbrMetallicRoughness"]["metallicRoughnessTexture"]["index"]
        pixels = self.texture_pixels(document, binary, rough)
        self.assertTrue(np.allclose(pixels[:, :, 2], 0.9, atol=0.01), pixels[0, 0])

    # With ORM packing the file holds the one ORM picture for occlusion, roughness and metallic, and its red,
    # green and blue are the three maps, so viewers read the same values as the separate maps.
    def test_orm_packing(self):
        document, binary = self.export_wall({"pack_orm": True})
        material = self.steel(document)
        pbr = material["pbrMetallicRoughness"]
        self.assertEqual(pbr.get("metallicFactor", 1.0), 1.0)
        self.assertEqual(pbr.get("roughnessFactor", 1.0), 1.0)
        texture = pbr["metallicRoughnessTexture"]["index"]
        self.assertEqual(material["occlusionTexture"]["index"], texture)
        pixels = self.texture_pixels(document, binary, texture)
        for index, wanted in enumerate((0.2, 0.6, 0.9)):
            self.assertTrue(np.allclose(pixels[:, :, index], wanted, atol=0.01), (index, pixels[0, 0]))


if __name__ == "__main__":
    unittest.main()
