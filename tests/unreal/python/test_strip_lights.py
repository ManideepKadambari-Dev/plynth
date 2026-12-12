import json
import math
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
from plynth_unreal.checks import strip_lights as strip_check  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import strip_lights  # noqa: E402


# Returns a job of the building Square with the gameplay data file listed when asked.
def make_job(source, gameplay=True):
    return {"format": "plynth-unreal-job", "version": 3, "job_id": "link-0a0b0c0d", "plynth_version": "0.4.2",
            "building": "Square", "project_folder": "C:/Projects/Square", "content_path": "/Game/Plynth/Square",
            "source_folder": source, "pack_materials": False, "grouped": False, "send": "all", "library": None, "parts": None,
            "meshes": [{"group": "building", "file": "Square.fbx", "actor": "Square",
                        "assets": [{"asset": "SM_Square", "translucent": False}]}],
            "instances": None, "kit": None, "materials_file": None,
            "data_files": ["Square_gameplay.json"] if gameplay else [],
            "level": {"place_actors": True, "tag": "Plynth:Square"}, "checks": None,
            "result_file": source + "/result.json"}


# Returns a strip piece of the gameplay data file.
def strip(strip_id, start, end, facing, power=20.0):
    return {"id": strip_id, "floor": "f1", "room": None, "kind": "strip",
            "position": [(start[i] + end[i]) / 2.0 for i in range(3)], "start": start, "end": end,
            "facing": facing, "width": 0.02, "power": power}


# Returns a gameplay data file with a ceiling light and the strip pieces given.
def gameplay(pieces):
    ceiling = {"id": "l1", "floor": "f1", "room": None, "kind": "ceiling", "position": [1.0, 1.0, 2.5]}
    return {"format": "plynth-gameplay", "version": 1, "project": "Square", "units": "metres", "up": "Z",
            "floors": [], "rooms": [], "doors": [], "lights": [ceiling] + pieces}


class StripLightTests(unittest.TestCase):
    # Makes a source folder for the gameplay file.
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.source = self.folder.name.replace("\\", "/")
        engine = fake_engine_pieces.installed()
        engine.__enter__()
        self.addCleanup(engine.__exit__, None, None, None)

    # Writes the gameplay file with the strip pieces.
    def write(self, pieces):
        with open(self.source + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            json.dump(gameplay(pieces), handle)

    # Plans the strip lights for a job as the Blueprint's plan does and returns the context holding them.
    def plan(self, **kwargs):
        ctx = Context(make_job(self.source, **kwargs), Result("link-0a0b0c0d"))
        name = strip_lights.gameplay_name(ctx)
        ctx.strip_lights = strip_lights.plan(ctx, strip_lights.read_strips(ctx.source(name))) if name is not None else []
        return ctx

    # A cove strip shining up gets a rect light in its middle in the building's frame, as long as the piece, turned to
    # face up, with its brightness in lumens.
    def test_plans_one_light_per_piece(self):
        self.write([strip("ls1", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [0.0, 0.0, 1.0]),
                    strip("ls1", [3.0, 0.0, 2.8], [3.0, 2.0, 2.8], [0.0, 0.0, 1.0], 10.0)])
        planned = self.plan().strip_lights
        self.assertEqual([light["label"] for light in planned], ["Square_Light_ls1_00", "Square_Light_ls1_01"])
        first = planned[0]
        self.assertEqual(first["location"], [150.0, 0.0, 280.0])
        self.assertAlmostEqual(first["rotation"][0], 90.0, places=4)
        self.assertAlmostEqual(first["length"], 300.0)
        self.assertAlmostEqual(first["width"], 2.0)
        self.assertAlmostEqual(first["lumens"], 20.0 * strip_lights.LUMENS_PER_WATT)

    # A strip shining sideways along plan Y gets its X axis turned toward Unreal's mirrored Y.
    def test_turns_to_face(self):
        piece = dict(strip("ls2", [0.0, 0.0, 1.0], [2.0, 0.0, 1.0], [0.0, 1.0, 0.0]), colour=[1.0, 1.0, 1.0])
        light = strip_lights.piece_light(piece, "L")
        self.assertAlmostEqual(light["rotation"][1], -90.0, places=4)
        self.assertAlmostEqual(light["rotation"][0], 0.0, places=4)
        self.assertAlmostEqual(light["length"], 200.0)

    # Without the gameplay data file there are no strip lights and the check passes.
    def test_gameplay_off(self):
        self.write([strip("ls1", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [0.0, 0.0, 1.0])])
        ctx = self.plan(gameplay=False)
        self.assertEqual(ctx.strip_lights, [])
        self.assertEqual(strip_check.run(ctx)[0], "pass")

    # A piece with broken values is left out and an unreadable file stops the send.
    def test_bad_data(self):
        broken = strip("ls1", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [0.0, 0.0, 1.0])
        broken["width"] = 0.0
        facing_along = strip("ls2", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [1.0, 0.0, 0.0])
        self.write([broken, facing_along])
        self.assertEqual(self.plan().strip_lights, [])
        with open(self.source + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            handle.write("{")
        with self.assertRaises(LinkError):
            self.plan()

    # The reach grows with the brightness and stays within its limits.
    def test_reach(self):
        self.assertEqual(strip_lights.reach_cm(0.0), strip_lights.MIN_RADIUS_CM)
        self.assertEqual(strip_lights.reach_cm(1e9), strip_lights.MAX_RADIUS_CM)
        lumens = 1000.0
        self.assertAlmostEqual(strip_lights.reach_cm(lumens), math.sqrt(lumens / math.pi / strip_lights.REACH_LUX) * 100.0)

    # The gameplay file's Blender watts turn back into core's lumens: 60 W is an 800 lm ceiling light, and a 9 m cove
    # at core's 300 lm a metre stays far below the old 9100 lm.
    def test_lumens_match_core(self):
        self.assertAlmostEqual(60.0 * strip_lights.LUMENS_PER_WATT, 800.0)
        cove = strip("ls1", [0.0, 0.0, 2.9], [9.0, 0.0, 2.9], [0.0, 0.0, 1.0], power=9.0 * 300.0 * 60.0 / 800.0)
        light = strip_lights.piece_light(dict(cove, colour=[1.0, 0.9, 0.8], shadow=True, reach=None), "L")
        self.assertAlmostEqual(light["lumens"], 2700.0)
        self.assertTrue(light["shadow"])


if __name__ == "__main__":
    unittest.main()
