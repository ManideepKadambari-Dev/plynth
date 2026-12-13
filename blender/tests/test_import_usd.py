"""Imports of USD files: the stage's units and up axis, and a file Blender itself wrote with a material and a
picture. Every source file is made by the test itself."""
import os

import bpy
import numpy as np

from cleanup_helpers import CleanupTest
from plynth.materials import read_pixels, to_bytes, write_png

# A box 100 wide, 200 high and 50 deep in centimetres, with Y up.
BOX_USDA = """#usda 1.0
(
    defaultPrim = "Root"
    metersPerUnit = 0.01
    upAxis = "Y"
)

def Xform "Root"
{
    def Mesh "Box"
    {
        int[] faceVertexCounts = [4, 4, 4, 4, 4, 4]
        int[] faceVertexIndices = [0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4, 1, 2, 6, 5, 2, 3, 7, 6, 3, 0, 4, 7]
        point3f[] points = [(-50, 0, -25), (50, 0, -25), (50, 200, -25), (-50, 200, -25), (-50, 0, 25), (50, 0, 25), (50, 200, 25), (-50, 200, 25)]
        uniform token subdivisionScheme = "none"
    }
}
"""


class UsdImportTests(CleanupTest):
    # Starts from an empty scene.
    def setUp(self):
        super().setUp()
        bpy.ops.wm.read_factory_settings(use_empty=True)

    # A stage in centimetres with Y up arrives in metres, standing up: 1 m wide, 0.5 m deep and 2 m high.
    def test_units_and_up_axis(self):
        path = self.path("in", "box.usda")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as handle:
            handle.write(BOX_USDA)
        result = self.cleanup(path, "usd")
        self.assertTrue(result["ok"], result["error"])
        size = result["output"]["size"]
        self.assertAlmostEqual(size["width"], 1.0, places=4)
        self.assertAlmostEqual(size["depth"], 0.5, places=4)
        self.assertAlmostEqual(size["height"], 2.0, places=4)
        self.assertEqual(result["output"]["triangles"], 12)
        self.assertNotIn("scale_suspicious", self.codes(result))

    # A USD file with a material that reads a picture keeps the picture as its base color map, copied as it is
    # though the importer reads it through a UV node, and its UVs.
    def test_material_and_picture(self):
        folder = self.path("in")
        os.makedirs(folder, exist_ok=True)
        picture = os.path.join(folder, "paint.png")
        pixels = np.zeros((16, 16, 3), dtype=np.uint8)
        pixels[:, :8] = (200, 40, 30)
        pixels[:, 8:] = (30, 60, 200)
        write_png(picture, pixels)
        mesh = bpy.data.meshes.new("Panel")
        mesh.from_pydata([(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)], [], [(0, 1, 2, 3)])
        layer = mesh.uv_layers.new(name="UVMap")
        for index, uv in enumerate(((0, 0), (1, 0), (1, 1), (0, 1))):
            layer.uv[index].vector = uv
        material = bpy.data.materials.new("Paint")
        material.use_nodes = True
        tree = material.node_tree
        shader = next(node for node in tree.nodes if node.type == "BSDF_PRINCIPLED")
        image = tree.nodes.new("ShaderNodeTexImage")
        image.image = bpy.data.images.load(picture)
        tree.links.new(image.outputs["Color"], shader.inputs["Base Color"])
        shader.inputs["Roughness"].default_value = 0.3
        mesh.materials.append(material)
        obj = bpy.data.objects.new("Panel", mesh)
        bpy.context.scene.collection.objects.link(obj)
        path = os.path.join(folder, "panel.usdc")
        bpy.ops.wm.usd_export(filepath=path)
        bpy.ops.wm.read_factory_settings(use_empty=True)

        result = self.cleanup(path, "usd")
        self.assertTrue(result["ok"], result["error"])
        output = result["output"]
        self.assertEqual(output["materials"], ["Paint"])
        entry = output["material_maps"][0]
        self.assertEqual(entry["maps"]["base_color"]["from"], "file")
        made = read_pixels(os.path.join(self.path("item"), *entry["maps"]["base_color"]["file"].split("/")))
        self.assertTrue(np.array_equal(to_bytes(made)[:, :, :3], pixels))
        self.assertNotIn("uv_map", entry)
        self.assertEqual(entry["maps"]["roughness"]["detail"], "0.3")
        self.assertAlmostEqual(output["size"]["width"], 1.0, places=4)
        self.assertAlmostEqual(output["size"]["height"], 1.0, places=4)

    # A zip that holds one USD file is read like the file.
    def test_zip_preference_knows_usd(self):
        from plynth.importers import zip as zip_importer
        self.assertEqual(zip_importer.pick_model(["a/chair.usdz", "a/notes.txt"]), "a/chair.usdz")
        self.assertEqual(zip_importer.pick_model(["chair.usda", "chair.obj"]), "chair.usda")
        self.assertEqual(zip_importer.pick_model(["chair.fbx", "chair.usd"]), "chair.fbx")
