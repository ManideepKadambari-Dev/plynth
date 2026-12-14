import json
import os
import struct
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal", "tests", "PlynthLinkTest", "Content",
                                "Python"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

import plynth_lamp_lab as lab  # noqa: E402

LAMPS_FILE = os.path.join(HERE, "..", "..", "..", "samples", "projects", "lamp-lab", "lamps.json")


# Packs one PNG chunk.
def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


# Writes an 8 bit PNG of the given rows of pixels, each row with its own filter, and returns its path.
def write_png(folder, rows, filters, channels=3):
    height, width = len(rows), len(rows[0])
    raw = bytearray()
    previous = bytearray(width * channels)
    for row, kind in zip(rows, filters):
        plain = bytearray(v for pixel in row for v in (pixel + (255,) if channels == 4 else pixel))
        raw.append(kind)
        raw += filtered(kind, plain, previous, channels)
        previous = plain
    header = struct.pack(">IIBBBBB", width, height, 8, 2 if channels == 3 else 6, 0, 0, 0)
    path = os.path.join(folder, "picture.png")
    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(raw)))
                     + chunk(b"IEND", b""))
    return path


# Applies a PNG filter to one row, as an encoder does.
def filtered(kind, row, previous, step):
    out = bytearray(len(row))
    for i in range(len(row)):
        left = row[i - step] if i >= step else 0
        up = previous[i]
        corner = previous[i - step] if i >= step else 0
        if kind == 0:
            guess = 0
        elif kind == 1:
            guess = left
        elif kind == 2:
            guess = up
        elif kind == 3:
            guess = (left + up) // 2
        else:
            p = left + up - corner
            a, b, c = abs(p - left), abs(p - up), abs(p - corner)
            guess = left if a <= b and a <= c else (up if b <= c else corner)
        out[i] = (row[i] - guess) & 0xFF
    return out


# A box round a middle point with a half size, in centimetres.
def box(centre, half):
    return ([c - half for c in centre], [c + half for c in centre])


class PngTests(unittest.TestCase):
    # Rows written with each of the five PNG filters read back as they were, for RGB and RGBA.
    def test_every_filter(self):
        rows = [[((x * 37 + y * 11) % 256, (x * 5) % 256, (y * 70) % 256) for x in range(6)] for y in range(5)]
        for channels in (3, 4):
            with tempfile.TemporaryDirectory() as folder:
                path = write_png(folder, rows, [0, 1, 2, 3, 4], channels)
                width, height, read = lab.read_png(path)
                self.assertEqual((width, height), (6, 5))
                self.assertEqual(read, rows)

    # A file that is not a PNG is refused.
    def test_not_png(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "picture.png")
            with open(path, "wb") as handle:
                handle.write(b"not a picture")
            with self.assertRaises(ValueError):
                lab.read_png(path)


class MeasureTests(unittest.TestCase):
    # A bright disc in the middle of a dark picture is bright and much brighter than the ring round it.
    def test_bright_bulb(self):
        size = 41
        rows = [[(250, 250, 250) if (x - 20) ** 2 + (y - 20) ** 2 <= 16 else (20, 20, 20) for x in range(size)]
                for y in range(size)]
        on, around = lab.bulb_contrast(size, size, rows, 4.0)
        self.assertGreater(on, lab.BULB_BRIGHT)
        self.assertLess(around, lab.RING_SHARE * on)

    # A dark bulb in a lit room fails.
    def test_dark_bulb(self):
        size = 41
        rows = [[(30, 30, 30) if (x - 20) ** 2 + (y - 20) ** 2 <= 16 else (120, 120, 120) for x in range(size)]
                for y in range(size)]
        on, around = lab.bulb_contrast(size, size, rows, 4.0)
        self.assertLess(on, lab.BULB_BRIGHT)
        self.assertGreater(around, on)

    # A bulb of 8 cm seen from a metre and a half across a 1280 pixel picture of 40 degrees is about 94 pixels wide.
    def test_seen_radius(self):
        self.assertAlmostEqual(lab.seen_radius(8.0, 150.0, 1280), 46.9, delta=0.5)


class BulbBoxTests(unittest.TestCase):
    # Triangles that touch are one bulb, triangles apart are separate bulbs.
    def test_boxes(self):
        first = [(0.0, 0.0, 0.0), (4.0, 0.0, 0.0), (0.0, 4.0, 4.0)]
        second = [(4.0, 0.0, 0.0), (8.0, 0.0, 0.0), (8.0, 4.0, 4.0)]
        apart = [(30.0, 0.0, 0.0), (34.0, 0.0, 0.0), (30.0, 4.0, 4.0)]
        boxes = lab.bulb_boxes([first, second, apart])
        self.assertEqual(len(boxes), 2)
        self.assertEqual(sorted(b[1][0] - b[0][0] for b in boxes), [4.0, 8.0])

    # A point counts as inside a box within the margin.
    def test_inside(self):
        b = box((0.0, 0.0, 0.0), 4.0)
        self.assertTrue(lab.inside((5.5, 0.0, 0.0), b))
        self.assertFalse(lab.inside((6.5, 0.0, 0.0), b))


class PlaceLampTests(unittest.TestCase):
    LAMP = {"item": "three", "bulbs": [{"centre": [4.65, 2.2, 2.38], "size": [0.08, 0.08, 0.08]},
                                       {"centre": [4.9, 2.2, 2.38], "size": [0.08, 0.08, 0.08]},
                                       {"centre": [5.15, 2.2, 2.38], "size": [0.08, 0.08, 0.08]}],
            "camera": [0.0, 1.2, -0.9]}

    # Three bulbs in place, each with its light, pass.
    def test_every_bulb_has_its_light(self):
        boxes = [box((465.0, 220.0, 238.0), 4.0), box((490.0, 220.0, 238.0), 4.0), box((515.0, 220.0, 238.0), 4.0)]
        lights = [("a", (465.0, 220.0, 238.0)), ("b", (490.0, 220.0, 238.0)), ("c", (515.0, 220.0, 238.0)),
                  ("far", (100.0, 100.0, 250.0))]
        placed = lab.place_lamp(self.LAMP, boxes, lights)
        self.assertEqual(placed["held"], [["a"], ["b"], ["c"]])
        self.assertEqual(placed["outside"], [])
        entry = lab.lamp_entry(placed, "lamp-three.png", 240.0, 60.0)
        self.assertTrue(entry["passed"], entry["note"])

    # One light for three bulbs, sitting above them on the bar: two bulbs are dark and the light is outside.
    def test_one_light_on_the_bar(self):
        boxes = [box((465.0, 220.0, 238.0), 4.0), box((490.0, 220.0, 238.0), 4.0), box((515.0, 220.0, 238.0), 4.0)]
        placed = lab.place_lamp(self.LAMP, boxes, [("bar", (490.0, 220.0, 251.0))])
        entry = lab.lamp_entry(placed, "lamp-three.png", 240.0, 60.0)
        self.assertFalse(entry["passed"])
        self.assertEqual(entry["without_light"], 3)
        self.assertEqual(entry["lights_outside"], ["bar"])

    # A pendant hanging upside down has its bulb far from where the lab expects it.
    def test_bulb_not_where_expected(self):
        boxes = [box((465.0, 220.0, 275.0), 4.0)]
        placed = lab.place_lamp(self.LAMP, boxes, [])
        entry = lab.lamp_entry(placed, None, 0.0, 0.0)
        self.assertEqual(entry["missing"], 3)
        self.assertFalse(entry["passed"])

    # A dim bulb fails even when everything is in place.
    def test_dim_bulb(self):
        boxes = [box((465.0, 220.0, 238.0), 4.0), box((490.0, 220.0, 238.0), 4.0), box((515.0, 220.0, 238.0), 4.0)]
        lights = [("a", (465.0, 220.0, 238.0)), ("b", (490.0, 220.0, 238.0)), ("c", (515.0, 220.0, 238.0))]
        entry = lab.lamp_entry(lab.place_lamp(self.LAMP, boxes, lights), "lamp-three.png", 90.0, 80.0)
        self.assertFalse(entry["passed"])

    # Every lamp of the lab can be placed from its own file.
    def test_lab_file(self):
        with open(LAMPS_FILE, encoding="utf-8") as handle:
            lamps = json.load(handle)["lamps"]
        for lamp in lamps:
            boxes = [box([v * lab.CM for v in bulb["centre"]], 2.0) for bulb in lamp["bulbs"]]
            lights = [(str(i), tuple(v * lab.CM for v in bulb["centre"])) for i, bulb in enumerate(lamp["bulbs"])]
            placed = lab.place_lamp(lamp, boxes, lights)
            self.assertTrue(lab.lamp_entry(placed, "x.png", 255.0, 10.0)["passed"], lamp["item"])


if __name__ == "__main__":
    unittest.main()
