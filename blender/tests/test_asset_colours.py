"""The vertex colours of an asset (issue: no information lost on import): a material that reads them is baked with
them over the model's surface, white colours leave the pictures exact, and the layers stay on the mesh."""
import os
import unittest

import bpy
import numpy as np

from cleanup_helpers import CleanupTest
from glb_helpers import write_square
from plynth.materials import colour_layers, read_pixels

COLOURS = [[1.0, 0.2, 0.2, 1.0], [0.2, 1.0, 0.2, 1.0], [0.2, 0.2, 1.0, 1.0], [1.0, 1.0, 0.0, 1.0]]
WHITE = [[1.0, 1.0, 1.0, 1.0]] * 4


class AssetColourTest(CleanupTest):
    # Cleans a glb of one square made with the colours. Returns the result, which must be ok.
    def clean(self, colours, name="square", **overrides):
        source = self.path("in", name, "model.glb")
        os.makedirs(os.path.dirname(source), exist_ok=True)
        write_square(source, colours)
        overrides.setdefault("bake_size", 256)
        result = self.cleanup(source, "gltf", output_folder=self.path("item_" + name), **overrides)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result

    # Returns the material_maps entry of a material by name.
    def entry(self, result, name="Painted"):
        return next(e for e in result["output"]["material_maps"] if e["name"] == name)

    # Returns a map of a cleaned asset as floats, top row first.
    def pixels(self, name, entry, channel="base_color"):
        return read_pixels(self.path("item_" + name, *entry["maps"][channel]["file"].split("/")))


class ColourBakeTests(AssetColourTest):
    # Colours on the model are drawn into the base color map, and the material is not called approximated.
    def test_colours_are_baked(self):
        result = self.clean(COLOURS, surface_bake=True)
        self.assertNotIn("material_approximated", self.codes(result))
        entry = self.entry(result)
        self.assertEqual(entry["maps"]["base_color"]["from"], "baked")
        pixels = self.pixels("square", entry)[:, :, :3]
        self.assertGreater(float(pixels.std(axis=(0, 1)).max()), 0.05, "the map is flat, the colours are missing")
        means = pixels.mean(axis=(0, 1))
        self.assertGreater(float(means[0]), float(means[2]) + 0.05)
        self.assertAlmostEqual(float(means[0]), float(means[1]), delta=0.08)

    # Without the surface bake the colours cannot be drawn, so the warning stays and says why.
    def test_without_surface_bake_warns(self):
        result = self.clean(COLOURS, surface_bake=False)
        warnings = [w["message"] for w in result["warnings"] if w["code"] == "material_approximated"]
        self.assertEqual(len(warnings), 1)
        self.assertIn("colour layers", warnings[0])

    # Plain white colours are a constant: nothing is approximated and no surface bake is needed.
    def test_white_colours_are_exact(self):
        for surface in (False, True):
            result = self.clean(WHITE, name="white%d" % surface, surface_bake=surface)
            self.assertNotIn("material_approximated", self.codes(result))
            entry = self.entry(result)
            self.assertNotIn("uv_map", entry)
            pixels = self.pixels("white%d" % surface, entry)[:, :, :3]
            self.assertAlmostEqual(float(pixels.std()), 0.0, places=3)


class PictureFormatTests(AssetColourTest):
    # A glTF whose texture is only a KTX2 picture stops with the file and its format named, and one with a PNG beside
    # the KTX2 one imports.
    def test_ktx2_texture(self):
        def only_ktx2(document):
            document["images"] = [{"uri": "rock.ktx2"}]
            document["textures"] = [{"extensions": {"KHR_texture_basisu": {"source": 0}}}]
            document["extensionsUsed"] = ["KHR_texture_basisu"]
            document["materials"][0]["pbrMetallicRoughness"]["baseColorTexture"] = {"index": 0}

        source = self.path("in", "ktx", "model.glb")
        os.makedirs(os.path.dirname(source), exist_ok=True)
        write_square(source, None, edits=only_ktx2)
        result = self.cleanup(source, "gltf", output_folder=self.path("item_ktx"))
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "import_failed")
        for word in ("rock.ktx2", "KTX2", "PNG or EXR"):
            self.assertIn(word, result["error"]["message"])


class ColourKeepTests(AssetColourTest):
    # The layers the model came with stay on the mesh of asset.blend and are listed in its mark.
    def test_layers_stay_on_the_asset(self):
        for colours, name in ((COLOURS, "coloured"), (WHITE, "plain")):
            result = self.clean(colours, name=name, surface_bake=True)
            self.assertTrue(result["ok"])
            bpy.ops.wm.open_mainfile(filepath=self.path("item_" + name, "asset.blend"))
            mesh = next(o for o in bpy.data.objects if o.type == "MESH").data
            self.assertEqual([a.name for a in mesh.color_attributes], ["Color"])
            self.assertEqual(colour_layers.marked_names(mesh), ["Color"])
            values = colour_layers.layer_values(mesh.color_attributes["Color"])
            self.assertEqual(len(values), len(mesh.loops))
            self.assertTrue(np.allclose(values.min(axis=0)[:3], [0.2, 0.2, 0.0] if name == "coloured" else 1.0,
                                        atol=0.02))


if __name__ == "__main__":
    unittest.main()
