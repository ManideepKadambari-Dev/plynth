"""The layout and UV rules of texture atlases and trim sheets of issues 121 and 122 without Blender: pages that never
scale a picture, UVs that land on the same texel as before, and the pixels of a page. Run:
python -I blender/tests/plain/run_plain_tests.py test_export_sheet_rules.py
"""
import os
import sys
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

from plynth.exporting import sheet_rules as rules  # noqa: E402


# Returns a picture whose every pixel differs, so a moved or scaled picture shows in the page.
def ramp(width, height, channels=3, dtype=np.uint8):
    values = (np.arange(width * height * channels) * 7 + 3) % (256 if dtype == np.uint8 else 65536)
    return values.astype(dtype).reshape(height, width, channels)


class Layout(unittest.TestCase):
    # A page is a power of two on both sides and holds every picture at its own size without overlap.
    def test_pack_keeps_sizes_and_does_not_overlap(self):
        sizes = [("a", 1040, 1040), ("b", 528, 528), ("c", 528, 528), ("d", 272, 272), ("e", 1040, 528)]
        pages = rules.pack_rects(sizes)
        placed = 0
        for page in pages:
            self.assertEqual(page["width"], rules.pow2_up(page["width"]))
            self.assertEqual(page["height"], rules.pow2_up(page["height"]))
            boxes = []
            for key, (x, y) in page["places"].items():
                w, h = next((w, h) for k, w, h in sizes if k == key)
                self.assertLessEqual(x + w, page["width"])
                self.assertLessEqual(y + h, page["height"])
                boxes.append((x, y, x + w, y + h))
                placed += 1
            for i, a in enumerate(boxes):
                for b in boxes[i + 1:]:
                    self.assertTrue(a[2] <= b[0] or b[2] <= a[0] or a[3] <= b[1] or b[3] <= a[1])
        self.assertEqual(placed, len(sizes))

    # Pictures that do not fit one page of the largest side go on more pages, and none is made smaller.
    def test_pack_splits_pages_instead_of_shrinking(self):
        sizes = [("p%d" % i, 2064, 2064) for i in range(6)]
        pages = rules.pack_rects(sizes, max_side=4096)
        self.assertGreater(len(pages), 1)
        for page in pages:
            self.assertLessEqual(page["width"], 4096)
            self.assertLessEqual(page["height"], 4096)
        self.assertEqual(sum(len(p["places"]) for p in pages), 6)

    # A picture larger than the largest side gets a page that holds it whole.
    def test_pack_grows_for_a_huge_picture(self):
        pages = rules.pack_rects([("big", 8208, 8208)], max_side=8192)
        self.assertEqual(len(pages), 1)
        self.assertGreaterEqual(pages[0]["width"], 8208)
        self.assertGreaterEqual(pages[0]["height"], 8208)

    # The same pictures always give the same pages.
    def test_pack_is_repeatable(self):
        sizes = [("x%d" % i, 100 + 16 * (i % 5), 90 + 16 * (i % 3)) for i in range(20)]
        self.assertEqual(rules.pack_rects(sizes), rules.pack_rects(list(reversed(sizes))))

    # Rows stack from the top without overlap, and too many rows start a second sheet.
    def test_stack_rows(self):
        sheets = rules.stack_rows([("a", 600), ("b", 600), ("c", 300)], max_side=1024)
        self.assertEqual(len(sheets), 2)
        for sheet in sheets:
            spans = sorted((y, y + next(h for k, h in (("a", 600), ("b", 600), ("c", 300)) if k == key))
                           for key, y in sheet["places"].items())
            for first, second in zip(spans, spans[1:]):
                self.assertLessEqual(first[1], second[0])
            self.assertGreaterEqual(sheet["height"], spans[-1][1])


class AtlasUv(unittest.TestCase):
    # A face moved by a whole number lands on the same texel on the page as the picture had before.
    def test_atlas_uv_lands_on_the_same_texel(self):
        picture = ramp(32, 16)
        page = rules.empty_page(128, 64, 3, 8, picture)
        place = (40, 8)
        rules.blit_atlas(page, picture, place)
        uv = np.array([[0.25, 0.5], [0.75, 0.25], [2.25, 1.5], [2.75, 1.25]])
        starts = np.array([0, 2])
        counts = np.array([2, 2])
        low, high, shift = rules.face_ranges(uv, starts)
        self.assertTrue(rules.atlas_fits(low, high, shift))
        out = rules.atlas_uv(uv, starts, counts, shift, (32, 16), place, (128, 64))
        for corner in range(4):
            u, v = uv[corner] - np.repeat(shift, counts, axis=0)[corner]
            column = int(u * 32)
            row_from_bottom = int(v * 16)
            row = 16 - 1 - row_from_bottom
            expected = picture[row, column]
            pu, pv = out[corner]
            page_column = int(pu * 128)
            page_row = 64 - 1 - int(pv * 64)
            self.assertTrue(np.array_equal(page[page_row, page_column], expected), (corner, page_row, page_column))

    # A face that spans a repeat of the picture does not fit an atlas.
    def test_atlas_rejects_a_face_across_a_repeat(self):
        uv = np.array([[0.5, 0.0], [1.5, 0.0], [1.5, 0.5], [0.5, 0.5]])
        low, high, shift = rules.face_ranges(uv, np.array([0]))
        self.assertFalse(rules.atlas_fits(low, high, shift))

    # The padding repeats the picture's own edge, so a lookup just outside it reads the edge colour.
    def test_atlas_padding_is_the_edge(self):
        picture = ramp(8, 8)
        page = rules.empty_page(64, 64, 3, 8, picture)
        rules.blit_atlas(page, picture, (16, 16))
        self.assertTrue(np.array_equal(page[16 + rules.ATLAS_PAD - 1, 16 + rules.ATLAS_PAD],
                                       picture[0, 0]))
        self.assertTrue(np.array_equal(page[16 + rules.ATLAS_PAD + 8, 16 + rules.ATLAS_PAD + 2], picture[7, 2]))


class TrimUv(unittest.TestCase):
    # The band of rows a trim uses is found from its faces and cut to them, never more than the picture.
    def test_band(self):
        self.assertEqual(rules.trim_band(0.25, 0.5, 64), (16, 16))
        self.assertIsNone(rules.trim_band(0.0, 1.5, 64))
        first, rows = rules.trim_band(0.0, 1.0, 64)
        self.assertEqual((first, rows), (0, 64))

    # A trim UV lands on the same texel of the sheet as of the picture, along any length in U, and the rows around
    # the band are the picture's true neighbours.
    def test_trim_uv_lands_on_the_same_texel(self):
        picture = ramp(64, 64)
        first, rows = rules.trim_band(0.25, 0.5, 64)
        pad = rules.TRIM_PAD
        sheet = rules.empty_page(64, 128, 3, 8, picture)
        place = 40
        rules.blit_band(sheet, picture, place, first, rows)
        uv = np.array([[0.1, 0.3], [3.7, 0.3], [3.7, 0.45], [0.1, 0.45]])
        counts = np.array([4])
        low, high, shift = rules.face_ranges(uv, np.array([0]))
        out = rules.trim_uv(uv, counts, shift, 64, first, rows, place, 128)
        for corner in range(4):
            u, v = uv[corner]
            column = int((u % 1.0) * 64)
            expected = picture[64 - 1 - int(v * 64), column]
            pu, pv = out[corner]
            got = sheet[128 - 1 - int(pv * 128), int((pu % 1.0) * 64)]
            self.assertTrue(np.array_equal(got, expected), corner)
        above = sheet[place + 0]
        row_above = (first + rows + pad - 1) % 64
        self.assertTrue(np.array_equal(above, picture[64 - 1 - row_above]))

    # A band at the top of a picture takes its padding from the bottom rows, as the picture repeats.
    def test_band_wraps_at_the_edge(self):
        picture = ramp(16, 16)
        sheet = rules.empty_page(16, 64, 3, 8, picture)
        first, rows = rules.trim_band(0.0, 0.25, 16)
        rules.blit_band(sheet, picture, 0, first, rows)
        band = rows + 2 * rules.TRIM_PAD
        bottom_row_of_band = sheet[band - 1]
        wrapped = (first - rules.TRIM_PAD) % 16
        self.assertTrue(np.array_equal(bottom_row_of_band, picture[16 - 1 - wrapped]))


class PageFormat(unittest.TestCase):
    # A page holds an alpha when one picture has it and 16 bits when one has them, and nothing is lost either way.
    def test_format_and_normalise(self):
        rgb8 = ramp(4, 4, 3)
        rgba16 = ramp(4, 4, 4, np.uint16)
        channels, bits = rules.page_format([rgb8, rgba16])
        self.assertEqual((channels, bits), (4, 16))
        again = rules.normalise(rgb8, channels, bits)
        self.assertEqual(again.dtype, np.uint16)
        self.assertTrue(np.array_equal(again[:, :, :3], rgb8.astype(np.uint16) * 257))
        self.assertTrue(np.all(again[:, :, 3] == 65535))
        grey = rules.normalise(ramp(4, 4, 1), 3, 8)
        self.assertTrue(np.array_equal(grey[:, :, 0], grey[:, :, 2]))


if __name__ == "__main__":
    unittest.main()
