import bpy
import unittest

import helpers
import shape_helpers as sh
import test_export_from_core as base
from export_helpers import job_params, read_names
from test_export_interior_split import shaped

FILE = "Square.fbx"
# With glass_together the building glass is written to a file of its own (issue 285).
GLASS_FILE = "Square_Glass.fbx"
TWO_FLOORS = sh.FLOORS
GLASS = ["Glass_o1"]


# Adds a box of the plan kind with its id to the scene.
def add_part(name, kind, centre, half, materials):
    obj = sh.add_box(name, centre, half, materials)
    obj["plynth_kind"] = kind
    obj["plynth_id"] = name
    return obj


class ShellMeshesTests(helpers.TempFolderTest):
    # Builds a two floor shell: on each floor walls with glass, a floor, a ceiling, and under the first floor a slab,
    # over the second a roof. Saves it and returns the path.
    def make_blend(self):
        sh.start_scene()
        bpy.data.objects.remove(bpy.data.objects["f1_Slab"], do_unlink=True)
        add_part("f1_Slab", "slab", (0.0, 0.0, -0.2), (3.0, 3.0, 0.1), ["Floor_a"])
        add_part("f1_Floor", "floor", (0.0, 0.0, 0.05), (3.0, 3.0, 0.05), ["Floor_a"])
        add_part("f1_Walls", "walls", (0.0, 0.0, 1.5), (3.0, 0.1, 1.5), ["Wall_a", "Glass_o1"])
        add_part("f1_Ceiling", "ceiling", (0.0, 0.0, 2.9), (3.0, 3.0, 0.05), ["Ceiling_a"])
        add_part("f2_Floor", "floor", (0.0, 0.0, 3.05), (3.0, 3.0, 0.05), ["Floor_a"])
        add_part("f2_Walls", "walls", (0.0, 0.0, 4.5), (3.0, 0.1, 1.5), ["Wall_a", "Glass_o1"])
        add_part("f2_Ceiling", "ceiling", (0.0, 0.0, 5.9), (3.0, 3.0, 0.05), ["Ceiling_a"])
        add_part("f2_Roof", "roof", (0.0, 0.0, 6.5), (3.0, 3.0, 0.3), ["Roof_a"])
        path = self.path("building.blend")
        bpy.ops.wm.save_as_mainfile(filepath=path)
        return path

    # Returns the job params for the scene with the shaping words, floors and glass slot always given.
    def job(self, **words):
        params = job_params(write=True, force=True, profile="unreal")
        params["blend_file"] = self.make_blend()
        params["output_folder"] = self.path("export", ".staging")
        params["expected_bounds"] = None
        words.setdefault("split_by_floor", True)
        words.setdefault("translucent_apart", True)
        words.setdefault("floors", TWO_FLOORS)
        words.setdefault("translucent_slots", GLASS)
        params["shaping"] = sh.shaping(**words)
        params["texture_budget"] = dict(sh.TEXTURE_BUDGET)
        return params

    # Runs the export and returns its output.
    def export(self, params):
        result = self.run_task("export", params, job_id="export-1")
        self.assertTrue(result["ok"], result["error"])
        return result["output"]

    # Returns the written files of the shell: the group's file and, with glass_together, the glass file.
    def shell_files(self, output):
        return [entry for entry in output["files"] if not entry.get("role")]

    # Returns the mesh entries of the shell's files, in file order.
    def meshes(self, output):
        return [mesh for entry in self.shell_files(output) for mesh in entry["meshes"]]

    # Returns the triangles of the shell's files.
    def triangles(self, output):
        return sum(entry["triangles"] for entry in self.shell_files(output))

    # Returns {material: triangles over all meshes}: the faces and their materials, which a cut or a join keeps.
    def faces_by_material(self, output):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        for entry in self.shell_files(output):
            bpy.ops.import_scene.fbx(filepath=self.path("export", ".staging", entry["file"]))
        found = {}
        for obj in bpy.data.objects:
            if obj.type != "MESH" or obj.name.startswith("UCX_"):
                continue
            obj.data.calc_loop_triangles()
            for triangle in obj.data.loop_triangles:
                material = obj.data.materials[triangle.material_index]
                key = material.name if material is not None else ""
                found[key] = found.get(key, 0) + 1
        return found

    # Returns the status of the checks that must pass for every shaping.
    def must_pass(self, output):
        checks = {c["id"]: c["status"] for c in output["checks"]}
        for check in ("naming", "transforms", "groups", "fbx_scale"):
            self.assertEqual(checks[check], "pass", check)

    # Without the new words the glass is one mesh for each floor and the opaque shell one mesh for each floor.
    def test_as_before(self):
        output = self.export(self.job())
        names = {m["name"] for m in self.meshes(output)}
        self.assertEqual(names, {"SM_Square_f1", "SM_Square_f2", "SM_Square_f1_Glass", "SM_Square_f2_Glass"})

    # With glass_together the glass of both floors is one mesh, and the faces and their materials are those of before.
    def test_glass_together(self):
        before = self.export(self.job())
        faces_before = self.faces_by_material(before)
        output = self.export(self.job(glass_together=True))
        glass = [m for m in self.meshes(output) if m["translucent"]]
        self.assertEqual([m["name"] for m in glass], ["SM_Square_Glass"])
        self.assertEqual({m["name"] for m in self.meshes(output)}, {"SM_Square_f1", "SM_Square_f2", "SM_Square_Glass"})
        self.assertEqual(glass[0]["materials"], GLASS)
        self.assertEqual(self.triangles(output), self.triangles(before))
        self.assertEqual(self.faces_by_material(output), faces_before)
        self.must_pass(output)
        self.assertEqual([entry["file"] for entry in self.shell_files(output)], [FILE, GLASS_FILE])
        self.assertIn("SM_Square_Glass", read_names(self.path("export", ".staging", GLASS_FILE)))
        self.assertNotIn("SM_Square_Glass", read_names(self.path("export", ".staging", FILE)))
        self.assertEqual(output["files"][1]["group"], output["files"][0]["group"])

    # The opaque shell of each floor is walls, floors and ceilings, slabs with floors and the roof with ceilings.
    def test_surfaces_apart(self):
        before = self.export(self.job())
        faces_before = self.faces_by_material(before)
        output = self.export(self.job(surfaces_apart=True))
        opaque = [m["name"] for m in self.meshes(output) if not m["translucent"]]
        self.assertEqual(opaque, ["SM_Square_f1_Walls", "SM_Square_f1_Floors", "SM_Square_f1_Ceilings",
                                  "SM_Square_f2_Walls", "SM_Square_f2_Floors", "SM_Square_f2_Ceilings"])
        by_name = {m["name"]: m for m in self.meshes(output)}
        self.assertEqual(by_name["SM_Square_f1_Floors"]["materials"], ["Floor_a"])
        self.assertEqual(by_name["SM_Square_f2_Ceilings"]["materials"], ["Ceiling_a", "Roof_a"])
        self.assertEqual(by_name["SM_Square_f1_Walls"]["materials"], ["Wall_a"])
        glass = sorted(m["name"] for m in self.meshes(output) if m["translucent"])
        self.assertEqual(glass, ["SM_Square_f1_Walls_Glass", "SM_Square_f2_Walls_Glass"])
        self.assertEqual(self.triangles(output), self.triangles(before))
        self.assertEqual(self.faces_by_material(output), faces_before)
        self.must_pass(output)

    # Both together: three opaque meshes for each floor and one glass mesh for the building.
    def test_both(self):
        output = self.export(self.job(surfaces_apart=True, glass_together=True))
        names = [m["name"] for m in self.meshes(output)]
        self.assertEqual(len(names), 7)
        self.assertEqual(names[-1], "SM_Square_Glass")
        self.assertEqual(sum(1 for m in self.meshes(output) if m["translucent"]), 1)
        self.must_pass(output)

    # Without translucent_apart there is no glass mesh to join.
    def test_glass_together_needs_translucent_apart(self):
        output = self.export(self.job(glass_together=True, translucent_apart=False))
        self.assertEqual({m["name"] for m in self.meshes(output)}, {"SM_Square_f1", "SM_Square_f2"})

    # The plain profile ignores both words.
    def test_plain_profile_unchanged(self):
        params = self.job(surfaces_apart=True, glass_together=True)
        params["profile"] = "plain"
        output = self.export(params)
        self.assertTrue(all("_Glass" not in m["name"] and "_Walls_" not in m["name"] for m in self.meshes(output)))


class ShellMeshesHouseTests(helpers.TempFolderTest):
    # A house with the rooms apart: the glass of the outside is one mesh and the glass that looks into rooms is one more,
    # every triangle is kept, and no check fails.
    def test_glass_together_with_split_interior(self):
        floors = [{"id": "f1", "bottom": 0.0, "top": 3.2}, {"id": "f2", "bottom": 3.2, "top": 6.2}]

        def run(name, **words):
            project, library = base.shared_house()
            job = base.fill(base.load_job("from_core_house_export"), project, library)
            job["params"]["output_folder"] = self.path(name, ".staging")
            job["params"]["write"] = True
            job["params"]["force"] = False
            job["params"]["profile"] = "unreal"
            shaped(job, split_interior=True, split_by_floor=True, translucent_apart=True, floors=floors, **words)
            result = self.run_task("export", job["params"], job_id="export-1")
            self.assertTrue(result["ok"], result["error"])
            return result["output"]

        before = run("before")
        after = run("after", glass_together=True, surfaces_apart=True)
        self.assertEqual(after["triangles"], before["triangles"])
        self.assertEqual([c["id"] for c in after["checks"] if c["status"] == "fail"], [])
        glass = [m["name"] for f in after["files"] for m in f["meshes"] if m["translucent"]]
        self.assertLessEqual(len(glass), 2, glass)
        self.assertTrue(all(name.endswith("_Glass") or name.endswith("_Glass_Inside") for name in glass), glass)
        names = [m["name"] for f in after["files"] for m in f["meshes"] if not m["translucent"]]
        self.assertTrue([n for n in names if "_Walls" in n], names)
        self.assertEqual(len(names), len(set(names)))


if __name__ == "__main__":
    unittest.main()
