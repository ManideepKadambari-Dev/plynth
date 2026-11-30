import copy
import json
import os
import unittest

import bpy
from mathutils import Vector

from build_helpers import BuildTest, load_params
from export_helpers import ExportTest, fixture_project

LIGHTING_FOLDER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data", "lighting")


# Reads a lighting fixture, the "lighting" field of a build job.
def lighting_fixture(name):
    with open(os.path.join(LIGHTING_FOLDER, name + ".json"), "r", encoding="utf-8") as handle:
        return json.load(handle)


# Returns the names of the light objects in the open file.
def light_names():
    return sorted(o.name for o in bpy.data.objects if o.type == "LIGHT")


class BuildLightingTests(BuildTest):
    # Builds the door fixture with the given lighting and returns the result. A sky an earlier test left in this
    # Blender session is dropped first, because the worker normally runs in a fresh session.
    def build_with(self, name):
        bpy.context.scene.world = None
        for world in list(bpy.data.worlds):
            bpy.data.worlds.remove(world)
        params = copy.deepcopy(load_params("door"))
        params["lighting"] = lighting_fixture(name)
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        return result

    # Opens the built building.blend.
    def open_blend(self):
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))

    # The step runs after the lights, the sun is in building.blend and building.fbx does not hold it.
    def test_sun_in_blend_not_in_fbx(self):
        result = self.build_with("sun_9h")
        steps = [s["step"] for s in result["output"]["steps"]]
        self.assertEqual(steps.index("lighting"), steps.index("lights") + 1)
        self.open_blend()
        sun = bpy.data.objects["Sun"]
        self.assertEqual(sun.type, "LIGHT")
        self.assertEqual(sun.data.type, "SUN")
        self.assertEqual(sun["plynth_kind"], "sun")
        wanted = lighting_fixture("sun_9h")["sun"]
        self.assertAlmostEqual(sun.data.energy, wanted["energy"], places=4)
        shines = sun.matrix_world.to_quaternion() @ Vector((0.0, 0.0, -1.0))
        for found, expected in zip(shines, wanted["direction"]):
            self.assertAlmostEqual(found, expected, places=4)
        with open(self.path("build", "building.fbx"), "rb") as handle:
            self.assertNotIn(b"Sun", handle.read())

    # The sky is a world with a gradient and Eevee is the engine.
    def test_sky_world(self):
        self.build_with("sky_only")
        self.open_blend()
        self.assertNotIn("Sun", bpy.data.objects)
        world = bpy.context.scene.world
        self.assertEqual(world.name, "Plynth Sky")
        kinds = {n.bl_idname for n in world.node_tree.nodes}
        self.assertIn("ShaderNodeBackground", kinds)
        self.assertIn("ShaderNodeMapRange", kinds)

    # A job with no sun and no sky builds as before.
    def test_none_adds_nothing(self):
        self.build_with("none")
        self.open_blend()
        self.assertNotIn("Sun", bpy.data.objects)
        self.assertNotEqual(getattr(bpy.context.scene.world, "name", None), "Plynth Sky")


class ExportWithoutSunTests(ExportTest):
    # A building.blend with a sun in it exports to a plain FBX that has no light named Sun.
    def test_plain_export_has_no_sun(self):
        project = fixture_project(clean=True)
        bpy.ops.wm.open_mainfile(filepath=project + "/build/building.blend")
        data = bpy.data.lights.new("Sun", "SUN")
        sun = bpy.data.objects.new("Sun", data)
        sun["plynth_kind"] = "sun"
        bpy.context.scene.collection.objects.link(sun)
        target = self.path("sunny", "building.blend")
        os.makedirs(os.path.dirname(target))
        bpy.ops.wm.save_as_mainfile(filepath=target, copy=True, relative_remap=False)
        for profile in ("plain", "unreal"):
            result = self.export(blend_file=target, clean=True, profile=profile)
            self.assertTrue(result["ok"], result["error"])
            for entry in result["output"]["files"]:
                with open(self.path("export", ".staging", entry["file"]), "rb") as handle:
                    self.assertNotIn(b"Sun", handle.read(), profile)


if __name__ == "__main__":
    unittest.main()
