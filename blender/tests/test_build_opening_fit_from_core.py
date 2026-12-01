import json
import os
import unittest

import bmesh
import bpy

import helpers
from build_helpers import BuildTest

CORE_COPY = os.path.join(helpers.REPO_FOLDER, "tests", "core", "data", "buildjob", "from_core_fit.json")


class OpeningFitFromCoreTests(BuildTest):
    # Writes a blend file with one collection holding a box of the given size, to library/<name>/asset.blend.
    def make_asset(self, name, size):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bm = bmesh.new()
        bmesh.ops.create_cube(bm, size=1.0)
        bmesh.ops.scale(bm, vec=size, verts=bm.verts)
        bmesh.ops.translate(bm, vec=(0.0, 0.0, size[2] / 2.0), verts=bm.verts)
        mesh = bpy.data.meshes.new(name)
        bm.to_mesh(mesh)
        bm.free()
        collection = bpy.data.collections.new(name)
        collection.objects.link(bpy.data.objects.new(name, mesh))
        path = self.path("library", name, "asset.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.data.libraries.write(path, {collection})
        bpy.ops.wm.read_factory_settings(use_empty=True)

    # Builds the fitting job core made, with a door and a window asset of the sizes core was given.
    def setUp(self):
        super().setUp()
        if not os.path.isfile(CORE_COPY):
            self.skipTest("from_core_fit.json has not been written yet")
        self.make_asset("door_a", (0.9, 0.05, 2.1))
        self.make_asset("win_a", (0.6, 0.05, 1.2))
        with open(CORE_COPY, "r", encoding="utf-8") as handle:
            text = handle.read()
        text = text.replace("@LIBRARY@", self.path("library").replace("\\", "/"))
        text = text.replace("@PROJECT@", self.path("project").replace("\\", "/"))
        self.params = json.loads(text)["params"]
        self.params["settings"]["bevel_width"] = 0.0
        self.result = self.build(self.params)

    # Every fit builds, the repeated window has two copies and no built fill is left.
    def test_builds_each_fit(self):
        self.assertTrue(self.result["ok"], self.result.get("error"))
        counts = self.result["output"]["counts"]
        self.assertEqual(counts["opening_assets"], 5)
        self.assertEqual(counts["fills"], 0)
        codes = [p["code"] for p in self.result["output"]["problems"]]
        self.assertNotIn("fill_asset_failed", codes)
        self.assertNotIn("opening_fit_ignored", codes)

    # The assets stand where core put them, across the wall at the depth it worked out.
    def test_assets_stand_where_core_put_them(self):
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        names = {obj.name: obj for obj in bpy.data.objects}
        for opening in self.params["floors"][0]["openings"]:
            placements = [opening["asset"]] + opening.get("asset_repeats", [])
            self.assertEqual(len(placements), 2 if opening["id"] == "o4" else 1)
            for k, placed in enumerate(placements):
                name = "%s_%s%s" % (placed["id"], opening["id"], "" if k == 0 else "_%d" % (k + 1))
                self.assertIn(name, names, sorted(names))
                for got, want in zip(names[name].location, placed["location"]):
                    self.assertAlmostEqual(got, want, places=5)


if __name__ == "__main__":
    unittest.main()
