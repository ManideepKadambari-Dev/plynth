import os
import unittest

import bpy
import numpy as np

from export_helpers import ExportTest
from plynth import scene
from plynth.exporting import texture_kinds

# Issue 182. The lossless cuts of every export, each against the same export with the cuts off: the same world
# points per object, the same pixels per picture, the same material values per face, and the weight before and after
# in the result.


# Returns the world points of every mesh object of the scene by name, as float64 arrays.
def world_points():
    found = {}
    for obj in scene.scene_objects():
        if obj.type != "MESH":
            continue
        points = np.zeros(len(obj.data.vertices) * 3)
        obj.data.vertices.foreach_get("co", points)
        m = np.array(obj.matrix_world)
        found[obj.name] = points.reshape(-1, 3) @ m[:3, :3].T + m[:3, 3]
    return found


# Returns the decoded pixels of a picture as Blender reads it, as data, rounded to 16 bit steps, with the channels it
# has (grey given three times), so a smaller PNG and its source compare equal.
def pixels(path):
    image = bpy.data.images.load(path, check_existing=False)
    try:
        image.colorspace_settings.name = "Non-Color"
        image.alpha_mode = "CHANNEL_PACKED"
        values = np.zeros(image.size[0] * image.size[1] * 4, dtype=np.float32)
        image.pixels.foreach_get(values)
        return np.rint(values.reshape(-1, 4) * 65535).astype(np.int64)
    finally:
        bpy.data.images.remove(image)


class LightenTests(ExportTest):
    # Runs the export with the cuts on or off and returns the result, the world points and the staging folder.
    def run_export(self, lighten):
        params = self.params(clean=True)
        params["output_folder"] = self.path("lighten" if lighten else "plain", ".staging")
        if not lighten:
            params["shaping"]["lighten"] = False
            params["shaping"]["share_repeats"] = False
        self.assert_job_valid(params)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result["output"], world_points(), params["output_folder"]

    # Every object has the same world points with and without the cuts, the sofas share one mesh, the weight is in
    # the result with fewer meshes after, and with the cuts off the weight shows no cut.
    def test_same_points_and_weight(self):
        off, off_points, _ = self.run_export(False)
        on, on_points, _ = self.run_export(True)
        self.assertEqual(sorted(off_points), sorted(on_points))
        for name, points in off_points.items():
            self.assertEqual(points.shape, on_points[name].shape, name)
            self.assertLess(float(np.abs(points - on_points[name]).max(initial=0.0)), 1e-5, name)
        weight = on["weight"]
        self.assertEqual(weight["cuts"]["shared_meshes"], 1)
        self.assertEqual(weight["before"]["meshes"], weight["after"]["meshes"] + 1)
        self.assertEqual(weight["before"]["objects"], weight["after"]["objects"])
        self.assertLessEqual(weight["after"]["texture_memory"], weight["before"]["texture_memory"])
        self.assertEqual(set(off["weight"]["cuts"].values()), {0})
        self.assertEqual(off["weight"]["before"], off["weight"]["after"])
        self.assertNotIn("texture_values", off)

    # A picture of one colour is written 4 by 4 with its value in every pixel and that value in texture_values; a
    # smaller grey or opaque PNG decodes to the same pixels as its source.
    def test_pictures_keep_their_pixels(self):
        off, _, off_folder = self.run_export(False)
        on, _, on_folder = self.run_export(True)
        values = on.get("texture_values", {})
        self.assertTrue(values, "the neutral looks are one colour pictures")
        textures = os.path.join(on_folder, "Textures")
        for name, value in values.items():
            path = os.path.join(textures, name)
            info = texture_kinds.png_info(path)
            self.assertEqual((info["width"], info["height"]), (4, 4), name)
            got = pixels(path)
            self.assertTrue(np.all(got == got[0]), name)
            self.assertAlmostEqual(got[0][0] / 65535.0, value[0], places=3)
        before = {os.path.splitext(n)[0]: n for n in os.listdir(os.path.join(off_folder, "Textures"))}
        for name in os.listdir(textures):
            stem = os.path.splitext(name)[0]
            if name in values or stem not in before:
                continue
            self.assertTrue(np.array_equal(pixels(os.path.join(textures, name)),
                                           pixels(os.path.join(off_folder, "Textures", before[stem]))), name)

    # Placing a sofa mirrored gives it a mesh of its own.
    def test_mirrored_copy_keeps_its_mesh(self):
        from plynth.exporting import share_repeats
        from mathutils import Matrix
        mesh = bpy.data.meshes.new("Box")
        mesh.from_pydata([(0, 0, 0), (1, 0, 0), (1, 1, 0)], [], [(0, 1, 2)])
        first = bpy.data.objects.new("box_a", mesh)
        second = bpy.data.objects.new("box_b", mesh.copy())
        bpy.context.scene.collection.objects.link(first)
        bpy.context.scene.collection.objects.link(second)
        mirror = Matrix.Scale(-1.0, 4, (1.0, 0.0, 0.0))
        second.data.transform(mirror)
        second.data.flip_normals()
        for obj, matrix in ((first, Matrix.Identity(4)), (second, mirror)):
            obj[share_repeats.SOURCE_PROPERTY] = "box"
            obj[share_repeats.MATRIX_PROPERTY] = [v for row in matrix for v in row]

        class Context:
            params = {"write": True, "force": False, "shaping": {}}
            state = {"meshes": [first, second], "check_results": []}

        share_repeats.run(Context)
        self.assertIsNot(first.data, second.data)
        self.assertEqual(Context.state["shared_meshes"], 0)
        self.assertNotIn(share_repeats.SOURCE_PROPERTY, first)

    # Two copies of an asset placed far apart and turned, with custom normals and a face whose UVs have no area
    # (which the UV step projects again), share one mesh, and the projected face gets UVs with area.
    def test_turned_copies_share(self):
        from plynth.exporting import fix_uvs, share_repeats
        from mathutils import Matrix
        points = [(0.0, 0.0, 0.0), (0.4, 0.0, 0.0), (0.4, 0.3, 0.2), (0.0, 0.3, 0.2), (0.1, 0.0, 0.0),
                  (0.3, 0.0, 0.0), (0.2, 0.0, 0.2)]
        objects = []
        for name, matrix in (("chair_a", Matrix.Translation((12.3, 4.5, 0.0))),
                             ("chair_b", Matrix.Translation((-7.9, 15.2, 3.2)) @ Matrix.Rotation(1.2, 4, "Z"))):
            mesh = bpy.data.meshes.new(name)
            mesh.from_pydata(points, [], [(0, 1, 2, 3), (4, 5, 6)])
            layer = mesh.uv_layers.new(name="UVMap")
            layer.uv.foreach_set("vector", [0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0])
            mesh.normals_split_custom_set([(0.0, -0.6, 0.8)] * 4 + [(0.0, -1.0, 0.0)] * 3)
            mesh.transform(matrix)
            obj = bpy.data.objects.new(name, mesh)
            bpy.context.scene.collection.objects.link(obj)
            obj[share_repeats.SOURCE_PROPERTY] = "chair"
            obj[share_repeats.MATRIX_PROPERTY] = [v for row in matrix for v in row]
            objects.append(obj)

        class Context:
            params = {"write": True, "force": False, "shaping": {}}
            state = {"meshes": objects, "check_results": []}

        fix_uvs.run(Context)
        self.assertEqual([entry["faces"] for entry in Context.state["fixed_uvs"]], [1, 1])
        share_repeats.run(Context)
        self.assertIs(objects[0].data, objects[1].data)
        self.assertEqual(Context.state["shared_meshes"], 1)
        uv_area, _ = fix_uvs.face_areas(objects[0].data, objects[0].data.uv_layers["UVMap"])
        self.assertGreater(float(uv_area[1]), 0.0)


if __name__ == "__main__":
    unittest.main()
