"""Which way is up after an import. Every model is built in code: a cabinet standing on the floor is written in each
format with the axes that format uses, read back through the cleanup and must stand again. A flat panel lying on its
back gets the maybe_lying warning, one standing or meant to lie flat does not."""
import copy
import math
import os
import sys
import unittest

import bpy

from cleanup_helpers import CleanupTest
from schema_check import load_schema, validate

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures"))
from import_fixtures import add_box, reset, save  # noqa: E402

CABINET = (0.6, 0.4, 1.8)
SELF = 1e-3


# Builds an upright cabinet with a plinth and returns nothing. The model stands on Z = 0 with Z up.
def make_cabinet():
    reset()
    add_box("body", CABINET, (0.0, 0.0, CABINET[2] / 2.0))
    add_box("plinth", (0.5, 0.3, 0.1), (0.0, 0.0, 0.05))


# Writes a flat panel of the given size lying with its thin side up (a picture lying on its back).
def make_panel(path, size, **place):
    reset()
    panel = add_box("panel", size, (0.0, 0.0, size[2] / 2.0))
    for key, value in place.items():
        setattr(panel, key, value)
    save(path)


class ArriveUprightTests(CleanupTest):
    # Cleans a file and returns the (width, depth, height) of the result, which must be ok.
    def size_of(self, path, kind, **overrides):
        result = self.cleanup(path, kind, **overrides)
        self.assertTrue(result["ok"], result["error"])
        size = result["output"]["size"]
        return (size["width"], size["depth"], size["height"]), result

    # Checks that the size is the cabinet's and the model stands on the floor.
    def assert_upright(self, size):
        self.assertAlmostEqual(size[2], CABINET[2] + 0.0, delta=SELF)
        self.assertAlmostEqual(max(size[0], size[1]), max(CABINET[0], CABINET[1]), delta=SELF)

    # A model made in Blender (Z up) arrives upright, also when a turned object holds it and when a turn sits
    # in the object that the mesh was made lying under (Y up mesh, object turned a quarter about X).
    def test_blend_variants(self):
        make_cabinet()
        save(self.path("in", "plain.blend"))
        self.assert_upright(self.size_of(self.path("in", "plain.blend"), "blend")[0])
        reset()
        body = add_box("body", (CABINET[0], CABINET[2], CABINET[1]), (0.0, CABINET[2] / 2.0, 0.0))
        body.rotation_euler = (math.radians(90.0), 0.0, 0.0)
        save(self.path("in", "turned.blend"))
        self.assert_upright(self.size_of(self.path("in", "turned.blend"), "blend")[0])

    # Every format arrives upright when written with the axes it is meant to be read with.
    def test_formats(self):
        make_cabinet()
        glb = self.path("in", "cabinet.glb")
        bpy.ops.export_scene.gltf(filepath=glb, export_format="GLB")
        fbx_y = self.path("in", "cabinet_y.fbx")
        bpy.ops.export_scene.fbx(filepath=fbx_y, axis_forward="-Z", axis_up="Y")
        fbx_z = self.path("in", "cabinet_z.fbx")
        bpy.ops.export_scene.fbx(filepath=fbx_z, axis_forward="-Y", axis_up="Z")
        obj = self.path("in", "cabinet.obj")
        bpy.ops.wm.obj_export(filepath=obj, forward_axis="NEGATIVE_Z", up_axis="Y")
        for path, kind in ((glb, "gltf"), (fbx_y, "fbx"), (fbx_z, "fbx"), (obj, "obj")):
            with self.subTest(file=os.path.basename(path)):
                size, result = self.size_of(path, kind, output_folder=self.path("item_" + os.path.basename(path)))
                self.assert_upright(size)
                self.assertNotIn("maybe_lying", self.codes(result))
                bpy.ops.wm.open_mainfile(filepath=self.path("item_" + os.path.basename(path), "asset.blend"))
                low = min(v.co.z for o in bpy.data.objects if o.type == "MESH" for v in o.data.vertices)
                self.assertAlmostEqual(low, 0.0, places=4)


class LyingWarningTests(CleanupTest):
    # Cleans a panel of the given size, made lying with Z up, and returns the result.
    def panel(self, size, **overrides):
        source = self.path("in", "panel.blend")
        make_panel(source, size)
        result = self.cleanup(source, "blend", asset_id="painting_wave", **overrides)
        self.assertTrue(result["ok"], result["error"])
        return result

    # Returns the maybe_lying warnings of a result.
    def lying(self, result):
        return [w for w in result["warnings"] if w["code"] == "maybe_lying"]

    # The warning code is not in the schema until its owner adds it, so the schema is checked with it listed.
    def assert_valid(self, result):
        schema = copy.deepcopy(load_schema("blender-result"))
        codes = schema["properties"]["warnings"]["items"]["properties"]["code"]["enum"]
        if "maybe_lying" not in codes:
            codes.append("maybe_lying")
        self.assertEqual(validate(result, schema), [])

    # A picture 1.0 by 0.8 m and 3 cm thick lying on its back is named, with the turn that stands it up.
    def test_lying_picture_is_named(self):
        result = self.panel((1.0, 0.8, 0.03))
        found = self.lying(result)
        self.assertEqual(len(found), 1)
        self.assertIn("painting_wave", found[0]["message"])
        self.assertIn("--x 90", found[0]["message"])
        self.assert_valid(result)

    # The turn the warning names stands the picture up and the warning goes away.
    def test_turn_in_the_warning_works(self):
        lying = self.panel((1.0, 0.8, 0.03))
        self.assertEqual(len(self.lying(lying)), 1)
        upright = self.panel((1.0, 0.8, 0.03), rotate_x=90)
        self.assertEqual(self.lying(upright), [])
        size = upright["output"]["size"]
        self.assertAlmostEqual(size["height"], 0.8, delta=SELF)
        self.assertAlmostEqual(size["depth"], 0.03, delta=SELF)

    # A picture that already stands, a rug, a pane of glass, a bed and a small tile say nothing.
    def test_things_that_may_lie_flat(self):
        cases = {"standing_picture": (1.0, 0.03, 0.8), "rug": (1.0, 1.5, 0.015), "big_rug": (2.0, 3.0, 0.03), "glass": (1.0, 1.0, 0.006),
                 "bed": (1.6, 2.0, 0.5), "coaster": (0.1, 0.1, 0.02), "cabinet": CABINET}
        for name, size in cases.items():
            with self.subTest(name):
                self.assertEqual(self.lying(self.panel(size)), [])


class SurfaceBakeSelectionTests(CleanupTest):
    # Objects removed from the scene stay in the view layer's list as None until it is updated. Unwrapping a
    # material after such a removal (the surface and camera of an earlier bake) must not stop on them.
    def test_prepare_after_removed_objects(self):
        from plynth.materials.bakers import eevee_surface
        from plynth import jobs
        import types
        reset()
        cube = add_box("cube", (0.5, 0.5, 0.5), (0.0, 0.0, 0.25))
        material = bpy.data.materials.new("Plain")
        cube.data.materials.append(material)
        spare = [bpy.data.objects.new("spare_%d" % i, None) for i in range(3)]
        for obj in spare:
            bpy.context.scene.collection.objects.link(obj)
        bpy.context.view_layer.update()
        for obj in spare:
            bpy.data.objects.remove(obj)
        stale = [o for o in bpy.context.view_layer.objects if o is None]
        self.assertTrue(stale, "this Blender no longer leaves removed objects in the list, the test proves nothing")
        job = types.SimpleNamespace(params={"bake_size": 256}, result_file=self.path("result.json"))
        layout = eevee_surface.prepare(jobs.Context(job), material)
        self.assertEqual([obj.name for obj, _ in layout.parts], ["cube"])
        self.assertIn("PlynthBake", [layer.name for layer in cube.data.uv_layers])

    # A mesh in a collection the view layer leaves out takes no part in the unwrap and does not stop it.
    def test_prepare_with_an_excluded_collection(self):
        from plynth.materials.bakers import eevee_surface
        from plynth import jobs
        import types
        reset()
        shown = add_box("shown", (0.5, 0.5, 0.5), (0.0, 0.0, 0.25))
        hidden = add_box("hidden", (0.5, 0.5, 0.5), (2.0, 0.0, 0.25))
        material = bpy.data.materials.new("Plain")
        for obj in (shown, hidden):
            obj.data.materials.append(material)
        collection = bpy.data.collections.new("spare")
        bpy.context.scene.collection.children.link(collection)
        bpy.context.scene.collection.objects.unlink(hidden)
        collection.objects.link(hidden)
        bpy.context.view_layer.layer_collection.children["spare"].exclude = True
        job = types.SimpleNamespace(params={"bake_size": 256}, result_file=self.path("result.json"))
        layout = eevee_surface.prepare(jobs.Context(job), material)
        self.assertEqual([obj.name for obj, _ in layout.parts], ["shown"])


if __name__ == "__main__":
    unittest.main()
