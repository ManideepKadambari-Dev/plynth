"""The size, small item, same content and ORM rules of the textures step, without Blender. Run:
python -I blender/tests/plain/run_plain_tests.py test_texture_budget.py
"""
import os
import struct
import sys
import tempfile
import unittest
import zlib

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

from plynth.exporting import texture_budget as tb  # noqa: E402

BUDGET = {"max_size": 2048, "small_item_max_size": 1024, "small_item_size": 0.5}
FULL = {"max_size": None, "small_item_max_size": None, "small_item_size": 0.5}


# Reads an RGB PNG of 8 or 16 bits without filters, as write_png writes it, into an array of (height, width, 3),
# checking every chunk's check sum.
def read_png(path):
    with open(path, "rb") as handle:
        data = handle.read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    at = 8
    header = None
    compressed = b""
    while at < len(data):
        length = struct.unpack(">I", data[at:at + 4])[0]
        kind = data[at + 4:at + 8]
        body = data[at + 8:at + 8 + length]
        crc = struct.unpack(">I", data[at + 8 + length:at + 12 + length])[0]
        assert crc == zlib.crc32(kind + body) & 0xFFFFFFFF
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            compressed += body
        at += 12 + length
    width, height, bits, colour, _, _, _ = header
    assert colour == 2
    raw = np.frombuffer(zlib.decompress(compressed), dtype=np.uint8)
    step = width * 3 * bits // 8 + 1
    rows = raw.reshape(height, step)
    assert not rows[:, 0].any()
    body = rows[:, 1:].copy()
    if bits == 16:
        return body.view(">u2").reshape(height, width, 3).astype(np.uint16), bits
    return body.reshape(height, width, 3), bits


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

    # Without caps (the full target) nothing has a cap, small items included, so 4K and 8K stay as they are.
    def test_full_size(self):
        self.assertIsNone(tb.cap_for(False, FULL))
        self.assertIsNone(tb.cap_for(True, FULL))
        self.assertIsNone(tb.cap_for(True, {"max_size": None, "small_item_max_size": 0}))
        self.assertEqual(tb.cap_for(True, {"max_size": None, "small_item_max_size": 512}), 512)
        self.assertEqual(tb.cap_for(True, {"max_size": 1024, "small_item_max_size": None}), 1024)
        self.assertEqual(tb.orm_size([(8192, 8192), (4096, 4096)], tb.cap_for(False, FULL)), (8192, 8192))

    # The mobile caps make a 4K map 1024 and a cup's 512.
    def test_mobile_caps(self):
        mobile = {"max_size": 1024, "small_item_max_size": 512, "small_item_size": 0.5}
        self.assertEqual(tb.target_size(4096, 4096, tb.cap_for(False, mobile)), (1024, 1024))
        self.assertEqual(tb.target_size(8192, 8192, tb.cap_for(True, mobile)), (512, 512))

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

    # Maps of different shapes give the widest width and the tallest height, so no map is made smaller.
    def test_orm_size_keeps_every_map(self):
        self.assertEqual(tb.orm_size([(4096, 1024), (2048, 2048)], None), (4096, 2048))
        self.assertEqual(tb.orm_source_size([(4096, 1024), (2048, 2048)]), (4096, 2048))
        self.assertEqual(tb.orm_size([(8192, 8192), (1024, 1024)], None), (8192, 8192))

    # A written entry names its sizes and packed channels, and a packed one the pixels of its maps.
    def test_file_entry(self):
        entry = tb.file_entry("T_Oak_ORM.png", 2048, 2048, 4096, 4096, 1200, tb.ORM_CHANNELS)
        self.assertEqual(entry["packed"], ["occlusion", "roughness", "metallic"])
        self.assertEqual((entry["source_width"], entry["width"]), (4096, 2048))
        self.assertNotIn("source_pixels", entry)
        packed = tb.file_entry("T_Oak_ORM.png", 4096, 4096, 4096, 4096, 1200, tb.ORM_CHANNELS, 3 * 4096 * 4096)
        self.assertEqual(packed["source_pixels"], 3 * 4096 * 4096)
        plain = tb.file_entry("T_Oak_Normal.png", 4096, 4096, 4096, 4096, 1200, (), 99)
        self.assertNotIn("source_pixels", plain)

    # A one colour picture written as 4 by 4 keeps its source size and says it is one colour; others say nothing.
    def test_constant_entry(self):
        entry = tb.file_entry("Oak_Roughness.png", 4, 4, 2048, 2048, 83, constant=True)
        self.assertEqual((entry["width"], entry["source_width"], entry["constant"]), (4, 2048, True))
        self.assertNotIn("constant", tb.file_entry("Oak_Normal.png", 2048, 2048, 2048, 2048, 1200))

    # Only the named one colour pictures are marked as carried by values; a named picture that is not one colour and
    # a one colour picture still shown stay unmarked.
    def test_mark_values(self):
        files = [tb.file_entry("Oak_Roughness.png", 4, 4, 2048, 2048, 83, constant=True),
                 tb.file_entry("Oak_Normal.png", 4, 4, 2048, 2048, 83, constant=True),
                 tb.file_entry("Oak_BaseColor.png", 2048, 2048, 2048, 2048, 1200)]
        tb.mark_values(files, ["Oak_Roughness.png", "Oak_BaseColor.png"])
        self.assertEqual([entry.get("value") for entry in files], [True, None, None])


class LosslessPackTests(unittest.TestCase):
    # Makes a plane of every 8 bit value (or a spread of 16 bit ones) as Blender gives them: floats 0 to 1.
    def plane(self, bits, width, height, seed):
        top = 65535 if bits == 16 else 255
        values = (np.arange(width * height, dtype=np.int64) * 7919 + seed * 104729) % (top + 1)
        return values.reshape(height, width), (values.astype(np.float32) / np.float32(top)).reshape(height, width)

    # Packs, writes and reads back a PNG.
    def round_trip(self, planes, constants, width, height, bits):
        samples = tb.orm_samples(planes, constants, width, height, bits)
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "T_Oak_ORM.png")
            tb.write_png(path, samples)
            return read_png(path)

    # Three 8 bit maps of one size come back bit for bit in red, green and blue of an 8 bit PNG.
    def test_8_bit_channels_bit_for_bit(self):
        width, height = 64, 48
        exact = {}
        planes = {}
        for seed, channel in enumerate(tb.ORM_CHANNELS):
            exact[channel], planes[channel] = self.plane(8, width, height, seed)
        pixels, bits = self.round_trip(planes, {}, width, height, tb.orm_bits([8, 8, 8]))
        self.assertEqual(bits, 8)
        for index, channel in enumerate(tb.ORM_CHANNELS):
            self.assertTrue(np.array_equal(pixels[:, :, index].astype(np.int64), exact[channel]), channel)

    # 16 bit maps give a 16 bit PNG whose channels read back bit for bit; an 8 bit map beside them keeps its
    # value times 257, which is the same value in 16 bits.
    def test_16_bit_channels_bit_for_bit(self):
        width, height = 40, 30
        occlusion_exact, occlusion = self.plane(16, width, height, 1)
        roughness_exact, roughness = self.plane(16, width, height, 2)
        metallic_exact, metallic = self.plane(8, width, height, 3)
        planes = {"occlusion": occlusion, "roughness": roughness, "metallic": metallic}
        pixels, bits = self.round_trip(planes, {}, width, height, tb.orm_bits([16, 16, 8]))
        self.assertEqual(bits, 16)
        self.assertTrue(np.array_equal(pixels[:, :, 0].astype(np.int64), occlusion_exact))
        self.assertTrue(np.array_equal(pixels[:, :, 1].astype(np.int64), roughness_exact))
        self.assertTrue(np.array_equal(pixels[:, :, 2].astype(np.int64), metallic_exact * 257))

    # A missing map is its constant everywhere: occlusion 1, roughness and metallic the material's values.
    def test_missing_channels_take_their_constants(self):
        _, roughness = self.plane(8, 8, 4, 5)
        pixels, _ = self.round_trip({"occlusion": None, "roughness": roughness, "metallic": None},
                                    {"roughness": 0.5, "metallic": 1.0}, 8, 4, 8)
        self.assertTrue((pixels[:, :, 0] == 255).all())
        self.assertTrue((pixels[:, :, 2] == 255).all())
        pixels16, _ = self.round_trip({"occlusion": None, "roughness": roughness, "metallic": None},
                                      {"metallic": 0.0}, 8, 4, 16)
        self.assertTrue((pixels16[:, :, 0] == 65535).all())
        self.assertTrue((pixels16[:, :, 2] == 0).all())

    # The bit depth is 16 as soon as one map has more than 8 bits, else 8.
    def test_bits(self):
        self.assertEqual(tb.orm_bits([8, 8]), 8)
        self.assertEqual(tb.orm_bits([8, 16]), 16)
        self.assertEqual(tb.orm_bits([]), 8)

    # The first row of the array is the top row of the file, and rows past one block are all written.
    def test_rows_in_order_over_many_blocks(self):
        width, height = 700, 2100
        samples = np.zeros((height, width, 3), dtype=np.uint8)
        samples[:, :, 0] = (np.arange(height) % 251)[:, None]
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "rows.png")
            tb.write_png(path, samples)
            pixels, _ = read_png(path)
        self.assertTrue(np.array_equal(pixels, samples))


if __name__ == "__main__":
    unittest.main()
