import json
import os
import sys
import tempfile
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

fake_unreal.install()

from plynth_unreal import assembly, jobfile, placements_file  # noqa: E402

IDENTITY = [1.0, 0.0, 0.0, 3.0, 0.0, 1.0, 0.0, 4.0, 0.0, 0.0, 1.0, 0.5, 0.0, 0.0, 0.0, 1.0]


# Returns the parts file a native send writes: library assets only, no FBX of its own.
def native_parts_doc():
    return {"format": "plynth-export-instances", "version": 1, "building": "Square", "file": "Square_Parts.fbx",
            "frame": {"units": "metres", "up": "z"},
            "meshes": [{"mesh": "SM_ChairOak", "asset": "chair_oak", "kind": "item", "mirrored": False, "slots": 1,
                        "triangles": 12, "library": {"asset": "chair_oak", "variant": ""},
                        "placements": [{"id": "i1", "group": "props", "matrix": IDENTITY}]},
                       {"mesh": "SM_ColumnA", "asset": "column_a", "kind": "part", "mirrored": False, "slots": 1,
                        "triangles": 40, "library": {"asset": "column_a", "variant": "ab12cd"},
                        "placements": [{"id": None, "group": "props", "matrix": IDENTITY}]}]}


class NativePartsTests(unittest.TestCase):
    # The file a native send writes is read by the placements reader, and the kind of each library asset reaches the
    # prop test through the job's parts section.
    def test_the_native_parts_file_is_read(self):
        with tempfile.TemporaryDirectory() as folder:
            with open(os.path.join(folder, "Square_parts.json"), "w", encoding="utf-8") as handle:
                json.dump(native_parts_doc(), handle)
            doc = placements_file.read(os.path.join(folder, "Square_parts.json"))
            self.assertEqual(placements_file.placement_count(doc), 2)
            job = {"parts": {"placements_file": "Square_parts.json", "meshes": []}}
            jobfile.validate_parts(job["parts"])
            ctx = types.SimpleNamespace(job=job, source=lambda name: os.path.join(folder, name))
            self.assertEqual(assembly.library_kinds(ctx), {"chair_oak": "item", "column_a": "part"})


if __name__ == "__main__":
    unittest.main()
