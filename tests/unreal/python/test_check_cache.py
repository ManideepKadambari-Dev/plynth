import json
import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import Obj, StaticMesh, Store, context, engine, temp_folder  # noqa: E402
from plynth_unreal import check_cache, link, mesh_settings, ue  # noqa: E402
from plynth_unreal.checks import collision  # noqa: E402
from plynth_unreal.registry import Check  # noqa: E402

PATH = "/Game/Plynth/House/Meshes/SM_House"


class CheckCacheTests(unittest.TestCase):
    # Starts a pretend project with one tagged mesh and a project folder for the results file.
    def setUp(self):
        self.store = Store()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.manager = temp_folder()
        self.folder = self.manager.__enter__()
        mesh = StaticMesh(PATH, ["Wall_w1"])
        mesh.props["body_setup"] = Obj(collision_trace_flag="CTF_USE_SIMPLE_AS_COMPLEX")
        mesh.tags[ue.TAG_SOURCE] = "hash-1"
        self.store.add(mesh)
        self.mesh = mesh
        self.runs = []
        self.state = {"saved": "10:1", "dirty": set()}
        self.patches = [mock.patch.object(ue, "dirty_packages", lambda: self.state["dirty"]),
                        mock.patch.object(ue, "package_state",
                                          lambda path, dirty: None if path in dirty else self.state["saved"]),
                        mock.patch.object(ue, "engine_version", lambda: "5.8.0"),
                        mock.patch.object(ue, "collision_count", lambda asset: 1)]
        for patch in self.patches:
            patch.start()

    def tearDown(self):
        for patch in reversed(self.patches):
            patch.stop()
        self.manager.__exit__(None, None, None)
        self.engine.__exit__(None, None, None)

    # Returns a context whose project folder is the scratch folder.
    def make(self, **changes):
        ctx = context(self.folder, project_folder=self.folder, **changes)
        ctx.job["checks"] = {"expected_bounds": None, "screenshot": None, "swap_probe": None}
        return ctx

    # Returns a counting check over the mesh, plus a level check that has no inputs.
    def entries(self, ctx, version=1):
        def counted(ctx):
            self.runs.append("counted")
            return "pass", "ok %s" % self.mesh.tags[ue.TAG_SOURCE]

        def level(ctx):
            self.runs.append("level")
            return "pass", "level"
        return [Check("counted", 1, counted, lambda ctx: ([PATH], ["x"]), version), Check("level", 2, level, None, 1),
                Check("collision", 3, collision.run, collision.run.__globals__ and None, 1)]

    def deliver(self, ctx, version=1):
        entries = self.entries(ctx, version)
        link.run_checks(ctx, entries)
        return [(c["id"], c["status"], c["message"]) for c in ctx.result.to_json()["checks"]]

    def test_an_unchanged_asset_is_not_checked_again_and_the_result_is_the_same(self):
        first = self.deliver(self.make())
        self.assertEqual(self.runs, ["counted", "level"])
        second = self.deliver(self.make())
        self.assertEqual(self.runs, ["counted", "level", "level"])
        self.assertEqual(first, second)

    def test_a_changed_source_hash_or_check_version_runs_the_check_again(self):
        self.deliver(self.make())
        self.mesh.tags[ue.TAG_SOURCE] = "hash-2"
        self.deliver(self.make())
        self.assertEqual(self.runs.count("counted"), 2)
        self.deliver(self.make(), version=2)
        self.assertEqual(self.runs.count("counted"), 3)

    def test_reuse_off_runs_everything_and_writes_nothing(self):
        self.deliver(self.make(reuse=False))
        self.deliver(self.make(reuse=False))
        self.assertEqual(self.runs.count("counted"), 2)
        self.assertFalse(os.path.exists(os.path.join(self.folder, "build", "unreal-check-results.json")))

    def test_the_results_with_and_without_reuse_are_equal(self):
        self.deliver(self.make())
        with_reuse = self.deliver(self.make())
        without = self.deliver(self.make(reuse=False))
        self.assertEqual(with_reuse, without)

    def test_an_edit_saved_in_the_editor_or_unsaved_runs_the_check_again(self):
        self.deliver(self.make())
        self.state["saved"] = "11:2"
        self.deliver(self.make())
        self.assertEqual(self.runs.count("counted"), 2)
        self.deliver(self.make())
        self.assertEqual(self.runs.count("counted"), 2)
        self.state["dirty"] = {PATH}
        self.deliver(self.make())
        self.deliver(self.make())
        self.assertEqual(self.runs.count("counted"), 4)

    def test_a_failure_is_never_kept(self):
        outcome = ["fail"]

        def flaky(ctx):
            self.runs.append("flaky")
            return outcome[0], "x"
        entry = Check("flaky", 1, flaky, lambda ctx: ([PATH], []), 1)
        link.run_checks(self.make(), [entry])
        outcome[0] = "pass"
        link.run_checks(self.make(), [entry])
        link.run_checks(self.make(), [entry])
        self.assertEqual(self.runs.count("flaky"), 2)

    def test_a_missing_or_untagged_input_is_not_kept(self):
        self.mesh.tags[ue.TAG_SOURCE] = ""
        self.deliver(self.make())
        self.deliver(self.make())
        self.assertEqual(self.runs.count("counted"), 2)

    def test_a_check_over_several_assets_runs_again_when_one_of_them_changes(self):
        other = StaticMesh("/Game/Plynth/House/Meshes/SM_Other", ["Wall_w1"])
        other.tags[ue.TAG_SOURCE] = "o-1"
        self.store.add(other)

        def both(ctx):
            self.runs.append("both")
            return "pass", "both"
        entry = Check("both", 1, both, lambda ctx: ([PATH, other.path], []), 1)
        link.run_checks(self.make(), [entry])
        link.run_checks(self.make(), [entry])
        other.tags[ue.TAG_SOURCE] = "o-2"
        link.run_checks(self.make(), [entry])
        self.assertEqual(self.runs.count("both"), 2)

    def test_a_broken_results_file_counts_as_empty(self):
        os.makedirs(os.path.join(self.folder, "build"))
        with open(os.path.join(self.folder, "build", "unreal-check-results.json"), "w") as handle:
            handle.write("{not json")
        self.deliver(self.make())
        self.assertEqual(self.runs.count("counted"), 1)

    def test_the_real_collision_check_is_kept_for_an_unchanged_mesh(self):
        entry = collision.run and [e for e in __import__("plynth_unreal.registry", fromlist=["x"]).CHECKS.ordered()
                                   if e.id == "collision"][0]
        ctx = self.make()
        mesh_settings.set_trace_flag(ctx, self.mesh)
        link.run_checks(ctx, [entry])
        first = ctx.result.to_json()["checks"]
        calls = []
        with mock.patch.object(ue, "collision_count", lambda asset: calls.append(1) or 1):
            ctx = self.make()
            link.run_checks(ctx, [entry])
        self.assertEqual(calls, [])
        self.assertEqual(ctx.result.to_json()["checks"], first)

    def test_the_job_file_accepts_the_reuse_switch(self):
        from plynth_unreal import jobfile
        job = fake_engine.job(self.folder)
        job["reuse"] = False
        jobfile.validate(job)
        job["reuse"] = "no"
        with self.assertRaises(Exception):
            jobfile.validate(job)


if __name__ == "__main__":
    unittest.main()
