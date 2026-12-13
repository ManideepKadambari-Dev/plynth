import json
import os
import struct
import unittest
import zipfile

import bpy

import helpers  # noqa: F401
from cleanup_helpers import CleanupTest

# What a model site writes into the asset block of a glTF. The names are made up.
EXTRAS = {
    "author": "Tessa Maker (https://models.example/tessa)",
    "license": "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)",
    "source": "https://models.example/3d-models/old-crate-0123abcd",
    "title": "Old Crate",
}
LICENSE_TXT = """Model Information:
* title:\tOld Crate
* source:\thttps://models.example/3d-models/old-crate-0123abcd
* author:\tTessa Maker (https://models.example/tessa)

Model License:
* license type:\tCC-BY-NC-4.0 (http://creativecommons.org/licenses/by-nc/4.0/)
* requirements:\tAuthor must be credited. No commercial use.
"""


# Rewrites the JSON part of a GLB file with a change made to its document, keeping the binary part.
def patch_glb(path, change):
    with open(path, "rb") as handle:
        data = handle.read()
    length = struct.unpack("<I", data[12:16])[0]
    document = json.loads(data[20:20 + length].decode("utf-8"))
    change(document)
    text = json.dumps(document).encode("utf-8")
    text += b" " * ((4 - len(text) % 4) % 4)
    rest = data[20 + length:]
    body = struct.pack("<II", len(text), 0x4E4F534A) + text + rest
    with open(path, "wb") as handle:
        handle.write(b"glTF" + struct.pack("<II", 2, 12 + len(body)) + body)


class SourceInfoTests(CleanupTest):
    def setUp(self):
        super().setUp()
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.mesh.primitive_cube_add(size=0.5, location=(0, 0, 0.25))

    # Exports the cube as a GLB into a folder of the input area and returns its path.
    def make_glb(self, folder, extras=None):
        path = self.path("in", folder, "scene.glb")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.export_scene.gltf(filepath=path, export_format="GLB")
        if extras is not None:
            patch_glb(path, lambda document: document["asset"].update({"extras": extras, "copyright": "2024 Tessa"}))
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return path

    # A GLB whose asset block carries a model site's extras reports them, word for word.
    def test_glb_extras(self):
        result = self.cleanup(self.make_glb("glb", EXTRAS), "gltf")
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        self.assertEqual(result["output"]["source_info"], {
            "title": "Old Crate",
            "author": "Tessa Maker (https://models.example/tessa)",
            "license_text": "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)",
            "license_url": "http://creativecommons.org/licenses/by/4.0/",
            "source_url": "https://models.example/3d-models/old-crate-0123abcd",
            "copyright": "2024 Tessa",
            "file": "scene.glb",
        })

    # A GLB that says nothing has no source_info, and a license beside a lone file is not read.
    def test_nothing_said(self):
        path = self.make_glb("plain")
        with open(self.path("in", "plain", "license.txt"), "w", encoding="utf-8") as handle:
            handle.write(LICENSE_TXT)
        result = self.cleanup(path, "gltf")
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("source_info", result["output"])

    # The same folder, picked as a folder, is searched: its license.txt fills the notes.
    def test_picked_folder(self):
        path = self.make_glb("picked")
        with open(self.path("in", "picked", "License.txt"), "w", encoding="utf-8") as handle:
            handle.write(LICENSE_TXT)
        result = self.cleanup(path, "gltf", source_folder=self.path("in", "picked"))
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        found = result["output"]["source_info"]
        self.assertEqual(found["title"], "Old Crate")
        self.assertEqual(found["license_text"], "CC-BY-NC-4.0 (http://creativecommons.org/licenses/by-nc/4.0/)\n"
                                                "Author must be credited. No commercial use.")
        self.assertEqual(found["license_url"], "http://creativecommons.org/licenses/by-nc/4.0/")
        self.assertEqual(found["file"], "License.txt")

    # A zip is searched too. The model's own extras come first and the license file fills the rest.
    def test_zip(self):
        glb = self.make_glb("zipped", {"title": "Crate from the file"})
        archive = self.path("in", "crate.zip")
        with zipfile.ZipFile(archive, "w") as handle:
            handle.write(glb, "crate/scene.glb")
            handle.writestr("crate/license.txt", LICENSE_TXT)
        result = self.cleanup(archive, "zip")
        self.assertTrue(result["ok"], result["error"])
        found = result["output"]["source_info"]
        self.assertEqual(found["title"], "Crate from the file")
        self.assertEqual(found["author"], "Tessa Maker (https://models.example/tessa)")
        self.assertEqual(found["file"], "crate/license.txt")

    # A USD layer's custom data is read without opening the stage.
    def test_usd_layer(self):
        try:
            from pxr import Sdf
        except ImportError:
            self.skipTest("This Blender has no USD library for Python")
        path = self.path("in", "usd", "crate.usda")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.usd_export(filepath=path)
        layer = Sdf.Layer.FindOrOpen(path)
        layer.customLayerData = {"copyright": "2024 Tessa Maker", "license": "CC0-1.0"}
        layer.Save()
        del layer
        bpy.ops.wm.read_factory_settings(use_empty=True)
        result = self.cleanup(path, "usd")
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(result["output"]["source_info"],
                         {"license_text": "CC0-1.0", "copyright": "2024 Tessa Maker", "file": "crate.usda"})

    # A source folder that is not text is a bad job.
    def test_bad_folder(self):
        result = self.cleanup(self.make_glb("bad"), "gltf", source_folder=7)
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "bad_job")


if __name__ == "__main__":
    unittest.main()
