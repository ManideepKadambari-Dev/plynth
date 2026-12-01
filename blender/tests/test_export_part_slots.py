import os
import unittest

import bpy

import export_helpers
from export_helpers import ExportTest, fixture_project

WALLS = ("w1", "w2", "w3", "w4")


# Returns the part slots of the door room fixture, written by hand the way core writes them: both sides of every
# wall, the wall tops, the threshold of the door and the one for other thresholds, the floor, the ceiling and the
# door's own parts as one slot.
def fixture_part_slots():
    slots = []
    for wall in WALLS:
        for side in ("left", "right"):
            slots.append({"name": "Wall_%s_%s" % (wall, side.capitalize()), "object": "f1_Walls",
                          "match": {"wall": wall, "side": side}})
    slots.append({"name": "WallTop_f1", "object": "f1_Walls", "match": {"top": True}})
    slots.append({"name": "Threshold_o1", "object": "f1_Thresholds", "match": {"opening": "o1"}})
    slots.append({"name": "Threshold_f1", "object": "f1_Thresholds", "match": {}})
    slots.append({"name": "Floor_r1", "object": "f1_r1_Floor", "match": {}})
    slots.append({"name": "Ceiling_r1", "object": "f1_r1_Ceiling", "match": {}})
    slots.append({"name": "Door_o1", "object": "f1_o1_Door", "match": {}})
    return slots


# Returns the sorted names of the part slots a current build uses: every fixture slot but the fallback for
# thresholds without an opening, which only an older building.blend reaches.
def used_part_slot_names():
    return sorted(s["name"] for s in fixture_part_slots() if s["name"] != "Threshold_f1")


# Returns the material names of every mesh of the scene, by object name.
def materials_by_object():
    return {o.name: [m.name if m else None for m in o.data.materials]
            for o in bpy.data.objects if o.type == "MESH" and o.get("plynth_kind") != "collision"}


class PartSlotTests(ExportTest):
    # Returns the export job params with the hand written part slots.
    def part_params(self, profile=None, **kwargs):
        params = self.params(clean=True, profile=profile, **kwargs)
        params["part_slots"] = fixture_part_slots()
        return params

    # The hand written job matches the job schema.
    def test_job_valid(self):
        self.assert_job_valid(self.part_params())

    # The build gives thresholds an opening attribute and the object its list, in the saved building.blend.
    def test_build_attributes(self):
        project = fixture_project(clean=True)
        bpy.ops.wm.open_mainfile(filepath=project + "/build/building.blend")
        obj = bpy.data.objects["f1_Thresholds"]
        attribute = obj.data.attributes.get("plynth_opening")
        self.assertIsNotNone(attribute)
        self.assertEqual(attribute.domain, "FACE")
        self.assertEqual(list(obj["plynth_openings"]), ["o1"])
        self.assertEqual({d.value for d in attribute.data}, {0})

    # The plain export gives every wall side, the tops and every part its own slot, named after the part slot,
    # with the base slot's material look and the same textures as without part slots.
    def test_plain(self):
        before = self.export(clean=True)
        self.assertTrue(before["ok"], before["error"])
        self.assertEqual(before["output"]["part_slots"], [])
        result = self.export(params=self.part_params())
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        output = result["output"]
        self.assertTrue(output["written"])
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] != "pass"], [])
        self.assertEqual(output["textures"], before["output"]["textures"])
        used = {entry["name"]: entry for entry in output["part_slots"]}
        self.assertEqual(sorted(used), used_part_slot_names())
        self.assertEqual(used["Wall_w1_Left"]["object"], "f1_Walls")
        self.assertEqual(used["Wall_w1_Left"]["base"], "Living_Wall")
        self.assertEqual(used["Wall_w1_Right"]["base"], "Exterior_Wall")
        self.assertEqual(used["WallTop_f1"]["base"], "Wall_Top")
        self.assertEqual(used["Floor_r1"]["base"], "Living_Floor")
        materials = materials_by_object()
        self.assertEqual(materials["f1_Walls"], sorted(materials["f1_Walls"]))
        for wall in WALLS:
            self.assertIn("Wall_%s_Left" % wall, materials["f1_Walls"])
            self.assertIn("Wall_%s_Right" % wall, materials["f1_Walls"])
        self.assertNotIn("Living_Wall", materials["f1_Walls"])
        self.assertEqual(materials["f1_r1_Floor"], ["Floor_r1"])
        copy_material = bpy.data.materials["Wall_w1_Left"]
        self.assertEqual(copy_material["plynth_base_slot"], "Living_Wall")
        base = bpy.data.materials["Living_Wall"]
        self.assertEqual(self.image_files(copy_material), self.image_files(base))
        self.assertTrue(self.image_files(copy_material))

    # Returns the image file names of a material, sorted.
    def image_files(self, material):
        return sorted(os.path.basename(n.image.filepath) for n in material.node_tree.nodes
                      if n.type == "TEX_IMAGE" and n.image is not None)

    # Every face of the walls ends on one of the part slots, and the names are the same on a second export.
    def test_faces_and_stable_names(self):
        first = self.export(params=self.part_params())["output"]["part_slots"]
        walls = bpy.data.objects["f1_Walls"]
        counts = [0] * len(walls.data.materials)
        for polygon in walls.data.polygons:
            counts[polygon.material_index] += 1
        self.assertEqual(sum(counts), len(walls.data.polygons))
        self.assertTrue(all(count > 0 for count in counts), counts)
        second = self.export(params=self.part_params())["output"]["part_slots"]
        self.assertEqual(first, second)

    # The unreal export reports the joined mesh as the object, and the FBX read back lists every part slot.
    def test_unreal(self):
        result = self.export(params=self.part_params(profile="unreal"))
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        output = result["output"]
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] not in ("pass", "skipped")], [])
        self.assertEqual({entry["object"] for entry in output["part_slots"]}, {"SM_Square"})
        names = sorted(entry["name"] for entry in output["part_slots"])
        self.assertEqual(names, used_part_slot_names())
        export_helpers.read_names(self.path("export", ".staging", "Square.fbx"))
        read_back = {m.name for m in bpy.data.materials}
        for name in names:
            self.assertIn(name, read_back)

    # A part slot that matches nothing is left out of the result, and an object the blend lacks is skipped.
    def test_unused_and_missing(self):
        params = self.part_params()
        params["part_slots"].append({"name": "Wall_w9_Left", "object": "f1_Walls", "match": {"wall": "w9", "side": "left"}})
        params["part_slots"].append({"name": "Stair_s1", "object": "f1_s1_Stair", "match": {}})
        output = self.export(params=params)["output"]
        names = [entry["name"] for entry in output["part_slots"]]
        self.assertNotIn("Wall_w9_Left", names)
        self.assertNotIn("Stair_s1", names)
        self.assertIn("Wall_w1_Left", names)

    # A building.blend whose thresholds have no opening attribute (made before part slots) exports with the
    # part_slots warning, and the thresholds still take the slot for other thresholds.
    def test_older_blend(self):
        project = fixture_project(clean=True)
        old = self.path("old", "building.blend")
        os.makedirs(os.path.dirname(old), exist_ok=True)
        bpy.ops.wm.open_mainfile(filepath=project + "/build/building.blend")
        thresholds = bpy.data.objects["f1_Thresholds"]
        thresholds.data.attributes.remove(thresholds.data.attributes["plynth_opening"])
        del thresholds["plynth_openings"]
        bpy.ops.wm.save_as_mainfile(filepath=old)
        params = self.part_params(blend_file=old)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        checks = {c["id"]: c for c in result["output"]["checks"]}
        self.assertEqual(checks["part_slots"]["status"], "warning", checks["part_slots"])
        self.assertEqual([f["object"] for f in checks["part_slots"]["findings"]], ["f1_Thresholds"])
        self.assertIn("Build again", checks["part_slots"]["message"])
        self.assertTrue(result["output"]["written"])
        names = {entry["name"] for entry in result["output"]["part_slots"]}
        self.assertIn("Threshold_f1", names)
        self.assertNotIn("Threshold_o1", names)
        for other in ("texel_density", "materials", "naming"):
            self.assertEqual(checks[other]["status"], "pass", checks[other])

    # A job with no part slots leaves every shared slot as it was and the check passes.
    def test_none(self):
        result = self.export(clean=True)
        checks = {c["id"]: c for c in result["output"]["checks"]}
        self.assertEqual(checks["part_slots"]["status"], "pass")
        self.assertIn("Living_Wall", materials_by_object()["f1_Walls"])

    # An object made from a catalog asset keeps its own slots even when the job lists part slots for it.
    def test_asset_object_is_left_alone(self):
        import types

        from plynth.exporting import part_slots
        for asset in ("straight_stair", None):
            mesh = bpy.data.meshes.new("Stair_" + str(asset))
            mesh.from_pydata([(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)], [], [(0, 1, 2, 3)])
            obj = bpy.data.objects.new("f9_s1_Stair", mesh)
            bpy.context.scene.collection.objects.link(obj)
            obj["plynth_kind"] = "stair"
            if asset:
                obj["plynth_asset"] = asset
            ctx = types.SimpleNamespace(
                params={"part_slots": [{"name": "Stair_s1", "object": "f9_s1_Stair", "match": {}}]},
                state={"meshes": [obj]})
            part_slots.run(ctx)
            listed = [e["object"] for e in ctx.state["part_slot_objects"]]
            self.assertEqual(listed, [] if asset else ["f9_s1_Stair"])
            bpy.data.objects.remove(obj)


if __name__ == "__main__":
    unittest.main()
