import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import StaticMesh, Store, UNREAL, engine  # noqa: E402
from plynth_unreal import ue  # noqa: E402
from plynth_unreal.checks import parts as parts_check  # noqa: E402
from plynth_unreal.steps import cleanup, part_slots  # noqa: E402
from test_placements import FakeActor, FakeActors, FakeComponent, FakeISM, FakeSubobjects, matrix_z  # noqa: E402

LIBRARY = "/Game/Plynth/Library/Assets"
TAG = "Plynth:House"
SLOT = "PlynthSlot:House"


class SlotActors(FakeActors):
    # A level whose class spawns give a static mesh actor with an empty mesh component.
    def spawn_actor_from_class(self, cls, location, rotation):
        actor = FakeActor()
        if cls is not FakeActor:
            actor.component = FakeComponent()
            actor.component.props["static_mesh"] = None
        actor.location = (location.x, location.y, location.z)
        self.all.append(actor)
        return actor


class PartSlotTests(unittest.TestCase):
    # Starts a pretend project with the library meshes of a chair, a door and a variant of the chair.
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.level = SlotActors()
        self.saved = {}
        for name, value in {"InstancedStaticMeshComponent": FakeISM, "Actor": FakeActor,
                            "get_engine_subsystem": lambda cls: FakeSubobjects()}.items():
            self.saved[name] = UNREAL.__dict__.get(name)
            setattr(UNREAL, name, value)
        self.patch = mock.patch.object(ue, "actors", lambda: self.level)
        self.patch.start()
        for path in ("ChairOak/SM_ChairOak", "ChairOak/SM_ChairOak_ab12cd", "DoorOak/SM_DoorOak"):
            self.store.add(StaticMesh(LIBRARY + "/" + path, ["Wood"]))
        self.store.add(StaticMesh("/Game/Plynth/House/Meshes/SM_House_Parts", ["Wood"]))
        self.store.add(StaticMesh("/Game/Plynth/House/Meshes/SM_House", ["Wood"]))
        house = FakeActor()
        house.label = "House"
        house.tags = [TAG]
        self.level.all.append(house)
        self.folder = None

    def tearDown(self):
        self.patch.stop()
        for name, value in self.saved.items():
            if value is None:
                UNREAL.__dict__.pop(name, None)
            else:
                setattr(UNREAL, name, value)
        self.engine.__exit__(None, None, None)

    # Returns a context for a parts job. chairs is how many chair placements the file lists.
    def context(self, send, chairs=3, door=True, mirrored=False, variant=False):
        meshes = [{"mesh": "ChairOak", "asset": "chair_oak", "kind": "item", "mirrored": False, "slots": 1,
                   "triangles": 10, "library": {"asset": "chair_oak", "variant": ""},
                   "placements": [{"id": "i%d" % n, "group": "walls", "matrix": matrix_z(90 * n, (n, 0.5, 0.0))}
                                  for n in range(chairs)]}]
        if mirrored:
            flipped = matrix_z(0, (7, 7, 0))
            flipped[0] = -1.0
            meshes[0]["placements"].append({"id": "i9", "group": "walls", "matrix": flipped})
        if variant:
            meshes.append({"mesh": "ChairOak_ab12cd", "asset": "chair_oak", "kind": "item", "mirrored": False,
                           "slots": 1, "triangles": 10, "library": {"asset": "chair_oak", "variant": "ab12cd"},
                           "placements": [{"id": "v1", "group": "walls", "matrix": matrix_z(0, (3, 3, 0))}]})
        if door:
            meshes.append({"mesh": "DoorOak", "asset": "door_oak", "kind": "door", "mirrored": False, "slots": 1,
                           "triangles": 10, "library": {"asset": "door_oak", "variant": ""},
                           "placements": [{"id": "d1", "group": "walls", "matrix": matrix_z(0, (4, 4, 0))}]})
        self.folder = self.folder or fake_engine_folder()
        fake_engine.write_json(self.folder, "House_parts.json",
                               {"format": "plynth-export-instances", "version": 1, "building": "House",
                                "file": "House_Parts.fbx", "frame": {"units": "metres", "up": "z"}, "meshes": meshes})
        entries = [{"group": "walls", "file": "House.fbx", "actor": "House",
                    "assets": [{"asset": "SM_House", "translucent": False}]}]
        parts = {"placements_file": "House_parts.json",
                 "meshes": [{"group": "walls", "file": "House_Parts.fbx", "actor": "House_Parts",
                             "assets": [{"asset": "SM_House_Parts", "translucent": False}]}]}
        return fake_engine.context(self.folder, None, meshes=entries, parts=parts, send=send,
                                   level={"place_actors": True, "tag": TAG})

    def slots(self):
        return [a for a in self.level.all if SLOT in a.tags]

    def named(self, label):
        return next((a for a in self.level.all if a.label == label), None)

    def test_a_shell_send_makes_empty_slots(self):
        ctx = self.context("shell")
        part_slots.run(ctx)
        door = self.named("House_door_d1")
        self.assertIsNotNone(door)
        self.assertIsNone(door.component.props["static_mesh"])
        chairs = self.named("House_ChairOak")
        self.assertEqual(chairs.components[0].get_instance_count(), 3)
        self.assertIsNone(chairs.components[0].props["static_mesh"])
        self.assertNotIn(SLOT, self.named("House").tags)
        self.assertEqual(parts_check.run(ctx)[0], "pass")

    def test_repeated_chairs_are_one_instanced_actor_and_a_single_door_is_one_slot_actor(self):
        part_slots.run(self.context("parts"))
        self.assertEqual(len([a for a in self.slots() if a.components]), 1)
        chairs = self.named("House_ChairOak")
        self.assertEqual(chairs.components[0].get_instance_count(), 3)
        self.assertEqual(chairs.components[0].props["static_mesh"].path, LIBRARY + "/ChairOak/SM_ChairOak")
        self.assertEqual(self.named("House_door_d1").component.props["static_mesh"].path,
                         LIBRARY + "/DoorOak/SM_DoorOak")
        self.assertIs(chairs.parent, self.named("House"))

    def test_the_parts_send_fills_the_slots_the_shell_send_made(self):
        part_slots.run(self.context("shell"))
        door = self.named("House_door_d1")
        part_slots.run(self.context("parts"))
        self.assertIs(self.named("House_door_d1"), door)
        self.assertEqual(door.component.props["static_mesh"].path, LIBRARY + "/DoorOak/SM_DoorOak")
        self.assertEqual(self.level.destroyed, [])

    def test_a_moved_slot_stays_and_a_swapped_mesh_stays(self):
        ctx = self.context("parts")
        part_slots.run(ctx)
        door = self.named("House_door_d1")
        door.location = (900.0, 0.0, 0.0)
        swapped = StaticMesh("/Game/Mine/SM_Door", ["Wood"])
        door.component.props["static_mesh"] = swapped
        part_slots.run(self.context("parts"))
        self.assertIs(self.named("House_door_d1"), door)
        self.assertEqual(door.location, (900.0, 0.0, 0.0))
        self.assertIs(door.component.props["static_mesh"], swapped)

    def test_a_part_removed_from_the_plan_loses_its_slot(self):
        part_slots.run(self.context("parts"))
        part_slots.run(self.context("parts", chairs=2, door=False))
        self.assertIsNone(self.named("House_door_d1"))
        self.assertIn("House_door_d1", self.level.destroyed)
        self.assertEqual(self.named("House_ChairOak").components[0].get_instance_count(), 2)

    def test_a_mirrored_placement_gets_a_negative_scale_on_the_shared_mesh(self):
        part_slots.run(self.context("parts", mirrored=True))
        added = self.named("House_ChairOak").components[0].instances
        self.assertEqual(len(added), 4)
        self.assertEqual(added[3][0].scale.x, -1.0)
        self.assertEqual(added[0][0].scale.x, 1.0)

    def test_a_variant_has_its_own_library_mesh(self):
        part_slots.run(self.context("parts", variant=True))
        actor = self.named("House_item_v1")
        self.assertEqual(actor.component.props["static_mesh"].path, LIBRARY + "/ChairOak/SM_ChairOak_ab12cd")

    def test_the_plynth_made_parts_mesh_gets_an_actor_and_a_shell_send_keeps_its_asset(self):
        part_slots.run(self.context("parts"))
        self.assertIsNotNone(self.named("House_Parts"))
        ctx = self.context("shell")
        from plynth_unreal.steps import parts as parts_step
        parts_step.run(ctx)
        self.assertIn("/Game/Plynth/House/Meshes/SM_House_Parts", ctx.expected)

    def test_a_shell_send_keeps_the_moving_pieces_assets(self):
        ctx = self.context("shell")
        self.assertTrue(cleanup.kept_for_parts(ctx, ctx.openings_folder + "/SM_Leaf"))
        self.assertFalse(cleanup.kept_for_parts(self.context("parts"), ctx.openings_folder + "/SM_Leaf"))
        self.assertFalse(cleanup.kept_for_parts(ctx, ctx.meshes_folder + "/SM_House"))


# Returns a fresh temporary folder that lives until the process ends.
def fake_engine_folder():
    import tempfile
    folder = tempfile.mkdtemp(prefix="plynth_slots_")
    return folder.replace("\\", "/")


if __name__ == "__main__":
    unittest.main()
