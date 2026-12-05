import copy
import os
import unittest

import bpy
from mathutils import Matrix, Vector

import test_build_assets
import test_build_parts
import test_build_railing_assets
from build_helpers import BuildTest
from schema_check import SCHEMA_FOLDER, load_schema, validate

PILLAR_SIZE = (0.3, 0.3, 2.4)
SCHEMA_FILE = os.path.join(SCHEMA_FOLDER, "blender-job-part-assets.schema.json")


# Two column copies on the floor and one band copy, as core writes them: the second column stretched up, the band
# turned a quarter turn.
def part_entries(look=None):
    entries = [
        {"part": "cl1", "kind": "column", "role": "column", "object": "f1_cl1_Column_01", "asset": "pillar",
         "location": [6.5, -1.5, 0.0], "rotation_z": 0.0, "scale": [1.0, 1.0, 1.0], "materials": [],
         "hidden_parts": []},
        {"part": "cl2", "kind": "column", "role": "column", "object": "f1_cl2_Column_01", "asset": "pillar",
         "location": [8.5, -1.5, 0.0], "rotation_z": 0.0, "scale": [1.0, 1.0, 1.1], "materials": [],
         "hidden_parts": []},
        {"part": "bd1", "kind": "band", "role": "band", "object": "f1_bd1_Band_01", "asset": "pillar",
         "location": [7.5, -2.5, 0.0], "rotation_z": 1.5707963267948966, "scale": [1.0, 1.0, 0.5], "materials": [],
         "hidden_parts": []},
    ]
    if look is not None:
        entries[0]["hidden_parts"] = look
    return entries


# Builds the square room with catalog assets placed in place of two columns and a band.
class PartAssetTests(BuildTest):
    make_asset = test_build_assets.AssetBuildTests.make_asset
    run_build = test_build_assets.AssetBuildTests.run_build
    box_asset = test_build_railing_assets.RailingAssetTests.box_asset

    # The job: the room and the part asset entries.
    def params(self, assets=None, entries=None):
        params = copy.deepcopy(test_build_parts.parts_params())
        params["assets"] = assets if assets is not None else [self.box_asset("pillar", PILLAR_SIZE)]
        floor = params["floors"][0]
        floor["parts"] = []
        floor["strip_lights"] = []
        floor["part_assets"] = entries if entries is not None else part_entries()
        return params

    # Every entry without a look becomes one instance empty of its asset, named, tagged and placed by the job, with
    # one convex hull placed the same way.
    def test_copies_placed_with_hulls(self):
        params = self.params()
        result = self.run_build(params)
        self.assertEqual(result["output"]["problems"], [])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        bpy.context.view_layer.update()
        for entry in params["floors"][0]["part_assets"]:
            obj = bpy.data.objects[entry["object"]]
            self.assertEqual(obj.instance_type, "COLLECTION")
            self.assertEqual(obj.instance_collection.name, entry["asset"])
            self.assertEqual(obj["plynth_kind"], entry["kind"])
            self.assertEqual(obj["plynth_id"], entry["part"])
            self.assertEqual(obj["plynth_asset"], entry["asset"])
            self.assertEqual(obj["plynth_role"], entry["role"])
            wanted = Matrix.LocRotScale(Vector(entry["location"]), Matrix.Rotation(entry["rotation_z"], 3, "Z"),
                                        Vector(entry["scale"]))
            hull = bpy.data.objects[entry["object"] + "_Collision_00"]
            self.assertEqual(hull["plynth_kind"], "collision")
            for row in range(4):
                for column in range(4):
                    self.assertAlmostEqual(obj.matrix_world[row][column], wanted[row][column], delta=1e-6)
                    self.assertAlmostEqual(hull.matrix_world[row][column], wanted[row][column], delta=1e-6)

    # The stretched column reaches 1.1 times the asset's height.
    def test_scaled_size_in_the_world(self):
        self.run_build(self.params())
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        bpy.context.view_layer.update()
        empty = bpy.data.objects["f1_cl2_Column_01"]
        corners = [empty.matrix_world @ Vector(c) for o in empty.instance_collection.all_objects
                   if o.type == "MESH" for c in o.bound_box]
        self.assertAlmostEqual(min(c.z for c in corners), 0.0, delta=1e-4)
        self.assertAlmostEqual(max(c.z for c in corners), 2.4 * 1.1, delta=1e-4)

    # A copy with a look is a real mesh, still placed and tagged by the job.
    def test_copy_with_a_look_is_a_mesh(self):
        params = self.params(entries=part_entries(look=["nothing"]))
        result = self.run_build(params)
        self.assertEqual(result["output"]["problems"], [])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        obj = bpy.data.objects["f1_cl1_Column_01"]
        self.assertEqual(obj.type, "MESH")
        self.assertEqual(obj["plynth_kind"], "column")
        self.assertEqual(obj["plynth_asset"], "pillar")
        self.assertAlmostEqual(obj.location.x, 6.5, delta=1e-6)

    # An asset whose file is missing gives one asset_load_failed for each part and role and nothing is placed.
    def test_missing_asset(self):
        assets = [{"id": "pillar", "blend_file": self.path("nowhere", "asset.blend"), "collection": "pillar",
                   "materials": []}]
        result = self.run_build(self.params(assets))
        problems = [(p["code"], p["severity"], p["object"]) for p in result["output"]["problems"]
                    if p["code"] == "asset_load_failed" and p["step"] == "part_assets"]
        self.assertEqual(sorted(problems), [("asset_load_failed", "error", "bd1"), ("asset_load_failed", "error", "cl1"),
                                            ("asset_load_failed", "error", "cl2")])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        self.assertNotIn("f1_cl1_Column_01", bpy.data.objects)
        self.assertTrue(os.path.isfile(self.path("build", "building.fbx")))

    # A floor with no part assets builds without problems.
    def test_none(self):
        result = self.run_build(self.params(entries=[]))
        self.assertEqual(result["output"]["problems"], [])

    # The entries match the contract schema.
    @unittest.skipUnless(os.path.isfile(SCHEMA_FILE), "the part assets schema is not in this branch yet")
    def test_entries_match_schema(self):
        entries = part_entries()
        for entry in entries:
            entry["materials"] = [{"slot": "Wood", "material": None, "build_slot": "Furniture"}]
        self.assertEqual(validate(entries, load_schema("blender-job-part-assets")), [])

    # A copy with rotation_x is tilted about its own x before it is turned, as an exposed rafter falls with its roof,
    # and its hull is tilted the same way.
    def test_rotation_x_tilts_before_the_turn(self):
        entry = {"part": "roof", "kind": "rafter", "role": "rafter", "object": "f1_roof_Rafter_01", "asset": "pillar",
                 "location": [7.5, -1.5, 2.0], "rotation_x": 0.5, "rotation_z": 1.0, "scale": [1.0, 1.0, 1.0],
                 "materials": [], "hidden_parts": []}
        result = self.run_build(self.params(entries=[entry]))
        self.assertEqual(result["output"]["problems"], [])
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
        bpy.context.view_layer.update()
        obj = bpy.data.objects[entry["object"]]
        turn = Matrix.Rotation(entry["rotation_z"], 3, "Z") @ Matrix.Rotation(entry["rotation_x"], 3, "X")
        wanted = Matrix.LocRotScale(Vector(entry["location"]), turn, Vector(entry["scale"]))
        hull = bpy.data.objects[entry["object"] + "_Collision_00"]
        for row in range(4):
            for column in range(4):
                self.assertAlmostEqual(obj.matrix_world[row][column], wanted[row][column], delta=1e-6)
                self.assertAlmostEqual(hull.matrix_world[row][column], wanted[row][column], delta=1e-6)


if __name__ == "__main__":
    unittest.main()
