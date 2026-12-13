import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402,F401
import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

from plynth_unreal import screenshot  # noqa: E402


class StreetPictureTests(unittest.TestCase):
    # The street picture is drawn, the engine waits for what the view asked for, and it is drawn again into the same
    # file, so a large Nanite mesh has its finer detail streamed in before the kept picture.
    def test_drawn_twice_with_a_wait(self):
        calls = []
        bounds = {"min": [0.0, -10.0, 0.0], "max": [10.0, -2.0, 6.0]}
        with mock.patch.object(screenshot, "capture", lambda path, eye, target, fov: calls.append(("capture", path))
                               or path), \
                mock.patch.object(screenshot, "wait_for_rendering", lambda: calls.append(("wait", None))):
            made = screenshot.street_picture("D:/shots/villa.png", bounds)
        street = "D:/shots/villa-street.png"
        self.assertEqual(made, street)
        self.assertEqual(calls, [("capture", street), ("wait", None), ("capture", street)])


if __name__ == "__main__":
    unittest.main()
