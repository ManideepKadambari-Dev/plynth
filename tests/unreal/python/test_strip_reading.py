import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

fake_unreal.install()

from plynth_unreal import screenshot  # noqa: E402


# Returns the two triangles of a flat strip piece lying on the z plane, length by width centimetres.
def piece(x, y, z, length, width):
    a, b, c, d = (x, y, z), (x + length, y, z), (x + length, y + width, z), (x, y + width, z)
    return [[a, b, c], [a, c, d]]


class StripReadingTests(unittest.TestCase):
    # Two separate strips are found as two pieces, the bigger one first, each with only its own triangles.
    def test_separate_strips_are_separate_pieces(self):
        triangles = piece(0, 0, 0, 900, 2) + piece(0, 500, 0, 200, 2)
        pieces = screenshot.strip_pieces(triangles)
        self.assertEqual(len(pieces), 2)
        self.assertEqual(len(pieces[0][2]), 2)
        self.assertEqual(len(pieces[1][2]), 2)
        self.assertGreater(screenshot.area(pieces[0][2][0]), screenshot.area(pieces[1][2][0]))

    # No more than STRIP_PIECES pieces are asked for, however many strips the building has.
    def test_piece_count_is_limited(self):
        triangles = []
        for index in range(screenshot.STRIP_PIECES + 5):
            triangles += piece(0, index * 100, 0, 50, 2)
        self.assertEqual(len(screenshot.strip_pieces(triangles)), screenshot.STRIP_PIECES)

    # Every piece gets camera spots on both sides of its face, so a strip whose front faces into a cornice is
    # still seen from the free side.
    def test_each_piece_has_views_on_both_sides(self):
        original = screenshot.camera_rotation
        screenshot.camera_rotation = lambda out, along, eye, point: out
        try:
            views = []
            for centre, along, found in screenshot.strip_pieces(piece(0, 0, 0, 900, 2) + piece(0, 500, 0, 200, 2)):
                views.append(screenshot.piece_views(centre, along, found))
        finally:
            screenshot.camera_rotation = original
        self.assertEqual([len(v) for v in views], [2, 2])
        for spots in views:
            heights = sorted(eye[2] for eye, _ in spots)
            self.assertLess(heights[0], 0.0)
            self.assertGreater(heights[1], 0.0)


if __name__ == "__main__":
    unittest.main()
