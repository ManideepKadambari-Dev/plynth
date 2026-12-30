import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import master as master_graph  # noqa: E402
from plynth_unreal import parameters, room_lights  # noqa: E402
from plynth_unreal.steps import far_proxy  # noqa: E402

IDS = ["r1", "r2", "r3"]


# Returns a planned light in a room.
def lamp(name, room):
    return bp.spec(name, "light", "props", light="point", lumens=800.0, color=[1.0, 1.0, 1.0], radius=400.0,
                   shadows=True, tags=["Plynth.Light", "Room:" + room])


# Returns the planned components of a building: its glass, a wall, the far version and lights in two of three rooms.
def building():
    return [bp.spec("Shell_Glass", "mesh", "shell", mesh="/Game/Plynth/House/Meshes/SM_House_Glass", tags=[]),
            bp.spec("Shell_f1_Walls", "mesh", "shell", mesh="/Game/Plynth/House/Meshes/SM_House_f1_Walls", tags=[]),
            bp.spec("FarVersion", "instanced", "shell", mesh="/Game/Plynth/House/Meshes/SM_House_Far",
                    instances=[bp.transform()], far=True, tags=["Plynth.Far"]),
            lamp("Light_a", "r1"), lamp("Light_b", "r3"), lamp("Light_c", "Outside")]


class WordTests(unittest.TestCase):
    # Room n is bit (n - 1) % 24 of word (n - 1) // 24, and the words stay exact whole numbers.
    def test_words(self):
        self.assertEqual(room_lights.words([]), [0.0, 0.0, 0.0, 0.0])
        self.assertEqual(room_lights.words([1, 3, 3]), [5.0, 0.0, 0.0, 0.0])
        self.assertEqual(room_lights.words([24, 25, 96, 97]), [float(2 ** 23), 1.0, 0.0, float(2 ** 23)])
        values = room_lights.words([2, 30, 75])
        for index in range(1, 97):
            self.assertEqual(room_lights.is_on(values, index), index in (2, 30, 75))

    # A light's room is the room its Room: tag names, 0 for a room the building does not list.
    def test_room_of(self):
        self.assertEqual(room_lights.room_of(lamp("L", "r2"), IDS), 2)
        self.assertEqual(room_lights.room_of(lamp("L", "Outside"), IDS), 0)
        self.assertEqual(room_lights.lit_rooms(building(), IDS), [1, 3])


class ApplyTests(unittest.TestCase):
    # The glass and the far version get the room switch in their custom data and a tag, other parts nothing; rooms
    # with lights start lit and the room without lights dark.
    def test_apply(self):
        out, data = room_lights.apply(building(), IDS)
        by_name = dict((item["name"], item["values"]) for item in out)
        glass = by_name["Shell_Glass"]
        self.assertIn(room_lights.GLASS_TAG, glass["tags"])
        known = parameters.ROOM_KNOWN_INDEX
        self.assertEqual(glass["custom_data"][:parameters.CUSTOM_DATA_FLOATS], list(parameters.CUSTOM_DATA_DEFAULT))
        self.assertEqual(set(glass["custom_data"][parameters.CUSTOM_DATA_FLOATS:known]), {0.0})
        self.assertEqual(glass["custom_data"][known:], [1.0, 5.0, 0.0, 0.0, 0.0, 2.0])
        self.assertEqual(by_name["FarVersion"]["custom_data"][known:], [1.0, 5.0, 0.0, 0.0, 0.0, 2.0])
        self.assertIn(room_lights.GLASS_TAG, by_name["FarVersion"]["tags"])
        self.assertNotIn("instance_data", by_name["FarVersion"])
        self.assertNotIn("custom_data", by_name["Shell_f1_Walls"])
        self.assertEqual(data["RoomIds"], IDS)
        self.assertEqual(data["RoomTags"], ["Room:r1", "Room:r2", "Room:r3"])
        self.assertEqual(data["RoomWords"], [0, 0, 0])
        self.assertEqual(data["RoomBits"], [1.0, 2.0, 4.0])
        self.assertEqual(data["RoomForced"], [False, False, False])

    # The glass keeps the Blueprint's variation before the room switch.
    def test_variation_kept(self):
        variation = [0.9, 0.8, 0.7, 0.2, 0.1, 0.5]
        out, _ = room_lights.apply(building(), IDS, variation)
        glass = [item for item in out if item["name"] == "Shell_Glass"][0]["values"]
        self.assertEqual(glass["custom_data"][:6], variation)
        self.assertEqual(len(glass["custom_data"]), parameters.ROOM_LAMPS_INDEX + 1)

    # A glass mesh without the marks of its panes gets no room switch, so the material does not read its texture
    # coordinates as a room or a lit value.
    def test_unmarked_glass_gets_no_switch(self):
        out, _ = room_lights.apply(building(), IDS, marked=lambda path: False)
        by_name = dict((item["name"], item["values"]) for item in out)
        self.assertNotIn("custom_data", by_name["Shell_Glass"])
        self.assertNotIn(room_lights.GLASS_TAG, by_name["Shell_Glass"]["tags"])
        self.assertIn("custom_data", by_name["FarVersion"])

    # A building without rooms still tells the material that its glass has the marks, with no room lit.
    def test_marked_glass_without_rooms(self):
        out = room_lights.know_panes(building(), None, lambda path: path.endswith("SM_House_Glass"))
        by_name = dict((item["name"], item["values"]) for item in out)
        known = parameters.ROOM_KNOWN_INDEX
        self.assertEqual(by_name["Shell_Glass"]["custom_data"][known:], [1.0, 0.0, 0.0, 0.0, 0.0, 0.0])
        self.assertEqual([name for name, values in by_name.items() if "custom_data" in values], ["Shell_Glass"])

    # Without rooms nothing changes, and the windows keep the lit share.
    def test_no_rooms(self):
        specs = building()
        out, data = room_lights.apply(specs, [])
        self.assertIs(out, specs)
        self.assertIsNone(data)


class MaterialTests(unittest.TestCase):
    # The glass twin reads a window's room bit, only with the switch set; the far version lights every window of a
    # room and dims them all by the share of the rooms with lights that are lit.
    def test_room_bit_near_and_far(self):
        near = master_graph.NIGHT_CODE
        self.assertIn("if (Known > 0.5 && RoomOf >= 0.5)", near)
        self.assertIn("fmod(floor(word / exp2((float)(r % 24))), 2.0) >= 1.0", near)
        far = far_proxy.GLOW_CODE % "1.0, 1.0, 1.0"
        self.assertIn("if (Known > 0.5 && Lamps > 0.5 && Mask.b * 255.0 >= 0.5)", far)
        self.assertIn("dim = saturate((float)on / Lamps);", far)
        self.assertEqual(parameters.ROOM_LAMPS_INDEX, 28)
        self.assertEqual(parameters.ROOM_UV, 2)
        # The four room words reach the night code as one vector of four, not the parameter's colour of three.
        import inspect
        self.assertIn('("Bits", custom_primitive(g, "PlynthRoomBits"), "RGBA")', inspect.getsource(master_graph))
        self.assertEqual(far_proxy.ROOM_DATA, (("Known", 23), ("B0", 24), ("B1", 25), ("B2", 26), ("B3", 27),
                                               ("Lamps", 28)))


if __name__ == "__main__":
    unittest.main()
