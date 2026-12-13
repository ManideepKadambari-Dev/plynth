import os
import unittest
from unittest import mock

import bmesh
import bpy

import export_helpers
from export_helpers import ExportTest
from plynth import scene
from plynth.exporting import far_proxy

FAR = {"file": "Square_Far.fbx", "texture": "Square_Far_BaseColor.png", "texture_size": 256, "triangles": 200,
       "distance": 150.0}


class FarProxyTests(ExportTest):
    # Returns the plain export params with the far version asked for.
    def far_params(self, profile=None, **changes):
        params = self.params(clean=True, profile=profile)
        params["far_proxy"] = dict(FAR, **changes)
        return params

    # The job with a far_proxy section matches the job schema.
    def test_job_valid(self):
        self.assert_job_valid(self.far_params())

    # A job without the section writes no far files and no far entry in the result.
    def test_not_asked(self):
        result = self.export(clean=True)
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("far_proxy", result["output"])
        self.assertNotIn("Square_Far.fbx", self.files_under(self.path("export", ".staging")))

    # The far file and its picture are written, within the triangle limit, and the building is left as it was.
    def test_far_proxy_written(self):
        result = self.export(params=self.far_params())
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        far = result["output"]["far_proxy"]
        self.assertIsNotNone(far)
        self.assertEqual(far["file"], "Square_Far.fbx")
        self.assertEqual(far["texture"], "Square_Far_BaseColor.png")
        self.assertEqual(far["texture_size"], 256)
        self.assertGreater(far["triangles"], 0)
        self.assertLessEqual(far["triangles"], FAR["triangles"])
        self.assertGreater(far["source_triangles"], 0)
        self.assertEqual(far["distance"], 150.0)
        files = self.files_under(self.path("export", ".staging"))
        self.assertIn("Square_Far.fbx", files)
        self.assertIn("Textures/Square_Far_BaseColor.png", files)
        self.assertEqual([c["id"] for c in result["output"]["checks"] if c["status"] == "fail"], [])
        self.assertNotIn("far_proxy", [c["id"] for c in result["output"]["checks"]])
        # No object of the far version is left in the scene, and the group files hold what they held.
        after = sorted(o.name for o in scene.scene_objects())
        self.assertEqual([n for n in after if "far" in n.lower()], [])
        names = export_helpers.read_names(self.path("export", ".staging", "Square_Far.fbx"))
        self.assertEqual(names, ["Square_Far"])

    # The unreal profile names the far mesh with the engine prefix.
    def test_far_proxy_unreal(self):
        result = self.export(params=self.far_params(profile="unreal"))
        self.assertTrue(result["ok"], result["error"])
        self.assertIsNotNone(result["output"]["far_proxy"])
        names = export_helpers.read_names(self.path("export", ".staging", "Square_Far.fbx"))
        self.assertEqual(names, ["SM_Square_Far"])

    # A job that only checks writes no far version.
    def test_check_only(self):
        params = self.far_params()
        params["write"] = False
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assertIsNone(result["output"]["far_proxy"])
        self.assertNotIn("Square_Far.fbx", self.files_under(self.path("export", ".staging")))

    # A fault while making the far version leaves it out with a warning and the export still passes.
    def test_fault_is_a_warning(self):
        with mock.patch.object(far_proxy, "bake", side_effect=RuntimeError("no Cycles")):
            result = self.export(params=self.far_params())
        self.assertTrue(result["ok"], result["error"])
        output = result["output"]
        self.assertTrue(output["written"])
        self.assertIsNone(output["far_proxy"])
        warning = [c for c in output["checks"] if c["id"] == "far_proxy"]
        self.assertEqual(len(warning), 1)
        self.assertEqual(warning[0]["status"], "warning")
        self.assertIn("no Cycles", warning[0]["message"])
        self.assertNotIn("Square_Far.fbx", self.files_under(self.path("export", ".staging")))
        self.assertEqual([n for n in (o.name for o in scene.scene_objects()) if "far" in n.lower()], [])

    # Builds a mesh of quads standing in a row along the wall at y 5, each in the material of the same number.
    def quad_row(self, materials):
        mesh = bpy.data.meshes.new("glow_test")
        editor = bmesh.new()
        for index, _ in enumerate(materials):
            x = index * 10.0
            points = [editor.verts.new(p) for p in ((x, 5.0, 1.0), (x + 1.0, 5.0, 1.0), (x + 1.0, 5.0, 2.0),
                                                     (x, 5.0, 2.0))]
            face = editor.faces.new(points)
            face.material_index = index
        editor.to_mesh(mesh)
        editor.free()
        for material in materials:
            mesh.materials.append(material)
        return mesh

    # The glass faces get a lit value and the glass flag, the rest zero, and a pane of two touching faces one value.
    def test_paint_glow(self):
        glass = bpy.data.materials.new("Clear glass")
        brick = bpy.data.materials.new("Brick")
        marked = bpy.data.materials.new("Pane")
        marked["plynth_glass"] = True
        mesh = self.quad_row([glass, brick, marked])
        try:
            far_proxy.paint_glow(mesh, (0.0, 0.0, 0.0))
            layer = mesh.attributes[far_proxy.GLOW_ATTRIBUTE]
            self.assertEqual(layer.domain, "CORNER")
            colours = [tuple(layer.data[i].color) for i in range(len(layer.data))]
            first, second, third = colours[0:4], colours[4:8], colours[8:12]
            self.assertEqual(len(set(first)), 1)
            self.assertAlmostEqual(first[0][1], 1.0)
            self.assertLess(first[0][0], 1.0)
            self.assertEqual(set(second), {(0.0, 0.0, 0.0, 1.0)})
            self.assertAlmostEqual(third[0][1], 1.0)
        finally:
            bpy.data.meshes.remove(mesh)
            for material in (glass, brick, marked):
                bpy.data.materials.remove(material)

    # The wall cut of a door or window whose own mesh is not in the far source (a library asset) is closed with a back
    # plane in the far copy, so the far version has no hole there, and the source object is left as it was.
    def test_wall_cuts_are_closed(self):
        mesh = bpy.data.meshes.new("far_cut_wall")
        editor = bmesh.new()
        corners = [editor.verts.new(p) for p in ((0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1),
                                                 (0, 0.3, 0), (1, 0.3, 0), (1, 0.3, 1), (0, 0.3, 1))]
        for index in range(4):
            after = (index + 1) % 4
            editor.faces.new([corners[index], corners[after], corners[after + 4], corners[index + 4]])
        editor.to_mesh(mesh)
        editor.free()
        mesh.attributes.new("plynth_side", "INT", "FACE")
        mesh.attributes["plynth_side"].data.foreach_set("value", [4] * 4)
        wall = bpy.data.objects.new("far_cut_wall", mesh)
        bpy.context.scene.collection.objects.link(wall)
        copy = None
        try:
            copy = far_proxy.joined_copy([wall])
            self.assertEqual(len(copy.data.polygons), 5)
            self.assertIn("Window_Back", [m.name for m in copy.data.materials if m is not None])
            self.assertEqual(len(mesh.polygons), 4)
        finally:
            if copy is not None:
                data = copy.data
                bpy.data.objects.remove(copy, do_unlink=True)
                bpy.data.meshes.remove(data)
            bpy.data.objects.remove(wall, do_unlink=True)
            bpy.data.meshes.remove(mesh)

    # A failed check stops the far version from being written when the job is not forced, and nothing of it is left in
    # the scene or the file; forced, it is written.
    def test_far_version_follows_the_checks(self):
        for force, expected in ((False, None), (True, True)):
            with mock.patch("plynth.exporting.checks.run_check",
                            side_effect=lambda ctx, check_id, check: {"id": check_id, "name": check_id,
                                                                      "phase": "scene", "status": "fail",
                                                                      "message": "forced fail", "findings": []}):
                params = self.far_params()
                params["force"] = force
                params["output_folder"] = self.path("check_%s" % force, ".staging")
                result = self.export(params=params)
            self.assertTrue(result["ok"], result["error"])
            written = "Square_Far.fbx" in self.files_under(params["output_folder"])
            self.assertEqual(written, bool(expected), force)
            self.assertEqual(result["output"]["far_proxy"] is not None, bool(expected), force)
            self.assertEqual([n for n in (o.name for o in bpy.data.objects) if "far" in n.lower()], [])
            self.assertEqual([m.name for m in bpy.data.materials if "far" in m.name.lower()], [])

    # A building with glass gets the glow picture beside the far picture, the size of the far picture, and the building
    # is left as it was.
    def test_glow_picture_written(self):
        with mock.patch.object(far_proxy, "has_glass", return_value=True):
            result = self.export(params=self.far_params())
        self.assertTrue(result["ok"], result["error"])
        self.assertIsNotNone(result["output"]["far_proxy"])
        files = self.files_under(self.path("export", ".staging"))
        self.assertIn("Textures/Square_Far_Glow.png", files)
        self.assertIn("Textures/Square_Far_BaseColor.png", files)
        picture = bpy.data.images.load(self.path("export", ".staging", "Textures", "Square_Far_Glow.png"))
        try:
            self.assertEqual(tuple(picture.size), (256, 256))
        finally:
            bpy.data.images.remove(picture)
        self.assertEqual([n for n in (o.name for o in scene.scene_objects()) if "far" in n.lower()], [])
        self.assertEqual([m.name for m in bpy.data.materials if "far" in m.name.lower()], [])

    # A building with no glass writes no glow picture.
    def test_no_glow_picture_without_glass(self):
        with mock.patch.object(far_proxy, "has_glass", return_value=False):
            result = self.export(params=self.far_params())
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("Textures/Square_Far_Glow.png", self.files_under(self.path("export", ".staging")))

    # A fault while baking the glow leaves the whole far version out with a warning, as any other fault does.
    def test_glow_fault_is_a_warning(self):
        with mock.patch.object(far_proxy, "has_glass", return_value=True), \
                mock.patch.object(far_proxy, "bake_glow", side_effect=RuntimeError("no glow")):
            result = self.export(params=self.far_params())
        self.assertTrue(result["ok"], result["error"])
        self.assertIsNone(result["output"]["far_proxy"])


if __name__ == "__main__":
    unittest.main()
