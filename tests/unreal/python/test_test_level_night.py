import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal", "tests", "PlynthLinkTest", "Content",
                                "Python"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import plynth_test_level  # noqa: E402


class Component(fake_unreal.Plain):
    # Records the calls a light component gets.
    def __init__(self):
        super().__init__()
        self.calls = []

    # Remembers the intensity a directional light is set to.
    def set_intensity(self, value):
        self.calls.append(("intensity", value))

    # Remembers that the sky was captured, with the real time capture as it was then.
    def recapture_sky(self):
        self.calls.append(("recapture", self.values.get("real_time_capture")))


class Holder(fake_unreal.Plain):
    # Stands in for an actor that holds a component.
    def __init__(self, name, component):
        super().__init__()
        self.values[name] = component


class NightTests(unittest.TestCase):
    # The night turns the sky light's real time capture off and captures the dark sky once, after its intensity is
    # set, so glass does not mirror the golden hour sky, and sets NightAmount to 1 so night pictures show the night.
    def test_night_captures_the_dark_sky(self):
        moon, sky = Component(), Component()
        sky.values["real_time_capture"] = True
        settings = fake_unreal.Plain()
        actors = {"DirectionalLight": Holder("directional_light_component", moon),
                  "SkyLight": Holder("light_component", sky),
                  "PostProcessVolume": Holder("settings", settings)}
        with mock.patch.object(plynth_test_level, "shown_level", return_value="Untitled"), \
                mock.patch.object(plynth_test_level, "console"), \
                mock.patch.object(plynth_test_level, "set_night_amount") as amount, \
                mock.patch.object(plynth_test_level, "actor_of",
                                  side_effect=lambda cls, *rest: actors[cls.__name__]):
            plynth_test_level.night()
        self.assertEqual(sky.values["intensity"], 0.03)
        self.assertEqual(sky.calls, [("recapture", False)])
        self.assertIn(("intensity", plynth_test_level.MOON_LUX), moon.calls)
        self.assertFalse(moon.values["atmosphere_sun_light"])
        amount.assert_called_once_with(1.0)


if __name__ == "__main__":
    unittest.main()
