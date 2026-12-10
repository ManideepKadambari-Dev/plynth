import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

fake_unreal.install()

import fake_engine_pieces  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import spot_lights, strip_lights  # noqa: E402


# Returns a job of the building Square with the gameplay data file listed when asked.
def make_job(source, gameplay=True):
    return {"format": "plynth-unreal-job", "version": 3, "job_id": "link-0a0b0c0d", "plynth_version": "0.4.3",
            "building": "Square", "project_folder": "C:/Projects/Square", "content_path": "/Game/Plynth/Square",
            "source_folder": source, "pack_materials": False, "grouped": False, "send": "all", "library": None, "parts": None,
            "meshes": [{"group": "building", "file": "Square.fbx", "actor": "Square",
                        "assets": [{"asset": "SM_Square", "translucent": False}]}],
            "instances": None, "kit": None, "materials_file": None,
            "data_files": ["Square_gameplay.json"] if gameplay else [],
            "level": {"place_actors": True, "tag": "Plynth:Square"}, "checks": None,
            "result_file": source + "/result.json"}


# Returns a downlight of the gameplay data file, shining straight down.
def spot(spot_id, position, power=8.0, angle=60.0, facing=None):
    return {"id": spot_id, "floor": "f1", "room": "r1", "kind": "spot", "position": position,
            "facing": facing or [0.0, 0.0, -1.0], "angle": angle, "power": power, "colour": [1.0, 0.9, 0.8]}


# Returns a light strip piece of the gameplay data file.
def strip(strip_id):
    return {"id": strip_id, "floor": "f1", "room": None, "kind": "strip", "position": [1.5, 0.0, 2.8],
            "start": [0.0, 0.0, 2.8], "end": [3.0, 0.0, 2.8], "facing": [0.0, 0.0, 1.0], "width": 0.02, "power": 20.0}


# Returns a gameplay data file with a ceiling light and the lights given.
def gameplay(lights):
    ceiling = {"id": "l1", "floor": "f1", "room": None, "kind": "ceiling", "position": [1.0, 1.0, 2.5]}
    return {"format": "plynth-gameplay", "version": 1, "project": "Square", "units": "metres", "up": "Z",
            "floors": [], "rooms": [], "doors": [], "lights": [ceiling] + lights}


class SpotLightTests(unittest.TestCase):
    # Makes a source folder for the gameplay file.
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.source = self.folder.name.replace("\\", "/")
        engine = fake_engine_pieces.installed()
        engine.__enter__()
        self.addCleanup(engine.__exit__, None, None, None)

    # Writes the gameplay file with the lights.
    def write(self, lights):
        with open(self.source + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            json.dump(gameplay(lights), handle)

    # Plans the spot lights of the gameplay file for a job, as the Blueprint's plan does, and returns them.
    def plan(self, **kwargs):
        ctx = Context(make_job(self.source, **kwargs), Result("link-0a0b0c0d"))
        name = strip_lights.gameplay_name(ctx)
        return spot_lights.plan(ctx, spot_lights.read_spots(ctx.source(name))) if name is not None else []

    # Each downlight gets a spot light at its place in the building's frame, turned to shine down, with its cone,
    # brightness in lumens and reach.
    def test_plans_one_light_per_spot(self):
        self.write([spot("cf1", [0.8, -0.8, 2.97]), spot("cf1", [2.0, -0.8, 2.97], power=6.0)])
        planned = self.plan()
        self.assertEqual([light["label"] for light in planned], ["Square_Spot_cf1_00", "Square_Spot_cf1_01"])
        first = planned[0]
        self.assertAlmostEqual(first["location"][0], 80.0)
        self.assertAlmostEqual(first["location"][1], 80.0)
        self.assertAlmostEqual(first["location"][2], 297.0)
        self.assertAlmostEqual(first["rotation"][0], -90.0, places=4)
        self.assertAlmostEqual(first["outer"], 30.0)
        self.assertAlmostEqual(first["inner"], 30.0 * (1.0 - spot_lights.SPOT_BLEND))
        self.assertAlmostEqual(first["lumens"], 8.0 * strip_lights.LUMENS_PER_WATT)
        self.assertGreaterEqual(first["radius"], spot_lights.MIN_RADIUS_CM)

    # The light budget's shadow and range (metres) in the file are used; a light without them keeps shadows and its own reach.
    def test_budget_values_set_shadows_and_range(self):
        budgeted = spot("cf1", [0.8, -0.8, 2.97])
        budgeted.update({"shadow": False, "range": 6.5})
        plain = spot("cf2", [2.0, -0.8, 2.97])
        self.write([budgeted, plain])
        lights = dict((light["label"], light) for light in self.plan())
        first = lights["Square_Spot_cf1_00"]
        self.assertFalse(first["shadow"])
        self.assertAlmostEqual(first["radius"], 650.0)
        second = lights["Square_Spot_cf2_00"]
        self.assertTrue(second["shadow"])
        self.assertGreaterEqual(second["radius"], spot_lights.MIN_RADIUS_CM)

    # A strip piece takes the same two values.
    def test_budget_values_for_a_strip_piece(self):
        piece = strip("ls1")
        piece.update({"shadow": False, "range": 4.0})
        self.write([piece])
        ctx = Context(make_job(self.source), Result("link-0a0b0c0d"))
        planned = strip_lights.plan(ctx, strip_lights.read_strips(ctx.source(strip_lights.gameplay_name(ctx))))
        light = dict((light["label"], light) for light in planned)["Square_Light_ls1_00"]
        self.assertFalse(light["shadow"])
        self.assertAlmostEqual(light["radius"], 400.0)

    # Broken budget values fall back to shadows on and the engine's own range.
    def test_broken_budget_values_are_ignored(self):
        self.assertEqual(strip_lights.budget_values({"shadow": "no", "range": -1}), (True, None))
        self.assertEqual(strip_lights.budget_values({"range": True}), (True, None))
        self.assertEqual(strip_lights.budget_values({}), (True, None))

    # A spot shining sideways along plan Y gets its X axis turned toward Unreal's mirrored Y, and a cone wider
    # than Unreal allows is held at its limit.
    def test_turns_to_face(self):
        light = spot_lights.spot_light(spot("cf2", [0.0, 0.0, 1.0], angle=170.0, facing=[0.0, 1.0, 0.0]), "L")
        self.assertAlmostEqual(light["rotation"][1], -90.0, places=4)
        self.assertAlmostEqual(light["rotation"][0], 0.0, places=4)
        self.assertEqual(light["outer"], spot_lights.MAX_HALF_ANGLE)

    # Without the gameplay data file there are no spot lights.
    def test_gameplay_off(self):
        self.write([spot("cf1", [0.8, -0.8, 2.97])])
        self.assertEqual(self.plan(gameplay=False), [])

    # A file with no spot lights gives no spot lights.
    def test_no_spots(self):
        self.write([strip("ls1")])
        self.assertEqual(self.plan(), [])

    # A spot with broken values is left out and an unreadable file stops the send.
    def test_bad_data(self):
        no_angle = spot("cf1", [0.8, -0.8, 2.97])
        no_angle["angle"] = 0.0
        no_facing = spot("cf2", [0.8, -0.8, 2.97], facing=[0.0, 0.0, 0.0])
        self.write([no_angle, no_facing])
        self.assertEqual(self.plan(), [])
        with open(self.source + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            handle.write("{")
        with self.assertRaises(LinkError):
            self.plan()


    # A point light of a lamp asset is planned as a point light, labelled Point, with its brightness and colour and no cone.
    def test_point_light_of_a_lamp_asset(self):
        point = {"id": "i1", "floor": "f1", "room": "r1", "kind": "point", "position": [1.0, -1.0, 0.4], "power": 10.0,
                 "colour": [1.0, 0.9, 0.8]}
        self.write([point])
        planned = self.plan()
        self.assertEqual([light["label"] for light in planned], ["Square_Point_i1_00"])
        light = planned[0]
        self.assertEqual(light["kind"], "point")
        self.assertAlmostEqual(light["location"][2], 40.0)

    # A rect light of a lamp asset is planned as a rect light, labelled Rect, sized in centimetres and turned to its facing.
    def test_rect_light_of_a_lamp_asset(self):
        rect = {"id": "i2", "floor": "f1", "room": "r1", "kind": "rect", "position": [1.0, -1.0, 2.0],
                "facing": [0.0, 0.0, -1.0], "width": 0.6, "height": 0.3, "power": 20.0, "colour": [1.0, 1.0, 1.0]}
        self.write([rect])
        planned = self.plan()
        self.assertEqual([light["label"] for light in planned], ["Square_Rect_i2_00"])
        light = planned[0]
        self.assertEqual(light["kind"], "rect")
        self.assertAlmostEqual(light["length"], 60.0)
        self.assertAlmostEqual(light["width"], 30.0)
        self.assertAlmostEqual(light["rotation"][0], -90.0, places=4)

    # A point light without a power, and a rect light without a size, are left out with a warning.
    def test_broken_lamp_lights_are_left_out(self):
        self.write([{"id": "i3", "floor": "f1", "room": None, "kind": "point", "position": [0.0, 0.0, 1.0],
                     "colour": [1.0, 1.0, 1.0]},
                    {"id": "i4", "floor": "f1", "room": None, "kind": "rect", "position": [0.0, 0.0, 1.0],
                     "facing": [0.0, 0.0, -1.0], "power": 5.0, "colour": [1.0, 1.0, 1.0]}])
        self.assertEqual(self.plan(), [])


if __name__ == "__main__":
    unittest.main()
