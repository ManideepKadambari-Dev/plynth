"""The name cutting for long project folders, without Blender.
Run: python -I blender/tests/plain/run_plain_tests.py test_path_fit.py
"""
import os
import sys
import unittest

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

from plynth import pathfit  # noqa: E402


# Returns an absolute folder path of exactly this many characters.
def folder_of(length):
    root = os.path.abspath(os.sep)
    return root + "f" * (length - len(root))


class PathFitTests(unittest.TestCase):
    def test_a_name_that_fits_is_unchanged(self):
        folder = folder_of(100)
        name = "Brick_BaseColor_" + "x" * 40 + ".png"
        self.assertEqual(pathfit.fit_name(folder, name), name)

    def test_the_edge_keeps_its_name_and_one_more_is_cut(self):
        stem = "s" * 80
        folder = folder_of(pathfit.MAX_PATH - len(stem) - 4 - 1)
        self.assertEqual(pathfit.fit_stem(folder, stem, ".png"), stem)
        longer = folder_of(len(folder) + 1)
        cut = pathfit.fit_stem(longer, stem, ".png")
        self.assertNotEqual(cut, stem)
        self.assertLessEqual(len(longer) + 1 + len(cut) + 4, pathfit.MAX_PATH)

    def test_a_cut_name_fits_and_two_long_names_stay_apart(self):
        folder = folder_of(200)
        first = pathfit.fit_name(folder, "m" * 90 + "_a.png")
        second = pathfit.fit_name(folder, "m" * 90 + "_b.png")
        self.assertNotEqual(first, second)
        for name in (first, second):
            self.assertTrue(name.endswith(".png"))
            self.assertLessEqual(len(folder) + 1 + len(name), pathfit.MAX_PATH)

    def test_a_name_is_never_cut_below_the_shortest_stem(self):
        folder = folder_of(250)
        cut = pathfit.fit_stem(folder, "z" * 100, ".png")
        self.assertEqual(len(cut), pathfit.SHORTEST_STEM)


if __name__ == "__main__":
    unittest.main()
