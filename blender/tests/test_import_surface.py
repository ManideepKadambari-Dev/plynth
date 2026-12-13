import copy
import json
import os
import unittest

import bpy
import numpy as np

import helpers  # noqa: F401
from build_helpers import BuildTest, load_params
from cleanup_helpers import CleanupTest
from plynth.building import assets as build_assets
from plynth.importers import gltf as gltf_importer
from plynth.materials import read_pixels, write_png
from schema_check import load_schema, validate

SIZE = 32


# Writes a glTF file with one square of one material named Leaf, whose picture is green with an alpha that rises
# evenly from left to right, and returns its path. changes are put into the material's entry of the file, so a
# test can say how the alpha is used and whether both sides show.
def make_gltf(folder, **changes):
    os.makedirs(folder, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    pixels = np.zeros((SIZE, SIZE, 4), dtype=np.uint8)
    pixels[:, :, 1] = 200
    pixels[:, :, 3] = np.linspace(0, 255, SIZE).astype(np.uint8)[None, :]
    picture = os.path.join(folder, "leaf.png")
    write_png(picture, pixels)
    mesh = bpy.data.meshes.new("Leaf")
    mesh.from_pydata([(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)], [], [(0, 1, 2, 3)])
    layer = mesh.uv_layers.new(name="UVMap")
    for loop, uv in zip(layer.data, ((0, 0), (1, 0), (1, 1), (0, 1))):
        loop.uv = uv
    material = bpy.data.materials.new("Leaf")
    material.use_nodes = True
    tree = material.node_tree
    shader = next(node for node in tree.nodes if node.type == "BSDF_PRINCIPLED")
    image = tree.nodes.new("ShaderNodeTexImage")
    image.image = bpy.data.images.load(picture)
    tree.links.new(image.outputs["Color"], shader.inputs["Base Color"])
    tree.links.new(image.outputs["Alpha"], shader.inputs["Alpha"])
    material.surface_render_method = "BLENDED"
    mesh.materials.append(material)
    bpy.context.scene.collection.objects.link(bpy.data.objects.new("Leaf", mesh))
    path = os.path.join(folder, "leaf.gltf")
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLTF_SEPARATE")
    with open(path, "r", encoding="utf-8") as handle:
        document = json.load(handle)
    entry = document["materials"][0]
    for key in ("alphaMode", "alphaCutoff", "doubleSided"):
        entry.pop(key, None)
    entry.update(changes)
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(document, handle)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    return path.replace("\\", "/")


class DocumentTests(unittest.TestCase):
    DOCUMENT = {"materials": [
        {"name": "Cloth", "doubleSided": True},
        {"name": "Leaf", "alphaMode": "MASK", "alphaCutoff": 0.3, "doubleSided": True},
        {"name": "Fern", "alphaMode": "MASK"},
        {"name": "Smoke", "alphaMode": "BLEND", "doubleSided": False},
        {"name": "Odd", "alphaMode": "MASK", "alphaCutoff": "half"},
        {"name": "Plain", "alphaMode": "OPAQUE"},
        {"alphaMode": "BLEND"}]}

    # Each material is listed with only what the file says, and a mask without a cutoff gets glTF's own 0.5.
    def test_surface_notes(self):
        self.assertEqual(gltf_importer.surface_notes_of(self.DOCUMENT), {
            "Cloth": {"two_sided": True},
            "Leaf": {"two_sided": True, "alpha_mode": "mask", "alpha_cutoff": 0.3},
            "Fern": {"alpha_mode": "mask", "alpha_cutoff": 0.5},
            "Smoke": {"alpha_mode": "blend"},
            "Odd": {"alpha_mode": "mask", "alpha_cutoff": 0.5}})
        self.assertEqual(gltf_importer.surface_notes_of(None), {})


class SurfaceCleanupTests(CleanupTest):
    # Cleans the leaf written with the given material words and returns the entry of its material.
    def entry_of(self, **changes):
        result = self.cleanup(make_gltf(self.path("in"), **changes), "gltf", asset_id="leaf")
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(validate(result, load_schema("blender-result")), [])
        entries = result["output"]["material_maps"]
        self.assertEqual(len(entries), 1)
        return entries[0]

    # Returns the opacity map of the cleaned leaf as numbers from 0 to 1.
    def opacity(self, entry):
        return read_pixels(self.path("item", *entry["maps"]["opacity"]["file"].split("/")))[:, :, 0]

    # A mask keeps its cutoff as a number and the file's own alpha in the opacity map, so an engine cuts it where
    # the file says, and a double sided material says so and keeps both sides in Blender.
    def test_mask_keeps_cutoff_and_alpha(self):
        entry = self.entry_of(alphaMode="MASK", alphaCutoff=0.3, doubleSided=True)
        self.assertEqual(entry["alpha_mode"], "mask")
        self.assertAlmostEqual(entry["alpha_cutoff"], 0.3)
        self.assertIs(entry["two_sided"], True)
        alpha = self.opacity(entry)
        between = np.count_nonzero((alpha > 0.1) & (alpha < 0.9)) / float(alpha.size)
        self.assertGreater(between, 0.6, "the opacity map was cut instead of keeping the file's alpha")
        self.open_asset()
        self.assertFalse(bpy.data.materials["Leaf"].use_backface_culling)

    # A blended material is called blended and has no cutoff; one sided stays unsaid.
    def test_blend(self):
        entry = self.entry_of(alphaMode="BLEND")
        self.assertEqual(entry["alpha_mode"], "blend")
        self.assertNotIn("alpha_cutoff", entry)
        self.assertNotIn("two_sided", entry)

    # An opaque double sided material has no opacity map, so only its sides are noted.
    def test_opaque_double_sided(self):
        entry = self.entry_of(doubleSided=True)
        self.assertIs(entry["two_sided"], True)
        self.assertNotIn("alpha_mode", entry)
        self.assertIsNone(entry["maps"]["opacity"]["file"])

    # A file that says nothing leaves the entry as it always was.
    def test_nothing_said(self):
        entry = self.entry_of()
        for key in ("two_sided", "alpha_mode", "alpha_cutoff"):
            self.assertNotIn(key, entry)


class SurfaceBuildTests(BuildTest, CleanupTest):
    # A build passes what the asset's file said on to the materials file and keeps both sides in Blender.
    def test_build_carries_sides_and_alpha(self):
        result = self.cleanup(make_gltf(self.path("in"), alphaMode="MASK", alphaCutoff=0.3, doubleSided=True), "gltf",
                              asset_id="leaf")
        self.assertTrue(result["ok"], result["error"])
        entry = result["output"]["material_maps"][0]
        maps = {channel: (self.path("item", *found["file"].split("/")) if found["file"] else None)
                for channel, found in entry["maps"].items()}
        bpy.ops.wm.read_factory_settings(use_empty=True)
        params = copy.deepcopy(load_params("square_room"))
        params["assets"] = [{"id": "leaf", "blend_file": self.path("item", "asset.blend"), "collection": "leaf",
                             "materials": [{"name": "Leaf", "maps": maps, "two_sided": True, "alpha_mode": "mask",
                                            "alpha_cutoff": 0.3}]}]
        params["floors"][0]["items"].append({"id": "i1", "asset": "leaf", "location": [2.0, -2.0, 0.0],
                                             "rotation_z": 0.0, "size": {"width": 1.0, "depth": 0.1, "height": 1.0},
                                             "wall": None})
        built = self.build(params)
        self.assertTrue(built["ok"], built["error"])
        with open(self.path("build", "materials.json"), "r", encoding="utf-8") as handle:
            data = json.load(handle)
        self.assertEqual(validate(data, load_schema("build-materials")), [])
        leaf = next(m for m in data["materials"] if m.get("asset") == "leaf")
        self.assertIs(leaf["two_sided"], True)
        self.assertEqual(leaf["alpha_source"], "mask")
        self.assertAlmostEqual(leaf["alpha_cutoff"], 0.3)
        self.assertEqual(leaf["alpha_mode"], "blend")
        plain = next(m for m in data["materials"] if m.get("asset") is None)
        for key in ("two_sided", "alpha_source", "alpha_cutoff"):
            self.assertNotIn(key, plain)

    # An entry without an opacity map takes the sides only, and one that says nothing adds nothing.
    def test_add_source_surface(self):
        material = bpy.data.materials.new("Sides")
        material.use_backface_culling = True
        listed = {"maps": {"opacity": None}}
        build_assets.add_source_surface(listed, material, {"two_sided": True, "alpha_mode": "mask", "alpha_cutoff": 0.3})
        self.assertEqual(listed, {"maps": {"opacity": None}, "two_sided": True})
        self.assertFalse(material.use_backface_culling)
        bare = {"maps": {"opacity": "D:/a.png"}}
        build_assets.add_source_surface(bare, material, {})
        self.assertEqual(bare, {"maps": {"opacity": "D:/a.png"}})
        faded = {"maps": {"opacity": "D:/a.png"}}
        build_assets.add_source_surface(faded, material, {"alpha_mode": "blend"})
        self.assertEqual(faded["alpha_source"], "blend")
        self.assertNotIn("alpha_cutoff", faded)


if __name__ == "__main__":
    unittest.main()
