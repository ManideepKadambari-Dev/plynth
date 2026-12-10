import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import temp_folder, write_json  # noqa: E402
from plynth_unreal.checks import scale  # noqa: E402

BOUNDS = {"min": [0.0, 0.0, 0.0], "max": [4.0, 4.0, 3.0]}


class ScaleWithKitTests(unittest.TestCase):
    # Returns a context whose job names an assembly with the given component names.
    def context(self, folder, names):
        if names is not None:
            write_json(folder, "House_assembly.json", {"components": [{"name": name} for name in names]})
        checks = {"expected_bounds": BOUNDS, "screenshot": None, "swap_probe": None, "perf": None}
        return fake_engine.context(folder, assembly_file="House_assembly.json" if names is not None else None,
                                   checks=checks)

    def test_kit_components_mean_the_walls_are_not_in_the_meshes(self):
        with temp_folder() as folder:
            ctx = self.context(folder, ["Shell_f1", "Kit_Wall_50x300x20_a1b2c3d4e5f6_0"])
            self.assertTrue(scale.kit_holds_walls(ctx))
            status, message = scale.run(ctx)
            self.assertEqual(status, "pass")
            self.assertIn("kit", message)

    def test_no_kit_components_or_no_assembly_means_the_walls_are_measured(self):
        with temp_folder() as folder:
            self.assertFalse(scale.kit_holds_walls(self.context(folder, ["Shell_f1"])))
        with temp_folder() as folder:
            self.assertFalse(scale.kit_holds_walls(self.context(folder, None)))
        with temp_folder() as folder:
            ctx = self.context(folder, None)
            ctx.job["assembly_file"] = "Missing_assembly.json"
            self.assertFalse(scale.kit_holds_walls(ctx))


if __name__ == "__main__":
    unittest.main()
