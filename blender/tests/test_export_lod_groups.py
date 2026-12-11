import os
import unittest

import bpy
import numpy as np

from export_helpers import ExportTest, fixture_project
from plynth import scene
from plynth.exporters import fbx_read, glb_read
from plynth.exporting import lod_group_rules, lod_groups

# 0.5.4. The plain export writes the simpler distance versions of its meshes into the same file as an LOD group when the
# job has lod_groups: an empty of the mesh's name (FBX node type LodGroup) with <name>_LOD0 (the full mesh, unchanged),
# <name>_LOD1 (about half the triangles) and <name>_LOD2 (about a quarter) under it.


class LodGroupTests(ExportTest):
    # Writes a copy of the shared building.blend in which every placed item has its surface subdivided twice, so the
    # items have enough triangles to get distance versions. Returns the copy's path.
    def dense_blend(self):
        source = fixture_project() + "/build/building.blend"
        target = self.path("dense", "building.blend")
        os.makedirs(os.path.dirname(target), exist_ok=True)
        bpy.ops.wm.open_mainfile(filepath=source)
        meshes = [o for o in bpy.data.objects if o.type == "MESH" and o.get("plynth_kind") not in ("collision", "light")]
        items = [o for o in meshes if o.get("plynth_kind") == "item" or (o.parent and o.parent.get("plynth_kind") == "item")]
        items = items or meshes
        self.assertTrue(items, "the fixture has no mesh")
        for obj in items:
            modifier = obj.modifiers.new("dense", "SUBSURF")
            modifier.levels = 2
            graph = bpy.context.evaluated_depsgraph_get()
            dense = bpy.data.meshes.new_from_object(obj.evaluated_get(graph), preserve_all_data_layers=True,
                                                    depsgraph=graph)
            obj.modifiers.remove(modifier)
            obj.data = dense
        bpy.ops.wm.save_as_mainfile(filepath=target, copy=True)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return target

    # Exports the dense building into a folder with or without LOD groups and returns (result output, file path).
    def export_into(self, name, lods, **extra):
        params = self.params(blend_file=self.dense, force=True)
        params["output_folder"] = self.path(name, ".staging")
        if lods:
            params["lod_groups"] = True
        for key, value in extra.items():
            params[key] = value
        if params.get("format") == "glb":
            params["groups"][0]["file"] = "Square.glb"
        self.assert_job_valid(params)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result.get("error"))
        self.assert_result_valid(result)
        self.assertTrue(result["output"]["written"])
        return result["output"], os.path.join(params["output_folder"], params["groups"][0]["file"])

    # Builds the dense building once for each test.
    def setUp(self):
        super().setUp()
        self.dense = self.dense_blend()

    # Returns {name: entry} of the mesh objects an FBX holds, read without importing it.
    def fbx_meshes(self, path):
        return {e["name"]: e for e in fbx_read.read_objects(path)}

    # Returns the names of the objects that got an LOD group.
    def grouped(self, meshes):
        return sorted(n[:-len("_LOD0")] for n in meshes if n.endswith("_LOD0"))

    # An FBX holds a LodGroup node, and for each grouped mesh the levels are in the file with about half and a quarter of
    # the triangles.
    def test_fbx_holds_the_levels(self):
        output, path = self.export_into("on", True)
        meshes = self.fbx_meshes(path)
        names = self.grouped(meshes)
        self.assertTrue(names, "no mesh got an LOD group")
        with open(path, "rb") as handle:
            self.assertIn(b"LodGroup", handle.read())
        for name in names:
            full = meshes[name + "_LOD0"]["triangles"]
            self.assertGreaterEqual(full, lod_group_rules.MIN_TRIANGLES, name)
            one = meshes[name + "_LOD1"]["triangles"]
            # Held edges, seams and borders can keep a boxy mesh above the target, but a level is only kept when it is
            # at least 15 percent smaller than the one before it.
            self.assertTrue(0.3 * full <= one <= 0.85 * full, "%s LOD1 has %d of %d" % (name, one, full))
            if name + "_LOD2" in meshes:
                two = meshes[name + "_LOD2"]["triangles"]
                self.assertTrue(0.12 * full <= two <= 0.85 * one, "%s LOD2 has %d of %d" % (name, two, full))
                self.assertLess(two, one)
        lods = output["lods"]
        self.assertEqual(lods["meshes"], len(names))
        self.assertEqual(lods["files"], [])
        self.assertEqual(lods["level_triangles"][0], sum(meshes[n + "_LOD0"]["triangles"] for n in names))
        self.assertGreater(lods["level_triangles"][0], lods["level_triangles"][1])
        entry_names = sorted(e["mesh"] for e in lods["entries"])
        self.assertEqual(entry_names, names)

    # The full meshes of the export with LOD groups are the meshes of the export without them: same triangles, same
    # place and size, and the object counts of the result only differ by the levels.
    def test_level_zero_equals_the_export_without_lods(self):
        off_output, off_path = self.export_into("off", False)
        on_output, on_path = self.export_into("on", True)
        plain = self.fbx_meshes(off_path)
        grouped = self.fbx_meshes(on_path)
        for name, entry in plain.items():
            twin = grouped.get(name + "_LOD0") or grouped.get(name)
            self.assertIsNotNone(twin, name)
            self.assertEqual(twin["triangles"], entry["triangles"], name)
            self.assertEqual(twin["points"], entry["points"], name)
            for side in ("min", "max"):
                for got, want in zip(twin[side], entry[side]):
                    self.assertAlmostEqual(got, want, places=4, msg=name)
        self.assertEqual(off_output["objects"], on_output["objects"])
        self.assertEqual(off_output["triangles"], on_output["triangles"])
        self.assertEqual(off_output["files"][0]["triangles"], on_output["files"][0]["triangles"])
        self.assertNotIn("level_triangles", off_output["lods"])

    # A mesh under the triangle threshold, a decal and glass get no levels.
    def test_small_meshes_and_glass_are_left_alone(self):
        _, off_path = self.export_into("off", False)
        _, on_path = self.export_into("on", True)
        plain = self.fbx_meshes(off_path)
        grouped = self.fbx_meshes(on_path)
        small = [n for n, e in plain.items() if e["triangles"] < lod_group_rules.MIN_TRIANGLES]
        self.assertTrue(small, "the fixture has no small mesh")
        for name in small:
            self.assertIn(name, grouped)
            self.assertNotIn(name + "_LOD1", grouped)
        for name, entry in plain.items():
            if entry["kind"] in ("decal", "light", "collision"):
                self.assertNotIn(name + "_LOD1", grouped)
        for obj in scene.scene_objects():
            if obj.get("plynth_kind") == "lod":
                klass = lod_groups.lod_class(list(obj.get("plynth_part_kinds") or []), *lod_groups.face_counts(obj.data))
                self.assertNotIn(klass, ("translucent", "mixed"), obj.name)

    # Points on a border, a seam, a sharp edge or a UV island edge of a full mesh are still points of its levels, so
    # openings and silhouettes keep their shape.
    def test_held_points_stay(self):
        self.export_into("on", True)
        levels = [o for o in scene.scene_objects() if o.get("plynth_kind") == "lod"]
        self.assertTrue(levels)
        for twin in levels:
            full = bpy.data.objects[twin["plynth_lod_of"]]
            free = set(lod_groups.free_points(full.data).tolist())
            points = np.zeros(len(full.data.vertices) * 3)
            full.data.vertices.foreach_get("co", points)
            points = np.round(points.reshape(-1, 3), 4)
            kept = np.zeros(len(twin.data.vertices) * 3)
            twin.data.vertices.foreach_get("co", kept)
            have = {tuple(p) for p in np.round(kept.reshape(-1, 3), 4)}
            held = [tuple(points[i]) for i in range(len(points)) if i not in free]
            lost = [p for p in held if p not in have]
            self.assertEqual(lost, [], "%s lost %d held points" % (twin.name, len(lost)))

    # The levels keep the UV maps and the material slots of the full mesh.
    def test_levels_keep_uvs_and_slots(self):
        self.export_into("on", True)
        levels = [o for o in scene.scene_objects() if o.get("plynth_kind") == "lod"]
        self.assertTrue(levels)
        for twin in levels:
            full = bpy.data.objects[twin["plynth_lod_of"]]
            self.assertEqual([l.name for l in twin.data.uv_layers], [l.name for l in full.data.uv_layers], twin.name)
            self.assertEqual([m.name if m else "" for m in twin.data.materials],
                             [m.name if m else "" for m in full.data.materials], twin.name)
            self.assertEqual(len(twin.vertex_groups), 0)

    # A GLB holds the same objects as named nodes under an empty node, and says so in its nodes.
    def test_glb_holds_named_nodes(self):
        output, path = self.export_into("glb", True, format="glb", embed_textures=True)
        names = [e["name"] for e in glb_read.inspect(path)]
        grouped = self.grouped({n: 1 for n in names})
        self.assertTrue(grouped)
        document = glb_read.read_document(path)
        nodes = document["nodes"]
        for name in grouped:
            holder = next(n for n in nodes if n.get("name") == name)
            children = [nodes[i].get("name") for i in holder.get("children", [])]
            self.assertIn(name + "_LOD0", children)
            self.assertIn(name + "_LOD1", children)
        self.assertEqual(output["lods"]["meshes"], len(grouped))

    # The hash of a file takes in its levels, so a file is only copied from an export that had the same levels, and a
    # copied file equals a written one.
    def test_reuse_hashes_the_levels(self):
        off, _ = self.export_into("off", False)
        on, _ = self.export_into("on", True)
        self.assertNotEqual(off["files"][0]["hash"], on["files"][0]["hash"])
        record = {"folder": self.path("on", ".staging"), "files": {on["files"][0]["file"]: on["files"][0]["hash"]},
                  "textures": {}}
        again, path = self.export_into("again", True, reuse=record)
        self.assertTrue(again["files"][0].get("reused"))
        self.assertEqual(again["files"][0]["hash"], on["files"][0]["hash"])
        stale = {"folder": self.path("off", ".staging"), "files": {off["files"][0]["file"]: off["files"][0]["hash"]},
                 "textures": {}}
        fresh, _ = self.export_into("fresh", True, reuse=stale)
        self.assertNotIn("reused", fresh["files"][0])
        with open(path, "rb") as a, open(os.path.join(self.path("fresh", ".staging"), "Square.fbx"), "rb") as b:
            self.assertEqual(a.read(), b.read())

    # Without the switch nothing is made: no level in the file, no _LOD name in the scene.
    def test_off_makes_nothing(self):
        output, path = self.export_into("off", False)
        self.assertEqual(self.grouped(self.fbx_meshes(path)), [])
        self.assertEqual(output["lods"]["meshes"], 0)
        self.assertNotIn("level_triangles", output["lods"])
        with open(path, "rb") as handle:
            self.assertNotIn(b"LodGroup", handle.read())

    # A check only run writes nothing and makes no levels.
    def test_check_only_makes_nothing(self):
        params = self.params(write=False, blend_file=self.dense)
        params["lod_groups"] = True
        result = self.export(params=params)
        self.assertTrue(result["ok"], result.get("error"))
        self.assertFalse(result["output"]["written"])
        self.assertEqual(result["output"]["lods"]["meshes"], 0)
        self.assertFalse([o for o in scene.scene_objects() if "_LOD" in o.name])

    # A lod_groups switch that is not true or false is a bad job.
    def test_bad_switch_is_refused(self):
        params = self.params(blend_file=self.dense)
        params["lod_groups"] = "yes"
        result = self.export(params=params)
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "bad_job")


if __name__ == "__main__":
    unittest.main()
