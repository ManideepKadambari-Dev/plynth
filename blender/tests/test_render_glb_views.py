import os
import unittest

import bpy

import helpers
from plynth.tasks import convert_asset_glb


# A camera of the job.
def camera(name, position, target=(0.0, 0.0, 0.5), fov=50.0):
    return {"name": name, "position": list(position), "target": list(target), "fov_degrees": fov}


class RenderGlbViewsTest(helpers.TempFolderTest):
    # Writes a GLB of one cube on a floor slab with the converter and returns its path.
    def make_glb(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        collection = bpy.data.collections.new("block")
        bpy.context.scene.collection.children.link(collection)
        bpy.ops.mesh.primitive_cube_add(size=1.0, location=(0, 0, 0.5))
        obj = bpy.context.active_object
        obj.name = "Block"
        for owner in list(obj.users_collection):
            owner.objects.unlink(obj)
        collection.objects.link(obj)
        blend = self.path("lib", "block", "asset.blend")
        os.makedirs(os.path.dirname(blend), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=blend, compress=False)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        params = {"asset_id": "block", "asset_folder": self.path("lib", "block"), "source_file": blend,
                  "collection": "block", "output_folder": self.path("glb")}
        result = self.run_task("convert_asset_glb", params)
        self.assertTrue(result["ok"], result.get("error"))
        return self.path("glb", convert_asset_glb.GLB_NAME)

    def params(self, glb, cameras):
        return {"glb_file": glb, "output_folder": self.path("views"), "size": 64, "cameras": cameras}

    def test_each_camera_gives_a_picture_with_its_name(self):
        glb = self.make_glb()
        cameras = [camera("front", (0.0, -4.0, 1.0)), camera("corner", (3.0, -3.0, 2.0))]
        result = self.run_task("render_glb_views", self.params(glb, cameras), job_id="test-2")
        self.assertTrue(result["ok"], result.get("error"))
        self.assert_result_valid(result)
        self.assertEqual([p["camera"] for p in result["output"]["pictures"]], ["front", "corner"])
        for name in ("front", "corner"):
            self.assertTrue(os.path.getsize(self.path("views", name + ".png")) > 0)

    def test_the_block_is_seen_and_the_sky_is_not(self):
        glb = self.make_glb()
        result = self.run_task("render_glb_views", self.params(glb, [camera("front", (0.0, -4.0, 1.0))]),
                               job_id="test-2")
        self.assertTrue(result["ok"], result.get("error"))
        image = bpy.data.images.load(self.path("views", "front.png"))
        try:
            width = image.size[0]
            pixels = list(image.pixels)
            centre = (width // 2 * width + width // 2) * 4
            corner = 0
            self.assertNotEqual(pixels[centre:centre + 3], pixels[corner:corner + 3])
        finally:
            bpy.data.images.remove(image)

    def test_a_missing_glb_is_an_import_failure(self):
        result = self.run_task("render_glb_views", self.params(self.path("none.glb"), [camera("a", (0, -4, 1))]))
        self.assertEqual(result["error"]["code"], "import_failed")

    def test_a_repeated_camera_name_is_a_bad_job(self):
        glb = self.make_glb()
        cameras = [camera("a", (0.0, -4.0, 1.0)), camera("a", (3.0, -3.0, 2.0))]
        result = self.run_task("render_glb_views", self.params(glb, cameras), job_id="test-2")
        self.assertEqual(result["error"]["code"], "bad_job")


if __name__ == "__main__":
    unittest.main()
