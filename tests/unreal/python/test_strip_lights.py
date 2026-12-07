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
def make_job(source, gameplay=True, place_actors=True):
    return {"format": "plynth-unreal-job", "version": 3, "job_id": "link-0a0b0c0d", "plynth_version": "0.4.2",
            "building": "Square", "project_folder": "C:/Projects/Square", "content_path": "/Game/Plynth/Square",
            "source_folder": source, "pack_materials": False, "grouped": False, "send": "all", "library": None, "parts": None,
            "meshes": [{"group": "building", "file": "Square.fbx", "actor": "Square",
                        "assets": [{"asset": "SM_Square", "translucent": False}]}],
            "instances": None, "kit": None, "materials_file": None,
            "data_files": ["Square_gameplay.json"] if gameplay else [],
            "level": {"place_actors": place_actors, "tag": "Plynth:Square"}, "checks": None,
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


class RectLight:
    # The class of the engine's rect light actor.
    pass


class Rotators:
    # Turns one rotation after another by adding the angles, which is right for the turns these tests use.
    @staticmethod
    def compose_rotators(first, second):
        return fake_engine_pieces.Rotator(first.roll + second.roll, first.pitch + second.pitch,
                                          first.yaw + second.yaw)


class StripLightTests(unittest.TestCase):
    # Opens a fake editor with the building's actor and a source folder for the gameplay file.
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.source = self.folder.name.replace("\\", "/")
        engine = fake_engine_pieces.installed()
        self.world = engine.__enter__()
        self.addCleanup(engine.__exit__, None, None, None)
        module = sys.modules["unreal"]
        module.RectLight = RectLight
        module.RectLightComponent = type("RectLightComponent", (), {})
        module.MathLibrary = Rotators
        module.LightUnits = fake_unreal.EnumStandIn("LightUnits")
        module.LinearColor = fake_unreal.LinearColor
        fake_engine_pieces.Actor.set_actor_location_and_rotation = (
            lambda actor, location, rotation, sweep, teleport: actor.__dict__.update(location=location,
                                                                                    rotation=rotation))
        self.addCleanup(delattr, fake_engine_pieces.Actor, "set_actor_location_and_rotation")
        fake_engine_pieces.Actor.get_attach_parent_actor = lambda actor: actor.parent
        self.addCleanup(delattr, fake_engine_pieces.Actor, "get_attach_parent_actor")
        subsystem = fake_engine_pieces.ActorSubsystem(self.world)
        self.building = subsystem.spawn_actor_from_class(object, fake_engine_pieces.Vector(500.0, 0.0, 0.0),
                                                         fake_engine_pieces.Rotator())
        self.building.set_actor_label("Square")
        self.building.set_editor_property("tags", ["Plynth:Square"])

    # Writes the gameplay file with the strip pieces.
    def write(self, pieces):
        with open(self.source + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            json.dump(gameplay(pieces), handle)

    # Runs the step for a job and returns the context.
    def send(self, **kwargs):
        ctx = Context(make_job(self.source, **kwargs), Result("link-0a0b0c0d"))
        strip_lights.run(ctx)
        return ctx

    # Returns the strip lights in the level by label.
    def lights(self):
        return dict((a.get_actor_label(), a) for a in self.world.actors if "Plynth:Square:Lights" in a.tags)

    # A cove strip shining up gets a rect light in its middle, as long as the piece, turned to face up, with its
    # brightness in lumens, its colour, shadows and the building's tag and folder.
    def test_spawns_one_light_per_piece(self):
        self.write([strip("ls1", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [0.0, 0.0, 1.0]),
                    strip("ls1", [3.0, 0.0, 2.8], [3.0, 2.0, 2.8], [0.0, 0.0, 1.0], 10.0)])
        ctx = self.send()
        lights = self.lights()
        self.assertEqual(sorted(lights), ["Square_Light_ls1_00", "Square_Light_ls1_01"])
        first = lights["Square_Light_ls1_00"]
        self.assertEqual(first.actor_class, RectLight)
        self.assertEqual(first.location.as_list(), [650.0, 0.0, 280.0])
        self.assertAlmostEqual(first.rotation.pitch, 90.0, places=4)
        self.assertIs(first.parent, self.building)
        self.assertEqual(first.folder, "Plynth/Square")
        component = first.get_editor_property("rect_light_component")
        self.assertAlmostEqual(component.get_editor_property("source_width"), 300.0)
        self.assertAlmostEqual(component.get_editor_property("source_height"), 2.0)
        self.assertAlmostEqual(component.get_editor_property("intensity"), 20.0 * strip_lights.LUMENS_PER_WATT)
        self.assertEqual(component.get_editor_property("intensity_units"), "LightUnits.LUMENS")
        self.assertTrue(component.get_editor_property("cast_shadows"))
        self.assertEqual(component.get_editor_property("mobility"), "ComponentMobility.MOVABLE")
        self.assertEqual(len(ctx.strip_lights), 2)
        self.assertEqual(strip_check.run(ctx)[0], "pass")

    # A strip shining sideways along plan Y gets its X axis turned toward Unreal's mirrored Y.
    def test_turns_to_face(self):
        piece = dict(strip("ls2", [0.0, 0.0, 1.0], [2.0, 0.0, 1.0], [0.0, 1.0, 0.0]), colour=[1.0, 1.0, 1.0])
        light = strip_lights.piece_light(piece, "L")
        self.assertAlmostEqual(light["rotation"][1], -90.0, places=4)
        self.assertAlmostEqual(light["rotation"][0], 0.0, places=4)
        self.assertAlmostEqual(light["length"], 200.0)

    # A second send keeps the lights, moves them with their strip and removes the light of a piece that is gone.
    def test_resend_updates_in_place(self):
        self.write([strip("ls1", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [0.0, 0.0, 1.0]),
                    strip("ls1", [3.0, 0.0, 2.8], [3.0, 2.0, 2.8], [0.0, 0.0, 1.0])])
        self.send()
        before = self.lights()["Square_Light_ls1_00"]
        self.write([strip("ls1", [0.0, 0.0, 2.5], [4.0, 0.0, 2.5], [0.0, 0.0, 1.0])])
        ctx = self.send()
        lights = self.lights()
        self.assertEqual(list(lights), ["Square_Light_ls1_00"])
        self.assertIs(lights["Square_Light_ls1_00"], before)
        self.assertEqual(before.location.as_list(), [700.0, 0.0, 250.0])
        actions = dict((entry["label"], entry["action"]) for entry in ctx.result.actors)
        self.assertEqual(actions, {"Square_Light_ls1_00": "kept", "Square_Light_ls1_01": "removed"})

    # With the gameplay data switched off the strip lights of an earlier send are removed.
    def test_gameplay_off_removes_lights(self):
        self.write([strip("ls1", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [0.0, 0.0, 1.0])])
        self.send()
        ctx = self.send(gameplay=False)
        self.assertEqual(self.lights(), {})
        self.assertEqual(strip_check.run(ctx)[0], "pass")

    # Without actors the step places nothing.
    def test_no_actors(self):
        self.write([strip("ls1", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [0.0, 0.0, 1.0])])
        self.send(place_actors=False)
        self.assertEqual(self.lights(), {})

    # A piece with broken values is left out and an unreadable file stops the send.
    def test_bad_data(self):
        broken = strip("ls1", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [0.0, 0.0, 1.0])
        broken["width"] = 0.0
        facing_along = strip("ls2", [0.0, 0.0, 2.8], [3.0, 0.0, 2.8], [1.0, 0.0, 0.0])
        self.write([broken, facing_along])
        self.assertEqual(self.send().strip_lights, [])
        with open(self.source + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            handle.write("{")
        with self.assertRaises(LinkError):
            self.send()

    # The reach grows with the brightness and stays within its limits.
    def test_reach(self):
        self.assertEqual(strip_lights.reach_cm(0.0), strip_lights.MIN_RADIUS_CM)
        self.assertEqual(strip_lights.reach_cm(1e9), strip_lights.MAX_RADIUS_CM)
        lumens = 1000.0
        self.assertAlmostEqual(strip_lights.reach_cm(lumens), math.sqrt(lumens / math.pi / strip_lights.REACH_LUX) * 100.0)


if __name__ == "__main__":
    unittest.main()
