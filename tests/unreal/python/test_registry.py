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
        planned = ["leave_level", "ownership", "stand_ins", "materials_file", "folders", "furniture_room", "library_textures", "master", "instances",
                   "swap_probe", "meshes", "far_proxy", "kit", "openings", "textures", "library_materials", "library_meshes", "lightmaps",
                   "instances_late", "library_instances",
                   "old_parents", "furniture_shown", "lod_reduction", "slots", "slot_audit", "starter_level", "ies_profiles", "assembly", "piece_blueprints", "classes", "looks", "shader_budget",
                   "data_files", "upgrade", "blueprint", "copy_looks", "exterior_blueprint", "interior_blueprint", "world", "interior_copies",
                   "data_layers", "packed_level", "cleanup", "show_building", "save"]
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
        self.assertIn("light_budget", ids)
        self.assertIn("pieces", ids)
        self.assertLess(ids.index("blueprint"), ids.index("pieces"))
        self.assertIn("exterior", ids)
        self.assertIn("interior", ids)
        self.assertIn("packed", ids)
        self.assertIn("slot_materials", ids)


if __name__ == "__main__":
    unittest.main()
