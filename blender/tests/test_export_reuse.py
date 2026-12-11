import os
import unittest

import bpy
from mathutils import Matrix

from export_helpers import ExportTest, fixture_project, grouped_groups

# Issue 241. An export that is given the last export's hashes copies a file or a picture whose hash did not change. What
# it copies must equal, byte for byte, what a full export writes.


class ExportReuseTests(ExportTest):
    # Returns the export params of the three group project, writing into a folder of its own.
    def grouped_params(self, name, blend_file=None, reuse=None, embed=False):
        params = self.params(blend_file=blend_file)
        params["groups"] = grouped_groups()
        params["output_folder"] = self.path(name)
        if reuse is not None:
            params["reuse"] = reuse
        if embed:
            params["embed_textures"] = True
        return params

    # Runs an export of the grouped project into a folder and returns its result.
    def run_into(self, name, **kwargs):
        result = self.export(params=self.grouped_params(name, **kwargs))
        self.assertTrue(result["ok"], result.get("error"))
        self.assertTrue(result["output"]["written"])
        return result["output"]

    # Returns the reuse record that lists what an export wrote into a folder.
    def record_of(self, output, name):
        files = {f["file"]: f["hash"] for f in output["files"] if f.get("hash")}
        textures = {t["file"]: t["source_hash"] for t in output.get("texture_files", []) if t.get("source_hash")}
        return {"folder": self.path(name), "files": files, "textures": textures}

    # Returns the bytes of every file under a folder, by relative name.
    def bytes_under(self, folder):
        found = {}
        for name in self.files_under(folder):
            with open(os.path.join(folder, name), "rb") as handle:
                found[name] = handle.read()
        return found

    # Writes a copy of the shared building.blend in which every placed item stands half a metre further along x.
    def moved_blend(self):
        source = fixture_project() + "/build/building.blend"
        target = self.path("moved", "building.blend")
        os.makedirs(os.path.dirname(target), exist_ok=True)
        bpy.ops.wm.open_mainfile(filepath=source)
        moved = [o for o in bpy.data.objects if o.get("plynth_kind") == "item" and o.parent is None]
        self.assertTrue(moved, "the fixture has no placed item to move")
        for obj in moved:
            obj.matrix_world = Matrix.Translation((0.5, 0.0, 0.0)) @ obj.matrix_world
        bpy.ops.wm.save_as_mainfile(filepath=target, copy=True)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        return target

    # A first export has a hash for every file and every picture and copies nothing.
    def test_a_full_export_gives_hashes_and_reuses_nothing(self):
        output = self.run_into("first")
        self.assertEqual(len(output["files"]), 3)
        for entry in output["files"]:
            self.assertEqual(len(entry["hash"]), 40, entry["file"])
            self.assertNotIn("reused", entry)
        self.assertTrue(output["texture_files"])
        for entry in output["texture_files"]:
            self.assertEqual(len(entry["source_hash"]), 40, entry["file"])
            self.assertNotIn("reused", entry)
        self.assertEqual(len({e["hash"] for e in output["files"]}), 3)

    # The same hashes from the same building give the same files twice.
    def test_two_full_exports_agree_on_hashes_and_bytes(self):
        first = self.run_into("first")
        second = self.run_into("second")
        self.assertEqual([e["hash"] for e in first["files"]], [e["hash"] for e in second["files"]])
        self.assertEqual({t["file"]: t["source_hash"] for t in first["texture_files"]},
                         {t["file"]: t["source_hash"] for t in second["texture_files"]})
        self.assertEqual(self.bytes_under(self.path("first")), self.bytes_under(self.path("second")))

    # An unchanged building copies every file and picture, and the folder is byte for byte what a full export writes.
    def test_an_unchanged_second_export_copies_everything_and_is_byte_equal(self):
        first = self.run_into("first")
        reused = self.run_into("reused", reuse=self.record_of(first, "first"))
        self.assertTrue(all(e.get("reused") for e in reused["files"]), reused["files"])
        self.assertTrue(all(t.get("reused") for t in reused["texture_files"]), reused["texture_files"])
        fresh = self.run_into("fresh")
        self.assertFalse(any(e.get("reused") for e in fresh["files"]))
        self.assertEqual(self.bytes_under(self.path("reused")), self.bytes_under(self.path("fresh")))
        self.assertEqual(self.bytes_under(self.path("reused")), self.bytes_under(self.path("first")))
        self.assert_result_valid(self.read_result(self.path("work", "result.json")))

    # A moved item rewrites only its file; the others are copied, and every file equals a full export of the moved building.
    def test_a_changed_item_rewrites_only_its_file(self):
        first = self.run_into("first")
        moved = self.moved_blend()
        reused = self.run_into("reused", blend_file=moved, reuse=self.record_of(first, "first"))
        by_file = {e["file"]: e for e in reused["files"]}
        before = {e["file"]: e for e in first["files"]}
        self.assertEqual(sorted(by_file), sorted(before))
        for name, entry in by_file.items():
            if name == "Square_Furniture_Living.fbx":
                self.assertNotIn("reused", entry)
                self.assertNotEqual(entry["hash"], before[name]["hash"])
            else:
                self.assertTrue(entry.get("reused"), name)
                self.assertEqual(entry["hash"], before[name]["hash"])
        self.assertTrue(all(t.get("reused") for t in reused["texture_files"]))
        fresh = self.run_into("fresh", blend_file=moved)
        self.assertEqual(self.bytes_under(self.path("reused")), self.bytes_under(self.path("fresh")))

    # A record that lists another hash, or a file that is gone, writes the file as usual.
    def test_a_wrong_hash_or_a_missing_old_file_writes_the_file(self):
        first = self.run_into("first")
        record = self.record_of(first, "first")
        name = sorted(record["files"])[0]
        record["files"][name] = "0" * 40
        picture = sorted(record["textures"])[0]
        os.remove(os.path.join(self.path("first"), "Textures", picture))
        output = self.run_into("second", reuse=record)
        by_file = {e["file"]: e for e in output["files"]}
        self.assertNotIn("reused", by_file[name])
        self.assertEqual(sum(1 for e in output["files"] if e.get("reused")), 2)
        by_picture = {t["file"]: t for t in output["texture_files"]}
        self.assertNotIn("reused", by_picture[picture])
        fresh = self.run_into("fresh")
        self.assertEqual(self.bytes_under(self.path("second")), self.bytes_under(self.path("fresh")))

    # Pictures inside the files are part of the file's hash, and a reused file still holds them.
    def test_files_with_embedded_textures_are_copied_and_equal(self):
        first = self.run_into("first", embed=True)
        reused = self.run_into("reused", embed=True, reuse=self.record_of(first, "first"))
        self.assertTrue(all(e.get("reused") for e in reused["files"]))
        fresh = self.run_into("fresh", embed=True)
        self.assertEqual(self.bytes_under(self.path("reused")), self.bytes_under(self.path("fresh")))
        plain = self.run_into("plain")
        self.assertNotEqual([e["hash"] for e in plain["files"]], [e["hash"] for e in first["files"]])

    # A reuse record that is not an object is a bad job, and the check only run keeps working.
    def test_a_bad_record_is_a_bad_job(self):
        params = self.grouped_params("first", reuse="not a record")
        result = self.export(params=params)
        self.assertFalse(result["ok"])
        self.assertEqual(result["error"]["code"], "bad_job")
        params = self.grouped_params("second", reuse={"folder": self.path("nothing"), "files": {}, "textures": {}})
        params["write"] = False
        self.assertTrue(self.export(params=params)["ok"])


if __name__ == "__main__":
    unittest.main()
