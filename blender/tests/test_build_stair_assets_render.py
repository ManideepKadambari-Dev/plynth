import copy
import math
import os
import unittest

import bpy
from mathutils import Vector

import test_build_stair_assets as base

RENDER_FOLDER_NAME = "PLYNTH_RENDER_FOLDER"
HIDDEN_KINDS = ("walls", "ceiling", "roof", "thresholds")


# Renders the built asset stairs, a straight one with a rail and a U one, in the two floor fixture from above and
# from the side, when PLYNTH_RENDER_FOLDER names a folder. Without it the tests are skipped, so the suite stays fast.
class StairAssetRenderTests(base.StairAssetJobs):
    def setUp(self):
        super().setUp()
        self.target = os.environ.get(RENDER_FOLDER_NAME)
        if not self.target:
            self.skipTest("%s is not set" % RENDER_FOLDER_NAME)
        os.makedirs(self.target, exist_ok=True)

    # Shows what a person looks for: the walls, ceilings and roofs hidden, the stair and the floors left.
    def prepare(self):
        for obj in bpy.data.objects:
            if obj.get("plynth_kind") in HIDDEN_KINDS or obj.get("plynth_kind") == "collision":
                obj.hide_render = True
        for mat in bpy.data.materials:
            if mat.use_nodes and "Principled BSDF" in mat.node_tree.nodes:
                colour = mat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value
                mat.diffuse_color = tuple(colour)
        scn = bpy.context.scene
        scn.render.engine = "BLENDER_WORKBENCH"
        scn.render.resolution_x = 1280
        scn.render.resolution_y = 800
        shading = scn.display.shading
        shading.light = "STUDIO"
        shading.color_type = "MATERIAL"
        shading.show_cavity = True
        scn.world = bpy.data.worlds.new("w")
        scn.world.color = (0.8, 0.85, 0.9)

    # Renders one picture from a place looking at a point.
    def shoot(self, name, eye, target, lens=28):
        scn = bpy.context.scene
        camera = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
        camera.data.lens = lens
        scn.collection.objects.link(camera)
        camera.location = eye
        direction = Vector(target) - Vector(eye)
        camera.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
        scn.camera = camera
        scn.render.filepath = os.path.join(self.target, name + ".png")
        bpy.ops.render.render(write_still=True)

    # One picture set for an asset.
    def render_asset(self, asset_id, label):
        self.run_build(self.job(asset_id))
        self.open_blend()
        self.prepare()
        self.shoot("%s_above" % label, (-1.0, 0.2, 8.5), (2.5, -1.5, 2.2))
        self.shoot("%s_from_floor_above" % label, (0.0, -3.7, 5.2), (2.0, -1.5, 3.0), 24)
        self.shoot("%s_side" % label, (2.5, 3.4, 1.6), (2.5, -1.5, 1.4), 22)
        self.shoot("%s_bottom" % label, (-0.4, -1.5, 1.3), (2.5, -1.5, 1.4), 20)

    def test_render_straight(self):
        self.render_asset(base.STRAIGHT, "straight")

    def test_render_u(self):
        self.render_asset(base.U_SHAPE, "u")


if __name__ == "__main__":
    unittest.main()
