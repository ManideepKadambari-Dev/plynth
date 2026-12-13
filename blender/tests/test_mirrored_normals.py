import unittest

import bpy
from mathutils import Matrix, Vector

from plynth import meshes, scene


# Makes a flat square facing up with custom normals that also point up.
def square_with_custom_normals():
    mesh = bpy.data.meshes.new("mirror_square")
    mesh.from_pydata([(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)], [], [(0, 1, 2, 3)])
    mesh.update()
    mesh.normals_split_custom_set([(0.0, 0.0, 1.0)] * len(mesh.loops))
    return mesh


# Says how many corners of a mesh have a normal pointing into their face.
def backwards_corners(mesh):
    count = 0
    for polygon in mesh.polygons:
        for index in polygon.loop_indices:
            if Vector(mesh.corner_normals[index].vector).dot(polygon.normal) < 0.0:
                count += 1
    return count


class MirroredNormalsTests(unittest.TestCase):
    def tearDown(self):
        for mesh in list(bpy.data.meshes):
            if mesh.name.startswith("mirror_square"):
                bpy.data.meshes.remove(mesh)

    # A mirrored copy keeps its faces and its custom normals pointing the same way, out of the surface.
    def test_mirror_keeps_custom_normals_outward(self):
        for matrix in (Matrix.Diagonal((-1.0, 1.0, 1.0, 1.0)), Matrix.Diagonal((1.0, 1.0, -1.0, 1.0)),
                       Matrix.Translation((2.0, 0.0, 0.0)) @ Matrix.Diagonal((1.0, -1.0, 1.0, 1.0))):
            mesh = square_with_custom_normals()
            meshes.transform_mesh(mesh, matrix)
            self.assertTrue(mesh.has_custom_normals)
            self.assertEqual(backwards_corners(mesh), 0)
            mesh.update()
            expected = (matrix.to_3x3().inverted().transposed() @ Vector((0.0, 0.0, 1.0))).normalized()
            self.assertAlmostEqual(mesh.polygons[0].normal.dot(expected), 1.0, places=5)

    # A plain move or turn leaves the normals as they are.
    def test_plain_move_keeps_normals(self):
        mesh = square_with_custom_normals()
        meshes.transform_mesh(mesh, Matrix.Rotation(0.5, 4, "X") @ Matrix.Translation((1.0, 2.0, 3.0)))
        self.assertEqual(backwards_corners(mesh), 0)

    # Normals that already face out are left alone; ones that face in are turned round.
    def test_outward_only_turns_backwards_normals(self):
        mesh = square_with_custom_normals()
        self.assertFalse(meshes.custom_normals_outward(mesh))
        mesh.normals_split_custom_set([(0.0, 0.0, -1.0)] * len(mesh.loops))
        self.assertTrue(meshes.custom_normals_outward(mesh))
        self.assertEqual(backwards_corners(mesh), 0)


class MirroredObjectTests(unittest.TestCase):
    def tearDown(self):
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
        for mesh in list(bpy.data.meshes):
            bpy.data.meshes.remove(mesh)

    # A mirrored object with custom normals keeps its face and its normals pointing up once its transform is
    # moved into the mesh, as the cleanup of an imported model does.
    def test_mirrored_object_keeps_normals_outward(self):
        mesh = bpy.data.meshes.new("mirror_object")
        mesh.from_pydata([(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)], [], [(0, 1, 2, 3)])
        mesh.update()
        mesh.normals_split_custom_set([(0.0, 0.0, 1.0)] * len(mesh.loops))
        obj = bpy.data.objects.new("mirror_object", mesh)
        bpy.context.scene.collection.objects.link(obj)
        obj.matrix_world = Matrix.Diagonal((-1.0, 1.0, 1.0, 1.0))
        bpy.context.view_layer.update()
        scene.apply_object_transforms([obj])
        self.assertGreater(obj.data.polygons[0].normal.z, 0.99)
        for index in obj.data.polygons[0].loop_indices:
            self.assertGreater(Vector(obj.data.corner_normals[index].vector).z, 0.99)
        self.assertEqual(obj.matrix_world, Matrix.Identity(4))


if __name__ == "__main__":
    unittest.main()
