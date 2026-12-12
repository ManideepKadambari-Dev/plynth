"""Tests of the perf runner's kept project: when the buildings of an earlier send are used again, and what each run
clears."""
import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))

import perf_project  # noqa: E402

BLUEPRINTS = ["/Game/Plynth/House/BP_House", "/Game/Plynth/Apartment/BP_Apartment"]


# Writes a file with some text, making its folders.
def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(text)


class KeyTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        root = self.folder.name
        self.plynth = os.path.join(root, "plynth.com")
        write(self.plynth, "build 1")
        self.sample = os.path.join(root, "samples", "house")
        write(os.path.join(self.sample, "project.json"), "{}")
        self.scripts = os.path.join(root, "plynth_unreal")
        write(os.path.join(self.scripts, "assembly.py"), "x = 1")
        self.inputs = {"plynth": self.plynth, "samples": [["house", self.sample]], "scripts": [self.scripts],
                       "switches": {"nanite": "on", "far": "off"}}

    def tearDown(self):
        self.folder.cleanup()

    def test_the_key_changes_with_the_build_the_samples_the_scripts_and_the_switches(self):
        first = perf_project.send_key(self.inputs)
        self.assertEqual(first, perf_project.send_key(self.inputs))
        # Compiled Python does not count.
        write(os.path.join(self.scripts, "__pycache__", "assembly.cpython-314.pyc"), "compiled")
        self.assertEqual(first, perf_project.send_key(self.inputs))
        keys = {first}
        write(self.plynth, "build 2")
        keys.add(perf_project.send_key(self.inputs))
        write(os.path.join(self.sample, "plan.json"), "{}")
        keys.add(perf_project.send_key(self.inputs))
        write(os.path.join(self.scripts, "assembly.py"), "x = 2")
        keys.add(perf_project.send_key(self.inputs))
        self.inputs["switches"]["far"] = "on"
        keys.add(perf_project.send_key(self.inputs))
        self.assertEqual(len(keys), 5)


class ProjectTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.project = self.folder.name

    def tearDown(self):
        self.folder.cleanup()

    def add_blueprints(self):
        for path in BLUEPRINTS:
            write(perf_project.blueprint_file(self.project, path), "asset")

    def test_sends_are_used_again_only_when_nothing_changed_and_the_blueprints_are_there(self):
        perf_project.init(self.project, "template")
        self.assertFalse(perf_project.check(self.project, "k1")["reuse"])
        perf_project.record(self.project, "k1", BLUEPRINTS)
        found = perf_project.check(self.project, "k1")
        self.assertFalse(found["reuse"])
        self.assertIn("missing", found["why"])
        self.add_blueprints()
        self.assertEqual(perf_project.check(self.project, "k1"),
                         {"reuse": True, "why": "nothing changed since the sends", "blueprints": BLUEPRINTS})
        self.assertFalse(perf_project.check(self.project, "k2")["reuse"])
        self.assertFalse(perf_project.check(self.project, "k1", resend=True)["reuse"])
        # A second init keeps the recorded sends.
        perf_project.init(self.project, "template")
        self.assertTrue(perf_project.check(self.project, "k1")["reuse"])

    def test_a_project_keeps_the_renderer_settings_it_was_made_with(self):
        perf_project.init(self.project, "template")
        with self.assertRaisesRegex(ValueError, "made with -ProjectSettings template"):
            perf_project.init(self.project, "test")

    def test_each_run_starts_without_the_last_run_level_and_keeps_the_rest(self):
        self.add_blueprints()
        for folder in perf_project.LEVEL_FOLDERS:
            write(os.path.join(self.project, *folder.split("/"), "A", "x.uasset"), "level")
        write(os.path.join(self.project, "DerivedDataCache", "cache.ddp"), "shaders")
        self.assertEqual(perf_project.clear_level(self.project), list(perf_project.LEVEL_FOLDERS))
        self.assertEqual(perf_project.clear_level(self.project), [])
        self.assertTrue(os.path.isfile(os.path.join(self.project, "DerivedDataCache", "cache.ddp")))
        self.assertTrue(all(os.path.isfile(perf_project.blueprint_file(self.project, path)) for path in BLUEPRINTS))

    def test_the_project_starts_without_a_frame_rate_limit_and_keeps_its_own_settings(self):
        engine = os.path.join(self.project, "Config", "DefaultEngine.ini")
        write(engine, "[/Script/Engine.RendererSettings]\nr.AllowStaticLighting=False\n")
        self.assertEqual(perf_project.uncap(self.project), ["Config/DefaultEngine.ini", "Config/DefaultEditorSettings.ini"])
        with open(engine, "r", encoding="utf-8") as handle:
            first = handle.read()
        # A second run puts the same block in place of the first one.
        perf_project.uncap(self.project)
        with open(engine, "r", encoding="utf-8") as handle:
            text = handle.read()
        self.assertEqual(text, first)
        self.assertEqual(text.count(perf_project.UNCAP_START), 1)
        self.assertTrue(text.startswith("[/Script/Engine.RendererSettings]\nr.AllowStaticLighting=False\n\n"))
        for line in ("[/Script/UnrealEd.EditorEngine]", "bSmoothFrameRate=False", "bUseFixedFrameRate=False",
                     'UpperBound=(Type="ERangeBoundTypes::Open")', "t.MaxFPS=1000", "r.VSync=0", "r.VSyncEditor=0"):
            self.assertIn(line, text)
        with open(os.path.join(self.project, "Config", "DefaultEditorSettings.ini"), "r", encoding="utf-8") as handle:
            settings = handle.read()
        for line in ("bThrottleCPUWhenNotForeground=False", "bEnableVSync=False", "bMonitorEditorPerformance=False"):
            self.assertIn(line, settings)

    def test_the_command_line_answers_in_one_json_line(self):
        def run(*argv):
            out = io.StringIO()
            with redirect_stdout(out):
                code = perf_project.main(list(argv))
            return code, json.loads(out.getvalue())

        code, answer = run("init", self.project, "template")
        self.assertEqual((code, answer["ok"], answer["stamp"]["sends"]), (0, True, None))
        code, answer = run("record", self.project, "k1", *BLUEPRINTS)
        self.assertEqual(answer["stamp"]["sends"]["blueprints"], BLUEPRINTS)
        self.add_blueprints()
        code, answer = run("check", self.project, "k1")
        self.assertTrue(answer["reuse"])
        code, answer = run("check", self.project, "k1", "--resend")
        self.assertFalse(answer["reuse"])
        code, answer = run("init", self.project, "test")
        self.assertEqual((code, answer["ok"]), (1, False))
        code, answer = run("uncap", self.project)
        self.assertEqual((code, len(answer["written"])), (0, 2))
        code, answer = run("nothing")
        self.assertEqual(code, 1)
        self.assertEqual(perf_project.blueprint_file(self.project, "/Engine/BP"), None)


if __name__ == "__main__":
    unittest.main()
