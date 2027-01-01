import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import temp_folder  # noqa: E402
from plynth_unreal import plugin_install  # noqa: E402


# Writes a file, making its folder.
def put(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(text)


class PluginInstallTests(unittest.TestCase):
    def setUp(self):
        self.manager = temp_folder()
        self.root = self.manager.__enter__()
        self.source = self.root + "/src"
        put(self.source + "/PlynthLink.uplugin", "{}")
        put(self.source + "/Source/PlynthLink/A.cpp", "a")
        put(self.source + "/Binaries/Win64/old.dll", "skip")
        self.project = self.root + "/Game"
        put(self.project + "/Game.uproject", json.dumps({"FileVersion": 3}))

    def tearDown(self):
        self.manager.__exit__(None, None, None)

    def uproject(self):
        with open(self.project + "/Game.uproject", "r", encoding="utf-8") as handle:
            return json.load(handle)

    def test_minor_version(self):
        self.assertEqual(plugin_install.minor_version("5.9.0"), "5.9")
        self.assertEqual(plugin_install.minor_version("5.10"), "5.10")
        with self.assertRaises(ValueError):
            plugin_install.minor_version("five")

    def test_install_copies_enables_and_skips_binaries(self):
        self.assertEqual(plugin_install.install(self.project, "5.9.0", self.source), "installed")
        target = self.project + "/Plugins/PlynthLink"
        self.assertTrue(os.path.isfile(target + "/PlynthLink.uplugin"))
        self.assertTrue(os.path.isfile(target + "/Source/PlynthLink/A.cpp"))
        self.assertFalse(os.path.exists(target + "/Binaries"))
        self.assertEqual(self.uproject()["Plugins"], [{"Name": "PlynthLink", "Enabled": True},
                                                      {"Name": "PythonScriptPlugin", "Enabled": True}])
        self.assertFalse(os.path.exists(self.project + "/Config"))

    def test_second_install_is_current_and_a_change_installs_again(self):
        plugin_install.install(self.project, "5.9.0", self.source)
        self.assertEqual(plugin_install.install(self.project + "/Game.uproject", "5.9.0", self.source), "current")
        put(self.source + "/Source/PlynthLink/A.cpp", "changed")
        self.assertEqual(plugin_install.install(self.project, "5.9.0", self.source), "installed")
        with open(self.project + "/Plugins/PlynthLink/Source/PlynthLink/A.cpp", encoding="utf-8") as handle:
            self.assertEqual(handle.read(), "changed")
        self.assertEqual(len(self.uproject()["Plugins"]), 2)

    def test_prebuilt_binaries_of_the_minor_version_go_along(self):
        put(self.source + "/Prebuilt/5.9/Binaries/Win64/UnrealEditor-PlynthLink.dll", "dll")
        plugin_install.install(self.project, "5.9.2", self.source)
        self.assertTrue(os.path.isfile(self.project + "/Plugins/PlynthLink/Binaries/Win64/UnrealEditor-PlynthLink.dll"))
        other = self.root + "/Other"
        put(other + "/Other.uproject", "{}")
        plugin_install.install(other, "5.8.0", self.source)
        self.assertFalse(os.path.exists(other + "/Plugins/PlynthLink/Binaries"))

    def test_a_prebuilt_folder_without_the_module_is_not_copied(self):
        put(self.source + "/Prebuilt/5.9/Binaries/Win64/UnrealEditor.modules", "{}")
        plugin_install.install(self.project, "5.9.0", self.source)
        self.assertFalse(os.path.exists(self.project + "/Plugins/PlynthLink/Binaries"))

    def test_a_disabled_entry_is_enabled_and_a_missing_project_is_an_error(self):
        put(self.project + "/Game.uproject", json.dumps({"Plugins": [{"Name": "PlynthLink", "Enabled": False}]}))
        plugin_install.install(self.project, "5.9.0", self.source)
        self.assertTrue(self.uproject()["Plugins"][0]["Enabled"])
        with self.assertRaises(FileNotFoundError):
            plugin_install.install(self.root + "/src", "5.9.0", self.source)

    # A built module keeps its length and the place of every text, and names no folder of the PC that built it.
    def test_local_folders_are_taken_out_of_a_built_module(self):
        with temp_folder() as folder:
            module = os.path.join(folder, "module.dll")
            engine = os.path.abspath(os.path.join(folder, "Some One", "UE_5.9"))
            text = os.path.join(engine, "Engine", "Array.h").replace("/", "\\").encode("utf-8")
            data = b"\x01\x02" + text + b"\0next\0"
            with open(module, "wb") as handle:
                handle.write(data)
            self.assertEqual(plugin_install.remove_local_paths(module, [engine]), 1)
            with open(module, "rb") as handle:
                cleaned = handle.read()
            self.assertEqual(len(cleaned), len(data))
            self.assertTrue(cleaned.startswith(b"\x01\x02Engine\\Array.h\0"))
            self.assertTrue(cleaned.endswith(b"\0next\0"))
            self.assertNotIn(b"Some One", cleaned)
            self.assertEqual(plugin_install.remove_local_paths(module, [engine]), 0)

    def test_main_usage(self):
        self.assertEqual(plugin_install.main([]), 2)


if __name__ == "__main__":
    unittest.main()
