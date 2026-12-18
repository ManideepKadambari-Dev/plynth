import json
import os

from cleanup_helpers import CleanupTest
from glb_helpers import GLB_MAGIC


class CleanupGlbTests(CleanupTest):
    # A cleanup with convert_glb writes asset.glb, its manifest and the pictures next to asset.blend in the same run.
    def test_the_glb_comes_with_the_cleanup(self):
        chair = self.copy_chair()
        result = self.cleanup(os.path.join(chair, "chair.obj"), "obj", convert_glb=True)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual([w for w in result["warnings"] if w["code"] == "glb_failed"], [])
        self.assert_result_valid(result)
        self.assertEqual(result["output"]["glb_file"], "asset.glb")
        self.assertEqual(result["output"]["glb_manifest_file"], "asset-glb.json")
        self.assertEqual(result["output"]["blend_file"], "asset.blend")
        self.assertEqual([w for w in result["warnings"] if w["code"] == "glb_failed"], [])
        with open(self.path("item", "asset.glb"), "rb") as handle:
            self.assertEqual(int.from_bytes(handle.read(4), "little"), GLB_MAGIC)
        with open(self.path("item", "asset-glb.json"), "r", encoding="utf-8") as handle:
            manifest = json.load(handle)
        self.assertEqual(manifest["converter"], "blend")
        self.assertTrue(manifest["meshes"])
        self.assertTrue(os.path.isfile(self.path("item", "asset.blend")))
        self.assertTrue(os.path.isdir(self.path("item", "textures")))

    # Without the switch nothing is written.
    def test_no_glb_without_the_switch(self):
        chair = self.copy_chair()
        result = self.cleanup(os.path.join(chair, "chair.obj"), "obj")
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("glb_file", result["output"])
        self.assertFalse(os.path.exists(self.path("item", "asset.glb")))
