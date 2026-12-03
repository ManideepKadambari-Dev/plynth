import json
import math
import unittest

import bpy

from test_build_materials import MaterialBuildTest


# Returns where a point given in metres lands on a texture placed by (u offset, v offset, degrees).
def undo(u, v, placement):
    du, dv, degrees = placement
    u, v = u - du, v - dv
    angle = -math.radians(degrees)
    return u * math.cos(angle) - v * math.sin(angle), u * math.sin(angle) + v * math.cos(angle)


class UvPlacementTests(MaterialBuildTest):
    # Checks every corner of an object's faces against the UV a placement gives: the surface's placement, then the
    # material's, undone and divided by the tile size. sign is -1 for a ceiling, whose V runs along minus Y.
    def assert_floor_uvs(self, name, tile, sign, material=None, surface=None):
        obj = bpy.data.objects[name]
        layer = obj.data.uv_layers["UVMap"]
        for polygon in obj.data.polygons:
            for index in polygon.loop_indices:
                co = obj.data.vertices[obj.data.loops[index].vertex_index].co
                u, v = co.x, sign * co.y
                for placement in (surface, material):
                    if placement is not None:
                        u, v = undo(u, v, placement)
                got = layer.uv[index].vector
                self.assertAlmostEqual(got[0], u / tile[0], delta=1e-5)
                self.assertAlmostEqual(got[1], v / tile[1], delta=1e-5)

    # A material's offset and rotation move and turn its texture on every surface it is on, and materials.json
    # says what was applied.
    def test_material_placement(self):
        placed = self.make_material("paint_a", tile=(2.0, 0.5))
        placed["uv_offset"] = [0.5, 0.0]
        placed["uv_rotation"] = 90.0
        params = self.with_materials(floor="paint_a", ceiling="paint_b",
                                     entries=[placed, self.make_material("paint_b", tile=(1.0, 4.0))])
        self.build_open(params)
        self.assert_floor_uvs("f1_r1_Floor", (2.0, 0.5), 1.0, material=(0.5, 0.0, 90.0))
        self.assert_floor_uvs("f1_r1_Ceiling", (1.0, 4.0), -1.0)
        with open(self.path("build", "materials.json"), encoding="utf-8") as handle:
            entries = {entry["name"]: entry for entry in json.load(handle)["materials"]}
        floor = [entry for entry in entries.values() if entry.get("material") == "paint_a"][0]
        self.assertEqual(floor["uv_offset"], [0.5, 0.0])
        self.assertEqual(floor["uv_rotation"], 90.0)
        ceiling = [entry for entry in entries.values() if entry.get("material") == "paint_b"][0]
        self.assertNotIn("uv_offset", ceiling)

    # A surface's placement comes after its material's, its tile size replaces the material's width with the same
    # proportion, and other surfaces of the same material keep theirs.
    def test_surface_placement(self):
        placed = self.make_material("paint_a", tile=(2.0, 0.5))
        placed["uv_offset"] = [0.25, 0.0]
        params = self.with_materials(floor="paint_a", ceiling="paint_a", entries=[placed])
        params["surface_uvs"] = [{"slot": "Floor_r1", "offset": [0.0, 1.0], "rotation": 30.0, "tile_size": 1.0,
                                  "object": "f1_r1_Floor", "match": {}},
                                 {"slot": "Ceiling_r9", "offset": [5.0, 5.0], "rotation": 0.0, "tile_size": None}]
        self.build_open(params)
        self.assert_floor_uvs("f1_r1_Floor", (1.0, 0.25), 1.0, material=(0.25, 0.0, 0.0), surface=(0.0, 1.0, 30.0))
        self.assert_floor_uvs("f1_r1_Ceiling", (2.0, 0.5), -1.0, material=(0.25, 0.0, 0.0))

    # A wall side placement takes only the faces of that side of that wall.
    def test_wall_side_placement(self):
        params = self.with_materials(inside="paint_a", outside="paint_b",
                                     entries=[self.make_material("paint_a", tile=(1.0, 1.0)),
                                              self.make_material("paint_b", tile=(1.0, 1.0))])
        self.build_open(params)
        walls = bpy.data.objects["f1_Walls"]
        before = [tuple(item.vector) for item in walls.data.uv_layers["UVMap"].uv]
        wall_id = list(walls["plynth_walls"])[0]
        params["surface_uvs"] = [{"slot": "Wall_x_Left", "offset": [0.5, 0.0], "rotation": 0.0, "tile_size": None,
                                  "object": "f1_Walls", "match": {"wall": wall_id, "side": "left"}}]
        self.build_open(params)
        walls = bpy.data.objects["f1_Walls"]
        after = [tuple(item.vector) for item in walls.data.uv_layers["UVMap"].uv]
        self.assertEqual(len(before), len(after))
        moved = [i for i, (a, b) in enumerate(zip(before, after)) if abs(a[0] - b[0]) > 1e-6 or abs(a[1] - b[1]) > 1e-6]
        self.assertTrue(moved)
        self.assertLess(len(moved), len(before))
        for i in moved:
            self.assertAlmostEqual(before[i][0] - after[i][0], 0.5, delta=1e-5)
            self.assertAlmostEqual(before[i][1], after[i][1], delta=1e-5)


if __name__ == "__main__":
    unittest.main()
