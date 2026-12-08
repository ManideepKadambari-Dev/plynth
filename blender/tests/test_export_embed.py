import os
import unittest

import bpy

from export_helpers import ExportTest
from plynth import scene

# Issue 183. The plain FBX with its textures inside: one file and no Textures folder, read back by Blender's FBX
# importer with every picture packed in the file and the same objects as the FBX with its textures beside it; the
# picture names inside name no Textures folder of this machine.


class EmbedTests(ExportTest):
    # Exports the clean fixture as FBX with or without the textures inside; returns the output and the folder.
    def export_fbx(self, embed):
        params = self.params(clean=True)
        params["output_folder"] = self.path("embedded" if embed else "beside", ".staging")
        if embed:
            params["embed_textures"] = True
        self.assert_job_valid(params)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result["output"], params["output_folder"]

    # The export is one FBX file holding every picture, with the same objects as the one with Textures beside it.
    def test_one_file(self):
        output, staging = self.export_fbx(True)
        names = sorted(o.name for o in scene.scene_objects() if o.type == "MESH")
        self.assertEqual(sorted(os.listdir(staging)), ["Square.fbx"])
        self.assertTrue(output["textures"])
        with open(os.path.join(staging, "Square.fbx"), "rb") as handle:
            data = handle.read()
        self.assertNotIn(os.path.join(staging, "Textures").replace("\\", "/").encode("utf-8"),
                         data.replace(b"\\", b"/"))
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.fbx(filepath=os.path.join(staging, "Square.fbx"))
        self.assertEqual(sorted(o.name for o in bpy.data.objects if o.type == "MESH"), names)
        images = [i for i in bpy.data.images if i.type == "IMAGE"]
        self.assertTrue(images)
        for image in images:
            self.assertIsNotNone(image.packed_file, image.name)

    # Without the option the textures stay beside the file, as before.
    def test_textures_beside(self):
        output, staging = self.export_fbx(False)
        self.assertIn("Textures", os.listdir(staging))
        self.assertEqual(sorted(os.listdir(os.path.join(staging, "Textures"))), sorted(output["textures"]))


if __name__ == "__main__":
    unittest.main()
