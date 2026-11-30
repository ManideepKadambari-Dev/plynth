import copy
import hashlib
import json
import os
import unittest

import bpy

from build_helpers import BuildTest, load_params


# Returns a copy of the two floor fixture, with every wall of the second floor higher.
def taller_top_floor(params):
    changed = copy.deepcopy(params)
    for solid in changed["floors"][1]["wall_solids"]:
        solid["height"] += 0.4
    return changed


# Returns a short stable text of a number list.
def rounded(values):
    return [round(v, 4) for v in values]


# Describes one object so that two builds can be compared: its kind, collections, mesh sums, UV sums and materials.
def describe_object(obj):
    entry = {
        "type": obj.type,
        "kind": obj.get("plynth_kind"),
        "id": obj.get("plynth_id"),
        "collections": sorted(c.name for c in obj.users_collection),
        "materials": [slot.material.name if slot.material else "" for slot in obj.material_slots],
    }
    if obj.type == "MESH":
        mesh = obj.data
        coords = [0.0, 0.0, 0.0]
        for vertex in mesh.vertices:
            for axis in range(3):
                coords[axis] += vertex.co[axis]
        uv_sum = [0.0, 0.0]
        layer = mesh.uv_layers.get("UVMap")
        if layer is not None:
            for item in layer.data:
                uv_sum[0] += item.uv[0]
                uv_sum[1] += item.uv[1]
        entry.update({
            "vertices": len(mesh.vertices),
            "faces": len(mesh.polygons),
            "co": rounded(coords),
            "uv": rounded(uv_sum),
            "matrix": rounded([v for row in obj.matrix_world for v in row]),
        })
    return entry


# Describes everything of the scene in building.blend: collections in order, objects and materials.
def describe_scene(blend):
    bpy.ops.wm.open_mainfile(filepath=blend)
    materials = {}
    for material in bpy.data.materials:
        if material.users == 0:
            continue
        images = sorted(os.path.basename(node.image.filepath) for node in (material.node_tree.nodes if material.node_tree else [])
                        if node.type == "TEX_IMAGE" and node.image is not None)
        materials[material.name] = images
    return {
        "collections": [c.name for c in bpy.context.scene.collection.children],
        "objects": {obj.name: describe_object(obj) for obj in bpy.data.objects},
        "materials": materials,
        "meshes": sorted(mesh.name for mesh in bpy.data.meshes if mesh.users > 0),
    }


# Returns the sha1 of a file.
def file_hash(path):
    with open(path, "rb") as handle:
        return hashlib.sha1(handle.read()).hexdigest()


class PartialBuildTests(BuildTest):
    # Builds params into the named folder under the given job id and returns the result.
    def build_in(self, folder, params, job_id, **extra):
        params = dict(params)
        params["output_folder"] = self.path(folder)
        params.update(extra)
        return self.run_task("build", params, job_id=job_id)

    # Reads materials.json of a build folder with its folder name replaced, so two folders compare equal.
    def materials_of(self, folder):
        with open(self.path(folder, "materials.json"), "r", encoding="utf-8") as handle:
            text = handle.read().replace(self.path(folder), "<out>")
        data = json.loads(text)
        data["materials"] = sorted(data["materials"], key=lambda entry: entry["name"])
        return data

    # Returns what a build reports, in a form two builds can be compared in.
    def reported(self, result):
        output = result["output"]
        problems = sorted(json.dumps(p, sort_keys=True) for p in output["problems"])
        return {"counts": output["counts"], "objects": output["objects"], "triangles": output["triangles"],
                "problems": problems}

    # The second floor changes: a partial build gives what a full build of the new plan gives, and the first
    # floor is not touched.
    def test_one_floor_equals_a_full_build(self):
        first = load_params("two_floors_stair")
        changed = taller_top_floor(first)

        started = self.build_in("a", first, "build-1")
        self.assertTrue(started["ok"], started["error"])
        before = describe_scene(self.path("a", "building.blend"))

        expected = self.build_in("b", changed, "build-3")
        self.assertTrue(expected["ok"], expected["error"])
        want = describe_scene(self.path("b", "building.blend"))

        partial = self.build_in("a", changed, "build-2", partial={"floors": ["f2"], "previous_job": "build-1"})
        self.assertTrue(partial["ok"], partial["error"])
        self.assert_result_valid(partial)
        got = describe_scene(self.path("a", "building.blend"))

        self.assertEqual(got["collections"], want["collections"])
        self.assertEqual(sorted(got["objects"]), sorted(want["objects"]))
        for name, entry in want["objects"].items():
            self.assertEqual(got["objects"][name], entry, name)
        self.assertEqual(got["materials"], want["materials"])
        self.assertEqual(got["meshes"], want["meshes"])

        for name, entry in before["objects"].items():
            if entry["collections"] == ["f1"]:
                self.assertEqual(got["objects"][name], entry, "the first floor was touched: " + name)
        top = [name for name, entry in want["objects"].items() if entry["collections"] == ["f2"]]
        self.assertTrue(top)
        self.assertNotEqual([got["objects"][n] for n in top], [before["objects"][n] for n in top])

        self.assertEqual(self.reported(partial), self.reported(expected))
        self.assertEqual(self.materials_of("a"), self.materials_of("b"))
        self.assertTrue(os.path.isfile(self.path("a", "building.fbx")))

    # A partial build can follow another partial build.
    def test_partial_after_partial(self):
        first = load_params("two_floors_stair")
        self.assertTrue(self.build_in("a", first, "build-1")["ok"])
        once = taller_top_floor(first)
        self.assertTrue(self.build_in("a", once, "build-2", partial={"floors": ["f2"], "previous_job": "build-1"})["ok"])
        twice = copy.deepcopy(once)
        for solid in twice["floors"][1]["wall_solids"]:
            solid["height"] -= 0.2
        result = self.build_in("a", twice, "build-3", partial={"floors": ["f2"], "previous_job": "build-2"})
        self.assertTrue(result["ok"], result["error"])
        expected = self.build_in("b", twice, "build-4")
        self.assertTrue(expected["ok"])
        self.assertEqual(self.reported(result), self.reported(expected))
        got = describe_scene(self.path("a", "building.blend"))
        want = describe_scene(self.path("b", "building.blend"))
        self.assertEqual(got["objects"], want["objects"])

    # The first floor changes and the second is kept.
    def test_lower_floor(self):
        first = load_params("two_floors_stair")
        self.assertTrue(self.build_in("a", first, "build-1")["ok"])
        changed = copy.deepcopy(first)
        for solid in changed["floors"][0]["wall_solids"]:
            solid["height"] += 0.1
        result = self.build_in("a", changed, "build-2", partial={"floors": ["f1"], "previous_job": "build-1"})
        self.assertTrue(result["ok"], result["error"])
        expected = self.build_in("b", changed, "build-3")
        self.assertEqual(self.reported(result), self.reported(expected))
        got = describe_scene(self.path("a", "building.blend"))
        want = describe_scene(self.path("b", "building.blend"))
        self.assertEqual(got["objects"], want["objects"])

    # A build of everything writes the state file that a later partial build checks.
    def test_state_file(self):
        self.assertTrue(self.build_in("a", load_params("two_floors_stair"), "build-1")["ok"])
        with open(self.path("a", "partial-state.json"), "r", encoding="utf-8") as handle:
            state = json.load(handle)
        self.assertEqual(state["format"], "plynth-partial-state")
        self.assertEqual(state["job_id"], "build-1")
        self.assertTrue(state["complete"])
        self.assertEqual(state["floors"], ["f1", "f2"])
        self.assertEqual(state["blend_size"], os.path.getsize(self.path("a", "building.blend")))
        self.assertEqual(sorted(state["floor_counts"]), ["f1", "f2"])

    # Every request the worker cannot honour is refused, and the files of the earlier build stay as they were.
    def test_refusals(self):
        first = load_params("two_floors_stair")
        self.assertTrue(self.build_in("a", first, "build-1")["ok"])
        files = ("building.blend", "building.fbx", "materials.json", "partial-state.json")
        before = {name: file_hash(self.path("a", name)) for name in files}
        changed = taller_top_floor(first)

        def refused(job_id, params, **partial):
            result = self.build_in("a", params, job_id, partial=partial)
            self.assertFalse(result["ok"])
            self.assertEqual(result["error"]["code"], "partial_refused")
            for name in files:
                self.assertEqual(file_hash(self.path("a", name)), before[name], name)

        refused("build-2", changed, floors=["f2"], previous_job="build-9")
        refused("build-2", changed, floors=["f1", "f2"], previous_job="build-1")
        refused("build-2", changed, floors=[], previous_job="build-1")
        refused("build-2", changed, floors=["f3"], previous_job="build-1")
        withAsset = copy.deepcopy(changed)
        withAsset["assets"] = [{"id": "sofa", "blend_file": "x.blend", "collection": "sofa", "materials": []}]
        refused("build-2", withAsset, floors=["f2"], previous_job="build-1")
        withItem = copy.deepcopy(changed)
        withItem["floors"][0]["items"] = [{"id": "i1"}]
        refused("build-2", withItem, floors=["f2"], previous_job="build-1")
        moved = copy.deepcopy(changed)
        moved["floors"].reverse()
        refused("build-2", moved, floors=["f2"], previous_job="build-1")

    # With no earlier build in the folder, the worker refuses.
    def test_no_earlier_build(self):
        result = self.build_in("a", taller_top_floor(load_params("two_floors_stair")), "build-2",
                               partial={"floors": ["f2"], "previous_job": "build-1"})
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "partial_refused")

    # A blend file that is not the one the state file describes is refused.
    def test_changed_blend(self):
        first = load_params("two_floors_stair")
        self.assertTrue(self.build_in("a", first, "build-1")["ok"])
        with open(self.path("a", "building.blend"), "ab") as handle:
            handle.write(b"x")
        result = self.build_in("a", taller_top_floor(first), "build-2", partial={"floors": ["f2"], "previous_job": "build-1"})
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "partial_refused")


if __name__ == "__main__":
    unittest.main()
