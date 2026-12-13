import unittest

import bpy
from plynth import meshes


# Makes a mesh of two squares side by side, the first on slot 0 and the second on slot 1, with a first UV map
# "UVMap" whose corners are all at (0.1, 0.1) and a second one "Bake" that holds each corner's own place.
def two_squares():
    mesh = bpy.data.meshes.new("unify_squares")
    mesh.from_pydata([(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0), (2, 0, 0), (2, 1, 0)], [],
                     [(0, 1, 2, 3), (1, 4, 5, 2)])
    mesh.update()
    for name in ("Own", "Baked"):
        mesh.materials.append(bpy.data.materials.new("unify_" + name))
    mesh.polygons[1].material_index = 1
    first = mesh.uv_layers.new(name="UVMap")
    second = mesh.uv_layers.new(name="Bake")
    for index, loop in enumerate(mesh.loops):
        first.uv[index].vector = (0.1, 0.1)
        place = mesh.vertices[loop.vertex_index].co
        second.uv[index].vector = (place.x / 2.0, place.y)
    return mesh


# Returns the UVs of a layer for the corners of one face, rounded.
def face_uvs(mesh, layer, face):
    return [tuple(round(value, 4) for value in mesh.uv_layers[layer].uv[index].vector)
            for index in mesh.polygons[face].loop_indices]


class UnifyUvMapsTests(unittest.TestCase):
    def tearDown(self):
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
        for mesh in list(bpy.data.meshes):
            bpy.data.meshes.remove(mesh)
        for material in list(bpy.data.materials):
            bpy.data.materials.remove(material)

    # The faces of the material that names a UV map get that map's UVs in the first UV map; the other faces keep
    # theirs, and what the first map held is kept beside it.
    def test_named_map_moves_into_the_first(self):
        mesh = two_squares()
        self.assertTrue(meshes.unify_uv_maps(mesh, {1: "Bake"}))
        self.assertEqual([layer.name for layer in mesh.uv_layers], ["UVMap", "Bake", meshes.SOURCE_UV_NAME])
        self.assertEqual(face_uvs(mesh, "UVMap", 0), [(0.1, 0.1)] * 4)
        self.assertEqual(face_uvs(mesh, "UVMap", 1), face_uvs(mesh, "Bake", 1))
        self.assertEqual(face_uvs(mesh, meshes.SOURCE_UV_NAME, 1), [(0.1, 0.1)] * 4)
        self.assertTrue(mesh.uv_layers["UVMap"].active_render)

    # A material that names the first UV map, one that is not there, or none at all changes nothing, and a second
    # run changes nothing more.
    def test_nothing_to_move(self):
        mesh = two_squares()
        for names in ({}, {1: "UVMap"}, {1: "Missing"}, {1: None}):
            self.assertFalse(meshes.unify_uv_maps(mesh, names), names)
        self.assertEqual(len(mesh.uv_layers), 2)
        self.assertTrue(meshes.unify_uv_maps(mesh, {1: "Bake"}))
        self.assertFalse(meshes.unify_uv_maps(mesh, {1: "Bake"}))
        self.assertEqual(len(mesh.uv_layers), 3)

    # Objects are matched to the UV map of each of their materials by the material's name.
    def test_by_material_name(self):
        mesh = two_squares()
        obj = bpy.data.objects.new("unify_object", mesh)
        meshes.unify_object_uv_maps([obj], {"unify_Baked": "Bake", "unify_Own": None})
        self.assertEqual(face_uvs(mesh, "UVMap", 1), face_uvs(mesh, "Bake", 1))
        self.assertEqual(face_uvs(mesh, "UVMap", 0), [(0.1, 0.1)] * 4)


if __name__ == "__main__":
    unittest.main()
