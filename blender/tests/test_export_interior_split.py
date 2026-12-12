import json
import os
import unittest

import bpy

import helpers
import test_export_from_core as base
from export_helpers import read_names
from plynth.exporting.lightmap_uvs import layer_is_clean


# Returns the shaping of the job with the keys of these tests added.
def shaped(job, **keys):
    job["params"]["shaping"].update(keys)
    return job


class InteriorSplitTests(helpers.TempFolderTest):
    # Returns the export job of the scratch project (the house with furniture, or the two floor house), with the
    # files going into a folder of this test.
    def job(self, house=False, profile=None, name="export"):
        project, library = base.shared_house() if house else base.shared_project()
        raw = "from_core_house_export" if house else "from_core_export"
        job = base.fill(base.load_job(raw), project, library)
        job["params"]["output_folder"] = self.path(name, ".staging")
        job["params"]["write"] = True
        job["params"]["force"] = False
        if profile is not None:
            job["params"]["profile"] = profile
        job["result_file"] = self.path(name, "result.json")
        os.makedirs(self.path(name), exist_ok=True)
        return job

    # Runs the export of a job and returns its output.
    def run_job(self, job):
        result = self.run_task("export", job["params"], job_id="export-1")
        self.assertTrue(result["ok"], result["error"])
        failed = [c for c in result["output"]["checks"] if c["status"] in ("fail", "error")]
        self.assertEqual(failed, [], "checks failed")
        return result["output"]

    # Reads the names of the objects of a written file.
    def names(self, name, file_name):
        return read_names(self.path(name, ".staging", file_name))

    # With nothing asked for the step does nothing: no zone report and no extra object.
    def test_off_changes_nothing(self):
        job = self.job()
        output = self.run_job(job)
        self.assertNotIn("interior_split", output)
        self.assertNotIn("exterior", output)
        self.assertEqual([n for n in self.names("export", "m9.fbx") if n.endswith("_Inside")], [])

    # The plain export with the split: every mesh that has faces of both kinds is two objects, and no triangle is
    # lost or made.
    def test_plain_split_keeps_every_triangle(self):
        whole = self.run_job(self.job(name="whole"))
        split = self.run_job(shaped(self.job(name="split"), split_interior=True))
        report = split["interior_split"]
        self.assertGreater(report["inside_faces"], 0)
        self.assertGreater(report["outside_faces"], 0)
        self.assertGreater(report["split_objects"], 0)
        self.assertEqual(split["triangles"], whole["triangles"])
        self.assertEqual(report["inside_triangles"] + report["outside_triangles"], split["triangles"])
        names = self.names("split", "m9.fbx")
        self.assertIn("f1_Walls_Inside", names)
        self.assertIn("f1_Walls", names)
        # The floors and ceilings of the rooms and the furniture are inside whole objects, never cut.
        self.assertNotIn("sofa_i1_Inside", names)
        meshes = {m["name"]: m for f in split["files"] for m in f["meshes"]}
        self.assertEqual(meshes["f1_Walls_Inside"]["zone"], "inside")
        self.assertEqual(meshes["f1_Walls"]["zone"], "outside")

    # The unreal export joins each floor's inside and outside apart: SM_<stem>_<floor> and SM_<stem>_<floor>_Inside.
    def test_unreal_split_meshes(self):
        floors = [{"id": "f1", "bottom": 0.0, "top": 3.2}, {"id": "f2", "bottom": 3.2, "top": 6.2}]
        job = shaped(self.job(house=True, profile="unreal", name="unreal"), split_interior=True, split_by_floor=True,
                     translucent_apart=True, floors=floors)
        output = self.run_job(job)
        meshes = [m for f in output["files"] for m in f["meshes"]]
        zones = {m["name"]: m.get("zone") for m in meshes}
        self.assertTrue([n for n, z in zones.items() if z == "inside"], zones)
        self.assertTrue([n for n, z in zones.items() if z == "outside"], zones)
        for name, zone in zones.items():
            self.assertEqual("_Inside" in name, zone == "inside", name)
        self.assertTrue([n for n in zones if n.endswith("_f1_Inside")], zones)
        self.assertTrue([n for n in zones if n.endswith("_f2")], zones)
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] == "fail"], [])

    # The outside only version is a file of its own, the building's files are the ones they would be without it.
    def test_exterior_leaves_the_building_alone(self):
        whole = self.run_job(self.job(house=True, profile="unreal", name="whole"))
        job = shaped(self.job(house=True, profile="unreal", name="outer"), exterior_only=True)
        outer = self.run_job(job)
        self.assertEqual([(f["file"], f["objects"], f["triangles"]) for f in outer["files"]],
                         [(f["file"], f["objects"], f["triangles"]) for f in whole["files"]])
        hashes = {m["name"]: m["hash"] for f in whole["files"] for m in f["meshes"]}
        again = {m["name"]: m["hash"] for f in outer["files"] for m in f["meshes"]}
        self.assertEqual(again, hashes)
        exterior = outer["exterior"]
        self.assertTrue(os.path.isfile(self.path("outer", ".staging", exterior["file"])))
        self.assertTrue(os.path.isfile(self.path("outer", ".staging", exterior["data"])))
        self.assertGreater(exterior["back_planes"], 0)
        self.assertLess(exterior["triangles"], whole["triangles"])
        with open(self.path("outer", ".staging", exterior["data"]), "r", encoding="utf-8") as handle:
            data = json.load(handle)
        self.assertEqual(data["format"], "plynth-export-exterior")
        self.assertEqual(data["back_planes"], exterior["back_planes"])
        self.assertTrue(all(len(m["hash"]) == 40 for m in data["meshes"]))
        self.assertIn("Window_Back", [name for m in data["meshes"] for name in m["slot_names"]])
        names = self.names("outer", exterior["file"])
        self.assertTrue([n for n in names if n.endswith("_Exterior") or "_Exterior_" in n], names)
        self.assertEqual([n for n in names if "_Inside" in n], [])

    # The exterior is asked for without the split and with it: the same outside faces either way.
    def test_exterior_same_with_split(self):
        plain = self.run_job(shaped(self.job(house=True, name="a"), exterior_only=True))["exterior"]
        split = self.run_job(shaped(self.job(house=True, name="b"), exterior_only=True, split_interior=True))["exterior"]
        self.assertEqual(plain["triangles"], split["triangles"])
        self.assertEqual(plain["back_planes"], split["back_planes"])

    # No outside version without the switch, and none when the export only checks.
    def test_exterior_needs_switch_and_write(self):
        output = self.run_job(self.job(house=True, name="a"))
        self.assertNotIn("exterior", output)
        job = shaped(self.job(house=True, name="b"), exterior_only=True)
        job["params"]["write"] = False
        output = self.run_job(job)
        self.assertNotIn("exterior", output)

    # The outside only version has one lightmap map in each mesh, last, never doubled, and a glass mesh holds the leaf marks
    # second (all 0): the maps of the copies it was joined from do not leak into it.
    def test_exterior_uv_maps(self):
        floors = [{"id": "f1", "bottom": 0.0, "top": 3.2}, {"id": "f2", "bottom": 3.2, "top": 6.2}]
        job = shaped(self.job(house=True, profile="unreal", name="uv"), exterior_only=True, split_by_floor=True,
                     floors=floors, translucent_apart=True, translucent_slots=["Glass"], glass_together=True,
                     parts_apart=True, parts_file="m12c_parts.json")
        output = self.run_job(job)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.fbx(filepath=self.path("uv", ".staging", output["exterior"]["file"]))
        found = [o for o in bpy.data.objects if o.type == "MESH" and not o.name.startswith("UCX_")]
        self.assertTrue(found)
        glass = 0
        for obj in found:
            names = [layer.name for layer in obj.data.uv_layers]
            self.assertEqual(len(names), len(set(names)), "%s repeats a map: %s" % (obj.name, names))
            self.assertEqual(names[0], "UVMap", obj.name)
            self.assertEqual(names[-1], "LightmapUV", obj.name)
            self.assertEqual(names.count("LightmapUV"), 1, obj.name)
            if "Plynth_Leaf" in names:
                glass += 1
                self.assertEqual(names[1], "Plynth_Leaf", obj.name)
                marks = [0.0] * (2 * len(obj.data.loops))
                obj.data.uv_layers["Plynth_Leaf"].data.foreach_get("uv", marks)
                self.assertTrue(all(value == 0.0 for value in marks[0::2]), obj.name)
            else:
                self.assertEqual(len(names), 2, "%s: %s" % (obj.name, names))
            obj.data.calc_loop_triangles()
            self.assertTrue(layer_is_clean(obj.data)[0], "%s has a lightmap map with overlaps" % obj.name)
        self.assertGreater(glass, 0)

    # The window back plane has its own material slot, which stays free for a fake interior.
    def test_back_slot(self):
        job = shaped(self.job(house=True, profile="unreal", name="back"), exterior_only=True)
        output = self.run_job(job)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.fbx(filepath=self.path("back", ".staging", output["exterior"]["file"]))
        slots = {m.name for o in bpy.data.objects if o.type == "MESH" for m in o.data.materials if m is not None}
        self.assertIn("Window_Back", slots)


if __name__ == "__main__":
    unittest.main()
