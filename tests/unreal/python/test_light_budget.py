import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402,F401
from plynth_unreal import assembly  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal.checks import blueprint as blueprint_check, light_budget  # noqa: E402


class Light:
    def __init__(self, shadows):
        self.props = {"component_tags": [bp.CLASS_PREFIX + "light_point"], "cast_shadows": shadows}

    def get_editor_property(self, name):
        if name not in self.props:
            raise AttributeError(name)
        return self.props[name]


class Mesh:
    def get_editor_property(self, name):
        if name == "component_tags":
            return [bp.CLASS_PREFIX + "mesh"]
        raise AttributeError(name)


class Ctx:
    def __init__(self, budgets, groups=("shell", "openings", "props")):
        self.budgets = budgets
        self.groups = set(groups)


# Builds a Blueprint with the given number of lights, how many of them cast shadows, and one mesh.
def blueprint_with(lights, shadowed):
    found = {"Shell": Mesh()}
    for index in range(lights):
        found["Lamp%d" % index] = Light(index < shadowed)
    return found


class LightBudgetTests(unittest.TestCase):
    def run_check(self, ctx, found):
        with mock.patch.object(blueprint_check, "built", lambda c: found):
            return light_budget.run(ctx)

    def test_no_budget_passes_without_looking(self):
        self.assertEqual(self.run_check(Ctx(None), blueprint_with(50, 50))[0], "pass")
        self.assertEqual(self.run_check(Ctx({"lights": None, "shadowed_lights": None}), blueprint_with(50, 50))[0], "pass")

    def test_under_at_and_over_the_light_count(self):
        budgets = {"lights": 4, "shadowed_lights": None}
        self.assertEqual(self.run_check(Ctx(budgets), blueprint_with(3, 3))[0], "pass")
        self.assertEqual(self.run_check(Ctx(budgets), blueprint_with(4, 4))[0], "pass")
        status, message = self.run_check(Ctx(budgets), blueprint_with(5, 0))
        self.assertEqual(status, "warning")
        self.assertIn("5 lights for a budget of 4", message)

    def test_under_at_and_over_the_shadow_count(self):
        budgets = {"lights": None, "shadowed_lights": 2}
        self.assertEqual(self.run_check(Ctx(budgets), blueprint_with(6, 1))[0], "pass")
        self.assertEqual(self.run_check(Ctx(budgets), blueprint_with(6, 2))[0], "pass")
        status, message = self.run_check(Ctx(budgets), blueprint_with(6, 3))
        self.assertEqual(status, "warning")
        self.assertIn("3 lights that cast shadows for a budget of 2", message)

    def test_both_over_gives_one_sentence(self):
        status, message = self.run_check(Ctx({"lights": 2, "shadowed_lights": 1}), blueprint_with(4, 3))
        self.assertEqual(status, "warning")
        self.assertEqual(message.count("."), 1)
        self.assertIn(" and ", message)

    def test_missing_blueprint_warns_and_a_send_without_props_passes(self):
        self.assertEqual(self.run_check(Ctx({"lights": 1, "shadowed_lights": None}), None)[0], "warning")
        self.assertEqual(self.run_check(Ctx({"lights": 1, "shadowed_lights": None}, groups=("shell",)), blueprint_with(9, 9))[0], "pass")

    # More shadowed lights on one place than Virtual Shadow Maps draw warn, with or without a budget, but not for a
    # send that leaves the lights alone.
    def test_shadow_overlap_warns_past_sixteen(self):
        ctx = Ctx(None)
        ctx.shadow_overlap = 16
        self.assertEqual(self.run_check(ctx, blueprint_with(2, 2))[0], "pass")
        ctx.shadow_overlap = 17
        status, message = self.run_check(ctx, blueprint_with(2, 2))
        self.assertEqual(status, "warning")
        self.assertIn("Up to 17 lights that cast shadows reach one place", message)
        self.assertIn("--shadows-per-room", message)
        budgeted = Ctx({"lights": 10, "shadowed_lights": None})
        budgeted.shadow_overlap = 20
        self.assertEqual(self.run_check(budgeted, blueprint_with(2, 2))[0], "warning")
        shell_only = Ctx(None, groups=("shell",))
        shell_only.shadow_overlap = 20
        self.assertEqual(self.run_check(shell_only, blueprint_with(2, 2))[0], "pass")

    def test_the_assembly_budgets_reach_the_context(self):
        ctx = Ctx(None)
        ctx.job = {}
        ctx.building = "Square"
        doc = {"tags": [], "budgets": {"lights": 8, "shadowed_lights": None}, "shadow_overlap": 3,
               "glow": [{"light": "ls1", "material": "Light_Strip", "nits": 4775.0}]}
        with mock.patch.object(assembly, "assembly_path", lambda c: "x"), mock.patch.object(assembly, "read", lambda p: doc), \
                mock.patch.object(assembly, "from_assembly", lambda *a: ([], [])), mock.patch.object(assembly, "import_places", lambda c: {}), \
                mock.patch.object(assembly, "add_draw_distances", lambda c, s: None):
            assembly.plan(ctx)
        self.assertEqual(ctx.budgets, {"lights": 8, "shadowed_lights": None})
        self.assertEqual(ctx.shadow_overlap, 3)
        self.assertEqual(ctx.glow, [{"light": "ls1", "material": "Light_Strip", "nits": 4775.0}])


if __name__ == "__main__":
    unittest.main()
