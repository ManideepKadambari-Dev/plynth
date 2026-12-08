import os
import unittest

import bpy

from export_helpers import ExportTest
from plynth import scene
from plynth.exporters import glb_read

# Issue 184. The GLB exporter: one file per group with its pictures inside and no Textures folder, every object by
# its plain name with its plynth extras, the sofas sharing one mesh, and read back by Blender's glTF importer with
# the same objects and their pictures.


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


if __name__ == "__main__":
    unittest.main()
