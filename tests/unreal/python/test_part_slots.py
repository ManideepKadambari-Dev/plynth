import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import StaticMesh, Store, engine  # noqa: E402
from plynth_unreal.steps import cleanup, part_slots  # noqa: E402
from test_placements import matrix_z  # noqa: E402

LIBRARY = "/Game/Plynth/Library/Assets"
TAG = "Plynth:House"


class PartSlotTests(unittest.TestCase):
    # Starts a pretend project with the library meshes of a chair, a door and a variant of the chair.
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.addCleanup(self.engine.__exit__, None, None, None)
        for path in ("ChairOak/SM_ChairOak", "ChairOak/SM_ChairOak_ab12cd", "DoorOak/SM_DoorOak"):
            self.store.add(StaticMesh(LIBRARY + "/" + path, ["Wood"]))
        self.store.add(StaticMesh("/Game/Plynth/House/Meshes/SM_House_Parts", ["Wood"]))
        self.store.add(StaticMesh("/Game/Plynth/House/Meshes/SM_House", ["Wood"]))
        self.folder = None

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

    # Returns the planned library meshes of a context by label.
    def planned(self, ctx):
        return dict((item["label"], item) for item in part_slots.plan(ctx, part_slots.read_doc(ctx)))

    # Repeated chairs are one instanced entry with every slot, a single door one entry of its own, each with its
    # library mesh.
    def test_repeated_chairs_are_one_instanced_entry_and_a_single_door_is_one_slot(self):
        planned = self.planned(self.context("parts"))
        self.assertEqual(sorted(planned), ["House_ChairOak", "House_door_d1"])
        chairs = planned["House_ChairOak"]
        self.assertFalse(chairs["single"])
        self.assertEqual(len(chairs["placements"]), 3)
        self.assertEqual(chairs["path"], LIBRARY + "/ChairOak/SM_ChairOak")
        self.assertTrue(planned["House_door_d1"]["single"])
        self.assertEqual(planned["House_door_d1"]["path"], LIBRARY + "/DoorOak/SM_DoorOak")

    # A part gone from the plan is no longer planned.
    def test_a_part_removed_from_the_plan_is_not_planned(self):
        planned = self.planned(self.context("parts", chairs=2, door=False))
        self.assertEqual(sorted(planned), ["House_ChairOak"])
        self.assertEqual(len(planned["House_ChairOak"]["placements"]), 2)

    # A mirrored placement keeps the shared mesh and gets a negative scale.
    def test_a_mirrored_placement_gets_a_negative_scale_on_the_shared_mesh(self):
        placed = self.planned(self.context("parts", mirrored=True))["House_ChairOak"]["placements"]
        self.assertEqual(len(placed), 4)
        self.assertEqual(placed[3][1][2][0], -1.0)
        self.assertEqual(placed[0][1][2][0], 1.0)

    def test_a_variant_has_its_own_library_mesh(self):
        planned = self.planned(self.context("parts", variant=True))
        self.assertEqual(planned["House_item_v1"]["path"], LIBRARY + "/ChairOak/SM_ChairOak_ab12cd")

    # The Plynth-made parts mesh is planned with its label, and a shell send keeps its asset.
    def test_the_plynth_made_parts_mesh_is_planned_and_a_shell_send_keeps_its_asset(self):
        plain = part_slots.plain_parts(self.context("parts"))
        self.assertEqual([(item["label"], item["path"]) for item in plain],
                         [("House_Parts", "/Game/Plynth/House/Meshes/SM_House_Parts")])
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
