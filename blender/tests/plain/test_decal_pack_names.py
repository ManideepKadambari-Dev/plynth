"""A decal pack named like a Megascans decal (made-up files with generated pictures, nothing from a store) is read as
a base colour, opacity, normal and roughness map, with the ambient occlusion and displacement maps kept. Run:
python -I blender/tests/plain/run_plain_tests.py test_decal_pack_names.py
"""
import os
import sys
import tempfile
import unittest
from unittest import mock

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

for stand_in in ("bpy", "bpy_extras", "bpy_extras.image_utils", "mathutils"):
    if stand_in not in sys.modules:
        sys.modules[stand_in] = mock.MagicMock()
from plynth.materials import names  # noqa: E402
from plynth.exporting import texture_budget  # noqa: E402

STEM = "madeup01_2K_"


class DecalPackNames(unittest.TestCase):
    # Writes a small generated picture for each name into a folder and returns the folder's file paths.
    def make_folder(self, folder, suffixes):
        paths = []
        for suffix in suffixes:
            path = os.path.join(folder, STEM + suffix)
            texture_budget.write_png(path if path.endswith(".png") else path + ".png",
                                     np.full((8, 8, 3), 128, dtype=np.uint8))
            paths.append(path if path.endswith(".png") else path + ".png")
        return paths

    def test_megascans_decal_names(self):
        with tempfile.TemporaryDirectory() as folder:
            files = self.make_folder(folder, ["Albedo", "Opacity", "Normal", "Roughness", "AO", "Displacement", "Cavity"])
            found = {channel: os.path.basename(path) for channel, path in names.match(files).items()}
        self.assertEqual(found, {"base_color": STEM + "Albedo.png", "opacity": STEM + "Opacity.png",
                                 "normal": STEM + "Normal.png", "roughness": STEM + "Roughness.png",
                                 "occlusion": STEM + "AO.png", "height": STEM + "Displacement.png"})

    def test_lod_and_size_words_do_not_hide_a_channel(self):
        for suffix, channel in (("Opacity_LOD0.png", "opacity"), ("Normal_LOD0.png", "normal"), ("Roughness_LOD0.png", "roughness"),
                                ("Albedo_LOD0.png", "base_color")):
            self.assertEqual(names.classify(STEM + suffix)[0], channel, suffix)

    def test_cavity_is_ignored(self):
        self.assertEqual(names.classify(STEM + "Cavity.png")[0], "ignored")


if __name__ == "__main__":
    unittest.main()
