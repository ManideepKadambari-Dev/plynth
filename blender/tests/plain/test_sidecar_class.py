"""The class field of material.json (plynth/materials/sidecar.py) checked without Blender."""
import os
import sys
import unittest
from unittest import mock

ADDED = [name for name in ("bpy", "numpy") if name not in sys.modules]
for stand_in in ADDED:
    sys.modules[stand_in] = mock.MagicMock()
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))

from plynth.jobs import WorkerError  # noqa: E402
from plynth.materials import sidecar  # noqa: E402

# Other test files must see the real numpy, or none, never the stand-in.
for stand_in in ADDED:
    sys.modules.pop(stand_in, None)

BASE = {"format": "plynth-material-source", "version": 1}


class SidecarClassTests(unittest.TestCase):
    # Every one of the 13 classes is accepted and reaches the source info.
    def test_known_classes(self):
        self.assertEqual(len(sidecar.CLASSES), 13)
        for name in sidecar.CLASSES:
            data = dict(BASE, id="x", **{"class": name})
            sidecar.check(data, "material.json")
            self.assertEqual(sidecar.info_of(data)["class"], name)

    # An unknown class is import_failed, and a file without a class has none in its info.
    def test_unknown_and_missing(self):
        with self.assertRaises(WorkerError) as caught:
            sidecar.check(dict(BASE, **{"class": "marble"}), "material.json")
        self.assertEqual(caught.exception.code, "import_failed")
        self.assertNotIn("class", sidecar.info_of(dict(BASE, id="x")))


if __name__ == "__main__":
    unittest.main()
