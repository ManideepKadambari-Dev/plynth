import copy
import json
import os
import unittest

import bpy
from mathutils import Vector

import stair_asset_helpers as fixtures
import test_build_asset_looks
from build_helpers import BuildTest, load_params
from plynth import scene
from schema_check import SCHEMA_FOLDER, load_schema, validate

OLD_X = (0.6, 4.92)
OLD_Y = (-2.0, -1.0)
CENTRE_Y = -1.5
FLOOR_ABOVE = 3.2
RISE = 3.2
STRAIGHT = "stair_straight"
U_SHAPE = "stair_u"


# Returns the value with each ring of the old well moved to the box of the asset stair, and anything else as it was.
def move_rings(value, width, depth):
    old = [[OLD_X[0], OLD_Y[0]], [OLD_X[1], OLD_Y[0]], [OLD_X[1], OLD_Y[1]], [OLD_X[0], OLD_Y[1]]]
    if isinstance(value, list):
        if value in (old, old[::-1]) or (len(value) == 4 and all(isinstance(p, list) and len(p) == 2 and not any(isinstance(c, (list, dict)) for c in p) for p in value) and sorted(value) == sorted(old)):
            return [[OLD_X[0] + (p[0] - OLD_X[0]) / (OLD_X[1] - OLD_X[0]) * depth,
                     CENTRE_Y + (p[1] - CENTRE_Y) * width] for p in value]
        return [move_rings(item, width, depth) for item in value]
    if isinstance(value, dict):
        return {key: move_rings(item, width, depth) for key, item in value.items()}
    return value


# Makes jobs of the two floor fixture with the stair of the first floor made from a catalog asset: straight with a
# rail, or U. Each asset stair is a hand written job entry following blender-job-stair-asset.schema.json.
class StairAssetJobs(BuildTest):
    make_looks = test_build_asset_looks.AssetLookTests.library_material

    # Saves the two fixture assets once for the test.
    def assets(self):
        if hasattr(self, "library"):
            return self.library
        straight = fixtures.save_asset(self.path("library", STRAIGHT, "asset.blend"), STRAIGHT, fixtures.fill_straight,
                                       fixtures.STRAIGHT_DEPTH)
        u_shape = fixtures.save_asset(self.path("library", U_SHAPE, "asset.blend"), U_SHAPE, fixtures.fill_u,
                                    fixtures.U_DEPTH)
        self.library = {STRAIGHT: (straight, fixtures.STRAIGHT_WIDTH, fixtures.STRAIGHT_DEPTH),
                        U_SHAPE: (u_shape, fixtures.U_WIDTH, fixtures.U_DEPTH)}
        return self.library

    # Makes the job params: the two floor fixture with the first floor's stair taken from asset_id.
    def job(self, asset_id=STRAIGHT, **asset_changes):
        blend, width, depth = self.assets()[asset_id]
        params = copy.deepcopy(load_params("two_floors_stair"))
        params["settings"]["bevel_width"] = 0.0
        params = move_rings(params, width, depth)
        params["assets"] = [{"id": asset_id, "blend_file": blend, "collection": asset_id, "materials": []}]
        stair = params["floors"][0]["stairs"][0]
        stair["steps"] = []
        stair["asset"] = {
            "id": asset_id,
            "location": [OLD_X[0] + depth / 2, CENTRE_Y, 0.0],
            "rotation_z": fixtures.climb_along_x(),
            "scale": [1.0, 1.0, RISE / fixtures.TOP],
        }
        stair["asset"].update(asset_changes)
        return params

    # Builds and returns the result.
    def run_build(self, params):
        result = self.build(params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result

    # Opens the saved building.
    def open_blend(self):
        bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))

    # Returns the world bounds of an object as (low, high).
    @staticmethod
    def bounds(obj):
        bpy.context.view_layer.update()
        points = [obj.matrix_world @ Vector(corner) for corner in obj.bound_box]
        return (Vector((min(p.x for p in points), min(p.y for p in points), min(p.z for p in points))),
                Vector((max(p.x for p in points), max(p.y for p in points), max(p.z for p in points))))

    # Returns the highest world z of the faces that use the named material.
    @staticmethod
    def top_of(obj, material):
        bpy.context.view_layer.update()
        heights = [(obj.matrix_world @ obj.data.vertices[i].co).z for p in obj.data.polygons
                   if obj.data.materials[p.material_index].name == material for i in p.vertices]
        return max(heights)

    # Returns how many faces of an object use the named material.
    @staticmethod
    def faces_of(obj, material):
        return len([p for p in obj.data.polygons if obj.data.materials[p.material_index].name == material])

# Checks what the build makes of an asset stair.
class StairAssetTests(StairAssetJobs):
    # The asset entry validates against the contract's schema when the repository has it.
    def test_entry_matches_schema(self):
        path = os.path.join(SCHEMA_FOLDER, "blender-job-stair-asset.schema.json")
        if not os.path.isfile(path):
            self.skipTest("the stair asset schema is not in the repository yet")
        with open(path, "r", encoding="utf-8") as handle:
            schema = json.load(handle)
        entry = self.job()["floors"][0]["stairs"][0]["asset"]
        self.assertEqual(validate(entry, schema), [])

    # Both hand written jobs match the build job schema as it stands.
    def test_jobs_match_job_schema(self):
        for asset_id in (STRAIGHT, U_SHAPE):
            params = self.job(asset_id)
            params["output_folder"] = self.path("build")
            job = {"format": "plynth-blender-job", "version": 1, "task": "build", "job_id": "x",
                   "result_file": self.path("r.json"), "params": params}
            self.assertEqual(validate(job, load_schema("blender-job")), [], asset_id)

    # A straight asset stair is one object named like Plynth's own, scaled on z only, with its top step at the
    # floor above and its box in the well. No Plynth steps are built and the hull is one convex mesh.
    def test_straight(self):
        result = self.run_build(self.job())
        self.assertEqual(result["output"]["problems"], [])
        self.assertEqual(result["output"]["counts"]["stairs"], 1)
        self.assertEqual(result["output"]["counts"]["collision"], 1)
        self.open_blend()
        stairs = [o for o in bpy.data.objects if o.get("plynth_kind") == "stair"]
        self.assertEqual([o.name for o in stairs], ["f1_s1_Stair"])
        obj = stairs[0]
        self.assertEqual(obj.type, "MESH")
        self.assertEqual(obj["plynth_id"], "s1")
        self.assertEqual(obj["plynth_asset"], STRAIGHT)
        self.assertEqual(tuple(obj.scale)[:2], (1.0, 1.0))
        self.assertAlmostEqual(obj.scale.z, RISE / fixtures.TOP, delta=1e-6)
        self.assertEqual(obj.users_collection[0].name, "f1")
        self.assertAlmostEqual(self.top_of(obj, "Wood"), FLOOR_ABOVE, delta=0.001)
        low, high = self.bounds(obj)
        self.assertAlmostEqual(low.x, OLD_X[0], delta=1e-4)
        self.assertAlmostEqual(high.x, OLD_X[1], delta=1e-4)
        self.assertAlmostEqual(low.y, OLD_Y[0], delta=0.06)
        self.assertAlmostEqual(high.y, OLD_Y[1], delta=0.06)
        self.assertAlmostEqual(low.z, 0.0, delta=1e-6)
        self.assertEqual(sorted(m.name for m in obj.data.materials), ["Metal", "Wood"])
        hull = bpy.data.objects["f1_s1_Stair_Collision_00"]
        self.assertEqual(hull["plynth_kind"], "collision")
        self.assertEqual(hull["plynth_collision_for"], "f1_s1_Stair")
        hull_low, hull_high = self.bounds(hull)
        self.assertAlmostEqual(hull_high.z, high.z, delta=0.01)
        self.assertAlmostEqual(hull_low.x, low.x, delta=0.01)
        self.assertEqual(len([o for o in bpy.data.objects if o.get("plynth_kind") == "collision"]), 1)

    # The U asset climbs to the floor above too, turned and sitting in its own well.
    def test_u_shape(self):
        result = self.run_build(self.job(U_SHAPE))
        self.assertEqual(result["output"]["problems"], [])
        self.assertEqual(result["output"]["counts"]["stairs"], 1)
        self.open_blend()
        obj = bpy.data.objects["f1_s1_Stair"]
        self.assertEqual(obj["plynth_asset"], U_SHAPE)
        self.assertAlmostEqual(self.top_of(obj, "Wood"), FLOOR_ABOVE, delta=0.001)
        low, high = self.bounds(obj)
        self.assertAlmostEqual(low.x, OLD_X[0], delta=1e-4)
        self.assertAlmostEqual(high.x, OLD_X[0] + fixtures.U_DEPTH, delta=1e-4)
        self.assertAlmostEqual(low.y, CENTRE_Y - fixtures.U_WIDTH / 2, delta=1e-4)
        self.assertAlmostEqual(high.y, CENTRE_Y + fixtures.U_WIDTH / 2, delta=1e-4)
        self.assertTrue(bpy.data.objects.get("f1_s1_Stair_Collision_00"))

    # A hidden part is left out of the mesh and of the hull.
    def test_hidden_part(self):
        self.run_build(self.job())
        self.open_blend()
        full = self.bounds(bpy.data.objects["f1_s1_Stair_Collision_00"])
        self.assertGreater(self.faces_of(bpy.data.objects["f1_s1_Stair"], "Metal"), 0)
        result = self.run_build(self.job(hidden_parts=["rail"]))
        self.assertEqual(result["output"]["problems"], [])
        self.open_blend()
        obj = bpy.data.objects["f1_s1_Stair"]
        self.assertEqual(self.faces_of(obj, "Metal"), 0)
        hull = self.bounds(bpy.data.objects["f1_s1_Stair_Collision_00"])
        self.assertLess(hull[1].z, full[1].z - 0.5)

    # A library material on the Wood slot is on every wooden face, the metal keeps the asset's own look, and the
    # materials file lists the material and the object's slots.
    def test_slot_material(self):
        params = self.job(materials=[{"slot": "Wood", "material": "oak_planks", "build_slot": "Stair_OakPlanks"}])
        params["materials"] = [self.make_looks("oak_planks", (200, 40, 40))]
        params["slots"] = list(params["slots"]) + [{"name": "Stair_OakPlanks", "material": "oak_planks",
                                                    "surface": "Stair"}]
        result = self.run_build(params)
        self.assertEqual(result["output"]["problems"], [])
        self.open_blend()
        obj = bpy.data.objects["f1_s1_Stair"]
        self.assertEqual(sorted(m.name for m in obj.data.materials), ["Metal", "Stair_OakPlanks"])
        with open(self.path("build", "materials.json"), "r", encoding="utf-8") as handle:
            data = json.load(handle)
        self.assertEqual({m["name"]: m["material"] for m in data["materials"]}["Stair_OakPlanks"], "oak_planks")
        listed = {o["name"]: o["slots"] for o in data["objects"]}
        self.assertEqual(sorted(listed["f1_s1_Stair"]), ["Metal", "Stair_OakPlanks"])

    # A material that is null keeps the asset's own look.
    def test_null_material(self):
        params = self.job(materials=[{"slot": "Wood", "material": None, "build_slot": "Stair_OakPlanks"}])
        self.run_build(params)
        self.open_blend()
        self.assertEqual(sorted(m.name for m in bpy.data.objects["f1_s1_Stair"].data.materials), ["Metal", "Wood"])

    # The asset keeps its own materials: the build does not give its slots the neutral Plynth look.
    def test_own_materials_kept(self):
        self.run_build(self.job())
        self.open_blend()
        mat = bpy.data.materials["Wood"]
        self.assertFalse([n for n in mat.node_tree.nodes if n.bl_idname == "ShaderNodeTexImage"])
        self.assertNotIn("Stair", [m.name for m in bpy.data.materials if m.users])

    # A job collision entry for the stair replaces the hull the build would make.
    def test_collision_entry_kept(self):
        params = self.job()
        params["floors"][0]["collision"].append({
            "target": {"kind": "stair", "id": "s1"}, "index": 0, "hulls": [],
            "pieces": [{"outline": [[0.6, -2.0], [4.92, -2.0], [4.92, -1.0], [0.6, -1.0]], "bottom": 0.0, "top": 1.0}]})
        result = self.run_build(params)
        self.assertEqual(result["output"]["counts"]["collision"], 1)
        self.open_blend()
        hull = bpy.data.objects["f1_s1_Stair_Collision_00"]
        self.assertEqual(len(hull.data.vertices), 8)

    # An asset that is not there is reported at the stair and nothing is built for it.
    def test_missing_asset(self):
        params = self.job()
        params["assets"][0]["blend_file"] = self.path("nowhere", "asset.blend")
        result = self.run_build(params)
        problems = result["output"]["problems"]
        self.assertEqual([(p["code"], p["severity"], p["object"], p["floor"]) for p in problems],
                         [("asset_load_failed", "error", "s1", "f1")])
        self.assertEqual(result["output"]["counts"]["stairs"], 0)

    # A copy with every part hidden fails with stair_failed and leaves no object.
    def test_everything_hidden(self):
        result = self.run_build(self.job(hidden_parts=["steps", "rail"]))
        problems = result["output"]["problems"]
        self.assertEqual([(p["code"], p["object"]) for p in problems], [("stair_failed", "s1")])
        self.assertEqual(result["output"]["counts"]["stairs"], 0)
        self.open_blend()
        self.assertFalse([o for o in bpy.data.objects if o.get("plynth_kind") == "stair"])

    # The FBX carries the stair object with both of its slots.
    def test_fbx(self):
        self.run_build(self.job())
        scene.clear_scene()
        bpy.ops.import_scene.fbx(filepath=self.path("build", "building.fbx"))
        stairs = [o for o in bpy.data.objects if o.type == "MESH" and "f1_s1_Stair" in o.name
                  and "Collision" not in o.name and "UCX" not in o.name]
        self.assertEqual(len(stairs), 1)
        self.assertEqual(sorted(m.name for m in stairs[0].data.materials), ["Metal", "Wood"])

    # A stair without an asset still builds its steps as before.
    def test_type_stair_unchanged(self):
        params = copy.deepcopy(load_params("two_floors_stair"))
        params["settings"]["bevel_width"] = 0.0
        result = self.run_build(params)
        self.assertEqual(result["output"]["counts"]["stairs"], 1)
        self.open_blend()
        obj = bpy.data.objects["f1_s1_Stair"]
        self.assertNotIn("plynth_asset", obj)
        self.assertEqual(obj.scale.z, 1.0)


if __name__ == "__main__":
    unittest.main()
