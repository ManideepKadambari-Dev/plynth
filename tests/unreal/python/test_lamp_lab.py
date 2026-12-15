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


# What a glowing bulb measures: bright at night, bright by its glow alone, dark with its glow off.
GLOWING = (255.0, 250.0, 15.0)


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
    # A point straight ahead shows in the middle of the picture, one to the camera's right (Unreal's y when looking
    # along x) right of it, one above it higher up, and one behind the camera nowhere.
    def test_project(self):
        eye, target = (0.0, 0.0, 0.0), (100.0, 0.0, 0.0)
        focal = 640.0 / lab.math.tan(lab.math.radians(lab.FIELD_OF_VIEW) / 2.0)
        x, y = lab.project((100.0, 0.0, 0.0), eye, target)
        self.assertAlmostEqual(x, 639.5)
        self.assertAlmostEqual(y, 359.5)
        x, y = lab.project((100.0, 10.0, 0.0), eye, target)
        self.assertAlmostEqual(x, 639.5 + 0.1 * focal)
        x, y = lab.project((100.0, 0.0, 10.0), eye, target)
        self.assertAlmostEqual(y, 359.5 - 0.1 * focal)
        self.assertIsNone(lab.project((-10.0, 0.0, 0.0), eye, target))

    # A camera looking up from below at an angle, as the lab's do, sees its target in the middle, and a bulb beside
    # the target to the side it is on.
    def test_project_looking_up(self):
        target = (465.0, 220.0, 238.0)
        eye = (465.0, 340.0, 148.0)
        x, y = lab.project(target, eye, target)
        self.assertAlmostEqual(x, 639.5)
        self.assertAlmostEqual(y, 359.5)
        # Looking along minus y, the camera's right is plus x.
        x, _ = lab.project((440.0, 220.0, 238.0), eye, target)
        self.assertLess(x, 639.5 - 100.0)
        _, y = lab.project((465.0, 220.0, 250.0), eye, target)
        self.assertLess(y, 359.5)

    # A bulb off the middle of the picture is measured where it shows, not at the middle: a picture with a bright
    # square where the bulb's box shows and a dark middle reads bright for the bulb.
    def test_bulb_measured_where_it_shows(self):
        width, height, view = 64, 36, 40.0
        eye, target = (0.0, 0.0, 0.0), (100.0, 0.0, 0.0)
        bulb = box((100.0, 20.0, 5.0), 3.0)
        middle, across, down = lab.projected_box(bulb, eye, target, width, height, view)
        rows = [[(250, 250, 250) if abs(x - middle[0]) <= across / 2.0 and abs(y - middle[1]) <= down / 2.0
                 else (10, 10, 10) for x in range(width)] for y in range(height)]
        self.assertLess(lab.disc_brightness(width, height, rows, ((width - 1) / 2.0, (height - 1) / 2.0), 1.5), 50.0)
        self.assertGreater(lab.bulb_brightness(width, height, rows, bulb, eye, target, view), lab.BULB_BRIGHT)

    # A bulb outside the picture or behind the camera has no measure.
    def test_bulb_not_in_picture(self):
        rows = [[(250, 250, 250)] * 64 for _ in range(36)]
        eye, target = (0.0, 0.0, 0.0), (100.0, 0.0, 0.0)
        self.assertIsNone(lab.bulb_brightness(64, 36, rows, box((100.0, 300.0, 0.0), 3.0), eye, target))
        self.assertIsNone(lab.bulb_brightness(64, 36, rows, box((-100.0, 0.0, 0.0), 3.0), eye, target))

    # A glowing bulb beside a wall its light makes as bright passes: the wall round it does not count, its glow does.
    def test_bulb_by_a_lit_wall(self):
        self.assertIsNone(lab.bulb_fault(255.0, 255.0, 20.0))

    # A bulb that is bright only because light falls on it fails: dim by its glow alone, or as bright with it off.
    def test_bulb_without_glow(self):
        self.assertIn("glow alone", lab.bulb_fault(255.0, 40.0, 30.0))
        self.assertIn("glow off", lab.bulb_fault(255.0, 255.0, 200.0))

    # A bulb dim at night or out of a picture fails.
    def test_dim_or_unseen_bulb(self):
        self.assertIn("dim at night", lab.bulb_fault(90.0, 255.0, 10.0))
        self.assertEqual(lab.bulb_fault(None, 255.0, 10.0), "not in the picture")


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
        entry = lab.lamp_entry(placed, {}, [GLOWING] * 3)
        self.assertTrue(entry["passed"], entry["note"])
        self.assertEqual([bulb["centre"][0] for bulb in entry["measured"]], [465.0, 490.0, 515.0])

    # One light for three bulbs, sitting above them on the bar: two bulbs are dark and the light is outside.
    def test_one_light_on_the_bar(self):
        boxes = [box((465.0, 220.0, 238.0), 4.0), box((490.0, 220.0, 238.0), 4.0), box((515.0, 220.0, 238.0), 4.0)]
        placed = lab.place_lamp(self.LAMP, boxes, [("bar", (490.0, 220.0, 251.0))])
        entry = lab.lamp_entry(placed, {}, [GLOWING] * 3)
        self.assertFalse(entry["passed"])
        self.assertEqual(entry["without_light"], 3)
        self.assertEqual(entry["lights_outside"], ["bar"])

    # A pendant hanging upside down has its bulb far from where the lab expects it.
    def test_bulb_not_where_expected(self):
        boxes = [box((465.0, 220.0, 275.0), 4.0)]
        placed = lab.place_lamp(self.LAMP, boxes, [])
        entry = lab.lamp_entry(placed, {}, [None] * 3)
        self.assertEqual(entry["missing"], 3)
        self.assertFalse(entry["passed"])

    # One bulb that does not glow fails the lamp even when everything is in place, and the note names it.
    def test_one_bulb_without_glow(self):
        boxes = [box((465.0, 220.0, 238.0), 4.0), box((490.0, 220.0, 238.0), 4.0), box((515.0, 220.0, 238.0), 4.0)]
        lights = [("a", (465.0, 220.0, 238.0)), ("b", (490.0, 220.0, 238.0)), ("c", (515.0, 220.0, 238.0))]
        placed = lab.place_lamp(self.LAMP, boxes, lights)
        entry = lab.lamp_entry(placed, {}, [GLOWING, (240.0, 30.0, 20.0), GLOWING])
        self.assertFalse(entry["passed"])
        self.assertIn("bulb 2", entry["note"])
        self.assertEqual([bulb["note"] == "ok" for bulb in entry["measured"]], [True, False, True])

    # One box for the whole lamp, as when the bulb slot's triangles take in the bar too, stands for one bulb only and
    # is too big to be a bulb, so the lamp fails instead of three bulbs sharing it.
    def test_one_box_for_three_bulbs(self):
        whole = ([460.0, 214.0, 234.0], [520.0, 226.0, 280.0])
        lights = [("a", (465.0, 220.0, 238.0)), ("b", (490.0, 220.0, 238.0)), ("c", (515.0, 220.0, 238.0))]
        placed = lab.place_lamp(self.LAMP, [whole], lights)
        self.assertEqual(sum(1 for found in placed["found"] if found is not None), 1)
        entry = lab.lamp_entry(placed, {}, [GLOWING] * 3)
        self.assertFalse(entry["passed"])
        self.assertEqual(entry["missing"], 2)
        self.assertEqual(entry["too_big"], 1)

    # Each found bulb goes to the expected bulb nearest it, even when another expected bulb comes first in the list.
    def test_nearest_bulb_wins(self):
        boxes = [box((490.0, 220.0, 238.0), 4.0)]
        placed = lab.place_lamp(self.LAMP, boxes, [])
        self.assertEqual([found is not None for found in placed["found"]], [False, True, False])

    # A box a little bigger than the lab's bulb is still the bulb; one much bigger is not.
    def test_too_big(self):
        size = [0.08, 0.08, 0.08]
        self.assertFalse(lab.too_big(box((0.0, 0.0, 0.0), 5.0), size))
        self.assertTrue(lab.too_big(box((0.0, 0.0, 0.0), 8.0), size))
        self.assertFalse(lab.too_big(([0.0, 0.0, 0.0], [3.0, 116.0, 3.0]), [1.16, 0.03, 0.03]))

    # Every lamp of the lab can be placed from its own file.
    def test_lab_file(self):
        with open(LAMPS_FILE, encoding="utf-8") as handle:
            lamps = json.load(handle)["lamps"]
        for lamp in lamps:
            boxes = [([(c - h / 2.0) * lab.CM for c, h in zip(bulb["centre"], bulb["size"])],
                      [(c + h / 2.0) * lab.CM for c, h in zip(bulb["centre"], bulb["size"])]) for bulb in lamp["bulbs"]]
            lights = [(str(i), tuple(v * lab.CM for v in bulb["centre"])) for i, bulb in enumerate(lamp["bulbs"])]
            placed = lab.place_lamp(lamp, boxes, lights)
            entry = lab.lamp_entry(placed, {}, [GLOWING] * len(lamp["bulbs"]))
            self.assertTrue(entry["passed"], "%s: %s" % (lamp["item"], entry["note"]))


if __name__ == "__main__":
    unittest.main()
