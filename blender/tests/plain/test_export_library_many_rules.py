"""Tests of the order, errors and resets of export_library_many without Blender, in plain Python:
python -I test_export_library_many_rules.py"""
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
BLENDER = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, BLENDER)

from plynth.jobs import WorkerError  # noqa: E402
from plynth.tasks import export_library_many as many  # noqa: E402


class RunEntriesTest(unittest.TestCase):
    # Runs the entries with a stand-in export that records what it saw and fails for the ids given.
    def run_with(self, ids, failing=(), broken=()):
        seen = []
        resets = []
        lines = []

        def export_one(ctx, report):
            seen.append((ctx.params["id"], len(resets)))
            if ctx.params["id"] in failing:
                raise WorkerError("export_failed", "%s could not be written." % ctx.params["id"])
            if ctx.params["id"] in broken:
                raise ValueError("bad value")
            ctx.output = {"mesh_file": "SM_%s.fbx" % ctx.params["id"], "meshes": [], "texture_files": []}
            ctx.warn("texture_shrunk", "a warning of %s" % ctx.params["id"])

        warnings = []
        results = many.run_entries([{"id": item} for item in ids], export_one, lambda: resets.append(1), warnings,
                                   lambda *args: lines.append(args))
        return results, seen, resets, lines, warnings

    def test_every_entry_runs_in_job_order_after_a_reset(self):
        results, seen, resets, lines, _ = self.run_with(["a", "b", "c"])
        self.assertEqual([item["id"] for item in results], ["a", "b", "c"])
        self.assertEqual(seen, [("a", 1), ("b", 2), ("c", 3)])
        self.assertEqual(len(resets), 4)
        self.assertEqual([line[1:3] for line in lines], [(1, 3), (2, 3), (3, 3)])

    def test_a_failed_entry_gives_its_error_and_the_next_still_runs(self):
        results, seen, _, _, _ = self.run_with(["a", "b", "c"], failing=("b",))
        self.assertEqual([item["ok"] for item in results], [True, False, True])
        self.assertEqual(results[1]["error"], {"code": "export_failed", "message": "b could not be written."})
        self.assertNotIn("output", results[1])
        self.assertEqual([item[0] for item in seen], ["a", "b", "c"])

    def test_an_unexpected_error_is_internal(self):
        results, _, _, _, _ = self.run_with(["a"], broken=("a",))
        self.assertEqual(results[0]["error"]["code"], "internal")
        self.assertIn("bad value", results[0]["error"]["message"])

    def test_the_output_of_each_entry_is_its_own(self):
        results, _, _, _, warnings = self.run_with(["a", "b"])
        self.assertEqual(results[0]["output"]["mesh_file"], "SM_a.fbx")
        self.assertEqual(results[1]["output"]["mesh_file"], "SM_b.fbx")
        self.assertEqual([item["message"] for item in warnings], ["a warning of a", "a warning of b"])

    def test_a_job_without_entries_or_ids_is_refused(self):
        for params in ({}, {"entries": []}, {"entries": [{"id": ""}]}, {"entries": ["x"]}):
            with self.assertRaises(WorkerError) as caught:
                many.check_params(params)
            self.assertEqual(caught.exception.code, "bad_job")


if __name__ == "__main__":
    unittest.main()
