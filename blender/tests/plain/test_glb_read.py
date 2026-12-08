"""The GLB reader the file checks use instead of importing the file (issue 184), without Blender: names, plynth
extras, boxes in Blender's frame through node transforms, and triangles. Run:
python -I blender/tests/plain/run_plain_tests.py test_glb_read.py
"""
import json
import os
import struct
import sys
import tempfile
import unittest

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

from plynth.exporters import glb_read  # noqa: E402


# Writes a GLB file holding the JSON document and an empty binary chunk.
def write_glb(path, document):
    text = json.dumps(document).encode("utf-8")
    text += b" " * ((4 - len(text) % 4) % 4)
    binary = b""
    body = struct.pack("<II", len(text), 0x4E4F534A) + text + struct.pack("<II", len(binary), 0x004E4942) + binary
    with open(path, "wb") as handle:
        handle.write(b"glTF" + struct.pack("<II", 2, 12 + len(body)) + body)


DOCUMENT = {
    "asset": {"version": "2.0"},
    "scenes": [{"nodes": [0, 1, 2]}],
    "nodes": [
        {"name": "Wall", "mesh": 0, "extras": {"plynth_kind": "wall", "plynth_id": "w1"}},
        {"name": "Chair_2", "mesh": 1, "translation": [2.0, 0.0, -3.0], "rotation": [0.0, 0.7071068, 0.0, 0.7071068],
         "extras": {"plynth_kind": "item", "plynth_id": "i2"}},
        {"name": "Group", "translation": [0.0, 1.0, 0.0], "children": [3]},
        {"name": "Chair", "mesh": 1, "extras": {"plynth_kind": "item", "plynth_id": "i1"}},
    ],
    "meshes": [
        {"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]},
        {"primitives": [{"attributes": {"POSITION": 2}, "indices": 3}, {"attributes": {"POSITION": 2}, "indices": 4}]},
    ],
    "accessors": [
        {"count": 8, "min": [0.0, 0.0, -0.2], "max": [4.0, 2.7, 0.0]},
        {"count": 36},
        {"count": 20, "min": [-0.25, 0.0, -0.25], "max": [0.25, 0.9, 0.25]},
        {"count": 30},
        {"count": 6},
    ],
}


class Inspect(unittest.TestCase):
    # Every mesh node is listed with its extras, its box moved by its node and its parents, Z up, and its triangles;
    # a shared mesh is listed for each node that places it.
    def test_inspect(self):
        folder = tempfile.mkdtemp()
        path = os.path.join(folder, "Flat.glb")
        write_glb(path, DOCUMENT)
        found = {entry["name"]: entry for entry in glb_read.inspect(path)}
        self.assertEqual(sorted(found), ["Chair", "Chair_2", "Wall"])
        wall = found["Wall"]
        self.assertEqual((wall["kind"], wall["id"], wall["triangles"]), ("wall", "w1", 12))
        self.assertEqual(wall["min"], [0.0, 0.0, 0.0])
        self.assertEqual(wall["max"], [4.0, 0.2, 2.7])
        chair = found["Chair"]
        self.assertEqual(chair["triangles"], 12)
        for got, want in zip(chair["min"] + chair["max"], [-0.25, -0.25, 1.0, 0.25, 0.25, 1.9]):
            self.assertAlmostEqual(got, want, places=6)
        moved = found["Chair_2"]
        for got, want in zip(moved["min"] + moved["max"], [1.75, 2.75, 0.0, 2.25, 3.25, 0.9]):
            self.assertAlmostEqual(got, want, places=5)

    # A file that is not a GLB, or a mesh without its box, gives None so the caller reads it the old way.
    def test_unreadable(self):
        folder = tempfile.mkdtemp()
        path = os.path.join(folder, "bad.glb")
        with open(path, "wb") as handle:
            handle.write(b"not a glb at all")
        self.assertIsNone(glb_read.inspect(path))
        document = json.loads(json.dumps(DOCUMENT))
        del document["accessors"][0]["min"]
        write_glb(path, document)
        self.assertIsNone(glb_read.inspect(path))


if __name__ == "__main__":
    unittest.main()
