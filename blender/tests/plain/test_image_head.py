"""Tests of the picture header reader in plain Python, with no Blender: python -I test_image_head.py"""
import importlib.util
import os
import struct
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
FILE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "imagehead.py"))
SPEC = importlib.util.spec_from_file_location("imagehead", FILE)
imagehead = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(imagehead)


# Returns the bytes of a PNG with the size and no pixels worth reading.
def png_bytes(width, height):
    def chunk(kind, body):
        block = kind + body
        return struct.pack(">I", len(body)) + block + struct.pack(">I", zlib.crc32(block) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(b"\x00")) + chunk(b"IEND", b"")


class ImageHeadTests(unittest.TestCase):
    # A PNG gives its size from the header, a text file and a missing file give None.
    def test_png_and_others(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "a.png")
            with open(path, "wb") as handle:
                handle.write(png_bytes(4096, 2048))
            self.assertEqual(imagehead.header_size(path), (4096, 2048))
            text = os.path.join(folder, "a.txt")
            with open(text, "wb") as handle:
                handle.write(b"not a picture at all, just text")
            self.assertIsNone(imagehead.header_size(text))
            self.assertIsNone(imagehead.header_size(os.path.join(folder, "missing.png")))


if __name__ == "__main__":
    unittest.main()
