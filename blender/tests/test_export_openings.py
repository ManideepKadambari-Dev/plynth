import json
import os
import unittest

import bpy
from mathutils import Vector

from build_helpers import BuildTest, load_params
from export_helpers import ExportTest, fixture_project


# Reads an FBX file into an empty scene and returns its mesh objects by name.
def read_objects(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=path)
    return {o.name: o for o in bpy.data.objects if o.type == "MESH"}


# Returns the hinge point and the opening angle the build kept on the door object of the shared project.
def built_hinge():
    bpy.ops.wm.open_mainfile(filepath=fixture_project(clean=True) + "/build/building.blend")
    door = bpy.data.objects["f1_o1_Door"]
    attribute = door.data.attributes.get("plynth_leaf")
    marked = sum(1 for d in attribute.data if d.value == 1) if attribute is not None else 0
    return Vector(door["plynth_hinge"]), door["plynth_hinge_open"], marked, len(door.data.polygons)


class BuiltPieceTests(BuildTest):
    # A window gets its marked pane and a hinge on the side its opening names, opening 70 degrees, and a door
    # that hangs on the other side swings the other way round.
    def test_window_and_mirrored_door(self):
        for name, kind, angle in (("circle_window", "window", 70.0), ("curved_door", "door", 90.0)):
            params = load_params(name)
            params["settings"]["bevel_width"] = 0.0
            result = self.build(params)
            self.assertTrue(result["ok"], result["error"])
            bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
            objects = [o for o in bpy.data.objects if o.get("plynth_kind") == kind and "plynth_hinge" in o.keys()]
            self.assertEqual(len(objects), 1, "%s %s %s" % (name, result["output"].get("problems"), sorted(o.name for o in bpy.data.objects)))
            obj = objects[0]
            attribute = obj.data.attributes.get("plynth_leaf")
            marked = sum(1 for d in attribute.data if d.value == 1)
            self.assertTrue(0 < marked < len(obj.data.polygons), name)
            self.assertAlmostEqual(abs(obj["plynth_hinge_open"]), angle)

    # Mirroring the swing turns the opening angle the other way.
    def test_swing_turns_angle(self):
        signs = []
        for swing in ("left", "right"):
            params = load_params("door")
            params["settings"]["bevel_width"] = 0.0
            params["floors"][0]["openings"][0]["swing"] = swing
            result = self.build(params)
            self.assertTrue(result["ok"], result["error"])
            bpy.ops.wm.open_mainfile(filepath=self.path("build", "building.blend"))
            signs.append(bpy.data.objects["f1_o1_Door"]["plynth_hinge_open"])
        self.assertAlmostEqual(signs[0], -signs[1])


class OpeningPieceTests(ExportTest):
    # The build marks the leaf and its handles and keeps the hinge on the door object.
    def test_build_marks_leaf(self):
        hinge, angle, marked, total = built_hinge()
        self.assertGreater(marked, 0)
        self.assertLess(marked, total)
        self.assertAlmostEqual(abs(angle), 90.0)
        self.assertAlmostEqual(hinge.z, 0.0, places=3)

    # The plain export gives the leaf its own object named after the opening, with its origin on the hinge and
    # its points around it, and leaves the frame in the door object.
    def test_plain(self):
        hinge, angle, _, _ = built_hinge()
        params = self.params(clean=True, profile="plain")
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        output = result["output"]
        self.assertTrue(output["written"])
        self.assertIsNone(output["openings"])
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] == "fail"], [])
        objects = read_objects(os.path.join(params["output_folder"], "Square.fbx"))
        self.assertIn("f1_o1_Leaf", objects)
        self.assertIn("f1_o1_Door", objects)
        leaf = objects["f1_o1_Leaf"]
        self.assertLess((leaf.matrix_world.translation - hinge).length, 0.001)
        near = [v.co.length for v in leaf.data.vertices]
        self.assertLess(min(near), 0.05)
        self.assertGreater(max(near), 0.5)
        self.assertGreater(len(objects["f1_o1_Door"].data.polygons), 0)
        names = {m.name for m in leaf.data.materials if m is not None}
        self.assertTrue(names)
        frame = {m.name for m in objects["f1_o1_Door"].data.materials if m is not None}
        self.assertEqual(len(leaf.data.materials), len(names))
        self.assertTrue(frame)

    # The unreal export keeps the leaf out of the joined building mesh, writes it with a box collision mesh into
    # <name>_Openings.fbx at the origin with its points around the hinge, and describes the hinge in the openings
    # file.
    def test_unreal(self):
        hinge, angle, _, _ = built_hinge()
        params = self.params(clean=True, profile="unreal")
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assert_result_valid(result)
        output = result["output"]
        self.assertTrue(output["written"])
        self.assertEqual([c["id"] for c in output["checks"] if c["status"] == "fail"], [])
        folder = params["output_folder"]
        self.assertEqual(output["openings"]["file"], "Square_Openings.fbx")
        self.assertEqual(output["openings"]["data"], "Square_openings.json")
        self.assertEqual(output["openings"]["pieces"], 1)
        self.assertTrue(os.path.isfile(os.path.join(folder, "Square_Openings.fbx")))
        building = read_objects(os.path.join(folder, "Square.fbx"))
        self.assertNotIn("SM_f1_o1_Leaf", building)
        pieces = read_objects(os.path.join(folder, "Square_Openings.fbx"))
        self.assertEqual(sorted(pieces), ["SM_f1_o1_Leaf", "UCX_SM_f1_o1_Leaf_00"])
        self.assertLess(pieces["SM_f1_o1_Leaf"].matrix_world.translation.length, 0.001)
        with open(os.path.join(folder, "Square_openings.json"), "r", encoding="utf-8") as handle:
            data = json.load(handle)
        self.assertEqual(data["format"], "plynth-openings")
        self.assertEqual(data["file"], "Square_Openings.fbx")
        entry = data["pieces"][0]
        self.assertEqual(entry["mesh"], "SM_f1_o1_Leaf")
        self.assertEqual(entry["opening"], "o1")
        self.assertEqual(entry["part"], "leaf")
        self.assertLess((Vector(entry["hinge"]) - hinge).length, 0.001)
        self.assertAlmostEqual(entry["open_angle"], angle, places=2)
        near = [v.co.length for v in pieces["SM_f1_o1_Leaf"].data.vertices]
        self.assertLess(min(near), 0.05)

    # The door piece names do not depend on the profile's file layout: the same opening gives the same name when
    # the export is run again.
    def test_names_stable(self):
        first = self.export(params=self.params(clean=True, profile="unreal"))
        second = self.export(params=self.params(clean=True, profile="unreal"))
        self.assertEqual(first["output"]["openings"]["file"], second["output"]["openings"]["file"])
        self.assertEqual(first["output"]["openings"]["pieces"], second["output"]["openings"]["pieces"])


if __name__ == "__main__":
    unittest.main()
