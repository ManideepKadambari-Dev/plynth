"""A 16 bit normal map stays 16 bit from the model or texture set into the library and into the export, where the
file is copied as it is."""
import os
import struct
import unittest

import numpy as np

import helpers  # noqa: F401
from material_helpers import MaterialTest, noise_image
from plynth.materials import read_image, write_png

SIZE = 32
BUDGET = {"max_size": None, "small_item_max_size": None, "small_item_size": 0.5}


# Returns a 16 bit normal map whose red and green hold steps finer than 8 bits can.
def deep_normal():
    ramp = np.linspace(30000, 34000, SIZE).astype(np.uint16)
    pixels = np.empty((SIZE, SIZE, 3), dtype=np.uint16)
    pixels[:, :, 0] = ramp[None, :]
    pixels[:, :, 1] = ramp[:, None]
    pixels[:, :, 2] = 65535
    return pixels


# Returns the bits each channel of a PNG file holds, from its header.
def png_bits(path):
    with open(path, "rb") as handle:
        head = handle.read(26)
    return struct.unpack(">B", head[24:25])[0]


# Returns the 16 bit numbers of the red, green and blue of a picture.
def words(path):
    pixels, bits = read_image(path)
    assert bits > 8, bits
    return np.rint(pixels[:, :, :3].astype(np.float64) * 65535.0).astype(np.uint16)


class NormalDepthTests(MaterialTest):
    # Makes a texture set with a 16 bit normal map and returns its folder and the normal's path.
    def deep_set(self):
        folder = self.make_set("deep", {"stone_col.png": noise_image(SIZE)})
        normal = os.path.join(folder, "stone_n.png")
        write_png(normal, deep_normal())
        self.assertEqual(png_bits(normal), 16)
        return folder, normal.replace("\\", "/")

    # The library keeps the file itself, so every one of its 16 bits is there.
    def test_library_keeps_16_bits(self):
        folder, normal = self.deep_set()
        result = self.clean_ok(folder, maps={"normal": normal}, normal="opengl")
        kept = self.map_path(result, "normal")
        self.assertEqual(png_bits(kept), 16)
        self.assertEqual(self.read_bytes(kept), self.read_bytes(normal))

    # A DirectX normal map has its green turned over and is written again, still 16 bit and with no step lost.
    def test_directx_flip_keeps_16_bits(self):
        folder, normal = self.deep_set()
        result = self.clean_ok(folder, maps={"normal": normal}, normal="directx")
        kept = self.map_path(result, "normal")
        self.assertEqual(png_bits(kept), 16)
        made, source = words(kept), deep_normal()
        self.assertTrue(np.array_equal(made[:, :, 0], source[:, :, 0]))
        self.assertTrue(np.array_equal(made[:, :, 1], 65535 - source[:, :, 1]))

    # The export copies the library's normal map as it is.
    def test_export_copies_the_file(self):
        folder, normal = self.deep_set()
        result = self.clean_ok(folder, maps={"normal": normal}, normal="opengl")
        maps = {channel: (self.map_path(result, channel) if result["output"]["maps"][channel]["file"] else None)
                for channel in ("base_color", "normal", "roughness", "metallic", "opacity", "occlusion")}
        params = {"profile": "unreal", "output_folder": self.path("export"), "kind": "material", "id": "deep_stone",
                  "maps": maps, "texture_budget": BUDGET, "pack_orm": False}
        exported = self.run_task("export_library", params, job_id="test-2")
        self.assertTrue(exported["ok"], exported.get("error"))
        files = [f["file"] for f in exported["output"]["texture_files"]]
        self.assertIn("T_DeepStone_Normal.png", files)
        written = self.path("export", "Textures", "T_DeepStone_Normal.png")
        self.assertEqual(png_bits(written), 16)
        self.assertEqual(self.read_bytes(written), self.read_bytes(normal))


if __name__ == "__main__":
    unittest.main()
