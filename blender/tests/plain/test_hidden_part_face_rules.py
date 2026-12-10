"""The hidden face rules for items without Blender. Run: python -I blender/tests/plain/run_plain_tests.py
test_hidden_part_face_rules.py
"""
import os
import sys
import unittest

try:
    import numpy as np
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
for folder in (HERE, os.path.abspath(os.path.join(HERE, "..", ".."))):
    if folder not in sys.path:
        sys.path.insert(0, folder)

from plynth.exporting import hidden_faces as hf  # noqa: E402
from plynth.exporting import hidden_part_faces as hp  # noqa: E402
from test_hidden_face_rules import BOX_FACES, BOX_NAMES, box, make_part  # noqa: E402


# Returns the triangles and unit normals of the building made of the given box parts.
def shell_of(*parts):
    world = hf.build_world(list(parts))
    return world.tris, hp.triangle_normals(world.tris)[0]


# Returns the names of the faces of an item part that are hidden against the shell.
def hidden_names(item, shell):
    tris, normals = shell
    found = hp.hidden_polygons(item, tris, normals)
    return sorted(BOX_NAMES[i] for i in np.flatnonzero(found))


class HiddenPartFaceTests(unittest.TestCase):
    # A box standing on a floor loses its underside, and only that.
    def test_underside_on_floor(self):
        shell = shell_of(box((-2, -2, -0.2), (4, 4, 0.0), "floor"))
        self.assertEqual(hidden_names(box((0, 0, 0), (1, 1, 1), "item"), shell), ["bottom"])

    # A box a centimetre above the floor keeps every face.
    def test_hovering_keeps_faces(self):
        shell = shell_of(box((-2, -2, -0.2), (4, 4, 0.0), "floor"))
        self.assertEqual(hidden_names(box((0, 0, 0.01), (1, 1, 1.01), "item"), shell), [])

    # A box half over the edge of the floor keeps its underside.
    def test_half_over_edge(self):
        shell = shell_of(box((-2, -2, -0.2), (0.5, 4, 0.0), "floor"))
        self.assertEqual(hidden_names(box((0, 0, 0), (1, 1, 1), "item"), shell), [])

    # A picture against a wall loses its back; the wall's faces are not touched by this rule.
    def test_back_on_wall(self):
        shell = shell_of(box((0, 0, 0), (4, 0.2, 3), "walls"))
        self.assertEqual(hidden_names(box((1, -0.05, 1), (2, 0.0, 2), "item"), shell), ["back"])

    # An open model (a box with no bottom) is never touched.
    def test_open_model_stays(self):
        shell = shell_of(box((-2, -2, -0.2), (4, 4, 0.0), "floor"))
        vertices = box((0, 0, 0), (1, 1, 1), "item")["vertices"]
        faces = [f for number, f in enumerate(BOX_FACES) if BOX_NAMES[number] != "top"]
        open_box = make_part(vertices, faces, "item")
        self.assertEqual(hp.hidden_polygons(open_box, *shell).sum(), 0)

    # A closed box with its normals turned inward is never touched.
    def test_inside_out_stays(self):
        shell = shell_of(box((-2, -2, -0.2), (4, 4, 0.0), "floor"))
        vertices = box((0, 0, 0), (1, 1, 1), "item")["vertices"]
        flipped = make_part(vertices, [list(reversed(f)) for f in BOX_FACES], "item")
        self.assertEqual(hp.hidden_polygons(flipped, *shell).sum(), 0)

    # A face of a translucent material is neither removed nor does it matter to the others.
    def test_translucent_stays(self):
        shell = shell_of(box((-2, -2, -0.2), (4, 4, 0.0), "floor"))
        item = box((0, 0, 0), (1, 1, 1), "item", eligible=[False] + [True] * 5)
        self.assertEqual(hidden_names(item, shell), [])

    # Two floor boxes side by side cover an underside that lies across their seam.
    def test_two_pieces_cover(self):
        shell = shell_of(box((-2, -2, -0.2), (0.5, 4, 0.0), "floor"), box((0.5, -2, -0.2), (4, 4, 0.0), "floor"))
        self.assertEqual(hidden_names(box((0, 0, 0), (1, 1, 1), "item"), shell), ["bottom"])

    # A seam with a hole of a few centimetres between the pieces keeps the underside.
    def test_gap_between_pieces(self):
        shell = shell_of(box((-2, -2, -0.2), (0.5, 4, 0.0), "floor"), box((0.53, -2, -0.2), (4, 4, 0.0), "floor"))
        self.assertEqual(hidden_names(box((0, 0, 0), (1, 1, 1), "item"), shell), [])


if __name__ == "__main__":
    unittest.main()
