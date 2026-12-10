import math
import os
import random
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Obj, StaticMesh, Store, UNREAL, engine  # noqa: E402
from plynth_unreal import placements_file, ue  # noqa: E402
from plynth_unreal.checks import actors as actors_check, placements as placements_check  # noqa: E402
from plynth_unreal.steps import level, placements  # noqa: E402

MESHES = "/Game/Plynth/House/Meshes"
TAG = "Plynth:House"


class FakeComponent(Obj):
    # A static mesh component, or an instanced one when it keeps instances.
    def __init__(self):
        super().__init__(static_mesh=None)
        self.instances = []

    def set_static_mesh(self, mesh):
        self.props["static_mesh"] = mesh

    def clear_instances(self):
        self.instances = []

    def add_instance(self, transform, world_space=False):
        self.instances.append((transform, world_space))

    def get_instance_count(self):
        return len(self.instances)


class FakeActor:
    # An actor in the pretend level.
    def __init__(self, mesh=None):
        self.tags = []
        self.label = ""
        self.parent = None
        self.components = []
        self.location = (0.0, 0.0, 0.0)
        self.scale = None
        self.component = None
        if mesh is not None:
            self.component = FakeComponent()
            self.component.props["static_mesh"] = mesh

    def get_actor_label(self):
        return self.label

    def set_actor_label(self, label):
        self.label = label

    def set_editor_property(self, name, value):
        if name == "tags":
            self.tags = list(value)

    def get_editor_property(self, name):
        if name == "static_mesh_component" and self.component is not None:
            return self.component
        raise KeyError(name)

    def set_folder_path(self, path):
        self.folder = path

    def set_actor_scale3d(self, scale):
        self.scale = scale

    def get_attach_parent_actor(self):
        return self.parent

    def attach_to_actor(self, parent, socket, *rules):
        self.parent = parent

    def get_components_by_class(self, cls):
        return [item for item in self.components if isinstance(item, cls)]


class FakeActors:
    # The actor subsystem of the pretend level.
    def __init__(self):
        self.all = []
        self.destroyed = []

    def get_all_level_actors(self):
        return list(self.all)

    def spawn_actor_from_object(self, asset, location, rotation):
        actor = FakeActor(asset)
        actor.location = (location.x, location.y, location.z)
        actor.rotation = rotation
        self.all.append(actor)
        return actor

    def spawn_actor_from_class(self, cls, location, rotation):
        actor = FakeActor()
        self.all.append(actor)
        return actor

    def destroy_actor(self, actor):
        self.all.remove(actor)
        self.destroyed.append(actor.label)


class FakeISM(FakeComponent):
    pass


class FakeSubobjects:
    # The subobject subsystem, adding an instanced component to an actor unless told to refuse.
    def __init__(self, refuse=False):
        self.refuse = refuse

    def k2_gather_subobject_data_for_instance(self, actor):
        return [actor]

    def add_new_subobject(self, params):
        if self.refuse:
            raise RuntimeError("not available")
        params.values["parent_handle"].components.append(FakeISM())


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
    # Starts a pretend project and level with two group meshes and, under the walls, a chair and a door.
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.level = FakeActors()
        self.saved = {}
        self.subobjects = FakeSubobjects()
        replaced = {"InstancedStaticMeshComponent": FakeISM, "Actor": FakeActor, "get_engine_subsystem":
                    lambda cls: self.subobjects}
        for name, value in replaced.items():
            self.saved[name] = UNREAL.__dict__.get(name)
            setattr(UNREAL, name, value)
        self.patch = mock.patch.object(ue, "actors", lambda: self.level)
        self.patch.start()
        for name in ("SM_House_f1", "SM_House_f1_Glass", "SM_ChairOak", "SM_DoorOak"):
            self.store.add(StaticMesh(MESHES + "/" + name, ["Wall_w1"]))
        self.chairs = 3

    def tearDown(self):
        self.patch.stop()
        for name, value in self.saved.items():
            if value is None:
                UNREAL.__dict__.pop(name, None)
            else:
                setattr(UNREAL, name, value)
        self.engine.__exit__(None, None, None)

    # Returns a context for a job with one group and its glass mesh, and the placements of the given chairs.
    def context(self, chairs=3, groups=None, place=True):
        entries = [{"group": "walls", "file": "House.fbx", "actor": "House",
                    "assets": [{"asset": "SM_House_f1", "translucent": False},
                               {"asset": "SM_House_f1_Glass", "translucent": True}]}]
        ctx = fake_engine.context(".", None, meshes=entries, level={"place_actors": place, "tag": TAG})
        ctx.instance_doc = {"meshes": [
            {"mesh": "SM_ChairOak", "kind": "item", "mirrored": False,
             "placements": [{"id": "i%d" % number, "group": (groups or ["walls"] * 9)[number],
                             "matrix": matrix_z(90 * number, (number, 0.5, 0.0))} for number in range(chairs)]},
            {"mesh": "SM_DoorOak", "kind": "door", "mirrored": False,
             "placements": [{"id": "d1", "group": "walls", "matrix": matrix_z(0, (4, 4, 0))}]}]}
        ctx.instance_meshes = {"SM_ChairOak": "item", "SM_DoorOak": "door"}
        ctx.job["instances"] = {"file": "House_Instances.fbx", "placements_file": "House_instances.json"}
        return ctx

    def named(self, label):
        return next((actor for actor in self.level.all if actor.label == label), None)

    def test_a_group_with_two_meshes_has_one_actor_for_the_first_and_an_attached_one_for_the_other(self):
        ctx = self.context()
        level.run(ctx)
        main = self.named("House")
        glass = self.named("House_f1_Glass")
        self.assertIsNotNone(main)
        self.assertIsNotNone(glass)
        self.assertEqual(len(self.level.all), 2)
        self.assertIs(glass.parent, main)
        self.assertEqual(level.actor_mesh_path(glass), MESHES + "/SM_House_f1_Glass")
        self.assertEqual(level.child_label("House", "SM_Other_f2"), "House_Other_f2")
        self.assertEqual(level.child_label("My_Flat", "SM_My_Flat_f2"), "My_Flat_f2")

    def test_a_house_actor_of_the_old_version_keeps_its_place_and_gets_the_new_first_mesh(self):
        old = FakeActor(self.store.assets[MESHES + "/SM_ChairOak"])
        old.label = "House"
        old.tags = [TAG]
        old.location = (500.0, 0.0, 0.0)
        self.level.all.append(old)
        ctx = self.context()
        level.run(ctx)
        self.assertIn(old, self.level.all)
        self.assertEqual(old.location, (500.0, 0.0, 0.0))
        self.assertEqual(level.actor_mesh_path(old), MESHES + "/SM_House_f1")
        self.assertEqual(len(self.level.all), 2)
        self.assertEqual(self.level.destroyed, [])

    def test_the_level_step_leaves_the_actors_of_repeated_meshes_alone(self):
        ctx = self.context()
        level.run(ctx)
        placements.run(ctx)
        count = len(self.level.all)
        level.run(self.context())
        self.assertEqual(len(self.level.all), count)
        self.assertEqual(self.level.destroyed, [])

    def test_each_repeated_mesh_gets_one_actor_with_every_placement_attached_to_the_group_actor(self):
        ctx = self.context(chairs=3)
        level.run(ctx)
        placements.run(ctx)
        chairs = self.named("House_ChairOak")
        self.assertIsNotNone(chairs)
        self.assertEqual(len(chairs.components), 1)
        self.assertEqual(chairs.components[0].get_instance_count(), 3)
        self.assertIs(chairs.parent, self.named("House"))
        self.assertIn(TAG, chairs.tags)
        self.assertIn(level.PLACEMENT_TAG, chairs.tags)
        self.assertEqual(self.named("House_DoorOak").components[0].get_instance_count(), 1)
        self.assertEqual(ctx.result.instances, 4)
        self.assertEqual(chairs.components[0].props["static_mesh"], self.store.assets[MESHES + "/SM_ChairOak"])

    def test_the_placements_are_in_unreal_units_and_not_in_world_space(self):
        ctx = self.context(chairs=2)
        level.run(ctx)
        placements.run(ctx)
        added = self.named("House_ChairOak").components[0].instances
        transform, world = added[1]
        self.assertFalse(world)
        self.assertEqual((transform.location.x, transform.location.y, transform.location.z), (100.0, -50.0, 0.0))
        self.assertAlmostEqual(transform.rotation.yaw, -90.0, places=4)

    def test_a_second_run_keeps_the_actor_where_the_user_moved_it_and_does_not_double_the_copies(self):
        level.run(self.context())
        placements.run(self.context())
        chairs = self.named("House_ChairOak")
        chairs.location = (900.0, 0.0, 0.0)
        again = self.context()
        level.run(again)
        placements.run(again)
        self.assertIs(self.named("House_ChairOak"), chairs)
        self.assertEqual(chairs.location, (900.0, 0.0, 0.0))
        self.assertEqual(chairs.components[0].get_instance_count(), 3)
        self.assertEqual(sum(1 for actor in self.level.all if actor.label == "House_ChairOak"), 1)
        self.assertEqual(again.result.actors[-1]["action"], "kept")

    def test_fewer_placements_after_a_change_and_a_mesh_that_is_gone_are_written_again_or_removed(self):
        level.run(self.context())
        placements.run(self.context(chairs=3))
        shorter = self.context(chairs=1)
        shorter.instance_doc["meshes"].pop()
        shorter.instance_meshes.pop("SM_DoorOak")
        placements.run(shorter)
        self.assertEqual(self.named("House_ChairOak").components[0].get_instance_count(), 1)
        self.assertIsNone(self.named("House_DoorOak"))
        self.assertIn("House_DoorOak", self.level.destroyed)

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

    def test_when_the_engine_will_not_add_the_component_each_copy_is_its_own_actor(self):
        self.subobjects.refuse = True
        ctx = self.context(chairs=2)
        level.run(ctx)
        placements.run(ctx)
        self.assertIsNone(self.named("House_ChairOak"))
        self.assertEqual(sorted(actor.label for actor in self.level.all if actor.label.startswith("House_ChairOak_")),
                         ["House_ChairOak_001", "House_ChairOak_002"])
        self.assertEqual(ctx.result.instances, 3)
        self.assertTrue(any("actor of its own" in warning for warning in self.store.warnings))
        again = self.context(chairs=2)
        placements.run(again)
        self.assertEqual(sum(1 for actor in self.level.all if actor.label.startswith("House_ChairOak_")), 2)

    def test_the_placements_check_counts_copies(self):
        ctx = self.context(chairs=3)
        level.run(ctx)
        placements.run(ctx)
        self.assertEqual(placements_check.run(ctx)[0], "pass")
        self.named("House_ChairOak").components[0].instances.pop()
        status, message = placements_check.run(ctx)
        self.assertEqual(status, "fail")
        self.assertIn("SM_ChairOak has 2 copies instead of 3", message)

    def test_the_placements_check_passes_without_instances(self):
        ctx = self.context()
        ctx.instance_doc = None
        self.assertEqual(placements_check.run(ctx)[0], "pass")

    def test_the_actors_check_counts_group_meshes_and_ignores_repeated_meshes(self):
        ctx = self.context()
        level.run(ctx)
        placements.run(ctx)
        self.assertEqual(actors_check.run(ctx)[0], "pass")
        self.level.all.remove(self.named("House_f1_Glass"))
        self.assertEqual(actors_check.run(ctx)[0], "fail")

    def test_a_cull_distance_in_the_file_sets_the_end_cull_distance_in_centimetres(self):
        ctx = self.context(chairs=3)
        ctx.instance_doc["meshes"][0]["cull_distance"] = 10.0
        level.run(ctx)
        placements.run(ctx)
        self.assertEqual(self.named("House_ChairOak").components[0].props["instance_end_cull_distance"], 1000)
        self.assertNotIn("instance_end_cull_distance", self.named("House_DoorOak").components[0].props)

    def test_without_a_cull_distance_nothing_is_set_and_a_distance_of_an_earlier_send_is_taken_off(self):
        ctx = self.context(chairs=3)
        level.run(ctx)
        placements.run(ctx)
        chairs = self.named("House_ChairOak").components[0]
        self.assertNotIn("instance_end_cull_distance", chairs.props)
        chairs.props["instance_end_cull_distance"] = 2500
        placements.run(ctx)
        self.assertEqual(chairs.props["instance_end_cull_distance"], 0)

    def test_nothing_is_placed_when_the_job_asks_for_no_actors(self):
        ctx = self.context(place=False)
        from plynth_unreal.registry import STEPS
        entry = [item for item in STEPS.ordered() if item.name == "placements"][0]
        self.assertFalse(entry.applies(ctx))


if __name__ == "__main__":
    unittest.main()
