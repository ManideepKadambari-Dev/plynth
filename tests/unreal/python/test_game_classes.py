import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402,F401
from plynth_unreal import game_classes as gc  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal.steps import blueprint as step, classes, world  # noqa: E402


class GameClassTests(unittest.TestCase):
    # The classes live in one shared folder under fixed names.
    def test_paths(self):
        self.assertEqual(gc.class_path("door"), "/Game/Plynth/Classes/BP_PlynthDoor")
        self.assertEqual(gc.class_path("window"), "/Game/Plynth/Classes/BP_PlynthWindow")
        self.assertEqual(gc.class_path("switch"), "/Game/Plynth/Classes/BPC_PlynthLightSwitch")

    # A door's values: the angle turned for Unreal's mirrored axis, the rooms from its tags, Outside for a side
    # without one, and no leaf mesh when there is none.
    def test_opening_data(self):
        data = gc.opening_data("/Game/M", 90.0, "o2", ["Plynth.Door", "Room:r1", "Room.Kitchen"])
        self.assertEqual(data, {"LeafMesh": "/Game/M", "OpenAngle": -90.0, "Opening": "o2", "RoomFront": "r1",
                                "RoomBack": "Outside"})
        self.assertNotIn("LeafMesh", gc.opening_data(None, 90.0, "o2", []))
        self.assertEqual(gc.door_rooms(["Room:a", "Room:b"]), ("a", "b"))

    # The class step makes only the classes the plan uses.
    def test_wanted(self):
        class Ctx:
            pass
        ctx = Ctx()
        ctx.components = [bp.spec("Door_o1", "child", "openings", actor_class=gc.class_path("door"), data={}),
                          bp.spec("Door_o2", "child", "openings", actor_class="/Game/Mine/BP_Door", data={}),
                          gc.switch_spec()]
        self.assertEqual(classes.wanted(ctx), {"door", "switch"})
        ctx.components = ctx.components[1:2]
        self.assertEqual(classes.wanted(ctx), set())

    # The world settings default to streaming on and no HLOD layer.
    def test_world_settings(self):
        self.assertEqual(world.settings({}), (True, None))
        self.assertEqual(world.settings({"world": {"spatially_loaded": False, "hlod_layer": "/Game/H"}}),
                         (False, "/Game/H"))

    # The actor tags add the building type and the assembly's tags after Plynth's own, each once.
    def test_actor_tags(self):
        class Ctx:
            pass
        ctx = Ctx()
        ctx.job = {"level": {"tag": "Plynth:Flat"}, "blueprint": {"type": "Corner shop"}}
        ctx.building_tags = ["Plynth.Building", "Size.Small", "Floors.2"]
        self.assertEqual(step.actor_tags(ctx), ["Plynth", "Plynth:Flat", "Plynth.Building", "Type.Corner_shop",
                                                "Size.Small", "Floors.2"])


if __name__ == "__main__":
    unittest.main()
