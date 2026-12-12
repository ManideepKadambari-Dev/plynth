"""Tests of the sample model boxes in plain Python, with no Blender: python -I test_sample_models.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
spec = importlib.util.spec_from_file_location("make_sample_models",
                                              os.path.join(REPO, "samples", "models", "make_sample_models.py"))
models = importlib.util.module_from_spec(spec)
spec.loader.exec_module(models)


# Says whether two boxes, each three (low, high) ranges, share some volume.
def overlap(a, b):
    return all(min(a[k][1], b[k][1]) - max(a[k][0], b[k][0]) > 1e-9 for k in range(3))


class SampleModelTests(unittest.TestCase):
    # No two boxes of a sample model share volume: their faces would lie in one plane and flicker in a game engine.
    def test_boxes_only_touch(self):
        for name, boxes in [("chair", models.BOXES)] + [(name, boxes) for name, boxes, _ in models.MODELS]:
            for i, (first, *a) in enumerate(boxes):
                for second, *b in boxes[i + 1:]:
                    self.assertFalse(overlap(a[:3], b[:3]), "%s: %s and %s overlap" % (name, first, second))

    # The written files are what the script makes now.
    def test_files_are_current(self):
        for name, boxes, materials in models.MODELS:
            path = os.path.join(REPO, "samples", "models", name, name + ".obj")
            with open(path, "rb") as handle:
                written = handle.read().replace(b"\r\n", b"\n")
            self.assertEqual(written, models.boxes_obj(name, name + ".mtl", boxes).encode("ascii"), path)


if __name__ == "__main__":
    unittest.main()
