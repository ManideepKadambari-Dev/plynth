"""How the asset GLB conversion matches the exporter's pictures to the library's files, checked without Blender.
Run: python -I blender/tests/plain/run_plain_tests.py test_convert_pictures.py
"""
import os
import shutil
import struct
import sys
import tempfile
import unittest
import zlib
from unittest import mock

try:
    import numpy  # noqa: F401
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

ADDED = [name for name in ("bpy", "bmesh", "bpy_extras", "bpy_extras.image_utils", "mathutils", "addon_utils",
                             "mathutils.bvhtree", "mathutils.geometry", "bpy.types", "bpy.props")
         if name not in sys.modules]
for stand_in in ADDED:
    sys.modules[stand_in] = mock.MagicMock()
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", ".."))

from plynth.tasks import convert_asset_glb  # noqa: E402

for stand_in in ADDED:
    sys.modules.pop(stand_in, None)


# Returns the bytes of a PNG of one flat colour: colour type 2 (RGB) or 6 (RGBA).
def png(width, height, alpha=False):
    channels = 4 if alpha else 3
    row = b"\x00" + b"\x80" * (width * channels)
    raw = zlib.compress(row * height)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, 8, 6 if alpha else 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", raw) + chunk(b"IEND", b"")


class Image:
    def __init__(self, name):
        self.name = name


class PictureMatchTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.folder, True)

    # Writes a picture under the folder and returns its path.
    def write(self, relative, data):
        path = os.path.join(self.folder, *relative.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as handle:
            handle.write(data)
        return path

    def test_a_file_name_two_materials_share_matches_neither(self):
        frame = self.write("maps/frame/base_color.png", png(64, 64))
        glass = self.write("maps/glass/base_color.png", png(4, 4))
        found = convert_asset_glb.pictures_by_stem({frame: Image("base_color.png"), glass: Image("base_color.png.001")})
        self.assertNotIn("base_color", found)
        self.assertEqual(found["base_color.png"], glass)

    def test_a_name_only_one_picture_has_matches_it(self):
        wood = self.write("maps/wood/wood_colour.png", png(8, 8))
        found = convert_asset_glb.pictures_by_stem({wood: None})
        self.assertEqual(found["wood_colour"], wood)

    def test_a_smaller_copy_gives_back_the_file(self):
        wood = self.write("maps/wood/base_color.png", png(64, 64))
        self.assertEqual(convert_asset_glb.lost_quality(wood, png(32, 32)), wood)

    def test_a_copy_with_opacity_the_file_lacks_is_kept(self):
        frame = self.write("maps/frame/base_color.png", png(64, 64))
        self.assertIsNone(convert_asset_glb.lost_quality(frame, png(16, 16, alpha=True)))

    def test_alpha_is_read_from_the_png_header(self):
        self.assertTrue(convert_asset_glb.has_alpha(png(2, 2, alpha=True)))
        self.assertFalse(convert_asset_glb.has_alpha(png(2, 2)))
        self.assertFalse(convert_asset_glb.has_alpha(b"\xff\xd8\xff\xe0jpeg"))


if __name__ == "__main__":
    unittest.main()
