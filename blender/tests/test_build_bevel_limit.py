import types
import unittest

import bmesh
import bpy

from plynth import meshes, scene
from plynth.building import bevel as bevel_step

WIDTH = 0.01


# Makes a closed box object of the given size with its lowest corner at the origin, linked to the scene.
def make_box(name, size):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for vert in bm.verts:
        vert.co = ((vert.co.x + 0.5) * size[0], (vert.co.y + 0.5) * size[1], (vert.co.z + 0.5) * size[2])
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# A stand-in for the build's context: only the problems list is used.
def make_ctx():
    return types.SimpleNamespace(state={"problems": []}, params={})


class BevelLimitTests(unittest.TestCase):
    def setUp(self):
        scene.clear_scene()

    # Bevels a box the way sills and parts with the project's own width are bevelled and returns the context, the
    # object and its volume before.
    def bevel_box(self, name, size, segments=1):
        obj = make_box(name, size)
        before = meshes.volume(obj)
        ctx = make_ctx()
        bevel_step.bevel(ctx, "f1", obj, WIDTH, segments, plan_id=name, own_width=True, fallback=False)
        return ctx, obj, before

    # The allowance is the length of the marked edges times the width squared times the shape factor and margin.
    def test_allowance_follows_the_edges(self):
        obj = make_box("edge", (1.0, 1.0, 1.0))
        bevel_step.mark_edges(obj)
        expected = 12 * 1.0 * WIDTH * WIDTH * bevel_step.SHAPE_FACTOR * bevel_step.VOLUME_MARGIN
        self.assertAlmostEqual(bevel_step.volume_allowance(obj.data, WIDTH), expected + bevel_step.MIN_VOLUME,
                               places=9)

    # A thin window sill loses far more than 2 percent of its volume to a bevel of its width, and that is sound.
    def test_thin_sill_bevel_succeeds(self):
        ctx, obj, before = self.bevel_box("sill", (1.0, 0.04, 0.03))
        self.assertEqual(ctx.state["problems"], [])
        after = meshes.volume(obj)
        self.assertGreater((before - after) / before, 0.02)
        self.assertTrue(meshes.is_manifold(obj))
        self.assertGreater(len(obj.data.polygons), 6)

    # A thin overhang plate is rounded too, without a bevel_failed problem.
    def test_overhang_bevel_succeeds(self):
        ctx, obj, before = self.bevel_box("overhang", (2.0, 0.3, 0.021), segments=2)
        self.assertEqual(ctx.state["problems"], [])
        self.assertLess(meshes.volume(obj), before)
        self.assertTrue(meshes.is_manifold(obj))
        self.assertGreater(len(obj.data.polygons), 6)

    # A bevel whose result moves the volume far more than its width explains is refused and the mesh is put back.
    def test_broken_bevel_is_rejected(self):
        obj = make_box("broken", (1.0, 0.04, 0.03))
        before = meshes.volume(obj)
        faces = len(obj.data.polygons)
        real_apply = meshes.apply_modifier

        # Applies the bevel and then pushes every point out, as a bevel that runs wild would.
        def wild_apply(target, modifier):
            real_apply(target, modifier)
            for vert in target.data.vertices:
                vert.co *= 1.5

        meshes.apply_modifier = wild_apply
        try:
            ctx = make_ctx()
            bevel_step.bevel(ctx, "f1", obj, WIDTH, 1, plan_id="broken", own_width=True, fallback=False)
        finally:
            meshes.apply_modifier = real_apply
        self.assertEqual([p["code"] for p in ctx.state["problems"]], ["bevel_failed"])
        self.assertAlmostEqual(meshes.volume(obj), before, places=9)
        self.assertEqual(len(obj.data.polygons), faces)

    # A bevel that leaves the mesh open is refused too.
    def test_open_bevel_is_rejected(self):
        obj = make_box("open", (1.0, 0.04, 0.03))
        real_apply = meshes.apply_modifier

        # Applies the bevel and then removes one face, as a bevel that tears the mesh would.
        def tearing_apply(target, modifier):
            real_apply(target, modifier)
            bm = bmesh.new()
            bm.from_mesh(target.data)
            bmesh.ops.delete(bm, geom=[bm.faces[:][0]], context="FACES_ONLY")
            bm.to_mesh(target.data)
            bm.free()

        meshes.apply_modifier = tearing_apply
        try:
            ctx = make_ctx()
            bevel_step.bevel(ctx, "f1", obj, WIDTH, 1, plan_id="open", own_width=True, fallback=False)
        finally:
            meshes.apply_modifier = real_apply
        self.assertEqual([p["code"] for p in ctx.state["problems"]], ["bevel_failed"])
        self.assertTrue(meshes.is_manifold(obj))


if __name__ == "__main__":
    unittest.main()
