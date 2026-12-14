import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402
import fake_engine  # noqa: E402

unreal = fake_unreal.install()
# The stand-in makes a new class on every lookup, so the sun's class is fixed once for isinstance to work.
if "DirectionalLight" not in vars(unreal):
    unreal.DirectionalLight = type("DirectionalLight", (fake_unreal.Plain,), {})

from plynth_unreal import game_classes as gc  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal import jobfile, light_scale  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402


class Ctx:
    # Holds the result a send writes its notes to and the job, which may set a fixed light scale.
    def __init__(self, **job):
        self.result = Result("job")
        self.job = job


class Light:
    # Stands in for a directional light component with an intensity and the sky sun switch.
    def __init__(self, lux, sky):
        self.values = {"intensity": lux, "atmosphere_sun_light": sky}

    # Returns a remembered property.
    def get_editor_property(self, name):
        return self.values[name]


# Makes a directional light actor of the stand-in engine with so many lux.
def sun_actor(lux, sky=True):
    actor = unreal.DirectionalLight()
    actor.set_editor_property("directional_light_component", Light(lux, sky))
    return actor


# Returns a stand-in actor subsystem that lists the given actors.
def level_with(*actors):
    tools = mock.Mock()
    tools.get_all_level_actors.return_value = list(actors)
    return tools


# Returns a point light spec of so many lumens.
def lamp(lumens):
    return bp.spec("Lamp", "light", "props", light="point", lumens=lumens, color=[1.0, 0.9, 0.8], radius=600.0,
                   shadows=True)


class ScaleTests(unittest.TestCase):
    # A 10 lux template sun gives lights half a percent of their lumens; a physical sun keeps real lumens.
    def test_scale_follows_the_sun(self):
        self.assertAlmostEqual(light_scale.scale_for(10.0), 0.005)
        self.assertAlmostEqual(light_scale.scale_for(12.0), 0.006)
        self.assertEqual(light_scale.scale_for(2000.0), 1.0)
        self.assertEqual(light_scale.scale_for(100000.0), 1.0)

    # A night level (directional light dimmer than 3 lux) is scaled to its moon, so a lit room of 100 lux gets forty
    # times the moon's light: 16 percent with a 0.4 lux moon; a moon of 0 counts as 0.4 lux. A level with no
    # directional light is scaled like a template day.
    def test_night_scales_to_the_moon(self):
        self.assertAlmostEqual(light_scale.scale_for(0.4), 0.16)
        self.assertAlmostEqual(light_scale.scale_for(0.1), 0.04)
        self.assertAlmostEqual(light_scale.scale_for(0.0), 0.16)
        self.assertAlmostEqual(light_scale.scale_for(None), 0.005)

    # Plynth's warm white is sent as a warm lamp; another colour, and the alpha of a light class colour, are kept.
    def test_warm_white_becomes_a_warm_lamp(self):
        self.assertEqual(light_scale.lamp_colour([1.0, 0.9, 0.8]), [1.0, 0.47, 0.16])
        self.assertEqual(light_scale.lamp_colour([1.0, 0.9, 0.8, 1.0]), [1.0, 0.47, 0.16, 1.0])
        self.assertEqual(light_scale.lamp_colour([0.2, 0.4, 1.0]), [0.2, 0.4, 1.0])

    # The sun is the brightest directional light that lights the sky; a light that does not wins only when no
    # light does.
    def test_level_sun_prefers_the_sky_sun(self):
        level = level_with(sun_actor(500.0, sky=False), sun_actor(12.0), object())
        with mock.patch.object(light_scale.ue, "actors", return_value=level):
            self.assertEqual(light_scale.level_sun_lux(), 12.0)
        level = level_with(sun_actor(0.4, sky=False))
        with mock.patch.object(light_scale.ue, "actors", return_value=level):
            self.assertEqual(light_scale.level_sun_lux(), 0.4)
        with mock.patch.object(light_scale.ue, "actors", return_value=level_with()):
            self.assertIsNone(light_scale.level_sun_lux())

    # Plynth's lights and the user's light class are scaled, other parts are not, and the result says by how much.
    def test_apply_scales_every_light(self):
        user = gc.user_light_spec(lamp(800.0), "/Game/MyLight.MyLight_C")
        door = bp.spec("Door", "child", "openings", actor_class="/Game/Door", data={"OpenAngle": 90.0})
        specs = [lamp(800.0), user, door, bp.spec("Wall", "mesh", "shell", mesh="/Game/SM_Wall")]
        ctx = Ctx()
        with mock.patch.object(light_scale.ue, "actors", return_value=level_with(sun_actor(12.0))):
            self.assertAlmostEqual(light_scale.apply(ctx, specs), 0.006)
        self.assertAlmostEqual(specs[0]["values"]["lumens"], 4.8)
        self.assertAlmostEqual(specs[1]["values"]["data"]["Intensity"], 4.8)
        self.assertEqual(specs[0]["values"]["color"], [1.0, 0.47, 0.16])
        self.assertEqual(specs[1]["values"]["data"]["LightColor"], [1.0, 0.47, 0.16, 1.0])
        self.assertEqual(specs[2]["values"]["data"], {"OpenAngle": 90.0})
        self.assertEqual(ctx.light_scale, 0.006)
        self.assertTrue(any("0.6% of their real lumens" in note and "12 lux" in note for note in ctx.result.notes))

    # At night the result names the moon the lights were scaled to.
    def test_night_note_names_the_moon(self):
        specs = [lamp(800.0)]
        ctx = Ctx()
        with mock.patch.object(light_scale.ue, "actors", return_value=level_with(sun_actor(0.4, sky=False))):
            self.assertAlmostEqual(light_scale.apply(ctx, specs), 0.16)
        self.assertAlmostEqual(specs[0]["values"]["lumens"], 128.0)
        self.assertTrue(any("a moon of 0.4 lux" in note for note in ctx.result.notes))

    # With a physically scaled sun the lumens stay real and no note is written.
    def test_physical_sun_keeps_real_lumens(self):
        specs = [lamp(800.0)]
        ctx = Ctx()
        with mock.patch.object(light_scale.ue, "actors", return_value=level_with(sun_actor(100000.0))):
            light_scale.apply(ctx, specs)
        self.assertEqual(specs[0]["values"]["lumens"], 800.0)
        self.assertEqual(ctx.result.notes, [])

    # A level the engine cannot list counts as having no sun.
    def test_unreadable_level_counts_as_no_sun(self):
        broken = mock.Mock()
        broken.get_all_level_actors.side_effect = RuntimeError("no world")
        with mock.patch.object(light_scale.ue, "actors", return_value=broken):
            self.assertIsNone(light_scale.level_sun_lux())


class FixedScaleTests(unittest.TestCase):
    # A fixed scale from the link multiplies every light's lumens by it and never reads the level's sun.
    def test_fixed_scale_replaces_the_sun_rule(self):
        user = gc.user_light_spec(lamp(800.0), "/Game/MyLight.MyLight_C")
        specs = [lamp(800.0), user]
        ctx = Ctx(light_scale=0.01)
        level = mock.Mock(side_effect=AssertionError("the level's sun is read"))
        with mock.patch.object(light_scale.ue, "actors", level):
            self.assertAlmostEqual(light_scale.apply(ctx, specs), 0.01)
        self.assertAlmostEqual(specs[0]["values"]["lumens"], 8.0)
        self.assertAlmostEqual(specs[1]["values"]["data"]["Intensity"], 8.0)
        self.assertEqual(specs[0]["values"]["color"], [1.0, 0.47, 0.16])
        self.assertEqual(ctx.light_scale, 0.01)
        self.assertTrue(any("1% of their real lumens" in note and "light scale 0.01" in note
                            for note in ctx.result.notes))

    # A fixed scale holds at night too: the moon rule belongs to auto only.
    def test_fixed_scale_ignores_night(self):
        specs = [lamp(800.0)]
        with mock.patch.object(light_scale.ue, "actors", return_value=level_with(sun_actor(0.4, sky=False))):
            self.assertAlmostEqual(light_scale.apply(Ctx(light_scale=0.5), specs), 0.5)
        self.assertAlmostEqual(specs[0]["values"]["lumens"], 400.0)

    # Without the job key the lights follow the sun as before.
    # Issue 290: the glow of lamp bulbs takes the scale the lights get, worked out once for the send.
    def test_glow_scale_is_the_light_scale(self):
        ctx = Ctx(light_scale=0.25)
        self.assertEqual(light_scale.glow_scale(ctx), 0.25)
        ctx.job["light_scale"] = 0.5
        self.assertEqual(light_scale.glow_scale(ctx), 0.25)
        with mock.patch.object(light_scale, "level_sun_lux", return_value=None):
            self.assertEqual(light_scale.glow_scale(Ctx()), light_scale.scale_for(None))

    def test_auto_keeps_the_sun_rule(self):
        specs = [lamp(800.0)]
        with mock.patch.object(light_scale.ue, "actors", return_value=level_with(sun_actor(12.0))):
            self.assertAlmostEqual(light_scale.apply(Ctx(), specs), 0.006)
        self.assertAlmostEqual(specs[0]["values"]["lumens"], 4.8)
        self.assertIsNone(light_scale.fixed_scale(Ctx()))

    # The job key is optional and a number above 0 and up to 100.
    def test_job_key(self):
        self.assertIn("light_scale", jobfile.OPTIONAL_KEYS)
        for value, ok in ((0.005, True), (1, True), (100, True), (0, False), (-1.0, False), (101, False),
                          ("auto", False), (True, False)):
            with fake_engine.temp_folder() as folder:
                try:
                    jobfile.validate(fake_engine.job(folder, light_scale=value))
                    self.assertTrue(ok, value)
                except LinkError as error:
                    self.assertFalse(ok, value)
                    self.assertIn("light_scale", error.message)


if __name__ == "__main__":
    unittest.main()
