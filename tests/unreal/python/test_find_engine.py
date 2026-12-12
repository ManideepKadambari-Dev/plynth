"""Tests of find-engine.ps1, which picks the Unreal Engine the test runners start, against made up install folders."""
import json
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
RUNNERS = os.path.join(HERE, "..")
FIND_ENGINE = os.path.join(RUNNERS, "find-engine.ps1")
TEST_PROJECT = os.path.join(HERE, "..", "..", "..", "engines", "unreal", "tests", "PlynthLinkTest", "PlynthLinkTest.uproject")
POWERSHELL = shutil.which("powershell.exe") or shutil.which("pwsh")


# Makes an install folder with UnrealEditor.exe and a Build.version of the given version.
def make_install(root, name, major, minor, patch, editor=True):
    folder = os.path.join(root, name)
    os.makedirs(os.path.join(folder, "Engine", "Build"))
    with open(os.path.join(folder, "Engine", "Build", "Build.version"), "w", encoding="utf-8") as handle:
        json.dump({"MajorVersion": major, "MinorVersion": minor, "PatchVersion": patch}, handle)
    if editor:
        binaries = os.path.join(folder, "Engine", "Binaries", "Win64")
        os.makedirs(binaries)
        with open(os.path.join(binaries, "UnrealEditor.exe"), "wb") as handle:
            handle.write(b"MZ")
    return folder


# Gives the UnrealEditor.exe of an install folder.
def editor_of(folder):
    return os.path.join(folder, "Engine", "Binaries", "Win64", "UnrealEditor.exe")


# Quotes a text for a PowerShell single quoted string.
def quoted(text):
    return "'" + text.replace("'", "''") + "'"


@unittest.skipUnless(POWERSHELL, "PowerShell is not installed")
class FindEngineTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        # The long form of the folder, so a runner whose temp path holds a short 8.3 name compares equal.
        self.root = os.path.realpath(self.folder.name)
        self.v58 = make_install(self.root, "UE_5.8", 5, 8, 1)
        self.v59 = make_install(self.root, "UE_5.9", 5, 9, 0)
        make_install(self.root, "UE_4.27", 4, 27, 2)
        make_install(self.root, "UE_5.99", 5, 99, 0, editor=False)
        self.roots = [self.v58, self.v59, os.path.join(self.root, "UE_4.27"), os.path.join(self.root, "UE_5.99"),
                      os.path.join(self.root, "gone")]

    def tearDown(self):
        self.folder.cleanup()

    # Runs one PowerShell line with find-engine.ps1 loaded and gives (exit code, printed text).
    def run_ps(self, line):
        script = "$ErrorActionPreference = 'Stop'; Set-StrictMode -Version 2; . %s; %s" % (quoted(FIND_ENGINE), line)
        done = subprocess.run([POWERSHELL, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", script],
                              capture_output=True, text=True, timeout=120)
        return done.returncode, (done.stdout + done.stderr).strip()

    # Gives the editor Resolve-UnrealEditor picks for -Editor and -Engine among the made up installs.
    def resolve(self, editor="", engine="", roots=None):
        listed = "@(%s)" % ", ".join(quoted(path) for path in (self.roots if roots is None else roots))
        return self.run_ps("Resolve-UnrealEditor %s %s %s" % (quoted(editor), quoted(engine), listed))

    def test_the_newest_unreal_engine_5_with_an_editor_is_picked(self):
        self.assertEqual(self.resolve(), (0, editor_of(self.v59)))

    def test_a_two_digit_minor_version_counts_as_newer(self):
        v510 = make_install(self.root, "UE_5.10", 5, 10, 0)
        self.assertEqual(self.resolve(roots=self.roots + [v510]), (0, editor_of(v510)))

    def test_engine_picks_a_version_or_a_folder(self):
        self.assertEqual(self.resolve(engine="5.8"), (0, editor_of(self.v58)))
        self.assertEqual(self.resolve(engine="5.9.0"), (0, editor_of(self.v59)))
        self.assertEqual(self.resolve(engine=self.v58), (0, editor_of(self.v58)))

    def test_editor_wins_over_engine(self):
        self.assertEqual(self.resolve(editor="C:/Elsewhere/UnrealEditor.exe", engine="5.8"),
                         (0, "C:/Elsewhere/UnrealEditor.exe"))

    def test_a_version_that_is_not_installed_or_no_install_at_all_stops_the_run(self):
        code, text = self.resolve(engine="5.7")
        self.assertNotEqual(code, 0)
        self.assertIn("Unreal Engine 5.7 is not installed", text)
        code, text = self.resolve(roots=[os.path.join(self.root, "UE_4.27")])
        self.assertNotEqual(code, 0)
        self.assertIn("No Unreal Engine 5 install was found", text)

    def test_the_project_copy_gets_the_association_of_the_engine_used(self):
        copy = os.path.join(self.root, "PlynthLinkTest.uproject")
        shutil.copyfile(TEST_PROJECT, copy)
        code, text = self.run_ps("Set-EngineAssociation %s %s" % (quoted(copy), quoted(editor_of(self.v59))))
        self.assertEqual(code, 0, text)
        with open(copy, "r", encoding="utf-8-sig") as handle:
            project = json.load(handle)
        self.assertEqual(project["EngineAssociation"], "5.9")
        self.assertIn({"Name": "PythonScriptPlugin", "Enabled": True}, project["Plugins"])
        self.assertEqual(self.run_ps("Get-EngineAssociation %s" % quoted(editor_of(self.v58))), (0, "5.8"))


class RunnerTests(unittest.TestCase):
    def test_no_runner_names_one_engine_version_and_each_finds_the_engine(self):
        for name in ("run-headless.ps1", "run-perf.ps1", "run-packaged-perf.ps1"):
            with open(os.path.join(RUNNERS, name), "r", encoding="utf-8") as handle:
                text = handle.read()
            self.assertNotIn("UE_5.", text, name)
            self.assertIn(". (Join-Path $PSScriptRoot 'find-engine.ps1')", text, name)
            self.assertIn("$Editor = Resolve-UnrealEditor $Editor $Engine", text, name)
            self.assertIn("Set-EngineAssociation", text, name)

    def test_the_test_project_names_no_engine_version(self):
        with open(TEST_PROJECT, "r", encoding="utf-8-sig") as handle:
            self.assertNotIn("EngineAssociation", json.load(handle))


if __name__ == "__main__":
    unittest.main()
