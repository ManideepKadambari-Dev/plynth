import copy
import json
import math
import os
import re
import unittest

import bmesh
import bpy
import numpy as np
from mathutils import Matrix

import budget_helpers as scenes
import helpers
import shape_helpers as sh
from export_helpers import ExportTest
from plynth.exporting import mesh_hash, part_models
from plynth.exporting import part_model_rules as rules

GROUP = "building"
NAME = re.compile(r"^SM_Square_Column_[0-9a-f]{6}$")


# Returns the rows of a placement's 16 numbers as a matrix.
def matrix_of(flat):
    return Matrix([flat[0:4], flat[4:8], flat[8:12], flat[12:16]])


# Makes a part like a column, as the build does: a notched box standing on the floor at x, y, turned by angle about its
# own middle, in world coordinates at an identity transform, with a UV map made from its own shape moved by shift tiles.
def part(name, x, y, angle=0.0, half=(0.1, 0.1, 1.25), kind="column", plan_id=None, shift=(0.0, 0.0), material="Wall_a",
         world_uv=False):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=2.0)
    for vert in bm.verts:
        vert.co.x *= half[0]
        vert.co.y *= half[1]
        vert.co.z = (vert.co.z + 1.0) * half[2]
    bm.verts.ensure_lookup_table()
    bm.verts[0].co.x -= 0.04
    layer = bm.loops.layers.uv.new("UVMap")
    for face in bm.faces:
        for loop in face.loops:
            loop[layer].uv = (loop.vert.co.x + shift[0], loop.vert.co.z + shift[1])
    c, s = math.cos(angle), math.sin(angle)
    for vert in bm.verts:
        vert.co.x, vert.co.y = c * vert.co.x - s * vert.co.y + x, s * vert.co.x + c * vert.co.y + y
    if world_uv:
        bm.faces.ensure_lookup_table()
        bm.normal_update()
        for face in bm.faces:
            ax, ay, az = abs(face.normal.x), abs(face.normal.y), abs(face.normal.z)
            for loop in face.loops:
                co = loop.vert.co
                loop[layer].uv = (co.x, co.y) if az >= ax and az >= ay else (co.y, co.z) if ax >= ay else (co.x, co.z)
    mesh = bpy.data.meshes.new(name)
    mesh.materials.append(sh.material(material))
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    obj["plynth_kind"] = kind
    obj["plynth_id"] = plan_id or name
    return obj


# Returns the points of an object in vertex order as an (n, 3) array, moved by a matrix when one is given.
def points_of(obj, matrix=None):
    matrix = matrix or Matrix.Identity(4)
    return np.array([tuple(matrix @ v.co) for v in obj.data.vertices], dtype=np.float64)


class PartModelTests(helpers.TempFolderTest):
    # Makes the models of the given parts and returns (objects, hulls, records, names without collision, sources) with the
    # sources a dictionary of each part's name to its points in vertex order, taken before the parts are removed.
    def make(self, parts, hulls=(), small=0.5):
        sources = {p.name: points_of(p) for p in parts}
        names = {p: p.name for p in parts}
        taken = {o.name.lower() for o in bpy.data.objects}
        found = part_models.make(list(parts), list(hulls), names, "Square", GROUP, small, taken)
        return found + (sources,)

    # Three copies of a column, one of them turned a quarter turn, and a taller column give two models.
    def test_equal_parts_are_one_model(self):
        sh.start_scene()
        parts = [part("c1", 1.0, 1.0), part("c2", 4.0, -2.0, math.radians(90)), part("c3", -3.0, 2.0, math.radians(37)),
                 part("t1", 0.0, 5.0, half=(0.1, 0.1, 1.8))]
        objects, hulls, records, bare, sources = self.make(parts)
        self.assertEqual(len(objects), 2)
        self.assertEqual(sorted(len(r["placements"]) for r in records), [1, 3])
        for obj in objects:
            self.assertRegex(obj.name, NAME)
            self.assertEqual(obj["plynth_kind"], "group")
        self.assertEqual([o for o in bpy.data.objects if o.name in sources], [])
        three = next(r for r in records if len(r["placements"]) == 3)
        model = bpy.data.objects[three["mesh"]]
        self.assertEqual(three["asset"], "part_column")
        self.assertEqual(three["kind"], "part")
        self.assertRegex(three["model"]["hash"], r"^[0-9a-f]{40}$")
        self.assertEqual(three["model"]["kind"], "column")
        self.assertEqual(three["mirrored"], False)
        # The model sits on the floor, centred, and each placement puts it back exactly where its part was.
        low = min(v.co.z for v in model.data.vertices)
        self.assertAlmostEqual(low, 0.0, places=6)
        self.assertAlmostEqual(sum(v.co.x for v in model.data.vertices) / len(model.data.vertices), 0.0, delta=0.05)
        wanted = [sources[n] for n in ("c1", "c2", "c3")]
        for placement in three["placements"]:
            placed = points_of(model, matrix_of(placement["matrix"]))
            hits = [i for i, source in enumerate(wanted)
                    if source is not None and float(np.abs(placed - source).max()) < 1e-4]
            self.assertEqual(len(hits), 1)
            wanted[hits[0]] = None
        self.assertEqual([w is None for w in wanted], [True, True, True])
        yaws = sorted(round(math.degrees(matrix_of(p["matrix"]).to_euler().z)) % 360 for p in three["placements"])
        self.assertEqual(len(set(yaws)), 3)
        # The records fit what the parts file says.
        json.dumps(records)

    # Columns whose UVs were projected on the world planes, standing at places that are not whole metres and turned,
    # are still one model, and the model's UVs are projected on its own planes.
    def test_world_projected_uvs(self):
        sh.start_scene()
        parts = [part("c1", 1.37, 2.11, world_uv=True), part("c2", 5.83, -3.29, math.radians(90), world_uv=True),
                 part("c3", -4.61, 7.07, math.radians(33), world_uv=True)]
        objects, hulls, records, bare, sources = self.make(parts)
        self.assertEqual(len(objects), 1)
        self.assertEqual(len(records[0]["placements"]), 3)
        uvs = np.array([loop.uv for loop in objects[0].data.uv_layers[0].data])
        self.assertLess(float(np.abs(uvs).max()), 3.0)

    # A UV map moved by whole tiles still gives one model; moved by half a tile it gives two.
    def test_uv_shift(self):
        sh.start_scene()
        whole = [part("c1", 0.0, 0.0), part("c2", 3.0, 0.0, shift=(4.0, -2.0))]
        self.assertEqual(len(self.make(whole)[0]), 1)
        sh.start_scene()
        half = [part("c1", 0.0, 0.0), part("c2", 3.0, 0.0, shift=(0.5, 0.0))]
        self.assertEqual(len(self.make(half)[0]), 2)

    # Parts with other materials are other models.
    def test_materials_make_other_models(self):
        sh.start_scene()
        parts = [part("c1", 0.0, 0.0), part("c2", 3.0, 0.0, material="Wall_b")]
        self.assertEqual(len(self.make(parts)[0]), 2)

    # Each model gets a box hull in its own frame, and a hull the build gave moves into the frame and is kept.
    def test_collision(self):
        sh.start_scene()
        parts = [part("c1", 2.0, 3.0), part("c2", 5.0, 3.0), part("s1", 0.0, 8.0, half=(0.5, 0.5, 0.5), kind="sculpture")]
        given = sh.add_box("c1_Collision_00", (2.0, 3.0, 1.25), (0.1, 0.1, 1.25))
        given["plynth_kind"] = "collision"
        given["plynth_collision_for"] = "c1"
        objects, hulls, records, bare, _ = self.make(parts, [given])
        by_kind = {r["model"]["kind"]: r for r in records}
        self.assertEqual(by_kind["column"]["model"]["collision"], "ucx")
        self.assertEqual(by_kind["sculpture"]["model"]["collision"], "convex")
        self.assertEqual(bare, [])
        for hull in hulls:
            self.assertRegex(hull.name, r"^UCX_SM_Square_[A-Za-z]+_[0-9a-f]{6}_00$")
            self.assertEqual(hull["plynth_kind"], "collision")
            self.assertIn(hull["plynth_collision_for"], {o.name for o in objects})
        column = bpy.data.objects[by_kind["column"]["mesh"]]
        hull = next(h for h in hulls if h["plynth_collision_for"] == column.name)
        self.assertEqual(hull.name, "UCX_%s_00" % column.name)
        self.assertAlmostEqual(min(v.co.z for v in hull.data.vertices), 0.0, places=5)
        self.assertAlmostEqual(max(v.co.z for v in hull.data.vertices), 2.5, places=5)
        self.assertEqual(bpy.data.objects.get("c1_Collision_00"), None)

    # A tiny prop and a door get no collision and are named in the list.
    def test_no_collision_for_tiny_and_walked_through(self):
        sh.start_scene()
        parts = [part("cup", 0.0, 0.0, half=(0.05, 0.05, 0.05), kind="sculpture"),
                 part("leaf", 3.0, 0.0, half=(0.45, 0.02, 1.0), kind="door"),
                 part("c1", 6.0, 0.0)]
        objects, hulls, records, bare, _ = self.make(parts)
        words = {r["model"]["kind"]: r["model"]["collision"] for r in records}
        self.assertEqual(words, {"sculpture": "none", "door": "none", "column": "box"})
        self.assertEqual(len(bare), 2)
        self.assertEqual(len(hulls), 1)
        for name in bare:
            self.assertEqual(bpy.data.objects[name]["plynth_collision_kind"], "none")
            self.assertFalse([h for h in hulls if h["plynth_collision_for"] == name])

    # The hash is the same for the same data in any order and changes when a point moves or a slot is renamed.
    def test_mesh_hash(self):
        sh.start_scene()
        a = part("a", 0.0, 0.0)
        b = part("b", 5.0, 0.0)
        b.data.transform(Matrix.Translation((-5.0, 0.0, 0.0)))
        a.data.transform(Matrix.Translation((0.0, 0.0, 0.0)))
        self.assertEqual(mesh_hash.object_hash(a), mesh_hash.object_hash(b))
        self.assertRegex(mesh_hash.object_hash(a), r"^[0-9a-f]{40}$")
        b.data.vertices[3].co.z += 0.01
        self.assertNotEqual(mesh_hash.object_hash(a), mesh_hash.object_hash(b))
        b.data.vertices[3].co.z -= 0.01
        self.assertEqual(mesh_hash.object_hash(a), mesh_hash.object_hash(b))
        b.data.materials[0] = sh.material("Wall_other")
        self.assertNotEqual(mesh_hash.object_hash(a), mesh_hash.object_hash(b))

    # The attributes the export puts on a mesh for its own steps are not part of its hash, so asking for the far version
    # or the split of the inside does not rename a part model; an attribute of the mesh itself still counts.
    def test_helper_attributes_do_not_change_the_hash(self):
        sh.start_scene()
        a = part("a", 0.0, 0.0)
        b = part("b", 0.0, 0.0)
        for name in ("plynth_inside", "plynth_side"):
            b.data.attributes.new(name, "INT", "FACE")
            b.data.attributes[name].data.foreach_set("value", [1] * len(b.data.polygons))
        self.assertEqual(mesh_hash.object_hash(a), mesh_hash.object_hash(b))
        b.data.attributes.new("roughness_tint", "FLOAT", "FACE")
        self.assertNotEqual(mesh_hash.object_hash(a), mesh_hash.object_hash(b))

    # Parts that differ only by those attributes are one model.
    def test_helper_attributes_do_not_split_models(self):
        sh.start_scene()
        parts = [part("c1", 1.0, 1.0), part("c2", 4.0, 3.0)]
        parts[1].data.attributes.new("plynth_inside", "INT", "FACE")
        parts[1].data.attributes["plynth_inside"].data.foreach_set("value", [1] * len(parts[1].data.polygons))
        objects, _, records, _, _ = self.make(parts)
        self.assertEqual(len(objects), 1)
        self.assertEqual(len(records[0]["placements"]), 2)

    # The same parts made twice give the same names, hashes and matrices, whatever order they were found in.
    def test_the_same_parts_give_the_same_models(self):
        runs = []
        for order in (False, True):
            sh.start_scene()
            parts = [part("c1", 1.0, 1.0), part("c2", 4.0, -2.0, math.radians(90))]
            if order:
                parts.reverse()
            runs.append(self.make(parts)[2])
        self.assertEqual(runs[0], runs[1])


class PartModelExportTests(ExportTest):
    profile = "unreal"

    # Saves a scene with a wall, three columns and a cup as a building.blend and returns the export job params with the
    # parts apart.
    def scene_params(self):
        scenes.empty_scene()
        scenes.add_box("Wall_A", (0.0, -0.1, 0.0), (4.0, 0.1, 3.0), "walls")
        part("col1", 6.0, 1.0)
        part("col2", 8.0, 1.0, math.radians(90))
        part("col3", 10.0, 3.0, math.radians(30))
        part("cup", 6.0, 5.0, half=(0.05, 0.05, 0.05), kind="sculpture")
        path = self.path("scene", "building.blend")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
        params = self.params(blend_file=path, force=True)
        params["materials"] = []
        params["shaping"] = dict(copy.deepcopy(scenes.SHAPING), parts_apart=True, parts_file="Square_parts.json")
        return params

    # The export writes one mesh for the three columns, places it three times in the parts file with its hash and
    # collision, leaves the cup without collision and says so, and the file check reads the parts file back.
    def test_models_in_the_export(self):
        params = self.scene_params()
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        output = result["output"]
        self.assertEqual(output["parts"]["file"], "Square_parts.json")
        with open(os.path.join(params["output_folder"], "Square_parts.json"), "r", encoding="utf-8") as handle:
            records = json.load(handle)["meshes"]
        models = {r["model"]["kind"]: r for r in records if "model" in r}
        self.assertEqual(sorted(models), ["column", "sculpture"])
        self.assertEqual(len(models["column"]["placements"]), 3)
        self.assertEqual(len(models["sculpture"]["placements"]), 1)
        self.assertEqual(models["column"]["model"]["collision"], "box")
        self.assertEqual(models["sculpture"]["model"]["collision"], "none")
        self.assertEqual(output["no_collision"], [models["sculpture"]["mesh"]])
        parts_file = next(f for f in output["files"] if f.get("role") == "parts")
        by_name = {m["name"]: m for m in parts_file["meshes"]}
        self.assertEqual(sorted(by_name), sorted(r["mesh"] for r in models.values()))
        for kind, record in models.items():
            summary = by_name[record["mesh"]]
            self.assertRegex(summary["hash"], r"^[0-9a-f]{40}$")
            self.assertEqual(summary["slot_names"], ["Wall_a"])
            self.assertEqual(summary["collision"], "none" if kind == "sculpture" else "box")
        shell = next(f for f in output["files"] if f.get("role") != "parts")
        for summary in shell["meshes"]:
            self.assertRegex(summary["hash"], r"^[0-9a-f]{40}$")
        checks = {c["id"]: c for c in output["checks"]}
        self.assertEqual(checks["part_collision"]["status"], "pass", checks["part_collision"])
        names = [o.name for o in bpy.data.objects]
        self.assertEqual([n for n in names if n.startswith("col")], [])

    # The same building exported twice gives the same hashes, names and placements.
    def test_stable_across_exports(self):
        first = self.export(params=self.scene_params())
        self.assertTrue(first["ok"], first["error"])
        second = self.export(params=self.scene_params())
        self.assertTrue(second["ok"], second["error"])
        pick = lambda result: [(m["name"], m["hash"]) for f in result["output"]["files"] for m in f["meshes"]]
        self.assertEqual(pick(first), pick(second))
        self.assertEqual(first["output"]["parts"], second["output"]["parts"])


if __name__ == "__main__":
    unittest.main()
