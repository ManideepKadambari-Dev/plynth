import bpy
import unittest

import helpers
import shape_helpers as sh
from export_helpers import ExportTest, fixture_project, job_params, read_names
from test_export_part_slots import fixture_part_slots

FILE = "Square.fbx"
TWO_FLOORS = sh.FLOORS


class SplitExportTests(helpers.TempFolderTest):
    # Builds a two floor scene and saves it: the slab under the first floor, walls of the first floor with three
    # materials, walls of the second floor with two and a glass one, and collision for the second floor's walls.
    def make_blend(self):
        sh.start_scene()
        first = sh.add_box("f1_Walls", (0.0, 0.0, 1.5), (3.0, 0.1, 1.5), ["Wall_a", "Wall_b", "Wall_c"])
        first["plynth_kind"] = "walls"
        first["plynth_id"] = "f1"
        second = sh.add_box("f2_Walls", (0.0, 0.0, 4.5), (3.0, 0.1, 1.5), ["Wall_a", "Wall_b", "Glass_o1"])
        second["plynth_kind"] = "walls"
        second["plynth_id"] = "f2"
        hull = sh.add_box("f2_Walls_Collision_00", (0.0, 0.0, 4.5), (3.0, 0.1, 1.5))
        hull["plynth_kind"] = "collision"
        hull["plynth_id"] = "f2"
        hull["plynth_collision_for"] = "f2_Walls"
        path = self.path("building.blend")
        bpy.ops.wm.save_as_mainfile(filepath=path)
        return path

    # Returns the job params for the scene with the shaping words.
    def job(self, profile="unreal", **words):
        params = job_params(write=True, force=True, profile=profile)
        params["blend_file"] = self.make_blend()
        params["output_folder"] = self.path("export", ".staging")
        params["expected_bounds"] = None
        params["shaping"] = sh.shaping(**words)
        params["texture_budget"] = dict(sh.TEXTURE_BUDGET)
        return params

    # Runs the export and returns its output.
    def export(self, params):
        result = self.run_task("export", params, job_id="export-1")
        self.assertTrue(result["ok"], result["error"])
        return result["output"]

    # Returns the mesh entries of the first written file as (name, slots, translucent) in file order.
    def meshes(self, output):
        return [(m["name"], m["slots"], m["translucent"]) for m in output["files"][0]["meshes"]]

    # Each floor is its own mesh, translucent faces are apart, and no mesh has more than two slots: the first
    # floor's three slots are cut into _f1 and _f1_2, the second floor's glass is in _f2_Glass. A collision piece
    # goes with the mesh that holds faces of its object. The file reads back with those names.
    def test_floors_glass_and_slot_cap(self):
        params = self.job(split_by_floor=True, translucent_apart=True, max_mesh_slots=2, floors=TWO_FLOORS,
                          translucent_slots=["Glass_o1"])
        output = self.export(params)
        self.assertTrue(output["written"])
        self.assertEqual(self.meshes(output), [("SM_Square_f1", 2, False), ("SM_Square_f1_2", 1, False),
                                               ("SM_Square_f2", 2, False), ("SM_Square_f2_Glass", 1, True)])
        entry = output["files"][0]
        self.assertEqual(entry["slots"], 6)
        self.assertEqual(sum(m["triangles"] for m in entry["meshes"]), entry["triangles"])
        names = read_names(self.path("export", ".staging", FILE))
        self.assertEqual(names, ["SM_Square_f1", "SM_Square_f1_2", "SM_Square_f2", "SM_Square_f2_Glass",
                                 "UCX_SM_Square_f2_00"])
        checks = {c["id"]: c["status"] for c in output["checks"]}
        for check in ("naming", "transforms", "groups", "fbx_scale"):
            self.assertEqual(checks[check], "pass", check)
        self.assertEqual(output["collision_objects"], 1)

    # The slots of a mesh are in name order, and the faces of every slot are on the one mesh.
    def test_slots_in_name_order(self):
        output = self.export(self.job(split_by_floor=True, max_mesh_slots=2, floors=TWO_FLOORS))
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.fbx(filepath=self.path("export", ".staging", FILE))
        found = {o.name: [m.name for m in o.data.materials] for o in bpy.data.objects if o.type == "MESH"}
        self.assertEqual(found["SM_Square_f1"], ["Wall_a", "Wall_b"])
        self.assertEqual(found["SM_Square_f1_2"], ["Wall_c"])
        self.assertEqual(found["SM_Square_f2"], ["Glass_o1", "Wall_a"])
        self.assertEqual(found["SM_Square_f2_2"], ["Wall_b"])
        self.assertEqual([m["name"] for m in output["files"][0]["meshes"]],
                         ["SM_Square_f1", "SM_Square_f1_2", "SM_Square_f2", "SM_Square_f2_2"])

    # A group on a single floor still carries the floor in its name, so the name does not change when a floor
    # is added.
    def test_one_floor_keeps_its_name(self):
        output = self.export(self.job(split_by_floor=True, floors=TWO_FLOORS[:1]))
        self.assertEqual([m[0] for m in self.meshes(output)], ["SM_Square_f1"])
        self.assertEqual(read_names(self.path("export", ".staging", FILE))[0], "SM_Square_f1")

    # With no floors listed, translucent faces alone are split off the one mesh; with no shaping the group is one
    # mesh named after its file, as before.
    def test_glass_only_and_no_shaping(self):
        output = self.export(self.job(translucent_apart=True, translucent_slots=["Glass_o1"]))
        self.assertEqual(self.meshes(output), [("SM_Square", 3, False), ("SM_Square_Glass", 1, True)])
        output = self.export(self.job())
        self.assertEqual(self.meshes(output), [("SM_Square", 4, False)])
        self.assertEqual(read_names(self.path("export", ".staging", FILE)), ["SM_Square", "UCX_SM_Square_00"])

    # A mesh whose faces are all translucent is the glass mesh and has no opaque twin.
    def test_all_glass(self):
        output = self.export(self.job(translucent_apart=True,
                                      translucent_slots=["Glass_o1", "Wall_a", "Wall_b", "Wall_c"]))
        self.assertEqual(self.meshes(output), [("SM_Square_Glass", 4, True)])

    # The plain profile ignores the shaping that is for engines: every object stays its own mesh in the file.
    def test_plain_profile_unchanged(self):
        output = self.export(self.job(profile="plain", split_by_floor=True, translucent_apart=True,
                                      max_mesh_slots=2, floors=TWO_FLOORS, translucent_slots=["Glass_o1"]))
        self.assertEqual(sorted(m[0] for m in self.meshes(output)), ["f1_Slab", "f1_Walls", "f2_Walls"])
        self.assertEqual(output["collision_objects"], 0)


class SplitFixtureTests(ExportTest):
    profile = "unreal"

    # The cottage fixture on one floor with part slots: the one mesh is SM_Square_f1, every part slot names it,
    # and no check fails.
    def test_part_slots_name_their_mesh(self):
        fixture_project(clean=True)
        params = self.params(clean=True)
        params["part_slots"] = fixture_part_slots()
        params["shaping"] = sh.shaping(split_by_floor=True, translucent_apart=True, max_mesh_slots=64,
                                       floors=[{"id": "f1", "bottom": 0.0, "top": 3.0}])
        params["texture_budget"] = dict(sh.TEXTURE_BUDGET)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        output = result["output"]
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] == "fail"], [])
        self.assertTrue(output["written"])
        self.assertEqual([m["name"] for m in output["files"][0]["meshes"]], ["SM_Square_f1"])
        self.assertEqual({entry["object"] for entry in output["part_slots"]}, {"SM_Square_f1"})
        self.assertEqual(sorted(entry["name"] for entry in output["part_slots"]),
                         sorted(s["name"] for s in fixture_part_slots()))
        names = read_names(self.path("export", ".staging", "Square.fbx"))
        self.assertEqual([n for n in names if not n.startswith("UCX_")], ["SM_Square_f1"])
        self.assertTrue(all(n.startswith("UCX_SM_Square_f1_") for n in names if n.startswith("UCX_")))
        slots = output["files"][0]["meshes"][0]["slots"]
        self.assertGreaterEqual(slots, len(output["part_slots"]))
        self.assertLessEqual(slots, 64)


if __name__ == "__main__":
    unittest.main()
