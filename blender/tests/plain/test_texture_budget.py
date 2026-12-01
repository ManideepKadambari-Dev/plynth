"""The size, small item, same content and ORM rules of the textures step, without Blender. Run:
python -I blender/tests/plain/run_plain_tests.py test_texture_budget.py
"""
import os
import sys
import tempfile
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

from plynth.exporting import texture_budget as tb  # noqa: E402

BUDGET = {"max_size": 2048, "small_item_max_size": 1024, "small_item_size": 0.5}


class SizeTests(unittest.TestCase):
    # A 4096 picture comes out 2048, and a picture within the cap and on powers of two stays.
    def test_cap(self):
        self.assertEqual(tb.target_size(4096, 4096, 2048), (2048, 2048))
        self.assertEqual(tb.target_size(2048, 2048, 2048), (2048, 2048))
        self.assertEqual(tb.target_size(512, 256, 2048), (512, 256))
        self.assertEqual(tb.target_size(8192, 4096, 2048), (2048, 1024))

    # A side that is not a power of two goes to the nearest one, and never above the cap.
    def test_nearest(self):
        self.assertEqual(tb.target_size(1000, 600, 2048), (1024, 512))
        self.assertEqual(tb.target_size(2000, 2000, 2048), (2048, 2048))
        self.assertEqual(tb.target_size(2049, 1500, 2048), (2048, 1024))
        self.assertEqual(tb.target_size(4096, 1000, 2048), (2048, 512))
        self.assertEqual(tb.target_size(1, 1, 2048), (1, 1))
        self.assertEqual(tb.target_size(3, 5, 2048), (4, 4))

    # The nearest power of two takes a tie upward and the cap is brought to a power of two.
    def test_helpers(self):
        self.assertEqual(tb.nearest_power_of_two(768), 1024)
        self.assertEqual(tb.nearest_power_of_two(767), 512)
        self.assertEqual(tb.floor_power_of_two(3000), 2048)
        self.assertEqual(tb.target_size(4096, 4096, 3000), (2048, 2048))

    # A cup's map is capped at 1024, a building map at 2048, and no cap means the size stays.
    def test_small_cap(self):
        self.assertEqual(tb.cap_for(True, BUDGET), 1024)
        self.assertEqual(tb.cap_for(False, BUDGET), 2048)
        self.assertEqual(tb.target_size(2048, 2048, tb.cap_for(True, BUDGET)), (1024, 1024))
        self.assertEqual(tb.cap_for(True, {"max_size": 512, "small_item_max_size": 1024}), 512)
        self.assertIsNone(tb.cap_for(False, None))

    # An asset is small by its largest copy, and exactly at the limit counts as small.
    def test_small_assets(self):
        sides = [("cup", 0.1), ("cup", 0.12), ("chair", 0.9), ("lamp", 0.5), ("lamp", 0.2), ("rug", 0.4), ("rug", 2.0)]
        self.assertEqual(tb.small_assets(sides, 0.5), {"cup", "lamp"})


class MergeTests(unittest.TestCase):
    # Makes a plan entry the way the textures step does.
    def entry(self, source, users, small, label="base_color", image="i"):
        return {"source": source, "images": [image], "users": list(users), "small": small,
                "uses": [(user, label) for user in users], "name": os.path.basename(source)}

    # Writes a file of the bytes in the folder.
    def write(self, folder, name, data):
        path = os.path.join(folder, name)
        with open(path, "wb") as handle:
            handle.write(data)
        return path

    # Two assets with one picture, under two names, give one file that counts as small only if both are small.
    def test_same_content_once(self):
        with tempfile.TemporaryDirectory() as folder:
            first = self.write(folder, "a.png", b"same")
            second = self.write(folder, "b.png", b"same")
            third = self.write(folder, "c.png", b"other")
            plan = [self.entry(first, ["cup"], True, image="one"), self.entry(second, ["plate"], False, image="two"),
                    self.entry(third, ["cup"], True, image="three")]
            kept = tb.merge_same_content(plan, tb.content_key)
        self.assertEqual([e["name"] for e in kept], ["a.png", "c.png"])
        self.assertEqual(kept[0]["images"], ["one", "two"])
        self.assertEqual(kept[0]["users"], ["cup", "plate"])
        self.assertFalse(kept[0]["small"])
        self.assertTrue(kept[1]["small"])

    # Equal pictures that are used as different channels stay apart, so each channel keeps its file name.
    def test_channels_stay_apart(self):
        with tempfile.TemporaryDirectory() as folder:
            first = self.write(folder, "n.png", b"gray")
            second = self.write(folder, "r.png", b"gray")
            plan = [self.entry(first, ["wall"], False, "normal"), self.entry(second, ["wall"], False, "roughness")]
            kept = tb.merge_same_content(plan, tb.content_key)
        self.assertEqual(len(kept), 2)


class PackTests(unittest.TestCase):
    # Two of the three maps are enough to pack, one is not.
    def test_can_pack(self):
        self.assertTrue(tb.can_pack({"roughness": "r.png", "metallic": "m.png"}))
        self.assertTrue(tb.can_pack({"occlusion": "o.png", "roughness": "r.png", "metallic": None}))
        self.assertFalse(tb.can_pack({"roughness": "r.png"}))
        self.assertFalse(tb.can_pack({}))

    # The ORM image has occlusion in red, roughness in green and metallic in blue, a channel without a map takes
    # the material's value (occlusion 1), and alpha is 1.
    def test_channels(self):
        occlusion = np.full((2, 4), 0.25)
        metallic = np.tile(np.linspace(0.0, 1.0, 4), (2, 1))
        pixels = tb.pack_orm_pixels({"occlusion": occlusion, "roughness": None, "metallic": metallic},
                                    {"roughness": 0.6, "metallic": 0.0}, 4, 2)
        self.assertEqual(pixels.shape, (2, 4, 4))
        self.assertTrue(np.allclose(pixels[:, :, 0], 0.25))
        self.assertTrue(np.allclose(pixels[:, :, 1], 0.6))
        self.assertTrue(np.allclose(pixels[:, :, 2], metallic))
        self.assertTrue(np.allclose(pixels[:, :, 3], 1.0))

    # With no occlusion map and no value, occlusion is 1.
    def test_occlusion_default(self):
        pixels = tb.pack_orm_pixels({"roughness": np.zeros((1, 1)), "metallic": np.zeros((1, 1))}, {}, 1, 1)
        self.assertEqual(float(pixels[0, 0, 0]), 1.0)

    # The ORM size is the largest map's size within the cap.
    def test_orm_size(self):
        self.assertEqual(tb.orm_size([(512, 512), (4096, 4096), (1024, 1024)], 2048), (2048, 2048))
        self.assertEqual(tb.orm_size([(512, 256), (1024, 512)], 2048), (1024, 512))
        self.assertEqual(tb.orm_size([(512, 256)], None), (512, 256))

    # A written entry names its sizes and packed channels.
    def test_file_entry(self):
        entry = tb.file_entry("T_Oak_ORM.png", 2048, 2048, 4096, 4096, 1200, tb.ORM_CHANNELS)
        self.assertEqual(entry["packed"], ["occlusion", "roughness", "metallic"])
        self.assertEqual((entry["source_width"], entry["width"]), (4096, 2048))


if __name__ == "__main__":
    unittest.main()
