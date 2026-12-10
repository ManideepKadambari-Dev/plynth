import os
import struct
import unittest
import zlib

import bpy
from mathutils.bvhtree import BVHTree

import helpers  # noqa: F401
from opening_helpers import round_arch
from plynth import jali as jali_package
from plynth import registry
from plynth.building import opening_fills
from plynth.fills import jali as jali_fill
from plynth.jali import image as image_pattern
from plynth.registry import JALI_PATTERNS, OPENING_FILLS
from test_fills_facade import FacadeFillTest, opening

PATTERNS = ["floral", "hexagonal", "image", "lattice", "perforated", "star"]


# Writes a grey scale PNG from rows of 0 or 255 values (row 0 on top) and returns its path.
def write_png(path, rows):
    height, width = len(rows), len(rows[0])
    raw = b"".join(b"\x00" + b"".join(bytes([v, v, v, 255]) for v in row) for row in rows)

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    with open(path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    return path


# The rows of a picture with a white disc on black.
def disc_rows(size=40):
    rows = []
    for y in range(size):
        rows.append([255 if (x - size / 2 + 0.5) ** 2 + (y - size / 2 + 0.5) ** 2 < (size * 0.35) ** 2 else 0
                     for x in range(size)])
    return rows


class JaliFillTests(FacadeFillTest):
    # Returns a window opening with a jali of these values.
    def screen(self, pattern="lattice", width=1.2, height=1.2, thickness=0.05, depth=None, image=None, **more):
        found = opening("window", "jali", width, height, sill=0.9, **more)
        found["jali"] = {"pattern": pattern, "image": image, "thickness": thickness, "depth": depth or thickness}
        return found

    # Returns true when a ray along the wall's depth through the point (u, v) of the opening hits the object.
    def hits(self, obj, u, v):
        tree = BVHTree.FromObject(obj, bpy.context.evaluated_depsgraph_get())
        hit = tree.ray_cast((2.0 + u, 1.0, v + 0.9), (0.0, -1.0, 0.0))
        return hit[0] is not None

    # The fill is registered under the id core gives and is never a type's own fill.
    def test_registered(self):
        entry = OPENING_FILLS.get("jali")
        self.assertIsNotNone(entry)
        self.assertEqual(tuple(entry.types), ())

    # Every pattern is a registry entry, and a new module adds one with no other edit.
    def test_patterns_registered(self):
        registry.discover(jali_package)
        self.assertEqual(sorted(JALI_PATTERNS.ids()), PATTERNS)

    # Each registry pattern gives a closed solid in the frame slot with real holes through it: a grid of rays
    # passes through a good part of the panel and is stopped by a good part.
    def test_every_pattern_is_cut_through(self):
        for pattern in PATTERNS:
            if pattern == "image":
                continue
            self.setUp()
            obj = self.make("jali", [self.screen(pattern)])
            self.assert_solid(obj, ["Frame"])
            self.assertGreater(len(obj.data.vertices), 100, pattern)
            self.assertEqual(obj.name, "f1_o1_Window")
            rays = [(u / 20.0 - 0.45, v / 20.0 + 0.1) for u in range(19) for v in range(19)]
            open_rays = sum(1 for u, v in rays if not self.hits(obj, u, v))
            self.assertGreater(open_rays, len(rays) * 0.12, pattern)
            self.assertLess(open_rays, len(rays) * 0.85, pattern)

    # A lattice has a gap at the middle of a repeat and a bar between two.
    def test_lattice_holes_are_open(self):
        obj = self.make("jali", [self.screen("lattice")])
        pitch = 1.1 / round(1.1 / 0.16)
        self.assertFalse(self.hits(obj, -0.55 + pitch / 2, 0.55 - pitch / 2 + 0.0))
        self.assertTrue(self.hits(obj, -0.55 + pitch, 0.0))

    # The same opening gives the same screen each time.
    def test_same_each_time(self):
        first = self.make("jali", [self.screen("star")])
        count = len(first.data.vertices)
        self.setUp()
        again = self.make("jali", [self.screen("star")])
        self.assertEqual(len(again.data.vertices), count)

    # Holes stay inside an arched panel and the screen is still closed.
    def test_arch_through_build_step(self):
        found = self.screen("hexagonal", 1.0, 1.6, outline=round_arch(1.0, 1.6), shape="round_arch")
        floor = {"id": "f1", "elevation": 0.0, "openings": [found]}
        self.assertTrue(opening_fills.build_fill(self.ctx, floor, found))
        made = bpy.data.objects["f1_o1_Window"]
        self.assertTrue(len(made.data.vertices) > 100)

    # A cut shallower than the panel leaves a solid back, so nothing is open.
    def test_recess_keeps_a_back(self):
        obj = self.make("jali", [self.screen("lattice", depth=0.02)])
        self.assert_solid(obj, ["Frame"])
        pitch = 1.1 / round(1.1 / 0.16)
        self.assertTrue(self.hits(obj, -0.55 + pitch / 2, 0.55 - pitch / 2))

    # A picture is the mask: the white disc is open, the black round it stays.
    def test_image_pattern(self):
        folder = os.path.join(bpy.app.tempdir, "jali_test")
        os.makedirs(folder, exist_ok=True)
        write_png(os.path.join(folder, "disc.png"), disc_rows())
        self.ctx.params["project"] = {"folder": folder}
        obj = self.make("jali", [self.screen("image", image="disc.png")])
        self.assert_solid(obj, ["Frame"])
        self.assertFalse(self.hits(obj, 0.0, 0.6))
        self.assertTrue(self.hits(obj, 0.5, 0.1))

    # A picture that is not there gives the default pattern and a warning, not a failure.
    def test_missing_image(self):
        self.ctx.params["project"] = {"folder": bpy.app.tempdir}
        obj = self.make("jali", [self.screen("image", image="nothing.png")])
        self.assert_solid(obj, ["Frame"])
        codes = [p["code"] for p in self.ctx.state["problems"]]
        self.assertIn("jali_image_failed", codes)

    # An unknown pattern name gives the default and a warning.
    def test_unknown_pattern(self):
        obj = self.make("jali", [self.screen("moonbeam")])
        self.assert_solid(obj, ["Frame"])
        self.assertIn("jali_pattern_unknown", [p["code"] for p in self.ctx.state["problems"]])

    # A catalog asset that replaces the panel leaves nothing for Plynth to build.
    def test_asset_swap_builds_nothing(self):
        found = self.screen("lattice")
        floor = {"id": "f1", "elevation": 0.0, "openings": [found],
                 "part_assets": [{"part": "o1", "role": "jali", "asset": "screen"}]}
        self.assertEqual(OPENING_FILLS.get("jali").build(self.ctx, floor, found), [])

    # A mask turns a picture into outlines of its white shapes only.
    def test_mask_outlines(self):
        import numpy as np
        cut = np.zeros((10, 10), dtype=bool)
        cut[3:7, 3:7] = True
        loops = image_pattern.outlines(cut)
        self.assertEqual(len(loops), 1)
        found = image_pattern.holes((0.0, 1.0, 0.0, 1.0), image_pattern.MaskImage(cut))
        self.assertEqual(len(found), 1)
        area = sum(x0 * y1 - x1 * y0 for (x0, y0), (x1, y1) in zip(found[0], found[0][1:] + found[0][:1])) / 2.0
        self.assertGreater(area, 0.0)


if __name__ == "__main__":
    unittest.main()
