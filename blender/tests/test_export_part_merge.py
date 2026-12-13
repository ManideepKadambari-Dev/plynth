import copy
import json
import os

import bpy
from mathutils import Vector

import budget_helpers as scenes
import helpers
import shape_helpers as sh
from export_helpers import ExportTest
from plynth.exporting import part_merge
from plynth.exporting import part_merge_rules as rules
from plynth.exporting.profiles.unreal import join_parts
from test_export_kit import corner_piece, edge, floor_piece, make_kit, prism, solid, stair_piece

GROUP = "building"
FLOORS = [{"id": "f1", "bottom": 0.0, "top": 3.0}, {"id": "f2", "bottom": 3.2, "top": 6.2}]
ONE_GROUP = [{"id": GROUP, "file": "Square.fbx", "kinds": [], "ids": []}]


# Makes a part box with the kind and plan id and the materials on its faces in turn.
def part(name, kind, centre, half, materials):
    obj = sh.add_box(name, centre, half, materials)
    obj["plynth_kind"] = kind
    obj["plynth_id"] = name
    return obj


# Gives a material a bright glow, as a lamp shade has.
def glowing(name):
    material = sh.material(name)
    shader = material.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Emission Strength"].default_value = 4.0
    shader.inputs["Emission Color"].default_value = (1.0, 0.9, 0.7, 1.0)
    return material


# Returns the world points of the faces of an object that show a material.
def points_with(obj, material_name):
    names = [m.name if m is not None else "" for m in obj.data.materials]
    found = []
    for polygon in obj.data.polygons:
        if names[polygon.material_index].split(".")[0] == material_name:
            found += [obj.matrix_world @ obj.data.vertices[i].co for i in polygon.vertices]
    return found


# Reads an FBX file into an empty scene and returns its mesh objects by name.
def read_file(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    return {o.name: o for o in bpy.data.objects if o.type == "MESH"}


class PartMergeTests(helpers.TempFolderTest):
    # Makes trims, posts and a frame on two floors with five materials, and parts that keep their own component: a big
    # canopy, a chair, a stair and a glowing lamp. Returns the parts.
    def scene(self):
        sh.start_scene()
        parts = [part("trim_a", "trim", (0.0, -3.0, 2.8), (6.0, 0.1, 0.1), ["Trim_a"]),
                 part("trim_b", "trim", (0.0, 3.0, 2.8), (6.0, 0.1, 0.1), ["Trim_b"]),
                 part("post_1", "column", (1.0, 0.0, 1.0), (0.1, 0.1, 1.0), ["Post_a", "Post_b"]),
                 part("post_2", "column", (2.0, 0.0, 1.0), (0.1, 0.1, 1.0), ["Post_a", "Post_b"]),
                 part("frame_1", "frame", (3.0, 0.0, 1.5), (0.5, 0.05, 0.6), ["Frame_a"]),
                 part("rail_2", "railing", (0.0, -3.0, 4.2), (5.0, 0.05, 0.5), ["Rail_a"]),
                 part("canopy", "canopy", (0.0, -5.0, 3.0), (4.0, 1.5, 0.1), ["Trim_a"]),
                 part("chair", "item", (0.0, 1.0, 0.4), (0.3, 0.3, 0.4), ["Wood_a"]),
                 part("stair", "stair", (-2.0, 0.0, 1.5), (0.5, 1.5, 1.5), ["Wood_a"]),
                 part("lamp", "trim", (-1.0, 0.0, 2.5), (0.2, 0.2, 0.2), ["Shade"])]
        glowing("Shade")
        return parts

    # Merges the parts with their names and returns (merged meshes, hulls, records, files, parts kept apart).
    def merge(self, parts, hulls=()):
        joining, apart = part_merge.pick(parts)
        names = {o: o.name for o in parts}
        taken = {o.name.lower() for o in bpy.data.objects}
        found = part_merge.make(joining, list(hulls), names, "Square", GROUP, 0.5, taken, FLOORS, join_parts)
        return found + (apart,)

    # Small details and frames join; the big canopy, the chair, the stair and the glowing lamp keep their own.
    def test_pick(self):
        parts = self.scene()
        joining, apart = part_merge.pick(parts)
        self.assertEqual(sorted(o.name for o in joining),
                         ["frame_1", "post_1", "post_2", "rail_2", "trim_a", "trim_b"])
        self.assertEqual(sorted(o.name for o in apart), ["canopy", "chair", "lamp", "stair"])

    # The parts of each floor become one mesh of at most four materials in the building's frame, cut in material name
    # order, every face where it was; the second floor gets its own mesh and file.
    def test_one_mesh_per_floor_at_most_four_materials(self):
        parts = self.scene()
        before = {name: points_with(bpy.data.objects[name], material)
                  for name, material in (("trim_a", "Trim_a"), ("post_2", "Post_b"), ("rail_2", "Rail_a"))}
        meshes, hulls, records, files, apart = self.merge(parts)
        names = sorted(o.name for o in meshes)
        self.assertEqual(names, ["SM_Square_Merged_f1", "SM_Square_Merged_f1_2", "SM_Square_Merged_f2"])
        first = bpy.data.objects["SM_Square_Merged_f1"]
        second = bpy.data.objects["SM_Square_Merged_f1_2"]
        self.assertEqual(sorted(m.name for m in first.data.materials), ["Frame_a", "Post_a", "Post_b", "Trim_a"])
        self.assertEqual([m.name for m in second.data.materials], ["Trim_b"])
        for obj in meshes:
            self.assertLessEqual(len(obj.data.materials), rules.MAX_SLOTS)
            self.assertEqual(tuple(obj.matrix_world.translation), (0.0, 0.0, 0.0))
        for name, material in (("trim_a", "Trim_a"), ("post_2", "Post_b")):
            after = points_with(first, material)
            for point in before[name]:
                self.assertTrue(any((point - other).length < 1e-5 for other in after), name)
        rail = points_with(bpy.data.objects["SM_Square_Merged_f2"], "Rail_a")
        self.assertEqual(len(rail), len(before["rail_2"]))
        for name in ("trim_a", "trim_b", "post_1", "post_2", "frame_1", "rail_2"):
            self.assertIsNone(bpy.data.objects.get(name), name)
        self.assertEqual(sorted(files), ["f1", "f2"])
        self.assertEqual(sorted(o.name for o in files["f2"] if o.get("plynth_kind") != "collision"),
                         ["SM_Square_Merged_f2"])

    # Each record places its mesh once at the building's frame, says which parts and kinds it holds and has a hash.
    def test_records(self):
        meshes, hulls, records, files, apart = self.merge(self.scene())
        by_mesh = {r["mesh"]: r for r in records}
        first = by_mesh["SM_Square_Merged_f1"]
        self.assertEqual(first["kind"], "part")
        self.assertEqual(first["asset"], "part_merged")
        self.assertEqual(first["model"]["kind"], rules.MERGED_KIND)
        self.assertRegex(first["model"]["hash"], r"^[0-9a-f]{40}$")
        self.assertEqual(first["merged"]["floor"], "f1")
        self.assertEqual(first["merged"]["parts"], ["frame_1", "post_1", "post_2", "trim_a"])
        self.assertEqual(first["merged"]["kinds"], ["column", "frame", "trim"])
        self.assertEqual(first["placements"], [{"id": None, "group": GROUP, "matrix": rules.identity_matrix()}])
        self.assertEqual(first["slots"], 4)
        json.dumps(records)

    # Every part keeps the simple collision it would have alone, as UCX_ meshes of the merged mesh that holds it: the
    # build's own hull where it has one, else a box or a convex hull by its kind.
    def test_collision(self):
        parts = self.scene()
        given = sh.add_box("post_1_Collision_00", (1.0, 0.0, 1.0), (0.1, 0.1, 1.0))
        given["plynth_kind"] = "collision"
        given["plynth_collision_for"] = "post_1"
        meshes, hulls, records, files, apart = self.merge(parts, [given])
        by_mesh = {r["mesh"]: r for r in records}
        self.assertEqual(by_mesh["SM_Square_Merged_f1"]["model"]["collision"], "ucx")
        for hull in hulls:
            self.assertRegex(hull.name, r"^UCX_SM_Square_Merged_f[12](_2)?_\d\d$")
            self.assertEqual(hull["plynth_kind"], "collision")
            self.assertIn(hull["plynth_collision_for"], {o.name for o in meshes})
        mine = [h for h in hulls if h["plynth_collision_for"] == "SM_Square_Merged_f1"]
        # Two posts (the given hull and a box), the frame and trim_a (convex hulls); trim_b's hull is on the _2 mesh.
        self.assertEqual(len(mine), 4)
        self.assertEqual(len([h for h in hulls if h["plynth_collision_for"] == "SM_Square_Merged_f1_2"]), 1)
        self.assertIn(given, hulls)
        tops = sorted(max((h.matrix_world @ v.co).z for v in h.data.vertices) for h in mine)
        self.assertAlmostEqual(tops[0], 2.0, places=4)
        self.assertAlmostEqual(tops[-1], 2.9, places=4)

    # The same parts merged twice give the same names and hashes, and moving a part on the second floor changes only
    # that floor's hash: a sync imports that floor's file again and no other.
    def test_change_touches_one_floor(self):
        first = {r["mesh"]: r["model"]["hash"] for r in self.merge(self.scene())[2]}
        again = {r["mesh"]: r["model"]["hash"] for r in self.merge(self.scene())[2]}
        self.assertEqual(first, again)
        parts = self.scene()
        rail = bpy.data.objects["rail_2"]
        for vertex in rail.data.vertices:
            vertex.co += Vector((0.0, 0.2, 0.0))
        moved = {r["mesh"]: r["model"]["hash"] for r in self.merge(parts)[2]}
        self.assertEqual(sorted(moved), sorted(first))
        self.assertNotEqual(moved["SM_Square_Merged_f2"], first["SM_Square_Merged_f2"])
        self.assertEqual(moved["SM_Square_Merged_f1"], first["SM_Square_Merged_f1"])
        self.assertEqual(moved["SM_Square_Merged_f1_2"], first["SM_Square_Merged_f1_2"])


class PartMergeExportTests(ExportTest):
    profile = "unreal"

    # Saves a building with a wall, trims and posts on two floors and a canopy, and returns the params of an Unreal
    # send with the parts apart, with merge_parts on or off.
    def scene_params(self, merge=True):
        scenes.empty_scene()
        scenes.add_box("Wall_A", (-4.0, -0.1, 0.0), (4.0, 0.1, 6.2), "walls", material=sh.material("Wall_a"))
        for name, kind, centre, half, materials in (
                ("trim_1", "trim", (0.0, -0.3, 2.8), (4.0, 0.1, 0.1), ["Trim_a"]),
                ("post_1", "column", (1.0, -1.0, 1.0), (0.1, 0.1, 1.0), ["Post_a"]),
                ("post_2", "column", (2.0, -1.0, 1.0), (0.1, 0.1, 1.0), ["Post_a"]),
                ("rail_2", "railing", (0.0, -1.0, 4.2), (3.0, 0.05, 0.5), ["Rail_a"]),
                ("canopy", "canopy", (0.0, -3.0, 3.0), (4.0, 1.5, 0.1), ["Trim_a"])):
            part(name, kind, centre, half, materials)
        path = self.path("scene", "building.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=True)
        params["materials"] = []
        params["groups"] = copy.deepcopy(ONE_GROUP)
        words = dict(remove_hidden_faces=False, parts_apart=True, parts_file="Square_parts.json", split_by_floor=True,
                     floors=FLOORS)
        if merge:
            words["merge_parts"] = True
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), **words)
        return params

    # The send writes the merged parts of each floor into a parts file of that floor and the canopy as a part model; the
    # parts file places each merged mesh once at the building's frame, the result lists the files with the role parts,
    # and the part collision check passes.
    def test_merged_files(self):
        params = self.scene_params()
        self.assert_job_valid(params)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        folder = params["output_folder"]
        parts_files = sorted(f["file"] for f in result["output"]["files"] if f.get("role") == "parts")
        self.assertEqual(parts_files, ["Square_Parts.fbx", "Square_Parts_f1.fbx", "Square_Parts_f2.fbx"])
        f1 = read_file(os.path.join(folder, "Square_Parts_f1.fbx"))
        self.assertIn("SM_Square_Merged_f1", f1)
        self.assertTrue(any(name.startswith("UCX_SM_Square_Merged_f1_") for name in f1))
        f2 = read_file(os.path.join(folder, "Square_Parts_f2.fbx"))
        self.assertIn("SM_Square_Merged_f2", f2)
        models = read_file(os.path.join(folder, "Square_Parts.fbx"))
        self.assertTrue(any(name.startswith("SM_Square_Canopy_") for name in models), sorted(models))
        with open(os.path.join(folder, "Square_parts.json"), "r", encoding="utf-8") as handle:
            records = json.load(handle)["meshes"]
        merged = [r for r in records if "merged" in r]
        self.assertEqual(sorted(r["mesh"] for r in merged), ["SM_Square_Merged_f1", "SM_Square_Merged_f2"])
        for record in merged:
            self.assertEqual(len(record["placements"]), 1)
            self.assertEqual(record["placements"][0]["matrix"], rules.identity_matrix())
        self.assertEqual(sorted(r["model"]["kind"] for r in records if "model" in r), ["canopy", "merged", "merged"])
        checks = {c["id"]: c for c in result["output"]["checks"]}
        self.assertEqual(checks["part_collision"]["status"], "pass", checks["part_collision"])

    # Without merge_parts (a plain export, or an older link) every part stays a part model, as before.
    def test_off_keeps_part_models(self):
        params = self.scene_params(merge=False)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        parts_files = sorted(f["file"] for f in result["output"]["files"] if f.get("role") == "parts")
        self.assertEqual(parts_files, ["Square_Parts.fbx"])
        with open(os.path.join(params["output_folder"], "Square_parts.json"), "r", encoding="utf-8") as handle:
            records = json.load(handle)["meshes"]
        self.assertFalse([r for r in records if "merged" in r])
        self.assertEqual(sorted(r["model"]["kind"] for r in records if "model" in r),
                         ["canopy", "column", "railing", "trim"])


# Returns a wall piece 0.5 m long with generic slots: the top S0, the room side S1 and the outside S2.
def generic_wall_piece(piece_id="Wall_50x300x20_9a8b7c6d5e4f"):
    points = [(0.0, -0.1), (0.5, -0.1), (0.5, 0.1), (0.0, 0.1)]
    edges = [edge("w1", "right", "r1", "S1"), edge("w1", None, None, "S1", True),
             edge("w1", "left", None, "S2"), edge("w1", None, None, "S1", True)]
    found = solid(points, edges)
    found["top_slot"] = "S0"
    return {"id": piece_id, "mesh": "SM_Kit_" + piece_id, "kind": "wall", "wall_solids": [found],
            "openings": [], "fills": [], "collision": [prism((0.0, -0.1), (0.5, 0.1))]}


class KitMergeExportTests(ExportTest):
    profile = "unreal"

    # Returns the params of the clean shared project with a kit that replaces the walls, three walls, two floor tiles and
    # a stair placed, sent to Unreal with the shell cut by floor and surface, with merge_parts on or off.
    def kit_params(self, merge=True):
        params = self.params(clean=True)
        wall = generic_wall_piece()
        tile = floor_piece()
        tile["wall_solids"][0]["top_slot"] = "S0"
        stair = stair_piece()
        params["kit"] = make_kit([wall, corner_piece(), tile, stair])
        params["kit"]["covers"] = ["walls"]
        slots = ["Wall_Top", "Living_Wall", "Exterior_Wall"]
        params["kit"]["placements"] = (
            [{"piece": wall["id"], "floor": "f1", "wall": "w1", "location": [0.5 * n, 0.0, 0.0], "rotation_z": 0.0,
              "slots": slots} for n in range(3)]
            + [{"piece": tile["id"], "floor": "f1", "location": [0.5 * n, 1.0, -0.02], "rotation_z": 0.0,
                "slots": ["Living_Floor"]} for n in range(2)]
            + [{"piece": stair["id"], "floor": "f1", "location": [2.0, 2.0, 0.0], "rotation_z": 0.0,
                "slots": ["Stair"]}])
        floors = [{"id": "f1", "bottom": 0.0, "top": 3.0}]
        words = dict(parts_apart=True, parts_file="Square_parts.json", split_by_floor=True, surfaces_apart=True,
                     floors=floors)
        if merge:
            words["merge_parts"] = True
        params["shaping"] = dict(params["shaping"], **words)
        return params

    # The placed walls and floor tiles join the shell's walls and floors meshes of their floor with the materials the
    # placements name, their collision with them; the stair keeps its placements, and the result names the pieces joined.
    def test_placed_pieces_join_the_shell(self):
        params = self.kit_params()
        if not all(name in {m["name"] for m in params["materials"]} for name in ("Living_Wall", "Living_Floor")):
            self.skipTest("the shared project has no Living_Wall or Living_Floor material")
        self.assert_job_valid(params)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        kit = result["output"]["kit"]
        self.assertEqual(kit["merged_pieces"], sorted([generic_wall_piece()["id"], floor_piece()["id"]]))
        shell = read_file(os.path.join(params["output_folder"], "Square.fbx"))
        walls = shell.get("SM_Square_f1_Walls")
        self.assertIsNotNone(walls, sorted(shell))
        names = {m.name.split(".")[0] for m in walls.data.materials}
        self.assertTrue({"Living_Wall", "Exterior_Wall", "Wall_Top"} <= names, names)
        self.assertFalse({"S0", "S1", "S2"} & names)
        hulls = [name for name in shell if name.startswith("UCX_SM_Square_f1_Walls_")]
        self.assertGreaterEqual(len(hulls), 3)
        floors = shell.get("SM_Square_f1_Floors")
        self.assertIsNotNone(floors, sorted(shell))
        self.assertIn("Living_Floor", {m.name.split(".")[0] for m in floors.data.materials})
        low = min((floors.matrix_world @ v.co).z for v in floors.data.vertices)
        self.assertLess(low, 0.0)

    # A kit that replaces the walls leaves the build without walls of its own, so a wall material can be in the file
    # while it shows on no face of the building. The placed walls still join the shell with it, as the export now
    # collects the materials the placed pieces show.
    def test_pieces_join_with_a_material_on_no_face(self):
        params = self.kit_params()
        if "Living_Wall" not in {m["name"] for m in params["materials"]}:
            self.skipTest("the shared project has no Living_Wall material")
        bpy.ops.wm.open_mainfile(filepath=params["blend_file"])
        spare = bpy.data.materials["Living_Wall"].copy()
        spare.name = "Spare_Wall"
        spare.use_fake_user = True
        params["blend_file"] = self.path("spare.blend")
        bpy.ops.wm.save_as_mainfile(filepath=params["blend_file"], copy=True)
        entry = copy.deepcopy(next(m for m in params["materials"] if m["name"] == "Living_Wall"))
        entry["name"] = "Spare_Wall"
        params["materials"].append(entry)
        for spot in params["kit"]["placements"]:
            spot["slots"] = ["Spare_Wall" if slot == "Living_Wall" else slot for slot in spot["slots"]]
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assertIn(generic_wall_piece()["id"], result["output"]["kit"]["merged_pieces"])
        shell = read_file(os.path.join(params["output_folder"], "Square.fbx"))
        walls = shell.get("SM_Square_f1_Walls")
        self.assertIsNotNone(walls, sorted(shell))
        self.assertIn("Spare_Wall", {m.name.split(".")[0] for m in walls.data.materials})

    # A placed ceiling piece joins the ceilings mesh with only the faces that look down into the room or to the side,
    # as the building's own ceilings do: its top lies inside the floor slab above.
    def test_ceiling_pieces_face_down(self):
        params = self.kit_params()
        if "Living_Ceiling" not in {m["name"] for m in params["materials"]}:
            self.skipTest("the shared project has no Living_Ceiling material")
        ceiling = floor_piece("Ceiling_50x2x50_0a1b2c3d4e5f")
        ceiling["kind"] = "ceiling"
        ceiling["mesh"] = "SM_Kit_" + ceiling["id"]
        params["kit"]["pieces"].append(ceiling)
        params["kit"]["placements"].append({"piece": ceiling["id"], "floor": "f1", "location": [0.0, 1.0, 2.8],
                                            "rotation_z": 0.0, "slots": ["Living_Ceiling"]})
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assertIn(ceiling["id"], result["output"]["kit"]["merged_pieces"])
        shell = read_file(os.path.join(params["output_folder"], "Square.fbx"))
        ceilings = shell.get("SM_Square_f1_Ceilings")
        self.assertIsNotNone(ceilings, sorted(shell))
        normal = ceilings.matrix_world.to_3x3()
        faces = [p for p in ceilings.data.polygons if (ceilings.matrix_world @ p.center).z > 2.79]
        self.assertTrue(faces)
        self.assertFalse([p for p in faces if (normal @ p.normal).normalized().z > 0.5])
        corners = ceilings.data.corner_normals
        self.assertFalse([p for p in faces for i in p.loop_indices if (normal @ corners[i].vector).normalized().z > 0.5])

    # Without merge_parts nothing is joined and the result names no piece.
    def test_off_joins_nothing(self):
        result = self.export(params=self.kit_params(merge=False))
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(result["output"]["kit"].get("merged_pieces", []), [])


# The floors of the house sample's build (from_core_house), as an Unreal send cuts its shell.
HOUSE_FLOORS = [{"id": "f1", "bottom": 0.0, "top": 3.0}, {"id": "f2", "bottom": 3.2, "top": 6.2}]


class HouseMergeTests(helpers.TempFolderTest):
    # Exports the house sample (two floors, real Plynth doors and windows, trims and a stair) with the shaping of an
    # Unreal send and merge_parts on: the export is written with no failing check, each floor's merged parts are a
    # file of their own, no merged mesh holds more than four materials, and the stair stays a part model.
    def test_house_send_with_merged_parts(self):
        from test_export_from_core import fill, load_job, shared_house
        job = fill(load_job("from_core_house_export"), *shared_house())
        params = job["params"]
        params["output_folder"] = self.path("export", ".staging")
        params["write"] = True
        params["force"] = True
        params["shaping"] = dict(params["shaping"], split_by_floor=True, floors=HOUSE_FLOORS, translucent_apart=True,
                                 translucent_slots=["Glass"], glass_together=True, surfaces_apart=True,
                                 parts_apart=True, parts_file="m12c_parts.json", merge_parts=True)
        result = self.run_task("export", params, job_id=job["job_id"])
        self.assertTrue(result["ok"], result["error"])
        self.assertTrue(result["output"]["written"], [c for c in result["output"]["checks"] if c["status"] == "fail"])
        parts_files = [f for f in result["output"]["files"] if f.get("role") == "parts"]
        merged_files = sorted(f["file"] for f in parts_files if "_Parts_" in f["file"])
        self.assertTrue(merged_files, sorted(f["file"] for f in parts_files))
        for entry in parts_files:
            for summary in entry["meshes"]:
                if "_Merged_" in summary["name"]:
                    self.assertLessEqual(summary["slots"], rules.MAX_SLOTS, summary["name"])
                    self.assertFalse(summary["translucent"], summary["name"])
        with open(os.path.join(params["output_folder"], "m12c_parts.json"), "r", encoding="utf-8") as handle:
            records = json.load(handle)["meshes"]
        merged = [r for r in records if "merged" in r]
        self.assertTrue(merged)
        for record in merged:
            self.assertNotIn("stair", record["merged"]["kinds"])
            self.assertNotIn("item", record["merged"]["kinds"])
        kinds = {r["model"]["kind"] for r in records if "model" in r and "merged" not in r}
        self.assertNotIn("trim", kinds)
        checks = {c["id"]: c for c in result["output"]["checks"]}
        self.assertNotEqual(checks["part_collision"]["status"], "fail", checks["part_collision"])
