import math
import os
import random
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Store, engine  # noqa: E402
from plynth_unreal import placements_file  # noqa: E402
from plynth_unreal.checks import placements as placements_check  # noqa: E402
from plynth_unreal.steps import level, placements  # noqa: E402

MESHES = "/Game/Plynth/House/Meshes"
TAG = "Plynth:House"


# Returns a matrix of 16 numbers, row by row, from a rotation about Z in degrees, a position and a scale.
def matrix_z(degrees, position, scale=1.0):
    c, s = math.cos(math.radians(degrees)) * scale, math.sin(math.radians(degrees)) * scale
    return [c, -s, 0, position[0], s, c, 0, position[1], 0, 0, scale, position[2], 0, 0, 0, 1]


# Returns the rotation matrix, as three rows, that Unreal's quaternion from a (pitch, yaw, roll) gives.
def unreal_matrix(pitch, yaw, roll):
    sp, cp = math.sin(math.radians(pitch) / 2), math.cos(math.radians(pitch) / 2)
    sy, cy = math.sin(math.radians(yaw) / 2), math.cos(math.radians(yaw) / 2)
    sr, cr = math.sin(math.radians(roll) / 2), math.cos(math.radians(roll) / 2)
    x = cr * sp * sy - sr * cp * cy
    y = -cr * sp * cy - sr * cp * sy
    z = cr * cp * sy - sr * sp * cy
    w = cr * cp * cy + sr * sp * sy
    return [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]


class FrameTests(unittest.TestCase):
    def test_the_position_goes_to_centimetres_with_y_mirrored(self):
        location, _, scale = placements_file.to_unreal(matrix_z(0, (1.0, 2.0, 3.0)))
        self.assertEqual([round(part, 6) for part in location], [100.0, -200.0, 300.0])
        self.assertEqual([round(part, 6) for part in scale], [1.0, 1.0, 1.0])

    def test_a_turn_to_the_left_becomes_a_turn_the_other_way(self):
        _, (pitch, yaw, roll), _ = placements_file.to_unreal(matrix_z(90, (0, 0, 0)))
        self.assertAlmostEqual(yaw, -90.0, places=4)
        self.assertAlmostEqual(pitch, 0.0, places=4)
        self.assertAlmostEqual(roll, 0.0, places=4)

    def test_scale_is_kept(self):
        _, _, scale = placements_file.to_unreal(matrix_z(30, (0, 0, 0), 2.5))
        self.assertEqual([round(part, 6) for part in scale], [2.5, 2.5, 2.5])

    def test_the_rotator_gives_back_the_mirrored_rotation_for_any_turn(self):
        random.seed(5)
        for _ in range(40):
            a, b, c = (random.uniform(-3.0, 3.0) for _ in range(3))
            rows = rotation_rows(a, b, c)
            matrix = [rows[0][0], rows[0][1], rows[0][2], 0, rows[1][0], rows[1][1], rows[1][2], 0,
                      rows[2][0], rows[2][1], rows[2][2], 0, 0, 0, 0, 1]
            _, (pitch, yaw, roll), _ = placements_file.to_unreal(matrix)
            back = unreal_matrix(pitch, yaw, roll)
            sign = (1.0, -1.0, 1.0)
            for row in range(3):
                for column in range(3):
                    self.assertAlmostEqual(back[row][column], sign[row] * sign[column] * rows[row][column], places=5)

    def test_a_matrix_that_mirrors_gets_a_negative_first_scale_and_a_proper_rotation(self):
        matrix = matrix_z(0, (0, 0, 0))
        matrix[0] = -1.0
        _, (pitch, yaw, roll), scale = placements_file.to_unreal(matrix)
        self.assertEqual(scale, [-1.0, 1.0, 1.0])
        self.assertAlmostEqual(pitch, 0.0, places=4)
        self.assertAlmostEqual(yaw, 0.0, places=4)
        self.assertAlmostEqual(roll, 0.0, places=4)

    def test_a_mirrored_mesh_keeps_its_positive_matrix_as_it_is(self):
        # The mirrored door is its own mesh, so its placement is turned like any other.
        _, (pitch, yaw, roll), scale = placements_file.to_unreal(matrix_z(180, (1, 1, 0)))
        self.assertAlmostEqual(abs(yaw), 180.0, places=4)
        self.assertEqual([round(part, 6) for part in scale], [1.0, 1.0, 1.0])

    def test_straight_up_does_not_break_the_conversion(self):
        matrix = [0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1]
        _, (pitch, yaw, roll), _ = placements_file.to_unreal(matrix)
        self.assertAlmostEqual(abs(pitch), 90.0, places=3)


# Returns a rotation matrix as three rows from three angles about X, Y and Z.
def rotation_rows(a, b, c):
    cx, sx, cy, sy, cz, sz = math.cos(a), math.sin(a), math.cos(b), math.sin(b), math.cos(c), math.sin(c)
    rx = [[1, 0, 0], [0, cx, -sx], [0, sx, cx]]
    ry = [[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]]
    rz = [[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]

    def product(left, right):
        return [[sum(left[r][k] * right[k][c_] for k in range(3)) for c_ in range(3)] for r in range(3)]
    return product(rz, product(ry, rx))


class LevelTests(unittest.TestCase):
    # Starts a pretend project with two group meshes and, under the walls, a chair and a door.
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.addCleanup(self.engine.__exit__, None, None, None)

    # Returns a context for a job with one group and its glass mesh, and the placements of the given chairs.
    def context(self, chairs=3, groups=None):
        entries = [{"group": "walls", "file": "House.fbx", "actor": "House",
                    "assets": [{"asset": "SM_House_f1", "translucent": False},
                               {"asset": "SM_House_f1_Glass", "translucent": True}]}]
        ctx = fake_engine.context(".", None, meshes=entries, level={"place_actors": True, "tag": TAG})
        ctx.instance_doc = {"meshes": [
            {"mesh": "SM_ChairOak", "kind": "item", "mirrored": False,
             "placements": [{"id": "i%d" % number, "group": (groups or ["walls"] * 9)[number],
                             "matrix": matrix_z(90 * number, (number, 0.5, 0.0))} for number in range(chairs)]},
            {"mesh": "SM_DoorOak", "kind": "door", "mirrored": False,
             "placements": [{"id": "d1", "group": "walls", "matrix": matrix_z(0, (4, 4, 0))}]}]}
        ctx.instance_meshes = {"SM_ChairOak": "item", "SM_DoorOak": "door"}
        ctx.job["instances"] = {"file": "House_Instances.fbx", "placements_file": "House_instances.json"}
        return ctx

    # A group's first mesh takes the group's label and its other meshes hang from it with their own labels.
    def test_a_group_with_two_meshes_plans_the_first_and_one_that_hangs_from_it(self):
        planned = level.actor_plan(self.context())
        self.assertEqual([(item["label"], item["parent"]) for item in planned],
                         [("House", None), ("House_f1_Glass", "House")])
        self.assertEqual(planned[1]["path"], MESHES + "/SM_House_f1_Glass")
        self.assertEqual(level.child_label("House", "SM_Other_f2"), "House_Other_f2")
        self.assertEqual(level.child_label("My_Flat", "SM_My_Flat_f2"), "My_Flat_f2")

    # Each repeated mesh is planned once for its group with every placement, in Unreal's units and frame.
    def test_each_repeated_mesh_is_planned_once_with_every_placement_in_unreal_units(self):
        planned = placements.plan(self.context(chairs=3))
        chairs = next(item for item in planned if item["mesh"] == "SM_ChairOak")
        self.assertEqual((chairs["label"], chairs["parent"], chairs["path"]),
                         ("House_ChairOak", "House", MESHES + "/SM_ChairOak"))
        self.assertEqual(len(chairs["transforms"]), 3)
        location, rotation, scale = chairs["transforms"][1]
        self.assertEqual([round(value, 4) for value in location], [100.0, -50.0, 0.0])
        self.assertAlmostEqual(rotation[1], -90.0, places=4)
        self.assertEqual(len(next(item for item in planned if item["mesh"] == "SM_DoorOak")["transforms"]), 1)

    def test_a_placement_in_a_group_the_job_does_not_have_goes_to_the_first_group(self):
        ctx = self.context(chairs=2, groups=["furniture_r4", "walls"])
        planned = placements.plan(ctx)
        chairs = [item for item in planned if item["mesh"] == "SM_ChairOak"]
        self.assertEqual(len(chairs), 1)
        self.assertEqual(chairs[0]["parent"], "House")
        self.assertEqual(len(chairs[0]["transforms"]), 2)

    def test_each_group_gets_its_own_actor_for_a_mesh_it_uses(self):
        ctx = self.context(chairs=2, groups=["walls", "porch"])
        ctx.job["meshes"].append({"group": "porch", "file": "Porch.fbx", "actor": "Porch",
                                  "assets": [{"asset": "SM_Porch", "translucent": False}]})
        labels = sorted(item["label"] for item in placements.plan(ctx) if item["mesh"] == "SM_ChairOak")
        self.assertEqual(labels, ["House_ChairOak", "Porch_ChairOak"])

    def test_the_placements_check_passes_without_instances(self):
        ctx = self.context()
        ctx.instance_doc = None
        self.assertEqual(placements_check.run(ctx)[0], "pass")

    def test_the_loose_actor_steps_are_no_longer_in_the_delivery_order(self):
        from plynth_unreal import steps
        from plynth_unreal.registry import STEPS, discover
        discover(steps)
        names = [item.name for item in STEPS.ordered()]
        for gone in ("level", "placements", "openings_actors", "part_slots", "spot_lights", "strip_lights"):
            self.assertNotIn(gone, names)
        self.assertIn("blueprint", names)
        for module, gone in ((level, "run"), (placements, "run"), (level, "spawn"), (placements, "instance_component")):
            self.assertFalse(hasattr(module, gone))


class MergedRecordTests(unittest.TestCase):
    # A parts file with the merged small parts of a floor (0.5.6) reads: one placement at the building's frame with no
    # plan id, the kind part and a merged entry naming the floor, the parts and their kinds.
    def test_a_merged_record_reads(self):
        identity = [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]
        doc = {"format": placements_file.FORMAT, "version": placements_file.VERSION, "meshes": [
            {"mesh": "SM_House_Merged_f1", "asset": "part_merged", "kind": "part", "mirrored": False, "slots": 3,
             "triangles": 480, "model": {"kind": "merged", "hash": "0" * 40, "collision": "ucx"},
             "merged": {"floor": "f1", "parts": ["c1", "t2"], "kinds": ["column", "trim"]},
             "placements": [{"id": None, "group": "building", "matrix": identity}]}]}
        placements_file.validate(doc)
        location, rotation, scale = placements_file.to_unreal(identity)
        self.assertEqual([round(v, 6) for v in location], [0.0, 0.0, 0.0])
        self.assertEqual([round(v, 6) for v in scale], [1.0, 1.0, 1.0])


if __name__ == "__main__":
    unittest.main()
