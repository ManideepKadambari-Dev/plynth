import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
import fake_unreal  # noqa: E402
from fake_engine import Material, MaterialInstanceConstant, Store, document, engine, material, temp_folder  # noqa: E402
from plynth_unreal import parameters, shader_budget  # noqa: E402
from plynth_unreal.checks import master as master_check  # noqa: E402
from plynth_unreal.checks import shader_budget as budget_check  # noqa: E402
from plynth_unreal.steps import instances  # noqa: E402
from plynth_unreal.steps import shader_budget as budget_step  # noqa: E402
from test_master import build  # noqa: E402

PACKAGE = os.path.join(HERE, "..", "..", "..", "engines", "unreal", "plynth_unreal")
MASTER = "/Game/Plynth/Library/Master"


# Returns the plan of an instance with a blend, a model, two sided or not and some switches on.
def plan(blend="opaque", model="standard", two_sided=False, switches=()):
    return {"switches": dict((name, True) for name in switches),
            "overrides": {"blend": blend, "model": model, "two_sided": two_sided}}


class AgreedListTests(unittest.TestCase):
    # Every switch of the parameter tables is on the agreed list with a reason, and the list names nothing more.
    def test_the_tables_and_the_list_agree(self):
        self.assertEqual(shader_budget.unlisted_switches(shader_budget.table_switches()), [],
                         "add the new switch to STATIC_SWITCHES in shader_budget.py with its reason")
        self.assertEqual(sorted(shader_budget.STATIC_SWITCHES), shader_budget.table_switches(),
                         "remove the switch the master no longer has from STATIC_SWITCHES")
        self.assertEqual(shader_budget.missing_reasons(), [])

    # Every static switch node the graph really builds is on the agreed list.
    def test_the_built_graph_has_only_listed_switches(self):
        for mode in master_graph_modes():
            _, recorder = build(mode)
            built = set(made.properties.get("parameter_name") for made in recorder.made
                        if made.properties.get("parameter_name") is not None and
                        type(made).__name__ == "MaterialExpressionStaticSwitchParameter")
            self.assertTrue(built)
            self.assertEqual(shader_budget.unlisted_switches(built), [], mode)

    # The one master is listed, and only the files the list names make a master material, new or copied from the
    # engine's own.
    def test_only_listed_makers_make_a_master(self):
        self.assertIn(parameters.MASTER_NAME, shader_budget.MASTERS)
        makers = set()
        for folder, _, files in os.walk(PACKAGE):
            for name in files:
                if not name.endswith(".py"):
                    continue
                path = os.path.join(folder, name)
                with open(path, encoding="utf-8") as handle:
                    if re.search(r"MaterialFactoryNew\s*\(|duplicate_asset\s*\(", handle.read()):
                        makers.add(os.path.relpath(path, PACKAGE).replace("\\", "/"))
        listed = set(entry["maker"] for entry in shader_budget.MASTERS.values())
        self.assertEqual(makers, listed, "list the new master in MASTERS in shader_budget.py with its reason")

    # The blends with a reason are exactly the blends instances can set.
    def test_every_blend_has_a_reason(self):
        self.assertEqual(sorted(shader_budget.BLENDS), sorted(parameters.BLEND_MODES))
        self.assertIn("translucent", shader_budget.BLENDS)


class CountTests(unittest.TestCase):
    # Instances with the same switches and overrides share one permutation; any difference makes another.
    def test_counts_distinct_combinations(self):
        same = [shader_budget.plan_combination(plan(switches=("UseBaseColorMap",))) for _ in range(3)]
        self.assertEqual(shader_budget.count(same), 1)
        mixed = same + [shader_budget.plan_combination(plan("translucent", switches=("UseTransmission",))),
                        shader_budget.plan_combination(plan(two_sided=True, switches=("UseBaseColorMap",))),
                        shader_budget.plan_combination(plan(switches=("UseBaseColorMap", "UseNormalMap")))]
        self.assertEqual(shader_budget.count(mixed), 4)
        self.assertEqual(shader_budget.count([]), 0)

    # A switch set off counts as off, and in the master's own shading mode the model follows the switches.
    def test_off_switches_and_expression_mode(self):
        off = plan()
        off["switches"]["UseNormalMap"] = False
        self.assertEqual(shader_budget.plan_combination(off), shader_budget.plan_combination(plan()))
        coat = plan(model="clear_coat")
        self.assertNotEqual(shader_budget.plan_combination(coat), shader_budget.plan_combination(plan()))
        self.assertEqual(shader_budget.plan_combination(coat, False), shader_budget.plan_combination(plan(), False))

    def test_summary(self):
        self.assertEqual(shader_budget.summary(1, 1),
                         "This send uses 1 shader permutation of M_Plynth_Master over 1 material instance.")
        self.assertIn("3 shader permutations", shader_budget.summary(3, 7))


class SendTests(unittest.TestCase):
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.master = self.store.add(Material(MASTER + "/" + parameters.MASTER_NAME))

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Runs the instance step and the count for three plain materials and a glass one.
    def send(self):
        entries = [material("RedBrick", values={"roughness": 0.9}), material("OakPlanks", values={"roughness": 0.4}),
                   material("Plaster", values={"roughness": 0.7}), material("Glass", blend="translucent")]
        ctx = fake_engine.context(self.folder, document(entries, []))
        ctx.parents = {"master": self.master}
        instances.run(ctx)
        budget_step.run(ctx)
        return ctx

    # The count goes in the result and its notes; a user changed instance is read from the engine.
    def test_the_send_reports_its_permutations(self):
        ctx = self.send()
        self.assertEqual(ctx.result.shader_permutations, 2)
        self.assertEqual(ctx.result.to_json()["shader_permutations"], 2)
        self.assertIn(shader_budget.summary(2, 4), ctx.result.notes)
        changed = self.store.add(MaterialInstanceConstant("/Game/Plynth/House/Materials/MI_Mine"))
        changed.switches = {"UseSheen": True}
        ctx.made_instances[changed.path] = (changed, None)
        budget_step.run(ctx)
        self.assertEqual(ctx.result.shader_permutations, 3)

    # The check passes for the listed master and fails for a switch or a master that is not listed.
    def test_the_check_names_what_is_not_listed(self):
        ctx = self.send()
        ctx.result.asset(MASTER + "/" + parameters.MASTER_NAME, "material", "unchanged")
        lists = {"switch": set(shader_budget.STATIC_SWITCHES)}
        original = master_check.found_parameters
        try:
            budget_check.found_parameters = lambda material: lists
            status, message = budget_check.run(ctx)
            self.assertEqual(status, "pass", message)
            self.assertIn("2 shader permutations", message)
            lists["switch"].add("UseSparkle")
            ctx.result.asset(MASTER + "/M_Plynth_Sparkle", "material", "created")
            status, message = budget_check.run(ctx)
        finally:
            budget_check.found_parameters = original
        self.assertEqual(status, "fail")
        self.assertIn("UseSparkle", message)
        self.assertIn("M_Plynth_Sparkle", message)


# Returns both ways the master can pick the shading model.
def master_graph_modes():
    from plynth_unreal import master
    return (master.MODE_OVERRIDE, master.MODE_EXPRESSION)

    # The far version's material, named after its building, counts as the agreed master M_Far.
    def test_the_far_material_is_the_agreed_master(self):
        ctx = self.send()
        ctx.far_proxy = {"material": "/Game/Plynth/House_Far/Materials/M_House_Far_Far"}
        ctx.result.asset(ctx.far_proxy["material"], "material", "created")
        lists = {"switch": set(shader_budget.STATIC_SWITCHES)}
        original = budget_check.found_parameters
        try:
            budget_check.found_parameters = lambda material: lists
            status, message = budget_check.run(ctx)
            self.assertEqual(status, "pass", message)
            ctx.far_proxy = None
            status, message = budget_check.run(ctx)
            self.assertEqual(status, "fail")
            self.assertIn("M_House_Far_Far", message)
        finally:
            budget_check.found_parameters = original


if __name__ == "__main__":
    unittest.main()
