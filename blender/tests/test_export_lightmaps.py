import os

import bmesh
import bpy
import numpy as np

import export_helpers
import helpers
import shape_helpers as sh
from export_helpers import ExportTest, grouped_groups, job_params
from plynth.exporting import lightmap_uvs
from plynth.exporting.lightmap_rules import LIGHTMAP_UV_NAME

FURNITURE = "SM_Square_Furniture_Living"


# Reads one written file into an empty scene and returns its mesh objects by name.
def read_meshes(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    return {o.name: o for o in bpy.data.objects if o.type == "MESH"}


class LightmapAndLodTests(ExportTest):
    # Exports the grouped fixture with a profile and returns the output.
    def run_groups(self, profile, **kwargs):
        params = self.params(clean=True, profile=profile, **kwargs)
        params["groups"] = [dict(g) for g in grouped_groups()]
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        return result["output"]

    # Reads a written file of this test's staging folder.
    def read(self, name):
        return read_meshes(self.path("export", ".staging", name))

    # Checks a read back mesh has its own UV map and then a lightmap map that lies inside the 0 to 1 square and
    # has no overlap.
    def assert_clean_lightmap(self, obj):
        layers = obj.data.uv_layers
        self.assertEqual(len(layers), 2, obj.name)
        self.assertEqual(layers[1].name, LIGHTMAP_UV_NAME, obj.name)
        triangles = lightmap_uvs.layer_triangles(obj.data, layers[1])
        self.assertIsNotNone(triangles, obj.name)
        points = triangles.reshape(-1, 2)
        self.assertGreaterEqual(float(points.min()), -1e-3, obj.name)
        self.assertLessEqual(float(points.max()), 1.0 + 1e-3, obj.name)
        self.assertGreater(float(np.ptp(points[:, 0])) * float(np.ptp(points[:, 1])), 0.0, obj.name)
        self.assertFalse(lightmap_uvs.has_overlap(triangles), obj.name)

    # The plain export gives every written mesh a clean second UV map, keeps the first one, writes no distance
    # versions and reports the count.
    def test_plain_lightmaps(self):
        output = self.run_groups("plain")
        report = output["lightmap_uvs"]
        self.assertEqual(report["overlapping"], [])
        self.assertEqual(report["padding_texels"], 2)
        self.assertEqual(output["lods"]["meshes"], 0)
        total = 0
        for entry in output["files"]:
            meshes = self.read(entry["file"])
            for obj in meshes.values():
                self.assert_clean_lightmap(obj)
                self.assertEqual(obj.data.uv_layers[0].name, "UVMap")
                total += 1
        self.assertEqual(report["meshes"], total)
        self.assertEqual([n for n in meshes if "_LOD" in n], [])

    # The unreal export gives the joined meshes a clean lightmap map and writes no distance versions of solid
    # furniture, which the engine draws with Nanite.
    def test_unreal_lods(self):
        output = self.run_groups("unreal")
        self.assertEqual(output["lightmap_uvs"]["overlapping"], [])
        lods = output["lods"]
        self.assertEqual(lods["entries"], [])
        self.assertEqual(lods["meshes"], 0)
        self.assertEqual(lods["objects"], 0)
        self.assertEqual(lods["files"], [])
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] in ("fail", "warning")], [])
        meshes = self.read("Square_Furniture_Living.fbx")
        self.assertEqual(sorted(n for n in meshes if not n.startswith("UCX_")), [FURNITURE])
        base = meshes[FURNITURE]
        self.assert_clean_lightmap(base)
        base.data.calc_loop_triangles()
        base_triangles = len(base.data.loop_triangles)
        self.assertEqual([t for t in output["textures"] if t.endswith(".fbx")], [])
        for group_file in ("Square_Walls.fbx", "Square_Floors.fbx"):
            self.assertEqual([n for n in self.read(group_file) if "_LOD" in n], [], group_file)
        written = {f["group"]: f for f in output["files"]}
        self.assertEqual(written["furniture_r1"]["objects"], 3)
        self.assertEqual(written["furniture_r1"]["triangles"], base_triangles)

    # One group that holds walls and furniture together gets no distance versions, and the counts of the
    # building do not change from the plain export's.
    def test_one_group_no_lods(self):
        plain = self.export(clean=True)["output"]
        output = self.export(clean=True, profile="unreal")["output"]
        self.assertEqual(output["lods"]["meshes"], 0)
        self.assertEqual(output["lods"]["entries"], [])
        self.assertEqual(plain["triangles"], output["triangles"] + (output["openings"] or {}).get("triangles", 0))
        self.assertEqual(output["lightmap_uvs"]["overlapping"], [])

    # A quality target without Nanite gives solid meshes distance versions too, at most its count of them.
    def test_unreal_lods_without_nanite(self):
        params = self.params(clean=True, profile="unreal")
        params["groups"] = [dict(g) for g in grouped_groups()]
        params["shaping"] = dict(params["shaping"], nanite=False, lod_count=1)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        lods = result["output"]["lods"]
        self.assertGreater(lods["meshes"], 0)
        self.assertEqual(lods["objects"], lods["meshes"])
        self.assertEqual(lods["meshes"], len(lods["entries"]))
        for entry in lods["entries"]:
            self.assertEqual(len(entry["triangles"]), 2, entry["mesh"])
        self.assertTrue(any(entry["kind"] != "translucent" for entry in lods["entries"]))

    # Nothing is written to check: no lightmap UVs and no distance versions are made.
    def test_check_only(self):
        output = self.export(clean=True, profile="unreal", write=False)["output"]
        self.assertFalse(output["written"])
        self.assertEqual(output["lightmap_uvs"]["meshes"], 0)
        self.assertEqual(output["lods"]["objects"], 0)

    # The lightmap map of a mesh follows its size: the gap between islands is the same number of texels, so a
    # small object leaves a wider share of the square than a large one.
    def test_padding_by_size(self):
        from plynth.exporting.lightmap_rules import island_margin, lightmap_resolution
        small = island_margin(lightmap_resolution([0.5, 0.5, 0.5]))
        large = island_margin(lightmap_resolution([12.0, 9.0, 6.0]))
        self.assertGreater(small, large)


class TranslucentLodTests(helpers.TempFolderTest):
    # Saves a scene with the slab and one finely cut glass pane and returns the file. The pane's only material is
    # blended, so the glass mesh split off from the slab has only see-through faces.
    def make_blend(self):
        sh.start_scene()
        pane = sh.add_box("f1_Glass", (0.0, 0.0, 1.5), (3.0, 0.05, 1.5), ["Glass_o1"])
        pane["plynth_kind"] = "walls"
        pane["plynth_id"] = "f1"
        pane.data.materials[0].surface_render_method = "BLENDED"
        bm = bmesh.new()
        bm.from_mesh(pane.data)
        bmesh.ops.subdivide_edges(bm, edges=list(bm.edges), cuts=6, use_grid_fill=True)
        bm.to_mesh(pane.data)
        bm.free()
        path = self.path("building.blend")
        bpy.ops.wm.save_as_mainfile(filepath=path)
        return path

    # A mesh made only of see-through faces gets distance versions in the unreal profile, and the versions are
    # written beside it.
    def test_glass_mesh_gets_lods(self):
        params = job_params(write=True, force=True, profile="unreal")
        params["blend_file"] = self.make_blend()
        params["output_folder"] = self.path("export", ".staging")
        params["expected_bounds"] = None
        params["shaping"] = sh.shaping(translucent_apart=True, translucent_slots=["Glass_o1"])
        params["texture_budget"] = dict(sh.TEXTURE_BUDGET)
        result = self.run_task("export", params, job_id="export-1")
        self.assertTrue(result["ok"], result["error"])
        lods = result["output"]["lods"]
        self.assertEqual(len(lods["entries"]), 1)
        entry = lods["entries"][0]
        self.assertEqual(entry["kind"], "translucent")
        self.assertGreaterEqual(len(entry["triangles"]), 2)
        self.assertEqual(entry["triangles"], sorted(entry["triangles"], reverse=True))
        self.assertEqual(lods["meshes"], 1)
        self.assertEqual(lods["objects"], len(entry["triangles"]) - 1)
        self.assertNotEqual(lods["files"], [])

    # The quality target's count limits the versions, and a count of 0 makes none.
    def test_lod_count(self):
        for count, versions in ((1, 1), (0, 0)):
            params = job_params(write=True, force=True, profile="unreal")
            params["blend_file"] = self.make_blend()
            params["output_folder"] = self.path("export%d" % count, ".staging")
            params["expected_bounds"] = None
            params["shaping"] = sh.shaping(translucent_apart=True, translucent_slots=["Glass_o1"], lod_count=count)
            params["texture_budget"] = dict(sh.TEXTURE_BUDGET)
            result = self.run_task("export", params, job_id="export-%d" % (count + 2))
            self.assertTrue(result["ok"], result["error"])
            self.assertEqual(result["output"]["lods"]["objects"], versions, count)
