import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402,F401
from plynth_unreal import jobfile  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402


class JobFileTests(unittest.TestCase):
    # Returns the message of the bad_job error a job raises, or None when it is valid.
    def problem(self, **changes):
        with fake_engine.temp_folder() as folder:
            try:
                jobfile.validate(fake_engine.job(folder, **changes))
            except LinkError as error:
                self.assertEqual(error.code, "bad_job")
                return error.message
        return None

    def test_a_version_2_job_is_valid(self):
        self.assertIsNone(self.problem())

    def test_the_job_version_is_2(self):
        self.assertEqual(jobfile.JOB_VERSION, 2)
        self.assertIn("version", self.problem(version=1))

    def test_the_old_texture_and_material_lists_are_not_accepted(self):
        message = self.problem(textures=[], materials=[])
        self.assertIn("unknown field", message)

    def test_the_materials_file_is_needed(self):
        with fake_engine.temp_folder() as folder:
            value = fake_engine.job(folder)
            del value["materials_file"]
            with self.assertRaises(LinkError) as caught:
                jobfile.validate(value)
            self.assertIn("materials_file", caught.exception.message)

    def test_the_materials_file_name_has_the_form(self):
        self.assertIsNone(self.problem(materials_file="My_Flat_materials.json"))
        self.assertIn("wrong form", self.problem(materials_file="materials.json"))
        self.assertIn("wrong form", self.problem(materials_file="a/b_materials.json"))

    def test_the_materials_file_is_null_exactly_when_materials_are_not_packed(self):
        self.assertIsNone(self.problem(pack_materials=False, materials_file=None))
        self.assertIn("not null", self.problem(pack_materials=False))
        self.assertIn("null", self.problem(materials_file=None))

    def test_the_swap_probe_is_a_slot_name_or_null(self):
        checks = {"expected_bounds": None, "screenshot": None, "swap_probe": "Wall_w3_Left"}
        self.assertIsNone(self.problem(checks=checks))
        self.assertIsNone(self.problem(checks=dict(checks, swap_probe=None)))
        self.assertIn("wrong form", self.problem(checks=dict(checks, swap_probe="Wall w3")))

    def test_checks_without_the_swap_probe_field_are_refused(self):
        self.assertIn("swap_probe", self.problem(checks={"expected_bounds": None, "screenshot": None}))


if __name__ == "__main__":
    unittest.main()
