"""The rules of the lossless mesh cuts of issue 182 without Blender: equal slots merged, exact copies of a face
found, layers at the end that nothing reads, and when two placed copies may share one mesh. Run:
python -I blender/tests/plain/run_plain_tests.py test_export_lighten_rules.py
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

from plynth.exporting import lighten_rules as rules  # noqa: E402


# Returns the corner points, starts, totals and slots of faces given as lists of points.
def faces_of(faces, slots):
    points, starts, totals = [], [], []
    for face in faces:
        starts.append(len(points))
        totals.append(len(face))
        points.extend(face)
    return np.array(points, dtype=np.float64), starts, totals, slots


A, B, C, D = (0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 1.0, 0.0), (0.0, 1.0, 0.0)


class Slots(unittest.TestCase):
    # Slots with equal prints go into the first of them; a slot that must stay keeps its number.
    def test_merge_targets(self):
        prints = [{"a": 1}, {"b": 2}, {"a": 1}, None, {"b": 2}]
        self.assertEqual(rules.merge_targets(prints), [0, 1, 0, 3, 1])

    # Faces follow their slot into its target.
    def test_remap(self):
        self.assertEqual(rules.remap_slots([0, 1, 2, 4, 9], [0, 1, 0, 3, 1]).tolist(), [0, 1, 0, 1, 1])


class Layers(unittest.TestCase):
    # Only layers at the end go, so the others keep their numbers; Plynth's own layers and named ones stay.
    def test_trailing_unused(self):
        self.assertEqual(rules.trailing_unused(["UVMap", "Extra", "Old"], set()), ["Old", "Extra"])
        self.assertEqual(rules.trailing_unused(["Spare", "UVMap"], set()), [])
        self.assertEqual(rules.trailing_unused(["UVMap", "Detail", "Old"], {"Old"}), [])
        self.assertEqual(rules.trailing_unused(["Col", "Plynth_Weathering"], set()), [])
        self.assertEqual(rules.trailing_unused(["Plynth_Weathering", "Col"], set()), ["Col"])
        self.assertEqual(rules.trailing_unused(["Plynth_Weathering", "Col"], set(), ["Col"]), [])
        self.assertEqual(rules.trailing_unused(["Col", "Spare"], set(), ["Col"]), ["Spare"])


class Duplicates(unittest.TestCase):
    # A face repeated with the same points, turning order (from any start) and slot is found; the first stays.
    def test_copy_found(self):
        points, starts, totals, slots = faces_of([[A, B, C, D], [C, D, A, B], [A, B, C]], [0, 0, 0])
        self.assertEqual(rules.duplicate_faces(points, starts, totals, slots), [1])

    # A back face (turned the other way), another slot or other UVs are not copies.
    def test_not_copies(self):
        points, starts, totals, slots = faces_of([[A, B, C, D], [D, C, B, A]], [0, 0])
        self.assertEqual(rules.duplicate_faces(points, starts, totals, slots), [])
        points, starts, totals, slots = faces_of([[A, B, C, D], [A, B, C, D]], [0, 1])
        self.assertEqual(rules.duplicate_faces(points, starts, totals, slots), [])
        points, starts, totals, slots = faces_of([[A, B, C, D], [A, B, C, D]], [0, 0])
        uv = np.zeros((8, 2))
        uv[5] = (0.5, 0.5)
        self.assertEqual(rules.duplicate_faces(points, starts, totals, slots, [uv]), [])
        self.assertEqual(rules.duplicate_faces(points, starts, totals, slots, [np.zeros((8, 2))]), [1])


# Returns mesh arrays for same_mesh from points and a slot list.
def arrays(points, slots=(0,), layer=None):
    return {"points": np.array(points, dtype=np.float64), "corners": np.array([0, 1, 2]),
            "starts": np.array([0]), "slots": np.array(slots), "normals": np.zeros((3, 3)),
            "layers": {"UVMap": np.zeros((3, 2)) if layer is None else layer}}


class Sharing(unittest.TestCase):
    # Copies within the tolerance share; a moved point, another slot or other UVs do not.
    def test_same_mesh(self):
        base = arrays([A, B, C])
        self.assertTrue(rules.same_mesh(base, arrays([A, B, (1.0, 1.0, 1e-7)])))
        self.assertFalse(rules.same_mesh(base, arrays([A, B, (1.0, 1.0, 1e-3)])))
        self.assertFalse(rules.same_mesh(base, arrays([A, B, C], slots=(1,))))
        self.assertFalse(rules.same_mesh(base, arrays([A, B, C], layer=np.ones((3, 2)))))

    # A mirrored placement keeps its own mesh.
    def test_handedness(self):
        self.assertTrue(rules.keeps_handedness([[0, -1, 0], [1, 0, 0], [0, 0, 1]]))
        self.assertFalse(rules.keeps_handedness([[-1, 0, 0], [0, 1, 0], [0, 0, 1]]))


if __name__ == "__main__":
    unittest.main()
