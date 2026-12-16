import math
import os
import types
import unittest

import bpy
from mathutils import Matrix

import helpers
import shape_helpers as sh
from export_helpers import ExportTest, fixture_project, job_params, read_names
from plynth import scene
from plynth.exporting import groups as groups_module
from plynth.exporting import instances

ONE_GROUP = [{"id": "building", "file": "Square.fbx", "kinds": [], "ids": []}]
FILE = "Square_Instances.fbx"


# Returns the rows of a placement's 16 numbers as a matrix.
def matrix_of(flat):
    return Matrix([flat[0:4], flat[4:8], flat[8:12], flat[12:16]])


# Returns the positions of the vertices of an object moved by a matrix, rounded and sorted, so two sets of
# points compare whatever order they come in.
def moved_points(obj, matrix):
    return sorted(tuple(round(c, 4) for c in (matrix @ v.co)) for v in obj.data.vertices)


# Returns the volume a mesh encloses by the direction of its faces: positive when they face outwards.
def signed_volume(obj):
    mesh = obj.data
    mesh.calc_loop_triangles()
    total = 0.0
    for tri in mesh.loop_triangles:
        a, b, c = (mesh.vertices[i].co for i in tri.vertices)
        total += a.dot(b.cross(c)) / 6.0
    return total


# Returns the world positions of the vertices of every mesh of an asset collection, moved by a matrix.
def asset_points(asset, matrix):
    objects = sorted((o for o in bpy.data.collections[asset].objects if o.type == "MESH"), key=lambda o: o.name)
    return sorted(tuple(round(c, 4) for c in (matrix @ v.co)) for o in objects for v in o.data.vertices)


class InstanceStepTests(helpers.TempFolderTest):
    # Makes a scene with the building slab, the asset and the placements given as (name, kind, id, location,
    # rotation, scale), and returns the empties by name.
    def make(self, placements, asset="chair", small=False):
        sh.start_scene()
        sh.add_asset(asset, small)
        found = {p[0]: sh.place(p[0], asset, p[1], p[2], p[3], p[4], p[5]) for p in placements}
        bpy.context.view_layer.update()
        return found

    # Runs the step with the given shaping and groups and returns its context.
    def run_step(self, shaping_words=None, groups=None, texture_budget=None):
        params = {"groups": groups or ONE_GROUP, "shaping": sh.shaping(**(shaping_words or {})),
                  "texture_budget": texture_budget or dict(sh.TEXTURE_BUDGET)}
        ctx = types.SimpleNamespace(params=params, state={})
        instances.run(ctx)
        return ctx

    # Returns three chairs placed in the building.
    def chairs(self):
        return [("chair_i1", "item", "i1", (1.0, 2.0, 0.0), 0.0, (1, 1, 1)),
                ("chair_i2", "item", "i2", (3.0, 1.0, 0.0), math.radians(90), (1, 1, 1)),
                ("chair_i3", "item", "i3", (-2.0, 0.5, 0.0), math.radians(30), (1, 1, 1))]

    # An asset placed three times becomes one mesh of kind instance with a placement for each copy, and the
    # empties are gone.
    def test_repeated_asset_made_once(self):
        self.make(self.chairs())
        ctx = self.run_step({"instances": True})
        records = ctx.state["instance_records"]
        self.assertEqual(len(records), 1)
        record = records[0]
        obj = record["object"]
        self.assertEqual(obj.name, "Chair")
        self.assertEqual(obj["plynth_kind"], "instance")
        self.assertEqual(obj["plynth_asset"], "chair")
        self.assertEqual(record["kind"], "item")
        self.assertFalse(record["mirrored"])
        self.assertEqual(len(obj.data.vertices), 16)
        self.assertEqual([p["id"] for p in record["placements"]], ["i1", "i2", "i3"])
        self.assertEqual({p["group"] for p in record["placements"]}, {"building"})
        self.assertEqual([o.name for o in bpy.data.objects if o.type == "EMPTY"], [])
        self.assertIn(obj.name, bpy.data.collections["Instances"].objects)
        self.assertGreater(signed_volume(obj), 0)

    # A placing empty of kind stair is never taken, however often the asset is placed.
    def test_stair_is_never_instanced(self):
        self.make([("stair_s1", "stair", "s1", (1.0, 2.0, 0.0), 0.0, (1, 1, 1)),
                   ("stair_s2", "stair", "s2", (3.0, 1.0, 0.0), 0.0, (1, 1, 1))])
        ctx = self.run_step({"instances": True})
        self.assertEqual(ctx.state["instance_records"], [])
        self.assertEqual(len([o for o in bpy.data.objects if o.type == "EMPTY"]), 2)

    # Every placement takes the mesh to where the copy stood: the matrix times the mesh gives the copy's points.
    def test_matrices_reproduce_the_placements(self):
        empties = self.make(self.chairs())
        want = {name: asset_points("chair", e.matrix_world) for name, e in empties.items()}
        ctx = self.run_step({"instances": True})
        record = ctx.state["instance_records"][0]
        got = [moved_points(record["object"], matrix_of(p["matrix"])) for p in record["placements"]]
        self.assertEqual(got, [want["chair_i1"], want["chair_i2"], want["chair_i3"]])

    # An item gets one convex hull in its own frame, tagged so no group takes it. The world collision made for the
    # placed items is gone.
    def test_item_hull_and_world_collision(self):
        empties = self.make(self.chairs())
        for empty in empties.values():
            sh.add_collision(empty)
        self.run_step({"instances": True})
        hulls = [o for o in bpy.data.objects if o.get("plynth_kind") == "collision"]
        self.assertEqual(len(hulls), 1)
        self.assertTrue(hulls[0].get(groups_module.INSTANCE_HULL))
        self.assertEqual(hulls[0]["plynth_collision_for"], "Chair")
        self.assertTrue(groups_module.is_standalone(hulls[0]))
        bounds = scene.world_bounds([hulls[0]])
        self.assertAlmostEqual(bounds[0].z, 0.0, places=3)
        self.assertAlmostEqual(bounds[1].z, 0.5, places=3)

    # Windows and doors get no hull. A mirrored placement uses the mirrored mesh, so every matrix has a positive
    # determinant, the mirrored mesh faces outwards, and each copy's points are where the copy stood.
    def test_mirrored_window(self):
        windows = [("window_o1", "window", "o1", (1.0, 0.0, 1.0), 0.0, (1, 1, 1)),
                   ("window_o2", "window", "o2", (4.0, 0.0, 1.0), math.radians(90), (-1, 1, 1)),
                   ("window_o3", "window", "o3", (7.0, 0.0, 1.0), 0.0, (1.2, 1, 1))]
        empties = self.make(windows, asset="window")
        want = {name: asset_points("window", e.matrix_world) for name, e in empties.items()}
        ctx = self.run_step({"instances": True})
        found = {r["object"].name: r for r in ctx.state["instance_records"]}
        self.assertEqual(sorted(found), ["Window", "Window_Mirrored"])
        self.assertFalse(found["Window"]["mirrored"])
        self.assertTrue(found["Window_Mirrored"]["mirrored"])
        self.assertEqual([p["id"] for p in found["Window"]["placements"]], ["o1", "o3"])
        self.assertEqual([p["id"] for p in found["Window_Mirrored"]["placements"]], ["o2"])
        for record in found.values():
            self.assertGreater(signed_volume(record["object"]), 0)
            for placement in record["placements"]:
                matrix = matrix_of(placement["matrix"])
                self.assertGreater(matrix.to_3x3().determinant(), 0)
                self.assertEqual(moved_points(record["object"], matrix), want["window_" + placement["id"]])
        self.assertEqual([o for o in bpy.data.objects if o.get("plynth_kind") == "collision"], [])
        original = found["Window"]["object"].data.vertices
        mirrored = found["Window_Mirrored"]["object"].data.vertices
        self.assertAlmostEqual(min(v.co.x for v in original), -max(v.co.x for v in mirrored), places=5)

    # Set dressing has no plan id of its own: the placement says none, and the group is found by the room.
    def test_dressing_has_no_id(self):
        self.make([("chair_r1_a", "dressing", "r1", (1, 1, 0), 0.0, (1, 1, 1)),
                   ("chair_r1_b", "dressing", "r1", (2, 1, 0), 0.0, (1, 1, 1))])
        ctx = self.run_step({"instances": True})
        record = ctx.state["instance_records"][0]
        self.assertEqual(record["kind"], "dressing")
        self.assertEqual([p["id"] for p in record["placements"]], [None, None])
        self.assertEqual(len([o for o in bpy.data.objects if o.get(groups_module.INSTANCE_HULL)]), 1)

    # Each placement names the group that takes it, by the same rules as the objects of the building.
    def test_group_of_each_placement(self):
        self.make(self.chairs())
        groups = [{"id": "furniture", "file": "Square_Furniture.fbx", "kinds": [], "ids": [], "name": "Furniture",
                   "members": [{"kind": "item", "id": "i1"}]},
                  {"id": "rest", "file": "Square.fbx", "kinds": [], "ids": [], "name": "Rest", "members": [],
                   "rest": True}]
        ctx = self.run_step({"instances": True}, groups)
        record = ctx.state["instance_records"][0]
        self.assertEqual([(p["id"], p["group"]) for p in record["placements"]],
                         [("i1", "furniture"), ("i2", "rest"), ("i3", "rest")])

    # A placement no group takes stays where it is, so the groups check still names it.
    def test_placement_no_group_takes_stays(self):
        self.make(self.chairs())
        groups = [{"id": "structure", "file": "Square.fbx", "kinds": ["slab"], "ids": []}]
        ctx = self.run_step({"instances": True}, groups)
        self.assertEqual(ctx.state["instance_records"], [])
        self.assertEqual(len([o for o in bpy.data.objects if o.type == "EMPTY"]), 3)

    # An asset used once stays as it is, and so does everything when the job does not ask for instances.
    def test_single_use_and_off_stay(self):
        empties = self.make(self.chairs()[:1])
        ctx = self.run_step({"instances": True})
        self.assertEqual(ctx.state["instance_records"], [])
        self.assertIn(empties["chair_i1"].name, bpy.data.objects)
        self.assertEqual(ctx.state["item_output"], [{"name": "chair", "kind": "asset", "placed": 1,
                                                      "instanced": False, "small": False, "triangles": 24}])
        self.make(self.chairs())
        for words in ({"instances": False}, None):
            ctx = self.run_step(words)
            self.assertEqual(ctx.state["instance_records"], [])
            self.assertEqual(len([o for o in bpy.data.objects if o.type == "EMPTY"]), 3)
            self.assertEqual([(i["placed"], i["instanced"]) for i in ctx.state["item_output"]], [(3, False)])

    # A job with no shaping at all behaves as one that asks for nothing.
    def test_no_shaping_key(self):
        self.make(self.chairs())
        ctx = types.SimpleNamespace(params={"groups": ONE_GROUP}, state={})
        instances.run(ctx)
        self.assertEqual(ctx.state["instance_records"], [])
        self.assertEqual(ctx.state["item_output"][0]["placed"], 3)

    # The items list a small asset as small, and an item with a look (a real copy of its objects) and a generator
    # item as themselves, never instanced.
    def test_items_listing(self):
        sh.start_scene()
        sh.add_asset("cup", small=True)
        sh.place("cup_i1", "cup", "item", "i1")
        sh.place("cup_i2", "cup", "item", "i2")
        for number in (1, 2):
            copy = sh.add_box("sofa_look_i%d" % number, (number * 2.0, 0.0, 0.5), (0.5, 0.5, 0.5), ["Fabric"])
            copy["plynth_kind"] = "item"
            copy["plynth_id"] = "c%d" % number
            copy["plynth_asset"] = "sofa_look"
        generated = sh.add_box("shelf_g1", (0.0, 5.0, 1.0), (0.4, 0.2, 1.0), ["Wood"])
        generated["plynth_kind"] = "generator"
        generated["plynth_id"] = "g1"
        generated["plynth_generator"] = "shelf"
        ctx = self.run_step({"instances": True})
        items = {(i["name"], i["kind"]): i for i in ctx.state["item_output"]}
        self.assertEqual(sorted(items), [("cup", "asset"), ("shelf_g1", "generator"), ("sofa_look", "asset")])
        self.assertTrue(items[("cup", "asset")]["small"])
        self.assertTrue(items[("cup", "asset")]["instanced"])
        self.assertEqual(items[("cup", "asset")]["placed"], 2)
        self.assertEqual((items[("sofa_look", "asset")]["placed"], items[("sofa_look", "asset")]["instanced"]),
                         (2, False))
        self.assertEqual(items[("sofa_look", "asset")]["triangles"], 12)
        self.assertEqual(items[("shelf_g1", "generator")]["triangles"], 12)
        self.assertFalse(items[("shelf_g1", "generator")]["instanced"])
        self.assertIn("sofa_look_i1", bpy.data.objects)
        self.assertIn("shelf_g1", bpy.data.objects)
        self.assertEqual([r["asset"] for r in ctx.state["instance_records"]], ["cup"])


class InstanceExportTests(helpers.TempFolderTest):
    # Builds the scene of three chairs, two windows (one mirrored) and a cup used once, saves it and returns its
    # path.
    def make_blend(self, chair_scales=None):
        sh.start_scene()
        sh.add_asset("chair")
        sh.add_asset("window")
        sh.add_asset("cup", small=True)
        # The seat and leg materials look different, so the export keeps both slots (equal ones are merged).
        sh.material("Wood").diffuse_color = (0.4, 0.25, 0.1, 1.0)
        for number, x in enumerate((1.0, 3.0, 5.0), start=1):
            scale = (chair_scales or {}).get(number, (1.0, 1.0, 1.0))
            sh.add_collision(sh.place("chair_i%d" % number, "chair", "item", "i%d" % number, (x, 2.0, 0.0), 0.0, scale))
        sh.place("window_o1", "window", "window", "o1", (1.0, 0.0, 1.0))
        sh.place("window_o2", "window", "window", "o2", (4.0, 0.0, 1.0), 0.0, (-1, 1, 1))
        sh.place("cup_i9", "cup", "item", "i9", (2.0, 2.0, 0.8))
        path = self.path("building.blend")
        bpy.ops.wm.save_as_mainfile(filepath=path)
        return path

    # Returns the job params for the scene with the shaping words, writing into a staging folder of this test.
    def job(self, profile, chair_scales=None, **words):
        params = job_params(write=True, force=True, profile=profile)
        params["blend_file"] = self.make_blend(chair_scales)
        params["output_folder"] = self.path("export", ".staging")
        params["shaping"] = sh.shaping(**words)
        params["texture_budget"] = dict(sh.TEXTURE_BUDGET)
        return params

    # Returns the names of the files under a folder of this test.
    def files_in(self, folder):
        found = []
        for _, _, names in os.walk(self.path(folder)):
            found += names
        return sorted(found)

    # The unreal export writes the chairs and the windows once each into the instances file, with every placement,
    # a hull for the chair and none for the windows, and leaves them out of the building's file. The cup used
    # once stays in the building.
    def test_unreal_instances_file(self):
        params = self.job("unreal", instances=True, instances_file=FILE)
        result = self.run_task("export", params, job_id="export-1")
        self.assertTrue(result["ok"], result["error"])
        output = result["output"]
        self.assertTrue(output["written"])
        made = output["instances"]
        self.assertEqual(made["file"], FILE)
        self.assertEqual([m["name"] for m in made["meshes"]], ["SM_Chair", "SM_Window", "SM_Window_Mirrored"])
        by_name = {m["name"]: m for m in made["meshes"]}
        self.assertEqual(len(by_name["SM_Chair"]["placements"]), 3)
        self.assertEqual(by_name["SM_Chair"]["kind"], "item")
        self.assertTrue(by_name["SM_Window_Mirrored"]["mirrored"])
        self.assertEqual(by_name["SM_Chair"]["slots"], 2)
        self.assertEqual(by_name["SM_Chair"]["triangles"], 24)
        self.assertEqual(made["triangles"], 24 * 3)
        self.assertEqual(made["objects"], 4)
        names = read_names(self.path("export", ".staging", FILE))
        self.assertEqual(names, ["SM_Chair", "SM_Window", "SM_Window_Mirrored", "UCX_SM_Chair_00"])
        building = read_names(self.path("export", ".staging", "Square.fbx"))
        self.assertTrue(all("Chair" not in n and "Window" not in n for n in building), building)
        items = {i["name"]: i for i in output["items"]}
        self.assertEqual([(i["placed"], i["instanced"]) for i in (items["chair"], items["window"], items["cup"])],
                         [(3, True), (2, True), (1, False)])
        checks = {c["id"]: c for c in output["checks"]}
        self.assertEqual(checks["instances_file"]["status"], "pass", checks["instances_file"])
        self.assertEqual(checks["naming"]["status"], "pass", checks["naming"])
        self.assertEqual(checks["transforms"]["status"], "pass", checks["transforms"])

    # Chairs sized differently (issue 329) still share the one chair mesh in the instances file, each placement keeping its
    # own scale, and the size of the asset is the size of its largest copy.
    def test_scaled_copies_share_a_mesh(self):
        params = self.job("unreal", chair_scales={2: (2.0, 1.0, 0.5), 3: (1.0, 1.5, 1.5)}, instances=True,
                          instances_file=FILE)
        result = self.run_task("export", params, job_id="export-1")
        self.assertTrue(result["ok"], result["error"])
        made = result["output"]["instances"]
        self.assertEqual([m["name"] for m in made["meshes"]], ["SM_Chair", "SM_Window", "SM_Window_Mirrored"])
        chair = {m["name"]: m for m in made["meshes"]}["SM_Chair"]
        self.assertEqual(len(chair["placements"]), 3)
        scales = sorted(tuple(round(matrix_of(p["matrix"]).to_scale()[axis], 4) for axis in range(3))
                        for p in chair["placements"])
        self.assertEqual(scales, [(1.0, 1.0, 1.0), (1.0, 1.5, 1.5), (2.0, 1.0, 0.5)])
        checks = {c["id"]: c for c in result["output"]["checks"]}
        self.assertEqual(checks["instances_file"]["status"], "pass", checks["instances_file"])

    # The building's counts leave the instance meshes out, and the world collision of the chairs is gone.
    def test_building_counts(self):
        output = self.run_task("export", self.job("unreal", instances=True, instances_file=FILE),
                               job_id="export-1")["output"]
        plain = self.run_task("export", self.job("unreal"), job_id="export-2")["output"]
        self.assertIsNone(plain["instances"])
        self.assertEqual(plain["collision_objects"], output["collision_objects"] + 3)
        self.assertEqual(plain["triangles"], output["triangles"] + 5 * 24)

    # Without instances the unreal export has no instances file, its check says skipped, and the chairs stay in
    # the building. The plain profile never writes one and keeps every placement as its own mesh.
    def test_off_and_plain(self):
        output = self.run_task("export", self.job("unreal"), job_id="export-1")["output"]
        self.assertIsNone(output["instances"])
        self.assertEqual({c["id"]: c["status"] for c in output["checks"]}["instances_file"], "skipped")
        self.assertEqual([f for f in self.files_in("export") if f.endswith("_Instances.fbx")], [])
        plain = self.run_task("export", self.job("plain"), job_id="export-2")["output"]
        self.assertIsNone(plain["instances"])
        self.assertNotIn("instances_file", [c["id"] for c in plain["checks"]])
        names = read_names(self.path("export", ".staging", "Square.fbx"))
        self.assertEqual(len([n for n in names if n.startswith("chair_i")]), 3)
        self.assertEqual([i["name"] for i in plain["items"]], ["chair", "cup", "window"])


class FixtureInstanceTests(ExportTest):
    profile = "unreal"

    # The cottage fixture has the same sofa twice: the unreal export with instances writes it once with both
    # placements, the building keeps no sofa, and no check fails.
    def test_sofa_once(self):
        fixture_project(clean=True)
        params = self.params(clean=True)
        params["shaping"] = sh.shaping(instances=True, instances_file=FILE)
        params["texture_budget"] = dict(sh.TEXTURE_BUDGET)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        output = result["output"]
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] == "fail"], [])
        self.assertTrue(output["written"])
        made = output["instances"]
        self.assertEqual([m["name"] for m in made["meshes"]], ["SM_Sofa"])
        self.assertEqual([p["id"] for p in made["meshes"][0]["placements"]], ["i1", "i2"])
        self.assertEqual({p["group"] for p in made["meshes"][0]["placements"]}, {"building"})
        for placement in made["meshes"][0]["placements"]:
            self.assertGreater(matrix_of(placement["matrix"]).to_3x3().determinant(), 0)
        self.assertIn("SM_Sofa", read_names(self.path("export", ".staging", FILE)))
        self.assertEqual([n for n in read_names(self.path("export", ".staging", "Square.fbx"))
                          if "sofa" in n.lower()], [])


if __name__ == "__main__":
    unittest.main()
