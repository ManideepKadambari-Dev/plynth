import atexit
import importlib.util
import json
import os
import shutil
import unittest

import bpy

import helpers
import test_export_from_core as base
from export_helpers import DATA_FOLDER
from schema_check import load_schema, validate

KIT_FILE = "m11_Kit.fbx"
LAYOUT_FILE = "m11_Kit_layout.json"
_project = {}


# Builds the scratch project once with the build job that plynth build made for it, and removes it when the
# tests end. Returns the project and library folders.
def shared_project():
    if "project" not in _project:
        fixture = base.Fixture()
        fixture.setUp()
        atexit.register(shutil.rmtree, fixture.folder, True)
        project = fixture.path("project")
        library = fixture.path("Library")
        export_job = base.fill(base.load_job("from_core_kit_export"), project, library)
        fixture.make_materials(export_job, library)
        for asset_id in base.ASSETS:
            fixture.make_asset(asset_id, library)
        build_job = base.fill(base.load_job("from_core_kit_build"), project, library)
        os.makedirs(project + "/build", exist_ok=True)
        result = fixture.run_task("build", build_job["params"], job_id="build-1")
        assert result["ok"], result["error"]
        _project["project"], _project["library"] = project, library
    return _project["project"], _project["library"]


# Loads kit_layout_check.py as a module without running it.
def load_layout_check():
    path = os.path.join(helpers.BLENDER_FOLDER, "tests", "kit_layout_check.py")
    spec = importlib.util.spec_from_file_location("kit_layout_check", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# Reads an FBX file into an empty scene and returns the sorted names of its mesh objects.
def read_names(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    return sorted(o.name for o in bpy.data.objects if o.type == "MESH")


# Returns the metres per UV unit of the faces of the objects, by (material, side or top and bottom), and the
# face area behind each number.
def density(objects):
    found = {}
    for obj in objects:
        mesh = obj.data
        layer = mesh.uv_layers[0].data
        for polygon in mesh.polygons:
            points = [layer[i].uv for i in polygon.loop_indices]
            area = abs(sum(points[k][0] * points[(k + 1) % len(points)][1]
                           - points[(k + 1) % len(points)][0] * points[k][1] for k in range(len(points)))) / 2.0
            if area < 1e-9:
                continue
            key = (mesh.materials[polygon.material_index].name.split(".")[0],
                   "side" if abs(polygon.normal.z) < 0.2 else "flat")
            total = found.setdefault(key, [0.0, 0.0])
            total[0] += polygon.area
            total[1] += area
    return {key: (values[0] ** 0.5 / values[1] ** 0.5, values[0]) for key, values in found.items()}


class FromCoreKitTests(helpers.TempFolderTest):
    # Returns the kit export job made by plynth export on the scratch project, with the folders filled in and the
    # files going into a staging folder of this test.
    def job(self, write=True):
        project, library = shared_project()
        job = base.fill(base.load_job("from_core_kit_export"), project, library)
        job["params"]["output_folder"] = self.path("export", ".staging")
        job["params"]["write"] = write
        job["result_file"] = self.path("work", "result.json")
        return job

    # Runs the export task of a job and returns the result.
    def export(self, job):
        return self.run_task("export", job["params"], job_id=job["job_id"])

    # The fixtures are plain job files with placeholders, and the export job matches the job schema.
    def test_job_validates(self):
        raw = base.load_job("from_core_kit_export")
        self.assertEqual(validate(raw, load_schema("blender-job")), [])
        self.assertEqual(validate(base.load_job("from_core_kit_build"), load_schema("blender-job")), [])
        self.assertIn("@PROJECT@", raw["params"]["project"]["folder"])
        job = self.job()
        self.assertEqual(validate(job, load_schema("blender-job")), [])
        self.assertNotIn("@", json.dumps(job))
        kit = job["params"]["kit"]
        self.assertEqual(kit["file"], KIT_FILE)
        self.assertEqual(sorted({p["kind"] for p in kit["pieces"]}), ["corner", "opening", "wall"])
        cuts = [e for p in kit["pieces"] for so in p["wall_solids"] for ring in [so["outline"]] + so["holes"]
                for e in ring["edges"] if e.get("kit_cut")]
        self.assertTrue(cuts)
        self.assertEqual({e["wall"] for e in cuts}, {None}, "core sends no wall on a kit cut")
        self.assertTrue(all(m["tile_size"] for m in job["params"]["materials"] if m["material"]))
        with open(os.path.join(DATA_FOLDER, "from_core_kit_layout.json"), "r", encoding="utf-8") as handle:
            layout = json.load(handle)
        self.assertEqual(validate(layout, load_schema("kit-layout")), [])
        self.assertEqual([p["id"] for p in kit["pieces"]], [p["id"] for p in layout["pieces"]])

    # The T junction corner keeps its visible faces: two strips of room wall with their room, wall and side, only the
    # arms between them cut, at every placement; and the faces left uncut add up, slot by slot, to the faces of
    # the built wall solids.
    def test_t_junction_corner_keeps_its_faces(self):
        job = base.load_job("from_core_kit_export")["params"]
        with open(os.path.join(DATA_FOLDER, "from_core_kit_layout.json"), "r", encoding="utf-8") as handle:
            layout = json.load(handle)
        counts = {p["id"]: p["count"] for p in layout["pieces"]}
        corners = [p for p in job["kit"]["pieces"] if p["kind"] == "corner" and len(p["wall_solids"][0]["outline"]["edges"]) == 6]
        self.assertEqual(len(corners), 1)
        ring = corners[0]["wall_solids"][0]["outline"]
        self.assertGreaterEqual(counts[corners[0]["id"]], 5)
        edges = ring["edges"]
        self.assertEqual([(e["slot"], bool(e.get("kit_cut"))) for e in edges],
                         [("S1", False), ("S0", True), ("S2", False), ("S0", True), ("S3", False), ("S0", True)])
        strips = [e for e in edges if e["side"] is not None and e["room"]]
        self.assertEqual(len({e["room"] for e in strips}), 2)
        for strip in strips:
            self.assertEqual(strip["side"], "right")
            self.assertTrue(strip["wall"] and strip["room"])
        points = ring["points"]
        for index, e in enumerate(edges):
            if e in strips:
                a, b = points[index], points[(index + 1) % 6]
                self.assertAlmostEqual(((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5, 0.09, delta=1e-6)

        def add(found, r, slots):
            for i, e in enumerate(r["edges"]):
                if not e.get("kit_cut"):
                    a, b = r["points"][i], r["points"][(i + 1) % len(r["points"])]
                    name = slots[int(e["slot"][1:])] if slots else e["slot"]
                    found[name] = found.get(name, 0.0) + ((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2) ** 0.5

        built = base.load_job("from_core_kit_build")["params"]["floors"][0]["wall_solids"]
        wanted = {}
        for solid in built:
            for r in [solid["outline"]] + solid["holes"]:
                add(wanted, r, None)
        by_id = {p["id"]: p for p in job["kit"]["pieces"]}
        got = {}
        for placement in layout["placements"]:
            for solid in by_id[placement["piece"]]["wall_solids"]:
                for r in [solid["outline"]] + solid["holes"]:
                    add(got, r, placement["slots"])
        self.assertEqual(sorted(wanted), sorted(got))
        for slot in wanted:
            self.assertAlmostEqual(got[slot], wanted[slot], delta=1e-3, msg=slot)

    # Every check passes, the kit file too, and the kit and the group files are written.
    def test_checks_pass_and_kit_written(self):
        job = self.job()
        result = self.export(job)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(validate(result, load_schema("blender-result")), [])
        output = result["output"]
        statuses = {c["id"]: c["status"] for c in output["checks"]}
        self.assertEqual([i for i, s in statuses.items() if s == "fail"], [])
        self.assertEqual(statuses["kit_file"], "pass")
        self.assertEqual(statuses["groups"], "pass")
        self.assertEqual(statuses["fbx_scale"], "pass")
        self.assertTrue(output["written"])
        pieces = job["params"]["kit"]["pieces"]
        self.assertEqual(output["kit"]["file"], KIT_FILE)
        self.assertEqual(output["kit"]["pieces"], len(pieces))
        self.assertEqual(output["kit"]["objects"], len(pieces) + sum(len(p["collision"]) for p in pieces))
        self.assertGreater(output["kit"]["triangles"], 0)
        self.assertTrue(os.path.isfile(self.path("export", ".staging", KIT_FILE)))
        names = read_names(self.path("export", ".staging", KIT_FILE))
        self.assertEqual(sorted(n for n in names if not n.startswith("UCX_")),
                         sorted(p["mesh"] for p in pieces))

    # No kit object is in a group file.
    def test_kit_not_in_group_files(self):
        output = self.export(self.job())["output"]
        for entry in output["files"]:
            names = read_names(self.path("export", ".staging", entry["file"]))
            self.assertEqual([n for n in names if "Kit_" in n], [])

    # With write false the pieces are checked and no kit file is written.
    def test_check_only(self):
        result = self.export(self.job(write=False))
        self.assertTrue(result["ok"], result["error"])
        self.assertIsNone(result["output"]["kit"])
        self.assertEqual([c["id"] for c in result["output"]["checks"] if c["status"] == "fail"], [])
        self.assertFalse(os.path.exists(self.path("export")))

    # A kit piece holds no material, so its UVs are in metres (one UV unit is one metre) for every generic slot, and
    # the material put on a placement scales them. The generic slots are materials of their own in the blend.
    def test_kit_uvs_are_in_metres(self):
        self.assertTrue(self.export(self.job(write=False))["ok"])
        pieces = [o for o in bpy.data.objects if o.name.startswith("SM_Kit_") and o.type == "MESH"]
        self.assertTrue(pieces)
        got = density(pieces)
        compared = 0
        for (name, _), (value, area) in got.items():
            self.assertRegex(name, r"^S[0-9]+$")
            if area > 1.0:
                self.assertAlmostEqual(value, 1.0, delta=0.03, msg=name)
                compared += 1
        self.assertGreaterEqual(compared, 2)

    # Placing the kit by its layout rebuilds the walls: same bounds, same area seen from above, and two pictures.
    # The unreal walls file is one joined mesh with the doors and trim, so the plain export's walls file, which
    # keeps every object apart, stands in for it.
    def test_layout_check(self):
        self.assertTrue(self.export(self.job())["ok"])
        folder = self.path("export", ".staging")
        plain = self.job()
        plain["params"]["profile"] = "plain"
        plain["params"]["output_folder"] = self.path("plain", ".staging")
        self.assertTrue(self.export(plain)["ok"])
        walls = next(g["file"] for g in plain["params"]["groups"] if g["id"] == "structure")
        shutil.copyfile(self.path("plain", ".staging", walls), os.path.join(folder, walls))
        shutil.copyfile(os.path.join(DATA_FOLDER, "from_core_kit_layout.json"), os.path.join(folder, LAYOUT_FILE))
        answer = load_layout_check().check(folder, self.path("renders"))
        self.assertTrue(answer["ok"], answer)
        self.assertEqual(answer["placed"], answer["placements"])
        self.assertEqual(answer["missing_pieces"], [])
        self.assertEqual(answer["visible_extra"], [], "collision or kit originals would show in the pictures")
        self.assertLessEqual(answer["bounds_difference"], 0.001)
        self.assertLessEqual(answer["area_difference"], 1e-3)
        self.assertGreater(answer["walls_top_area"], 10.0)
        for name in answer["renders"]:
            self.assertGreater(os.path.getsize(self.path("renders", name)), 1000)
        keep = os.environ.get("PLYNTH_KIT_RENDERS")
        if keep:
            os.makedirs(keep, exist_ok=True)
            for name in answer["renders"]:
                shutil.copyfile(self.path("renders", name), os.path.join(keep, name))

    # With covers the group files are written without the walls the kit pieces replace, the walls are still
    # checked in the scene, and the files hold fewer triangles. The pieces rebuild the walls in test_layout_check.
    def test_covers_drop_the_walls_from_the_group_files(self):
        before = self.export(self.job())
        covering = self.job()
        covering["params"]["kit"]["covers"] = ["walls"]
        after = self.export(covering)
        self.assertTrue(before["ok"] and after["ok"], (before["error"], after["error"]))
        self.assertEqual(validate(after, load_schema("blender-result")), [])
        self.assertEqual(after["output"]["kit"]["covers"], ["walls"])
        checks = {c["id"]: c["status"] for c in after["output"]["checks"]}
        self.assertEqual([i for i, s in checks.items() if s == "fail"], [])
        self.assertEqual(checks["scale"], "pass")
        total = lambda output: sum(f["triangles"] for f in output["files"])
        self.assertLess(total(after["output"]), total(before["output"]) - 100)
        self.assertEqual(after["output"]["kit"]["pieces"], before["output"]["kit"]["pieces"])


if __name__ == "__main__":
    unittest.main()
