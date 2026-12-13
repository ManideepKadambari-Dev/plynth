import types
import unittest
from unittest import mock

import bmesh
import bpy

from plynth import scene
from plynth.building import bevel as bevel_step
from plynth.building import roofs

WIDTH = 0.01
SEGMENTS = 2


# A stand-in for the build's context: only the problems list and the params are used.
def make_ctx():
    return types.SimpleNamespace(state={"problems": []}, params={})


# Makes a closed box object of the given size with its lowest corner at the origin, linked to the scene, of the given
# kind. flush gives every face the roof's flush mark (1 or 0) when it is not None.
def make_box(name, size, kind, flush=None):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for vert in bm.verts:
        vert.co = ((vert.co.x + 0.5) * size[0], (vert.co.y + 0.5) * size[1], (vert.co.z + 0.5) * size[2])
    if flush is not None:
        layer = bm.faces.layers.int.new(roofs.FLUSH_LAYER)
        for face in bm.faces:
            face[layer] = flush
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    obj["plynth_kind"] = kind
    obj["plynth_id"] = "f1"
    bpy.context.scene.collection.objects.link(obj)
    return obj


# Returns how many vertices lie within a millimetre of a corner of the box's footprint.
def sharp_corner_verts(obj, size):
    corners = [(0.0, 0.0), (size[0], 0.0), (size[0], size[1]), (0.0, size[1])]
    return sum(1 for v in obj.data.vertices for x, y in corners if abs(v.co.x - x) < 1e-3 and abs(v.co.y - y) < 1e-3)


# Returns how many faces stand upright. The tidy step after a bevel splits the long top and bottom into triangles, so
# the rounding is counted on the upright faces, which stay quads: 4 sides and SEGMENTS new ones at each corner.
def upright_faces(obj):
    return sum(1 for p in obj.data.polygons if abs(p.normal.z) < 1e-3)


class CornerBevelTests(unittest.TestCase):
    def setUp(self):
        scene.clear_scene()

    # With the default width (the walls' own, no look width) a slab's upright corners are rounded like the walls'
    # corners above and below it, and its flat edges stay sharp: a box gets two faces more on each of its 4 corners.
    def test_slab_corners_round_with_the_walls(self):
        size = (4.0, 3.0, 0.2)
        slab = make_box("f1_Slab", size, "slab")
        self.assertEqual(sharp_corner_verts(slab, size), 8)
        ctx = make_ctx()
        bevel_step.match_wall_corners(ctx, WIDTH, SEGMENTS, False)
        self.assertEqual(ctx.state["problems"], [])
        self.assertEqual(sharp_corner_verts(slab, size), 0)
        self.assertEqual(upright_faces(slab), 4 + 4 * SEGMENTS)
        self.assertNotIn(bevel_step.WEIGHT, slab.data.attributes)
        self.assertEqual(list(slab.modifiers), [])

    # A roof edge that lies flat on the wall rounds the same way; one that stands clear (an eave) stays sharp.
    def test_flush_roof_edges_round_and_eaves_do_not(self):
        size = (4.0, 3.0, 0.3)
        flush = make_box("f1_Roof_00", size, "roof", flush=1)
        eave = make_box("f1_Roof_01", size, "roof", flush=0)
        bevel_step.match_wall_corners(make_ctx(), WIDTH, SEGMENTS, False)
        self.assertEqual(sharp_corner_verts(flush, size), 0)
        self.assertEqual(upright_faces(flush), 4 + 4 * SEGMENTS)
        self.assertEqual(sharp_corner_verts(eave, size), 8)
        self.assertEqual(upright_faces(eave), 4)

    # With the project's own width the slab is left to look_bevel, which rounds all its edges, and only roofs are matched.
    def test_own_width_leaves_slabs_to_look_bevel(self):
        size = (4.0, 3.0, 0.2)
        slab = make_box("f1_Slab", size, "slab")
        bevel_step.match_wall_corners(make_ctx(), WIDTH, SEGMENTS, True)
        self.assertEqual(len(slab.data.polygons), 6)

    # The look step does the matching when the width is the default one, and leaves a job with no bevel alone.
    def test_look_bevel_matches_the_default_width(self):
        size = (4.0, 3.0, 0.2)
        slab = make_box("f1_Slab", size, "slab")
        ctx = make_ctx()
        ctx.params = {"settings": {"bevel_width": WIDTH, "bevel_segments": SEGMENTS}}
        bevel_step.look_bevel(ctx)
        self.assertEqual(upright_faces(slab), 4 + 4 * SEGMENTS)
        flat = make_box("f2_Slab", size, "slab")
        ctx.params = {"settings": {"bevel_width": 0.0}}
        bevel_step.look_bevel(ctx)
        self.assertEqual(len(flat.data.polygons), 6)


class OpenMeshBevelTests(unittest.TestCase):
    def setUp(self):
        scene.clear_scene()

    # A roof section is open (its flat top has no underside), where a volume says nothing: its flush corners still
    # round, judged by the surface area instead.
    def test_open_roof_corners_round(self):
        size = (4.0, 3.0, 0.3)
        roof = make_box("f1_Roof_00", size, "roof", flush=1)
        bm = bmesh.new()
        bm.from_mesh(roof.data)
        bottom = [face for face in bm.faces if face.normal.z < -0.5]
        bmesh.ops.delete(bm, geom=bottom, context="FACES_ONLY")
        bm.to_mesh(roof.data)
        bm.free()
        self.assertFalse(bevel_step.meshes.is_manifold(roof))
        ctx = make_ctx()
        bevel_step.match_wall_corners(ctx, WIDTH, SEGMENTS, False)
        self.assertEqual(ctx.state["problems"], [])
        self.assertEqual(upright_faces(roof), 4 + 4 * SEGMENTS)


    # A corner whose end is a junction of three faces on one edge (a parapet on its edge strip) cannot be rounded
    # without tearing the faces there, so it stays sharp and nothing is reported; the clean corners still round.
    def test_junction_corner_stays_sharp(self):
        size = (4.0, 3.0, 0.3)
        roof = make_box("f1_Roof_00", size, "roof", flush=1)
        bm = bmesh.new()
        bm.from_mesh(roof.data)
        layer = bm.faces.layers.int.get(roofs.FLUSH_LAYER)
        top = sorted((v for v in bm.verts if v.co.z > 0.1 and v.co.y < 0.1), key=lambda v: v.co.x)
        extra = bm.verts.new((2.0, -1.0, size[2]))
        face = bm.faces.new((top[0], top[1], extra))
        face[layer] = 0
        bm.to_mesh(roof.data)
        bm.free()
        ctx = make_ctx()
        bevel_step.match_wall_corners(ctx, WIDTH, SEGMENTS, False)
        self.assertEqual(ctx.state["problems"], [])
        self.assertEqual(upright_faces(roof), 4 + 2 * SEGMENTS)


class FailedBevelTests(unittest.TestCase):
    def setUp(self):
        scene.clear_scene()

    # When applying the bevel fails, the clamped try (tidy off) used to leave its modifier on the walls.
    def test_failed_bevel_leaves_no_modifier(self):
        obj = make_box("walls", (2.0, 2.0, 2.0), "walls")

        def fail(target, modifier):
            raise RuntimeError("cannot apply")

        with mock.patch.object(bevel_step.meshes, "apply_modifier", fail):
            done = bevel_step.try_bevel(obj, WIDTH, SEGMENTS, False, 0.0, True, False)
        self.assertFalse(done)
        self.assertEqual([m.name for m in obj.modifiers], [])
        self.assertEqual(len(obj.data.polygons), 6)


if __name__ == "__main__":
    unittest.main()
