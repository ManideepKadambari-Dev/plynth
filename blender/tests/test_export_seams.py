import copy
import os
import unittest

import bpy

import budget_helpers as scenes
from export_helpers import ExportTest
from plynth.quality import topology


class SeamTests(ExportTest):
    # Saves the scene as a building.blend of its own and runs the export on it, with hidden face removal off so every
    # face stays to be looked at.
    def run_scene(self):
        path = self.path("scene", "building.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=True)
        params["materials"] = []
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), remove_hidden_faces=False)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        return result["output"]

    # Returns the points of an object in world space, rounded to a tenth of a millimetre.
    def points(self, name):
        obj = bpy.data.objects[name]
        return {tuple(round(c, 4) for c in obj.matrix_world @ v.co) for v in obj.data.vertices}

    # Two walls meet under one slab: the slab's band runs corner to corner, so its bottom edges get a point where
    # the walls meet and no crack can open there. The walls keep their points and faces. The three slab faces that
    # got a point are cut into triangles (four for the bottom, three for each side), so no triangle runs along the
    # three points in a line, and none is a sliver.
    def test_slab_edge_split_at_wall_joint(self):
        scenes.empty_scene()
        scenes.add_box("Wall_A", (0.0, 0.0, 0.0), (2.0, 0.2, 3.0), "walls")
        scenes.add_box("Wall_B", (2.0, 0.0, 0.0), (4.0, 0.2, 3.0), "walls")
        scenes.add_box("Slab", (0.0, 0.0, 3.0), (4.0, 0.2, 3.2), "slab")
        self.run_scene()
        points = self.points("Slab")
        self.assertIn((2.0, 0.0, 3.0), points)
        self.assertIn((2.0, 0.2, 3.0), points)
        self.assertEqual(len(bpy.data.objects["Slab"].data.vertices), 10)
        self.assertEqual(len(bpy.data.objects["Wall_A"].data.vertices), 8)
        self.assertEqual(len(bpy.data.objects["Wall_B"].data.vertices), 8)
        slab = bpy.data.objects["Slab"].data
        self.assertEqual(len(slab.polygons), 13)
        self.assertEqual(sorted(len(face.vertices) for face in slab.polygons), [3] * 10 + [4] * 3)
        self.assertEqual(len(bpy.data.objects["Wall_A"].data.polygons), 6)
        for name in ("Slab", "Wall_A", "Wall_B"):
            self.assertEqual(topology.slivers_of(bpy.data.objects[name].data), 0, name)
        slab.calc_loop_triangles()
        self.assertTrue(all(tri.area > 1e-6 for tri in slab.loop_triangles))

    # A slab a few micrometres off the wall below: the corners of the two are moved together, so they meet exactly.
    def test_near_points_meet(self):
        scenes.empty_scene()
        scenes.add_box("Wall", (0.0, 0.0, 0.0), (4.0, 0.2, 3.0), "walls")
        scenes.add_box("Slab", (0.000004, 0.0, 3.000003), (4.0, 0.2, 3.2), "slab")
        self.run_scene()
        wall = bpy.data.objects["Wall"]
        slab = bpy.data.objects["Slab"]
        corners = {tuple(wall.matrix_world @ v.co) for v in wall.data.vertices}
        low = [tuple(slab.matrix_world @ v.co) for v in slab.data.vertices if (slab.matrix_world @ v.co).z < 3.1]
        self.assertEqual(len(low), 4)
        for point in low:
            self.assertIn(point, corners)

    # Items and catalog assets are left as they are.
    def test_other_kinds_untouched(self):
        scenes.empty_scene()
        scenes.add_box("Wall_A", (0.0, 0.0, 0.0), (2.0, 0.2, 3.0), "walls")
        scenes.add_box("Wall_B", (2.0, 0.0, 0.0), (4.0, 0.2, 3.0), "walls")
        scenes.add_box("Shelf", (0.0, 0.0, 3.0), (4.0, 0.2, 3.2), "item", asset="shelf")
        self.run_scene()
        self.assertEqual(len(bpy.data.objects["Shelf"].data.vertices), 8)


if __name__ == "__main__":
    unittest.main()
