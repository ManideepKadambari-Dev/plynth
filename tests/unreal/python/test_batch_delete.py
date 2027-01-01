import os
import sys
import types
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

fake_unreal.install()

from plynth_unreal import components, link_bundle, ue  # noqa: E402
from plynth_unreal.steps import blueprint as blueprint_step  # noqa: E402


# An asset tool that counts how often it is asked, and refuses one path when many are deleted at once.
class Assets:
    def __init__(self, paths, refuses=()):
        self.paths = set(paths)
        self.refuses = set(refuses)
        self.batches = []
        self.single = []

    def does_asset_exist(self, path):
        return path in self.paths

    def load_asset(self, path):
        return path if path in self.paths else None

    def delete_loaded_assets(self, assets):
        self.batches.append(list(assets))
        self.paths -= set(assets) - self.refuses
        return not self.refuses

    def delete_asset(self, path):
        self.single.append(path)
        return False


class BatchDelete(unittest.TestCase):
    def delete(self, tool, paths):
        with mock.patch.object(ue, "assets", lambda: tool), mock.patch.object(ue, "in_memory", lambda path: None):
            return ue.delete_all(paths)

    def test_many_assets_go_in_one_call(self):
        tool = Assets(["/Game/A", "/Game/B", "/Game/C"])
        self.assertEqual(self.delete(tool, ["/Game/A", "/Game/B", "/Game/Missing"]), {"/Game/A", "/Game/B", "/Game/Missing"})
        self.assertEqual(tool.batches, [["/Game/A", "/Game/B"]])
        self.assertEqual(tool.single, [])
        self.assertEqual(tool.paths, {"/Game/C"})

    def test_what_stays_is_tried_alone_and_not_counted(self):
        tool = Assets(["/Game/A", "/Game/B"], refuses=["/Game/B"])
        self.assertEqual(self.delete(tool, ["/Game/A", "/Game/B"]), {"/Game/A"})
        self.assertEqual(tool.single, ["/Game/B"])


class BatchRemove(unittest.TestCase):
    def test_the_plugin_says_which_parts_are_gone(self):
        library = types.SimpleNamespace(remove_parts=lambda blueprint, names: [name for name in names if name != "Held"])
        with mock.patch.object(link_bundle, "plugin_library", lambda: library):
            self.assertEqual(link_bundle.remove_parts(None, ["Wall", "Held"]), {"Wall"})

    def test_an_older_plugin_leaves_all_to_the_caller(self):
        for library in (None, types.SimpleNamespace()):
            with mock.patch.object(link_bundle, "plugin_library", lambda found=library: found):
                self.assertEqual(link_bundle.remove_parts(None, ["Wall"]), set())


class Part:
    def __init__(self, name):
        self.name = name

    def get_name(self):
        return self.name


class PlacedParts(unittest.TestCase):
    def test_a_part_of_a_building_made_again_is_told(self):
        self.assertTrue(blueprint_step.thrown_away(Part("TRASH_StaticMeshComponent_165")))
        self.assertFalse(blueprint_step.thrown_away(Part("Shell_Glass")))

    def test_the_colour_data_goes_through_the_quiet_way(self):
        written = []
        with mock.patch.object(ue, "set_value", lambda part, name, value: written.append(name)):
            self.assertTrue(components.set_custom_data(Part("Shell_Glass"), [0.5]))
        self.assertEqual(written, ["custom_primitive_data"])


if __name__ == "__main__":
    unittest.main()
