import copy
import types
import unittest

import bmesh
import bpy
from mathutils import Matrix, Vector

from build_helpers import BuildTest, load_params
from plynth import bridges, meshes, scene, sweep_mesh
from plynth.building import decals, export_fbx, parts
from plynth.generating import finish as generator_finish
from test_build_parts import part
from test_build_ruins import TOP_BREAK, wall_break


# Makes a unit cube mesh object (centred on the origin, faces out) linked to the scene.
def make_cube(name, scale=(1.0, 1.0, 1.0), sharp=None):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    if sharp is not None:
        mesh.edges[sharp].use_edge_sharp = True
    obj = bpy.data.objects.new(name, mesh)
    obj.scale = scale
    obj.location = (0.0, 0.0, 0.0)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# Returns true when every face of the mesh looks away from the middle of the object.
def faces_out(mesh):
    centre = sum((v.co for v in mesh.vertices), Vector()) / len(mesh.vertices)
    return all(p.normal.dot(p.center - centre) > 0.0 for p in mesh.polygons)


class MirroredObjectTests(unittest.TestCase):
    def setUp(self):
        scene.clear_scene()

    # A generator object mirrored by a negative scale comes out with its faces out, and edges its source marked sharp stay
    # sharp.
    def test_generator_join_turns_a_mirrored_object_out_and_keeps_sharp_edges(self):
        obj = make_cube("gen_cube", scale=(-1.0, 1.0, 1.0), sharp=0)
        default = bpy.data.materials.new("default")
        gen = types.SimpleNamespace(materials={}, keep_uvs=False)
        bm, kept, normals = generator_finish.join(gen, [obj], default)
        try:
            self.assertEqual(len(bm.faces), 6)
            self.assertIsNone(normals)
            centre = sum((v.co for v in bm.verts), Vector()) / len(bm.verts)
            for face in bm.faces:
                self.assertGreater(face.normal.dot(face.calc_center_median() - centre), 0.0)
            sharp = [edge for edge in bm.edges if not edge.smooth]
            self.assertEqual(len(sharp), 1)
        finally:
            bm.free()

    # A plain object is not turned.
    def test_generator_join_keeps_a_plain_object(self):
        obj = make_cube("gen_cube")
        gen = types.SimpleNamespace(materials={}, keep_uvs=False)
        bm, _, _ = generator_finish.join(gen, [obj], bpy.data.materials.new("default"))
        try:
            centre = sum((v.co for v in bm.verts), Vector()) / len(bm.verts)
            self.assertTrue(all(f.normal.dot(f.calc_center_median() - centre) > 0.0 for f in bm.faces))
        finally:
            bm.free()

    # A bridge object mirrored by a negative scale is joined with its faces out.
    def test_bridge_realize_turns_a_mirrored_object_out(self):
        obj = make_cube("bridge_cube", scale=(1.0, -2.0, 1.0))
        result = bridges.realize([obj], "joined")
        self.assertEqual(len(result.data.polygons), 6)
        self.assertTrue(faces_out(result.data))


class SweepUvTests(unittest.TestCase):
    def setUp(self):
        scene.clear_scene()

    # A sweep inside a part keeps the UVs along its path in the default uv mode instead of a world projection.
    def test_sweep_keeps_its_path_uvs(self):
        profile = [(0.0, 0.0), (0.05, 0.0), (0.05, 0.1), (0.0, 0.1)]
        sections = [[(6.0 + s, -2.0 + u, 0.5 + v) for u, v in profile] for s in (0.0, 1.0, 2.5)]
        made = part("f1_sw1_Sweep", "test_sweep", "sw1", bevel=False)
        made["sweeps"] = [{"slot": "Box_Top", "closed": False, "sections": sections}]
        ctx = types.SimpleNamespace(params={}, state={})
        collection = bpy.data.collections.new("sweep_test")
        bpy.context.scene.collection.children.link(collection)
        obj = parts.make_part(ctx, made, collection)
        expected = sweep_mesh.sweep_mesh(sections, False)
        wanted = sorted((round(u, 5), round(v, 5)) for corners in expected["uvs"] for u, v in corners)
        layer = obj.data.uv_layers.active
        found = sorted((round(loop.uv[0], 5), round(loop.uv[1], 5)) for loop in layer.data)
        self.assertEqual(found, wanted)


class RuinBreakTests(BuildTest):
    # A break that lies nowhere near a wall is reported and not counted as cut.
    def test_break_that_reaches_no_wall_fails(self):
        params = copy.deepcopy(load_params("square_room"))
        far = [(s + 100.0, z) for s, z in TOP_BREAK]
        params["floors"][0]["wall_breaks"] = [wall_break("w1", 0.0, far)]
        params["settings"] = dict(params["settings"], bevel_width=0.0)
        result = self.build(params)
        self.assertTrue(result["ok"], result.get("error"))
        problems = [p for p in result["output"]["problems"] if p["code"] == "cut_failed"]
        self.assertEqual(len(problems), 1)
        self.assertEqual(result["output"]["counts"].get("wall_breaks_cut", 0), 0)


class InstanceOffsetTests(unittest.TestCase):
    def setUp(self):
        scene.clear_scene()

    # The parts of a realised instance sit where Blender shows the instance: moved back by the collection's offset.
    def test_instance_offset_is_applied(self):
        collection = bpy.data.collections.new("asset")
        source = make_cube("asset_cube")
        source.matrix_world = Matrix.Translation((0.5, 0.0, 0.0))
        bpy.context.scene.collection.objects.unlink(source)
        collection.objects.link(source)
        collection.instance_offset = (1.0, 2.0, 0.0)
        empty = bpy.data.objects.new("inst", None)
        empty.instance_type = "COLLECTION"
        empty.instance_collection = collection
        empty.location = (10.0, 0.0, 0.0)
        bpy.context.scene.collection.objects.link(empty)
        bpy.context.view_layer.update()
        export_fbx.realize_instances()
        copy_object = bpy.data.objects["inst_asset_cube"]
        self.assertAlmostEqual(copy_object.matrix_world.translation.x, 9.5, places=5)
        self.assertAlmostEqual(copy_object.matrix_world.translation.y, -2.0, places=5)


class HealTests(unittest.TestCase):
    def setUp(self):
        scene.clear_scene()

    # A long edge with 700 vertices of small neighbours on it is healed all the way, not only for the first 500.
    def test_many_t_junctions_are_healed(self):
        count = 700
        bm = bmesh.new()
        top = [bm.verts.new((float(i), 0.0, 0.0)) for i in range(count + 1)]
        low = [bm.verts.new((float(i), -1.0, 0.0)) for i in range(count + 1)]
        for i in range(count):
            bm.faces.new([top[i], low[i], low[i + 1], top[i + 1]])
        bm.faces.new([top[0], top[count], bm.verts.new((float(count), 1.0, 0.0)), bm.verts.new((0.0, 1.0, 0.0))])
        mesh = bpy.data.meshes.new("crack")
        bm.to_mesh(mesh)
        bm.free()
        obj = bpy.data.objects.new("crack", mesh)
        bpy.context.scene.collection.objects.link(obj)
        meshes.heal_t_junctions(obj)
        check = bmesh.new()
        check.from_mesh(obj.data)
        shared = [edge for edge in check.edges if len(edge.link_faces) == 2 and abs(edge.verts[0].co.y) < 1e-6
                  and abs(edge.verts[1].co.y) < 1e-6]
        check.free()
        self.assertEqual(len(shared), count)


class DecalAxesTests(unittest.TestCase):
    # A wall decal on a level face (it looks straight up) takes the floor axes instead of collapsing.
    def test_wall_decal_on_a_level_face(self):
        right, up = decals.plane_axes(Vector((0.0, 0.0, 1.0)), "wall", 0.0)
        self.assertAlmostEqual(right.length, 1.0, places=6)
        self.assertAlmostEqual(up.length, 1.0, places=6)
        self.assertAlmostEqual(right.dot(up), 0.0, places=6)
        self.assertAlmostEqual(right.dot(Vector((0.0, 0.0, 1.0))), 0.0, places=6)

    # A wall decal on an upright face is laid out as before.
    def test_wall_decal_on_an_upright_face(self):
        right, up = decals.plane_axes(Vector((0.0, 1.0, 0.0)), "wall", 0.0)
        self.assertAlmostEqual(up.z, 1.0, places=6)
        self.assertAlmostEqual(abs(right.x), 1.0, places=6)


if __name__ == "__main__":
    unittest.main()
