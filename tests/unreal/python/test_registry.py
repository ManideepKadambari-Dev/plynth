import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402,F401
from plynth_unreal import checks, steps  # noqa: E402
from plynth_unreal.registry import CHECKS, STEPS, discover  # noqa: E402


class RegistryTests(unittest.TestCase):
    def test_every_step_and_check_loads_in_the_planned_order(self):
        discover(steps)
        discover(checks)
        names = [entry.name for entry in STEPS.ordered()]
        planned = ["ownership", "materials_file", "folders", "swap_probe", "meshes", "parts", "lods", "lightmaps", "far_proxy", "kit",
                   "openings", "library_textures", "textures", "library_meshes", "master", "instances", "library_instances",
                   "old_parents", "shader_budget", "slots", "openings_blueprint",
                   "data_files", "starter_level", "level", "openings_actors", "placements",
                   "spot_lights", "strip_lights", "part_slots", "cleanup", "save"]
        self.assertEqual(names, planned)
        ids = [entry.id for entry in CHECKS.ordered()]
        self.assertIn("library", ids)
        self.assertIn("user_slots", ids)
        self.assertLess(ids.index("master"), ids.index("material_slots"))
        self.assertLess(ids.index("master"), ids.index("shader_budget"))
        self.assertIn("nanite", ids)
        self.assertIn("placements", ids)
        self.assertIn("strip_lights", ids)
        self.assertIn("spot_lights", ids)


if __name__ == "__main__":
    unittest.main()
