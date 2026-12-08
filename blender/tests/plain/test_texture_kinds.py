"""The lossless picture cuts of issue 182 without Blender: one colour, grey and opaque alpha pictures, the smaller
PNG they become (decoded pixels equal), the values the materials file gets and the names of merged pictures. Run:
python -I blender/tests/plain/run_plain_tests.py test_texture_kinds.py
"""
import os
import sys
import tempfile
import types
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
BLENDER = os.path.abspath(os.path.join(HERE, "..", ".."))
TESTS = os.path.abspath(os.path.join(HERE, ".."))
for folder in (BLENDER, TESTS):
    if folder not in sys.path:
        sys.path.insert(0, folder)

if "bpy" not in sys.modules:
    stand_in = types.ModuleType("bpy")
    stand_in.app = types.SimpleNamespace(version_string="5.2.0")
    stand_in.path = types.SimpleNamespace(abspath=lambda path: path)
    sys.modules["bpy"] = stand_in

from plynth.exporting import texture_kinds as tk  # noqa: E402
from plynth.exporting import textures  # noqa: E402
import sameness  # noqa: E402


# Decodes a PNG written by the cut back into an array of (height, width, channels) through the sameness kit's
# reader, which knows nothing of the writer.
def decoded(path):
    width, height, channels, depth, data = sameness.png_pixels(path)
    dtype = ">u2" if depth == 16 else np.uint8
    return np.frombuffer(data[:width * height * channels * depth // 8], dtype=dtype).reshape(height, width, channels)


class Kinds(unittest.TestCase):
    # Makes a folder for the written pictures.
    def setUp(self):
        self.folder = tempfile.mkdtemp()

    # A picture of one colour is found and keeps its value.
    def test_constant(self):
        samples = np.full((8, 8, 3), (200, 10, 30), dtype=np.uint8)
        found = tk.analyse(samples, 8)
        self.assertEqual(found["constant"], (200, 10, 30))
        self.assertFalse(found["grey"])
        self.assertFalse(found["opaque"])

    # One different pixel is enough to keep a picture as it is.
    def test_not_constant(self):
        samples = np.full((8, 8, 3), 90, dtype=np.uint8)
        samples[7, 7, 0] = 91
        found = tk.analyse(samples, 8)
        self.assertIsNone(found["constant"])
        self.assertFalse(found["grey"])

    # A grey RGB picture and an alpha at its top are found, in 8 and 16 bits.
    def test_grey_and_opaque(self):
        for bits, dtype in ((8, np.uint8), (16, np.uint16)):
            top = (1 << bits) - 1
            samples = np.zeros((4, 5, 4), dtype=dtype)
            ramp = np.arange(20, dtype=np.int64).reshape(4, 5) * (top // 20)
            for c in range(3):
                samples[:, :, c] = ramp
            samples[:, :, 3] = top
            found = tk.analyse(samples, bits)
            self.assertTrue(found["grey"])
            self.assertTrue(found["opaque"])
            self.assertEqual(tk.smaller_channels(4, found, True), 1)
            self.assertEqual(tk.smaller_channels(4, found, False), 3)

    # The smaller form keeps every decoded value: grey in one channel, 16 bits kept, the alpha that carries something
    # kept.
    def test_smaller_png_keeps_pixels(self):
        rng = np.random.default_rng(3)
        for bits, dtype in ((8, np.uint8), (16, np.uint16)):
            grey = rng.integers(0, (1 << bits), size=(33, 17), dtype=np.int64).astype(dtype)
            alpha = rng.integers(0, (1 << bits), size=(33, 17), dtype=np.int64).astype(dtype)
            samples = np.stack([grey, grey, grey, alpha], axis=2)
            kinds = tk.analyse(samples, bits)
            channels = tk.smaller_channels(4, kinds, True)
            self.assertEqual(channels, 2)
            reduced = tk.reduce_samples(samples, channels)
            path = os.path.join(self.folder, "grey_%d.png" % bits)
            tk.write_samples(path, reduced)
            back = decoded(path)
            self.assertEqual(back.shape, (33, 17, 2))
            self.assertTrue(np.array_equal(back[:, :, 0], grey))
            self.assertTrue(np.array_equal(back[:, :, 1], alpha))
            info = tk.png_info(path)
            self.assertEqual((info["bits"], info["colour_type"], info["channels"]), (bits, 4, 2))

    # An RGBA picture with an opaque alpha becomes RGB with the same colours.
    def test_opaque_alpha_dropped(self):
        rng = np.random.default_rng(5)
        samples = rng.integers(0, 256, size=(9, 11, 4), dtype=np.int64).astype(np.uint8)
        samples[:, :, 3] = 255
        kinds = tk.analyse(samples, 8)
        channels = tk.smaller_channels(4, kinds, True)
        self.assertEqual(channels, 3)
        path = os.path.join(self.folder, "rgb.png")
        tk.write_samples(path, tk.reduce_samples(samples, channels))
        self.assertTrue(np.array_equal(decoded(path), samples[:, :, :3]))

    # The same samples give the same bytes, so a written picture compares equal between two exports.
    def test_same_bytes(self):
        samples = np.full((40, 40, 1), 77, dtype=np.uint8)
        self.assertEqual(tk.png_bytes(samples), tk.png_bytes(samples.copy()))

    # A one colour picture is written 4 by 4 with its value in every pixel.
    def test_constant_picture(self):
        path = os.path.join(self.folder, "flat.png")
        tk.write_samples(path, tk.constant_samples((12, 200, 7), 8))
        back = decoded(path)
        self.assertEqual(back.shape, (4, 4, 3))
        self.assertTrue(np.all(back == np.array([12, 200, 7], dtype=np.uint8)))

    # The header reader sees the channels, bits and the chunks that travel, and a picture with a colour profile is
    # never made grey.
    def test_png_info_and_chunks(self):
        path = os.path.join(self.folder, "profiled.png")
        samples = np.full((2, 2, 3), 9, dtype=np.uint8)
        tk.write_samples(path, samples, [(b"gAMA", b"\x00\x00\xb1\x8f"), (b"iCCP", b"rgb\x00\x00xyz")])
        info = tk.png_info(path)
        self.assertEqual(info["channels"], 3)
        self.assertFalse(tk.may_grey(info))
        self.assertEqual([kind for kind, _ in tk.kept_chunks(info, 3)], [b"gAMA", b"iCCP"])
        self.assertEqual([kind for kind, _ in tk.kept_chunks(info, 1)], [b"gAMA"])
        self.assertIsNone(tk.png_info(__file__))

    # Only small pictures and ones whose file is far smaller than their pixels are decoded to look for one colour.
    def test_maybe_constant(self):
        self.assertTrue(tk.maybe_constant(4, 4, 70))
        self.assertTrue(tk.maybe_constant(2048, 2048, 40000))
        self.assertFalse(tk.maybe_constant(2048, 2048, 3000000))

    # The materials file gets the value as the file stores it; a grey picture gives its value three times; a colour
    # becomes linear only where the shader shows it as sRGB.
    def test_values(self):
        self.assertEqual(tk.material_value((64,), 8, False), [round(64 / 255, 6)] * 3)
        self.assertEqual(tk.material_value((255, 0, 0, 255), 8, False), [1.0, 0.0, 0.0, 1.0])
        linear = tk.material_value((204, 224, 235), 8, True)
        self.assertAlmostEqual(linear[0], tk.to_linear(204 / 255), places=6)
        self.assertAlmostEqual(tk.as_number([0.25, 0.25, 0.25]), 0.25)
        self.assertAlmostEqual(tk.as_number([1.0, 0.0, 0.0]), 0.2126)

    # Memory counts every channel and a third more for the smaller copies.
    def test_memory(self):
        self.assertEqual(tk.texture_memory(1024, 1024, 1), round(1024 * 1024 * 4 / 3))
        self.assertEqual(tk.texture_memory(4, 4, 3), 64)


class Names(unittest.TestCase):
    # A picture merged with another of the same content is found by the name the material wanted; a name two
    # entries want or a file already has is left out.
    def test_alias_names(self):
        plan = [{"name": "Oak_BaseColor.png", "wanted": {"Oak_BaseColor", "Pine_BaseColor"}},
                {"name": "Oak_Roughness.png", "wanted": {"Oak_Roughness", "Oak_Metallic", "Shared_X"}},
                {"name": "Ash_Normal.png", "wanted": {"Ash_Normal", "Shared_X"}}]
        self.assertEqual(textures.alias_names(plan), {"Pine_BaseColor": "Oak_BaseColor.png",
                                                      "Oak_Metallic": "Oak_Roughness.png"})

    # Merging keeps the names every merged entry wanted and the first entry's name.
    def test_merge_wanted(self):
        first = {"name": "A_BaseColor.png", "images": [1], "users": ["A"], "uses": [("A", "base_color")],
                 "small": False, "wanted": {"A_BaseColor"}, "key": "x"}
        second = {"name": "B_Roughness.png", "images": [2], "users": ["B"], "uses": [("B", "roughness")],
                  "small": False, "wanted": {"B_Roughness"}, "key": "x"}
        kept = textures.merge_wanted([first, second], lambda entry: entry["key"])
        self.assertEqual(kept, [first])
        self.assertEqual(first["wanted"], {"A_BaseColor", "B_Roughness"})
        self.assertEqual(first["images"], [1, 2])


if __name__ == "__main__":
    unittest.main()
