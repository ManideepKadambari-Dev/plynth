import json
import os

import bpy
import numpy as np

import helpers
from budget_helpers import read_picture
from plynth.exporting import fake_interior_rules as rules
from plynth.exporting.texture_budget import write_png
from schema_check import load_schema, validate
from test_export_from_core import fill, load_job, shared_house

CELL = 256


# The fake interiors of issue 257 on the built house: a one point picture of each of its larger rooms in one atlas,
# the interiors file the engine reads, a folder of pictures used in place of the rooms, and nothing at all when the
# switch is off.
class InteriorsTests(helpers.TempFolderTest):
    # Returns the house's export job writing into a staging folder of this test, with the fake interiors given.
    def job(self, interiors):
        project, library = shared_house()
        job = fill(load_job("from_core_house_export"), project, library)
        job["params"]["output_folder"] = self.path("export", ".staging")
        job["params"]["write"] = True
        job["params"]["force"] = True
        if interiors is not None:
            job["params"]["shaping"]["fake_interiors"] = interiors
        job["result_file"] = self.path("work", "result.json")
        return job

    # Runs the export of a job and returns its output, checked against the schemas.
    def export(self, job):
        self.assertEqual(validate(job, load_schema("blender-job")), [])
        result = self.run_task("export", job["params"], job_id=job["job_id"])
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual(validate(result, load_schema("blender-result")), [])
        return result["output"]

    # Returns the interiors file the export wrote.
    def interiors_file(self, output):
        path = self.path("export", ".staging", output["interiors"]["file"])
        with open(path, "r", encoding="utf-8") as handle:
            return json.load(handle)

    # Each room picture fills its place in the atlas, the file says how the engine reads it, and the scene keeps no
    # camera or light of the pictures.
    def test_rooms(self):
        output = self.export(self.job({"source": "rooms", "folder": None, "cell": CELL}))
        report = output["interiors"]
        self.assertGreaterEqual(report["rooms"], 2)
        doc = self.interiors_file(output)
        self.assertEqual(doc["format"], "plynth-interiors")
        self.assertEqual(doc["rooms"], report["rooms"])
        self.assertEqual(doc["far_fraction"], rules.FAR_FRACTION)
        self.assertTrue(all(side > 1.0 for side in doc["room_size"]))
        (width, height), pixels = read_picture(self.path("export", ".staging", doc["atlas"]))
        self.assertEqual((width, height), (doc["columns"] * CELL, doc["rows"] * CELL))
        for index in range(doc["rooms"]):
            row, column = divmod(index, doc["columns"])
            cell = pixels[height - (row + 1) * CELL:height - row * CELL, column * CELL:(column + 1) * CELL, :3]
            self.assertGreater(float(cell.std()), 0.01, "room picture %d is one flat colour" % index)
            self.assertGreater(float(cell.mean()), 0.03, "room picture %d is black" % index)
        self.assertFalse(any(name.startswith("PlynthInterior") for name in bpy.data.objects.keys()))
        self.assertFalse(os.path.exists(self.path("export", ".staging", ".interiors")))

    # The pictures of a folder go into the atlas in name order, each scaled to its place.
    def test_folder(self):
        folder = self.path("pictures")
        os.makedirs(folder)
        colours = {"a_room.png": (200, 30, 30), "b_room.png": (30, 200, 30), "c_room.png": (30, 30, 200)}
        for name, colour in colours.items():
            write_png(os.path.join(folder, name), np.tile(np.array(colour, dtype=np.uint8), (40, 60, 1)))
        output = self.export(self.job({"source": "folder", "folder": folder, "cell": 64}))
        doc = self.interiors_file(output)
        self.assertEqual((doc["rooms"], doc["columns"], doc["rows"]), (3, 3, 1))
        self.assertEqual([item["file"] for item in doc["pictures"]], sorted(colours))
        (width, height), pixels = read_picture(self.path("export", ".staging", doc["atlas"]))
        self.assertEqual((width, height), (192, 64))
        for index, colour in enumerate(colours.values()):
            found = pixels[32, index * 64 + 32, :3] * 255.0
            self.assertTrue(np.allclose(found, colour, atol=2), (index, found))

    # A missing folder is refused with bad_job; no switch writes no atlas and no interiors file.
    def test_folder_missing_and_off(self):
        job = self.job({"source": "folder", "folder": self.path("nowhere"), "cell": 64})
        result = self.run_task("export", job["params"], job_id=job["job_id"])
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "bad_job")
        output = self.export(self.job(None))
        self.assertNotIn("interiors", output)
        staging = self.path("export", ".staging")
        self.assertFalse([name for name in os.listdir(staging) if name.endswith("_interiors.json")])
