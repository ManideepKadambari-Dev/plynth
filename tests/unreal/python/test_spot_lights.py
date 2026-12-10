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
from plynth_unreal.checks import spot_lights as spot_check  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402
from plynth_unreal.steps import spot_lights, strip_lights  # noqa: E402


# Returns a job of the building Square with the gameplay data file listed when asked.
def make_job(source, gameplay=True, place_actors=True):
    return {"format": "plynth-unreal-job", "version": 3, "job_id": "link-0a0b0c0d", "plynth_version": "0.4.3",
            "building": "Square", "project_folder": "C:/Projects/Square", "content_path": "/Game/Plynth/Square",
            "source_folder": source, "pack_materials": False, "grouped": False, "send": "all", "library": None, "parts": None,
            "meshes": [{"group": "building", "file": "Square.fbx", "actor": "Square",
                        "assets": [{"asset": "SM_Square", "translucent": False}]}],
            "instances": None, "kit": None, "materials_file": None,
            "data_files": ["Square_gameplay.json"] if gameplay else [],
            "level": {"place_actors": place_actors, "tag": "Plynth:Square"}, "checks": None,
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


class SpotLight:
    # The class of the engine's spot light actor.
    pass


class RectLight:
    # The class of the engine's rect light actor.
    pass


class PointLight:
    # The class of the engine's point light actor.
    pass


class Rotators:
    # Turns one rotation after another by adding the angles, which is right for the turns these tests use.
    @staticmethod
    def compose_rotators(first, second):
        return fake_engine_pieces.Rotator(first.roll + second.roll, first.pitch + second.pitch,
                                          first.yaw + second.yaw)


class SpotLightTests(unittest.TestCase):
    # Opens a fake editor with the building's actor and a source folder for the gameplay file.
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.source = self.folder.name.replace("\\", "/")
        engine = fake_engine_pieces.installed()
        self.world = engine.__enter__()
        self.addCleanup(engine.__exit__, None, None, None)
        module = sys.modules["unreal"]
        module.SpotLight = SpotLight
        module.SpotLightComponent = type("SpotLightComponent", (), {})
        module.RectLight = RectLight
        module.PointLight = PointLight
        module.PointLightComponent = type("PointLightComponent", (), {})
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

    # Writes the gameplay file with the lights.
    def write(self, lights):
        with open(self.source + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            json.dump(gameplay(lights), handle)

    # Runs the spot step, or both light steps, for a job and returns the context.
    def send(self, both=False, **kwargs):
        ctx = Context(make_job(self.source, **kwargs), Result("link-0a0b0c0d"))
        if both:
            strip_lights.run(ctx)
        spot_lights.run(ctx)
        return ctx

    # Returns the actors in the level with a tag, by label.
    def tagged(self, tag):
        return dict((a.get_actor_label(), a) for a in self.world.actors if tag in a.tags)

    # Returns the spot lights in the level by label.
    def spots(self):
        return self.tagged("Plynth:Square:Spots")

    # Each downlight gets a spot light at its place, turned to shine down, with its cone, brightness in lumens,
    # reach, colour, shadows and the building's tag and folder.
    def test_spawns_one_light_per_spot(self):
        self.write([spot("cf1", [0.8, -0.8, 2.97]), spot("cf1", [2.0, -0.8, 2.97], power=6.0)])
        ctx = self.send()
        lights = self.spots()
        self.assertEqual(sorted(lights), ["Square_Spot_cf1_00", "Square_Spot_cf1_01"])
        first = lights["Square_Spot_cf1_00"]
        self.assertEqual(first.actor_class, SpotLight)
        location = first.location.as_list()
        self.assertAlmostEqual(location[0], 580.0)
        self.assertAlmostEqual(location[1], 80.0)
        self.assertAlmostEqual(location[2], 297.0)
        self.assertAlmostEqual(first.rotation.pitch, -90.0, places=4)
        self.assertIs(first.parent, self.building)
        self.assertEqual(first.folder, "Plynth/Square")
        component = first.get_editor_property("spot_light_component")
        self.assertAlmostEqual(component.get_editor_property("outer_cone_angle"), 30.0)
        self.assertAlmostEqual(component.get_editor_property("inner_cone_angle"), 30.0 * (1.0 - spot_lights.SPOT_BLEND))
        self.assertAlmostEqual(component.get_editor_property("intensity"), 8.0 * strip_lights.LUMENS_PER_WATT)
        self.assertEqual(component.get_editor_property("intensity_units"), "LightUnits.LUMENS")
        self.assertGreaterEqual(component.get_editor_property("attenuation_radius"), spot_lights.MIN_RADIUS_CM)
        self.assertTrue(component.get_editor_property("cast_shadows"))
        self.assertEqual(component.get_editor_property("mobility"), "ComponentMobility.MOVABLE")
        self.assertEqual(len(ctx.spot_lights), 2)
        self.assertEqual(spot_check.run(ctx)[0], "pass")

    # The light budget's shadow and range (metres) in the file are used; a light without them keeps shadows and its own reach.
    def test_budget_values_set_shadows_and_range(self):
        budgeted = spot("cf1", [0.8, -0.8, 2.97])
        budgeted.update({"shadow": False, "range": 6.5})
        plain = spot("cf2", [2.0, -0.8, 2.97])
        self.write([budgeted, plain])
        self.send()
        lights = self.spots()
        first = lights["Square_Spot_cf1_00"].get_editor_property("spot_light_component")
        self.assertFalse(first.get_editor_property("cast_shadows"))
        self.assertAlmostEqual(first.get_editor_property("attenuation_radius"), 650.0)
        second = lights["Square_Spot_cf2_00"].get_editor_property("spot_light_component")
        self.assertTrue(second.get_editor_property("cast_shadows"))
        self.assertGreaterEqual(second.get_editor_property("attenuation_radius"), spot_lights.MIN_RADIUS_CM)

    # A strip piece takes the same two values.
    def test_budget_values_for_a_strip_piece(self):
        piece = strip("ls1")
        piece.update({"shadow": False, "range": 4.0})
        self.write([piece])
        self.send(both=True)
        light = self.tagged("Plynth:Square:Lights")["Square_Light_ls1_00"]
        component = light.get_editor_property("rect_light_component")
        self.assertFalse(component.get_editor_property("cast_shadows"))
        self.assertAlmostEqual(component.get_editor_property("attenuation_radius"), 400.0)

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

    # Strip lights and spot lights live side by side: neither step removes the other's lights.
    def test_strips_and_spots_keep_each_other(self):
        self.write([strip("ls1"), spot("cf1", [0.8, -0.8, 2.97])])
        self.send(both=True)
        self.send(both=True)
        self.assertEqual(list(self.spots()), ["Square_Spot_cf1_00"])
        self.assertEqual(list(self.tagged("Plynth:Square:Lights")), ["Square_Light_ls1_00"])

    # A second send keeps the lights, moves them and removes the light of a spot that is gone.
    def test_resend_updates_in_place(self):
        self.write([spot("cf1", [0.8, -0.8, 2.97]), spot("cf1", [2.0, -0.8, 2.97])])
        self.send()
        before = self.spots()["Square_Spot_cf1_00"]
        self.write([spot("cf1", [1.0, -1.0, 2.5])])
        ctx = self.send()
        lights = self.spots()
        self.assertEqual(list(lights), ["Square_Spot_cf1_00"])
        self.assertIs(lights["Square_Spot_cf1_00"], before)
        self.assertAlmostEqual(before.location.as_list()[2], 250.0)
        actions = dict((entry["label"], entry["action"]) for entry in ctx.result.actors)
        self.assertEqual(actions, {"Square_Spot_cf1_00": "kept", "Square_Spot_cf1_01": "removed"})

    # With the gameplay data switched off the spot lights of an earlier send are removed, and without actors
    # the step places nothing.
    def test_gameplay_off_and_no_actors(self):
        self.write([spot("cf1", [0.8, -0.8, 2.97])])
        self.send()
        ctx = self.send(gameplay=False)
        self.assertEqual(self.spots(), {})
        self.assertEqual(spot_check.run(ctx)[0], "pass")
        self.send(place_actors=False)
        self.assertEqual(self.spots(), {})

    # A file with no spot lights gives no spot lights and the check passes.
    def test_no_spots(self):
        self.write([strip("ls1")])
        ctx = self.send()
        self.assertEqual(ctx.spot_lights, [])
        self.assertEqual(self.spots(), {})
        self.assertEqual(spot_check.run(ctx)[0], "pass")

    # A spot with broken values is left out and an unreadable file stops the send.
    def test_bad_data(self):
        no_angle = spot("cf1", [0.8, -0.8, 2.97])
        no_angle["angle"] = 0.0
        no_facing = spot("cf2", [0.8, -0.8, 2.97], facing=[0.0, 0.0, 0.0])
        self.write([no_angle, no_facing])
        self.assertEqual(self.send().spot_lights, [])
        with open(self.source + "/Square_gameplay.json", "w", encoding="utf-8") as handle:
            handle.write("{")
        with self.assertRaises(LinkError):
            self.send()


    # A point light of a lamp asset gets a point light actor, labelled Point, with its brightness and colour and no cone.
    def test_point_light_of_a_lamp_asset(self):
        point = {"id": "i1", "floor": "f1", "room": "r1", "kind": "point", "position": [1.0, -1.0, 0.4], "power": 10.0,
                 "colour": [1.0, 0.9, 0.8]}
        self.write([point])
        self.send()
        lights = self.spots()
        self.assertEqual(sorted(lights), ["Square_Point_i1_00"])
        actor = lights["Square_Point_i1_00"]
        self.assertEqual(actor.actor_class, PointLight)
        self.assertAlmostEqual(actor.location.as_list()[2], 40.0)
        self.assertIs(actor.parent, self.building)

    # A rect light of a lamp asset gets a rect light actor, labelled Rect, sized in centimetres and turned to its facing.
    def test_rect_light_of_a_lamp_asset(self):
        rect = {"id": "i2", "floor": "f1", "room": "r1", "kind": "rect", "position": [1.0, -1.0, 2.0],
                "facing": [0.0, 0.0, -1.0], "width": 0.6, "height": 0.3, "power": 20.0, "colour": [1.0, 1.0, 1.0]}
        self.write([rect])
        self.send()
        lights = self.spots()
        self.assertEqual(sorted(lights), ["Square_Rect_i2_00"])
        actor = lights["Square_Rect_i2_00"]
        self.assertEqual(actor.actor_class, RectLight)
        self.assertAlmostEqual(actor.rotation.pitch, -90.0, places=4)

    # A point light without a power, and a rect light without a size, are left out with a warning.
    def test_broken_lamp_lights_are_left_out(self):
        self.write([{"id": "i3", "floor": "f1", "room": None, "kind": "point", "position": [0.0, 0.0, 1.0],
                     "colour": [1.0, 1.0, 1.0]},
                    {"id": "i4", "floor": "f1", "room": None, "kind": "rect", "position": [0.0, 0.0, 1.0],
                     "facing": [0.0, 0.0, -1.0], "power": 5.0, "colour": [1.0, 1.0, 1.0]}])
        self.send()
        self.assertEqual(self.spots(), {})

if __name__ == "__main__":
    unittest.main()
