"""Tests that loading a map takes a PNG or JPEG size from its header and decodes only other files, in plain Python
with a stand-in for Blender: python -I test_load_image_header.py"""
import importlib.util
import os
import struct
import sys
import tempfile
import types
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
PLYNTH = os.path.normpath(os.path.join(HERE, "..", "..", "plynth"))
PACKAGE = "plynth_load_image_stub"


class StandInImage:
    def __init__(self, path, width, height):
        self.filepath = path
        self.width = width
        self.height = height
        self.size_reads = 0
        self.colorspace_settings = types.SimpleNamespace(name="sRGB")

    # Counts each read of the size, which in Blender decodes the picture.
    @property
    def size(self):
        self.size_reads += 1
        return (self.width, self.height)


class StandInImages:
    def __init__(self):
        self.decoded = {}
        self.loaded = []
        self.removed = []

    # Loads an image whose decoded size is the one set for its path, (0, 0) when none is set.
    def load(self, path, check_existing=False):
        image = StandInImage(path, *self.decoded.get(path, (0, 0)))
        self.loaded.append(image)
        return image

    # Removes an image.
    def remove(self, image):
        self.removed.append(image)


# Loads shading.py with stand-ins for bpy and the surfaces module, and the real picture header reader.
def load_shading(images):
    fake_bpy = types.ModuleType("bpy")
    fake_bpy.data = types.SimpleNamespace(images=images)
    package = types.ModuleType(PACKAGE)
    package.__path__ = [PLYNTH]
    surfaces = types.ModuleType(PACKAGE + ".surfaces")
    spec = importlib.util.spec_from_file_location(PACKAGE + ".imagehead", os.path.join(PLYNTH, "imagehead.py"))
    imagehead = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(imagehead)
    saved = {name: sys.modules.get(name) for name in ("bpy", PACKAGE, PACKAGE + ".surfaces", PACKAGE + ".imagehead")}
    sys.modules.update({"bpy": fake_bpy, PACKAGE: package, PACKAGE + ".surfaces": surfaces,
                        PACKAGE + ".imagehead": imagehead})
    try:
        spec = importlib.util.spec_from_file_location(PACKAGE + ".shading", os.path.join(PLYNTH, "shading.py"))
        shading = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(shading)
    finally:
        for name, module in saved.items():
            if module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module
    return shading


# Returns the bytes of a PNG with the size in its header and no pixels worth reading.
def png_bytes(width, height):
    def chunk(kind, body):
        block = kind + body
        return struct.pack(">I", len(body)) + block + struct.pack(">I", zlib.crc32(block) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(b"\x00")) + chunk(b"IEND", b"")


# Returns the bytes of a JPEG start with a frame header of the size.
def jpeg_bytes(width, height):
    frame = struct.pack(">BHHB", 8, height, width, 3) + b"\x01\x11\x00" * 3
    return b"\xff\xd8\xff\xc0" + struct.pack(">H", len(frame) + 2) + frame + b"\xff\xd9"


class LoadImageTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.images = StandInImages()
        self.shading = load_shading(self.images)

    def tearDown(self):
        self.folder.cleanup()

    # Writes a file into the test folder and returns its path.
    def write(self, name, data):
        path = os.path.join(self.folder.name, name)
        with open(path, "wb") as handle:
            handle.write(data)
        return path

    # A PNG and a JPEG with a size in the header are loaded without reading the size, colour space set.
    def test_header_size_skips_the_decode(self):
        for name, data in (("a.png", png_bytes(64, 32)), ("b.jpg", jpeg_bytes(20, 10))):
            path = self.write(name, data)
            image = self.shading.load_image(path, "Non-Color")
            self.assertEqual(image.size_reads, 0)
            self.assertEqual(image.colorspace_settings.name, "Non-Color")
        self.assertEqual(self.images.removed, [])

    # A file whose header gives no size is decoded, as before, and kept when it has pixels.
    def test_other_files_are_decoded(self):
        path = self.write("c.tga", b"not a png or jpeg")
        self.images.decoded[path] = (8, 8)
        image = self.shading.load_image(path, "sRGB")
        self.assertGreater(image.size_reads, 0)
        self.assertEqual(self.images.removed, [])

    # A file that decodes to no pixels is removed and raises the same message as before.
    def test_no_pixels_raises(self):
        for name, data in (("d.tga", b"nothing"), ("e.png", png_bytes(0, 16))):
            path = self.write(name, data)
            with self.assertRaises(self.shading.MapError) as caught:
                self.shading.load_image(path, "sRGB")
            self.assertEqual(str(caught.exception), "%s has no pixels." % name)
        self.assertEqual(len(self.images.removed), 2)

    # A missing file raises before anything is loaded.
    def test_missing_file_raises(self):
        with self.assertRaises(self.shading.MapError):
            self.shading.load_image(os.path.join(self.folder.name, "gone.png"), "sRGB")
        self.assertEqual(self.images.loaded, [])


if __name__ == "__main__":
    unittest.main()
