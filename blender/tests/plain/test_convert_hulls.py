"""How the asset GLB conversion writes the collision shapes of a model into the GLB, checked without Blender.
Run: python -I blender/tests/plain/run_plain_tests.py test_convert_hulls.py
"""
import os
import struct
import sys
import unittest
from unittest import mock

try:
    import numpy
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


class ConvertHullsTest(unittest.TestCase):
    def test_shapes_join_the_first_mesh_as_points_with_y_up(self):
        document = {"meshes": [{"name": "a", "extras": {"kept": 1}}, {"name": "b"}],
                    "bufferViews": [{"buffer": 0, "byteLength": 5}], "accessors": [{"bufferView": 0}],
                    "buffers": [{"byteLength": 5}]}
        hull = numpy.array([[1, 2, 3], [4, 5, 6], [7, 8, 9], [0, 0, 1]], dtype=float)
        blob = convert_asset_glb.add_hulls(document, b"12345", [hull, hull + 1.0])
        self.assertEqual(document["meshes"][0]["extras"], {"kept": 1, "plynth_hulls": [1, 2]})
        self.assertNotIn("extras", document["meshes"][1])
        self.assertEqual(document["buffers"][0]["byteLength"], len(blob))
        accessor = document["accessors"][1]
        view = document["bufferViews"][accessor["bufferView"]]
        # Five bytes and three of padding, then four points of three floats.
        self.assertEqual((view["byteOffset"], view["byteLength"], accessor["count"]), (8, 48, 4))
        self.assertEqual(struct.unpack_from("<6f", blob, 8), (1.0, 3.0, -2.0, 4.0, 6.0, -5.0))
        self.assertEqual(accessor["min"], [0.0, 1.0, -8.0])
        self.assertEqual(accessor["max"], [7.0, 9.0, 0.0])

    def test_an_asset_without_shapes_is_left_as_it_is(self):
        document = {"meshes": [{"name": "a"}]}
        self.assertEqual(convert_asset_glb.add_hulls(document, b"1234", []), b"1234")
        self.assertEqual(document, {"meshes": [{"name": "a"}]})

    # The number says which conversions are out of date, so core and the worker must agree on it.
    def test_the_converter_version_is_the_one_core_expects(self):
        header = os.path.join(HERE, "..", "..", "..", "core", "include", "plynth", "core", "native", "LibraryGlb.h")
        with open(header, "r", encoding="utf-8") as handle:
            self.assertIn("kAssetGlbConverterVersion = %d;" % convert_asset_glb.CONVERTER_VERSION, handle.read())


if __name__ == "__main__":
    unittest.main()
