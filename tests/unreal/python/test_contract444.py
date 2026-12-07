import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from plynth_unreal import virtual_textures  # noqa: E402
from plynth_unreal.context import Context  # noqa: E402
from plynth_unreal.result import Result  # noqa: E402


class SharedLibraryContextTests(unittest.TestCase):
    def context(self, **changes):
        with fake_engine.temp_folder() as folder:
            job = fake_engine.job(folder, **changes)
            return Context(job, Result(job["job_id"]))

    def test_the_library_paths_are_the_projects_shared_folders(self):
        context = self.context()
        self.assertEqual(context.library_path, "/Game/Plynth/Library")
        self.assertEqual(context.library_assets_folder, "/Game/Plynth/Library/Assets")
        self.assertEqual(context.library_textures_folder, "/Game/Plynth/Library/Textures")
        self.assertEqual(context.master_folder, "/Game/Plynth/Library/Master")

    def test_all_runs_the_shell_and_the_parts_steps(self):
        context = self.context()
        self.assertTrue(context.send_shell())
        self.assertTrue(context.send_parts())

    def test_shell_runs_only_the_shell_steps(self):
        context = self.context(send="shell")
        self.assertTrue(context.send_shell())
        self.assertFalse(context.send_parts())

    def test_parts_runs_only_the_parts_steps(self):
        context = self.context(send="parts")
        self.assertFalse(context.send_shell())
        self.assertTrue(context.send_parts())

    def test_virtual_textures_are_off_until_the_setting_is_read(self):
        self.assertFalse(virtual_textures.enabled())


class NotExactResultTests(unittest.TestCase):
    def test_the_list_is_written_only_when_there_is_one(self):
        result = Result("link-3f9a07c1")
        self.assertNotIn("material_not_exact", result.to_json())
        result.not_exact("MI_Velvet", ["sheen"])
        result.not_exact("MI_Velvet", ["sheen", "clear_coat"])
        self.assertEqual(result.to_json()["material_not_exact"],
                         [{"material": "MI_Velvet", "features": ["sheen", "clear_coat"]}])


if __name__ == "__main__":
    unittest.main()
