import os

import bpy
import numpy as np

import export_helpers
from export_helpers import ExportTest, grouped_groups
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

    # The unreal export does the same for the joined meshes, and writes simpler versions of the furniture only.
    def test_unreal_lods(self):
        output = self.run_groups("unreal")
        self.assertEqual(output["lightmap_uvs"]["overlapping"], [])
        lods = output["lods"]
        self.assertEqual([e["mesh"] for e in lods["entries"]], [FURNITURE])
        entry = lods["entries"][0]
        self.assertEqual(entry["kind"], "furniture")
        self.assertEqual(lods["meshes"], 1)
        self.assertEqual(lods["objects"], len(entry["triangles"]) - 1)
        self.assertEqual(len(lods["files"]), lods["objects"])
        self.assertGreaterEqual(len(entry["triangles"]), 2)
        self.assertEqual(entry["triangles"], sorted(entry["triangles"], reverse=True))
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] in ("fail", "warning")], [])
        meshes = self.read("Square_Furniture_Living.fbx")
        self.assertEqual(sorted(n for n in meshes if not n.startswith("UCX_")), [FURNITURE])
        base = meshes[FURNITURE]
        self.assert_clean_lightmap(base)
        base.data.calc_loop_triangles()
        self.assertEqual(len(base.data.loop_triangles), entry["triangles"][0])
        base_materials = sorted(m.name for m in base.data.materials)
        expected = ["Textures/Lods/%s_LOD%d.fbx" % (FURNITURE, i) for i in range(1, len(entry["triangles"]))]
        self.assertEqual(lods["files"], expected)
        self.assertEqual(self.files_under(self.path("export", ".staging", "Textures", "Lods")),
                         [os.path.basename(f) for f in expected])
        self.assertEqual([t for t in output["textures"] if t.endswith(".fbx")], [])
        for number, name in enumerate(expected, start=1):
            found = read_meshes(self.path("export", ".staging", name))
            self.assertEqual(list(found), ["%s_LOD%d" % (FURNITURE, number)])
            obj = found["%s_LOD%d" % (FURNITURE, number)]
            obj.data.calc_loop_triangles()
            read_back = len(obj.data.loop_triangles)
            self.assertGreater(read_back, 0)
            self.assertLessEqual(read_back, entry["triangles"][number])
            self.assertGreaterEqual(read_back, entry["triangles"][number] * 0.8)
            self.assertLess(entry["triangles"][number], entry["triangles"][number - 1])
            self.assertEqual(sorted(m.name for m in obj.data.materials), base_materials)
            self.assert_clean_lightmap(obj)
        for group_file in ("Square_Walls.fbx", "Square_Floors.fbx"):
            self.assertEqual([n for n in self.read(group_file) if "_LOD" in n], [], group_file)
        written = {f["group"]: f for f in output["files"]}
        self.assertEqual(written["furniture_r1"]["objects"], 3)
        self.assertEqual(written["furniture_r1"]["triangles"], entry["triangles"][0])

    # One group that holds walls and furniture together gets no distance versions, and the counts of the
    # building do not change from the plain export's.
    def test_one_group_no_lods(self):
        plain = self.export(clean=True)["output"]
        output = self.export(clean=True, profile="unreal")["output"]
        self.assertEqual(output["lods"]["meshes"], 0)
        self.assertEqual(output["lods"]["entries"], [])
        self.assertEqual(plain["triangles"], output["triangles"] + (output["openings"] or {}).get("triangles", 0))
        self.assertEqual(output["lightmap_uvs"]["overlapping"], [])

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
