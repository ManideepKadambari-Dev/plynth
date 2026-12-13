"""The vertex colours an asset came with stay in the exported files, behind the layers Plynth writes itself."""
import copy
import os
import unittest

import bpy
import numpy as np

import budget_helpers as scenes
from export_helpers import ExportTest
from plynth.materials import colour_layers


class ColourExportTests(ExportTest):
    # Adds a box with the colour layers given, a marked one for each name in model, and an unmarked "Stray" when asked.
    def add_prop(self, name, low, high, model=("Paint",), stray=False, own=(), mark=True):
        obj = scenes.add_box(name, low, high, "item", asset="chair")
        mesh = obj.data
        for layer in list(model) + (["Stray"] if stray else []) + list(own):
            attribute = mesh.color_attributes.new(layer, "FLOAT_COLOR", "CORNER")
            attribute.data.foreach_set("color", np.tile([0.25, 0.5, 0.75, 1.0], len(mesh.loops)))
        if mark:
            mesh[colour_layers.MARK] = '["%s"]' % '", "'.join(model) if model else "[]"
        return obj

    # Saves the scene and returns job params for it with the profile.
    def scene_params(self, profile):
        path = self.path("scene", "building.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=True, profile=profile)
        params["materials"] = []
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), remove_hidden_faces=False)
        return params

    # Exports with the profile and returns the colour layer names of each exported mesh, by object.
    def exported_layers(self, profile):
        result = self.export(params=self.scene_params(profile))
        self.assertTrue(result["ok"], result["error"])
        scenes.empty_scene()
        found = [n for n in os.listdir(self.path("export", ".staging")) if n.lower().endswith(".fbx")]
        bpy.ops.import_scene.fbx(filepath=self.path("export", ".staging", found[0]))
        return [[a.name for a in o.data.color_attributes] for o in bpy.data.objects if o.type == "MESH"]

    # A layer the model came with stays in the file and one nothing marks goes, as before.
    def test_marked_layers_stay(self):
        scenes.empty_scene()
        self.add_prop("Chair", (0, 0, 0), (1, 1, 1), stray=True)
        layers = self.exported_layers("plain")
        self.assertEqual(layers, [["Paint"]])

    # Plynth's layers come first in the plain file, the model's after them, with the values unchanged.
    def test_own_layers_first(self):
        scenes.empty_scene()
        obj = self.add_prop("Chair", (0, 0, 0), (1, 1, 1), own=("Plynth_Weathering",))
        before = [a.name for a in obj.data.color_attributes]
        self.assertEqual(before, ["Paint", "Plynth_Weathering"])
        layers = self.exported_layers("plain")
        self.assertEqual(layers, [["Plynth_Weathering", "Paint"]])
        mesh = next(o for o in bpy.data.objects if o.type == "MESH").data
        values = colour_layers.layer_values(mesh.color_attributes["Paint"])
        self.assertTrue(np.allclose(values, [0.25, 0.5, 0.75, 1.0], atol=0.01))

    # The Unreal file keeps the model's layers only while none of Plynth's is there for the engine to read first.
    def test_unreal_reads_the_first_layer(self):
        scenes.empty_scene()
        self.add_prop("Chair", (0, 0, 0), (1, 1, 1))
        self.assertEqual(self.exported_layers("unreal"), [["Paint"]])
        scenes.empty_scene()
        self.add_prop("Chair", (0, 0, 0), (1, 1, 1), own=("Plynth_Weathering",))
        self.assertEqual(self.exported_layers("unreal"), [["Plynth_Weathering"]])


if __name__ == "__main__":
    unittest.main()
