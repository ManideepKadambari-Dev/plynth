"""Tests of the export step caches (kept pictures and scene check answers) with stand-ins for Blender, in plain
Python: python -I test_export_cache.py"""
import os
import shutil
import sys
import tempfile
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
BLENDER = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, BLENDER)

bpy = types.ModuleType("bpy")
bpy.app = types.SimpleNamespace(version_string="4.5.0")
bpy.path = types.SimpleNamespace(abspath=lambda path: path)
sys.modules["bpy"] = bpy

from plynth import cache, quality  # noqa: E402
from plynth.exporting import run_check, textures  # noqa: E402


class Context:
    # Holds a job's params and state as the worker's context does.
    def __init__(self, params):
        self.params = params
        self.state = {}


class Check:
    # A registered check that counts how often it runs.
    def __init__(self, phase="scene", answer=None, error=None):
        self.phase = phase
        self.name = "Test check"
        self.answer = answer or quality.result("warning", "One thing.", [quality.finding("Look here.", "Wall_1", "w1")])
        self.error = error
        self.calls = 0
        self.run = self.go

    def go(self, ctx):
        self.calls += 1
        if self.error:
            raise self.error
        return self.answer


class Image:
    # An image datablock that only remembers where it points.
    def __init__(self):
        self.filepath = ""
        self.reloaded = 0

    def reload(self):
        self.reloaded += 1


class ExportCacheTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.mkdtemp()
        self.blend = os.path.join(self.folder, "build", "building.blend")
        os.makedirs(os.path.dirname(self.blend))
        with open(self.blend, "wb") as handle:
            handle.write(b"blend one")
        self.params = {"blend_file": self.blend, "force": False, "write": True,
                       "cache": {"folder": os.path.join(self.folder, "build", "cache"), "version": 1}}

    def tearDown(self):
        shutil.rmtree(self.folder, ignore_errors=True)

    def context(self, use_cache=True):
        params = dict(self.params)
        if not use_cache:
            params.pop("cache")
        return Context(params)

    def test_a_scene_check_with_the_same_inputs_is_not_run_again_and_answers_the_same(self):
        check = Check()
        first = run_check(self.context(), "topology", check)
        second = run_check(self.context(), "topology", check)
        plain = run_check(self.context(use_cache=False), "topology", Check())
        self.assertEqual(check.calls, 1)
        self.assertEqual(first, second)
        self.assertEqual(first, plain)

    def test_the_use_counts_in_the_context(self):
        ctx = self.context()
        check = Check()
        run_check(ctx, "topology", check)
        run_check(ctx, "topology", check)
        self.assertEqual(ctx.state["reused_results"], 1)

    def test_a_changed_blend_file_runs_the_check_again(self):
        check = Check()
        run_check(self.context(), "topology", check)
        with open(self.blend, "wb") as handle:
            handle.write(b"blend two, longer")
        run_check(self.context(), "topology", check)
        self.assertEqual(check.calls, 2)

    def test_a_changed_job_runs_the_check_again(self):
        check = Check()
        run_check(self.context(), "topology", check)
        self.params["write"] = False
        run_check(self.context(), "topology", check)
        self.assertEqual(check.calls, 2)

    def test_a_forced_export_after_a_blocked_one_reuses_its_answers(self):
        check = Check()
        blocked = run_check(self.context(), "topology", check)
        self.params["force"] = True
        forced = run_check(self.context(), "topology", check)
        self.assertEqual(check.calls, 1)
        self.assertEqual(forced, blocked)

    def test_a_changed_picture_runs_the_check_again(self):
        source = os.path.join(self.folder, "a.png")
        with open(source, "wb") as handle:
            handle.write(b"one")
        check = Check()
        ctx = self.context()
        ctx.state["texture_plan"] = [{"source": source}]
        run_check(ctx, "materials", check)
        with open(source, "wb") as handle:
            handle.write(b"another one")
        again = self.context()
        again.state["texture_plan"] = [{"source": source}]
        run_check(again, "materials", check)
        self.assertEqual(check.calls, 2)

    def test_each_check_has_its_own_answer(self):
        one, other = Check(), Check(answer=quality.result("pass", "Fine."))
        self.assertNotEqual(run_check(self.context(), "uvs", one), run_check(self.context(), "scale", other))
        self.assertEqual(run_check(self.context(), "uvs", one)["status"], "warning")

    def test_a_check_that_raises_is_never_kept(self):
        check = Check(error=ValueError("broken"))
        first = run_check(self.context(), "topology", check)
        self.assertEqual(first["status"], "error")
        run_check(self.context(), "topology", check)
        self.assertEqual(check.calls, 2)

    def test_a_file_check_is_never_kept(self):
        check = Check(phase="file")
        run_check(self.context(), "fbx_scale", check)
        run_check(self.context(), "fbx_scale", check)
        self.assertEqual(check.calls, 2)

    def test_a_job_without_a_cache_keeps_nothing(self):
        check = Check()
        run_check(self.context(use_cache=False), "topology", check)
        run_check(self.context(use_cache=False), "topology", check)
        self.assertEqual(check.calls, 2)
        self.assertFalse(os.path.exists(os.path.join(self.folder, "build", "cache")))

    def test_a_kept_file_is_copied_byte_for_byte(self):
        ctx = self.context()
        target = os.path.join(self.folder, "out.png")
        with open(target, "wb") as handle:
            handle.write(b"\x89PNG made once")
        cache.store_file(ctx, "texture", ["a", 1], target)
        other = os.path.join(self.folder, "copy.png")
        self.assertTrue(cache.lookup_file(ctx, "texture", ["a", 1], other))
        with open(other, "rb") as handle:
            self.assertEqual(handle.read(), b"\x89PNG made once")
        self.assertFalse(cache.lookup_file(ctx, "texture", ["a", 2], other))

    def test_a_missing_kept_file_is_a_miss(self):
        ctx = self.context()
        target = os.path.join(self.folder, "out.png")
        with open(target, "wb") as handle:
            handle.write(b"x")
        cache.store_file(ctx, "texture", ["a"], target)
        os.remove(cache.artifact_path(ctx.params["cache"]["folder"], "texture", ["a"], target))
        self.assertFalse(cache.lookup_file(ctx, "texture", ["a"], os.path.join(self.folder, "copy.png")))

    # Returns a plan entry for one picture that is resized, with the source file made.
    def resize_entry(self):
        source = os.path.join(self.folder, "wood.png")
        if not os.path.exists(source):
            with open(source, "wb") as handle:
                handle.write(b"source pixels")
        return {"source": source, "name": "Wood_BaseColor.png", "convert": False, "images": [Image()], "users": [],
                "uses": [], "small": False}

    def write_with(self, ctx, writer):
        entry = self.resize_entry()
        folder = os.path.join(self.folder, "Textures")
        os.makedirs(folder, exist_ok=True)
        original = textures.texture_budget.write_resized
        textures.texture_budget.write_resized = writer
        try:
            return entry, textures.write_entry(entry, folder, (1024, 1024), (2048, 2048), ctx)
        finally:
            textures.texture_budget.write_resized = original

    def test_a_resized_picture_is_made_once_and_the_second_export_gets_the_same_file(self):
        made = []

        def writer(source, target, width, height):
            made.append(target)
            with open(target, "wb") as handle:
                handle.write(b"resized to %d by %d" % (width, height))

        entry, first = self.write_with(self.context(), writer)
        with open(entry["target"], "rb") as handle:
            first_bytes = handle.read()
        os.remove(entry["target"])
        entry, second = self.write_with(self.context(), writer)
        with open(entry["target"], "rb") as handle:
            second_bytes = handle.read()
        self.assertEqual(len(made), 1)
        self.assertEqual(first_bytes, second_bytes)
        self.assertEqual(first, second)
        self.assertEqual(entry["images"][0].reloaded, 1)

    def test_the_picture_is_the_same_with_and_without_the_cache(self):
        def writer(source, target, width, height):
            with open(target, "wb") as handle:
                handle.write(b"resized to %d by %d" % (width, height))

        entry, with_cache = self.write_with(self.context(), writer)
        with open(entry["target"], "rb") as handle:
            kept = handle.read()
        entry, without = self.write_with(None, writer)
        with open(entry["target"], "rb") as handle:
            plain = handle.read()
        self.assertEqual(kept, plain)
        self.assertEqual(with_cache, without)

    def test_a_plain_copy_is_not_kept(self):
        ctx = self.context()
        entry = self.resize_entry()
        folder = os.path.join(self.folder, "Textures")
        os.makedirs(folder)
        textures.write_entry(entry, folder, (2048, 2048), (2048, 2048), ctx)
        self.assertFalse(os.path.exists(ctx.params["cache"]["folder"]))

    def test_a_changed_source_picture_is_made_again(self):
        made = []

        def writer(source, target, width, height):
            made.append(source)
            with open(target, "wb") as handle:
                handle.write(open(source, "rb").read()[:3])

        entry, _ = self.write_with(self.context(), writer)
        with open(entry["source"], "wb") as handle:
            handle.write(b"new source pixels, longer than before")
        self.write_with(self.context(), writer)
        self.assertEqual(len(made), 2)


if __name__ == "__main__":
    unittest.main()
