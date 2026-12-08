import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import (Color, Material, MaterialInstanceConstant, Library, Store, Texture, document, engine,  # noqa: E402
                         material, temp_folder)
from plynth_unreal import instance_plan, instance_state, ue  # noqa: E402
from plynth_unreal.steps import cleanup, instances, old_parents  # noqa: E402

MATERIALS = "/Game/Plynth/House/Materials"
TEXTURES = "/Game/Plynth/House/Textures"
MASTER = "/Game/Plynth/Library/Master"


def entries():
    return [
        material("OakPlanks", textures={"base_color": "Textures/OakPlanks_BaseColor.jpg"}),
        material("Plaster", klass="plaster", values={"roughness": 0.9}),
        material("Neutral_Glass", blend="translucent", klass="glass", values={"opacity": 0.3}, two_sided=True),
    ]


SLOTS = [("Wall_w1_Left", "Plaster"), ("Wall_w1_Right", "Plaster"), ("Floor_f1", "OakPlanks"),
         ("Window_w1_Glass", "Neutral_Glass")]


class InstanceTests(unittest.TestCase):
    # Starts a pretend project with the three parents and the oak texture, and a context for the document.
    def setUp(self):
        self.store = Store()
        self.folder_manager = temp_folder()
        self.folder = self.folder_manager.__enter__()
        self.engine = engine(self.store)
        self.engine.__enter__()
        self.master = self.store.add(Material(MASTER + "/M_Plynth_Master"))
        self.master.tags[ue.TAG_BUILDING] = ""
        texture = self.store.add(Texture(TEXTURES + "/T_OakPlanks_BaseColor"))
        texture.tags[ue.TAG_SOURCE] = "stamp-1"

    def tearDown(self):
        self.engine.__exit__(None, None, None)
        self.folder_manager.__exit__(None, None, None)

    # Runs the instance step for a document and returns the context.
    def send(self, doc=None, **changes):
        ctx = fake_engine.context(self.folder, doc or document(entries(), SLOTS), **changes)
        ctx.parents = {"master": self.master}
        instances.run(ctx)
        return ctx

    def actions(self, ctx):
        return dict((entry["path"].rsplit("/", 1)[-1], entry["action"]) for entry in ctx.result.assets)

    def test_the_first_send_makes_the_material_instances(self):
        ctx = self.send()
        self.assertEqual(self.actions(ctx), {"MI_OakPlanks": "created", "MI_Plaster": "created",
                                             "MI_Neutral_Glass": "created"})

    def test_each_material_instance_has_the_master_as_parent(self):
        self.send()
        for name in ("MI_OakPlanks", "MI_Plaster", "MI_Neutral_Glass"):
            self.assertIs(self.store.assets[MATERIALS + "/" + name].props["parent"], self.master)

    def test_defaults_are_left_unset_on_the_material_instance(self):
        ctx = self.send(document([material("Plain")], []))
        plain = self.store.assets[MATERIALS + "/MI_Plain"]
        self.assertEqual(plain.props["scalar_parameter_values"], [])
        self.assertEqual(plain.props["vector_parameter_values"], [])
        self.assertEqual(plain.switches, {})
        self.assertEqual(self.actions(ctx)["MI_Plain"], "created")

    def test_the_maps_values_and_two_sided_setting_are_set(self):
        self.send()
        oak = self.store.assets[MATERIALS + "/MI_OakPlanks"]
        self.assertEqual(oak.switches, {"UseBaseColorMap": True})
        self.assertIs(oak.props["texture_parameter_values"][0].props["parameter_value"],
                      self.store.assets[TEXTURES + "/T_OakPlanks_BaseColor"])
        plaster = self.store.assets[MATERIALS + "/MI_Plaster"]
        self.assertEqual([(item.props["parameter_info"].props["name"], item.props["parameter_value"])
                          for item in plaster.props["scalar_parameter_values"]], [("Roughness", 0.9)])
        glass = self.store.assets[MATERIALS + "/MI_Neutral_Glass"]
        self.assertTrue(glass.props["base_property_overrides"].props["two_sided"])
        self.assertTrue(glass.props["base_property_overrides"].props["override_two_sided"])

    def test_the_blend_and_shading_model_are_overrides(self):
        self.send()
        glass = self.store.assets[MATERIALS + "/MI_Neutral_Glass"].props["base_property_overrides"].props
        self.assertTrue(glass["override_blend_mode"])
        self.assertEqual(glass["blend_mode"], "BlendMode.BLEND_TRANSLUCENT")
        self.assertFalse(glass["override_shading_model"])
        plaster = self.store.assets[MATERIALS + "/MI_Plaster"].props["base_property_overrides"].props
        self.assertFalse(plaster["override_blend_mode"])

    def test_a_clear_coat_material_overrides_the_shading_model(self):
        paint = material("Paint", klass="other", textures={"coat": "Textures/Paint_Coat.png"},
                         description={"features": ["clear_coat"], "depth_off": [], "not_carried": [],
                                      "overrides": {"blend": "opaque", "model": "clear_coat", "two_sided": False}})
        self.store.add(Texture(TEXTURES + "/T_Paint_Coat"))
        ctx = self.send(document([paint], []))
        instance = self.store.assets[MATERIALS + "/MI_Paint"]
        sets = instance.props["base_property_overrides"].props
        self.assertTrue(sets["override_shading_model"])
        self.assertEqual(sets["shading_model"], "MaterialShadingModel.MSM_CLEAR_COAT")
        self.assertTrue(instance.switches["UseClearCoat"])
        self.assertTrue(instance.switches["UseClearCoatMap"])
        self.assertEqual(ctx.not_exact, {})

    def test_what_the_master_cannot_carry_is_listed(self):
        velvet = material("Velvet", klass="fabric", description={
            "features": ["clear_coat", "sheen"], "depth_off": [], "not_carried": ["sheen"],
            "overrides": {"blend": "opaque", "model": "clear_coat", "two_sided": False}})
        ctx = self.send(document([velvet], []))
        self.assertEqual(ctx.not_exact, {"MI_Velvet": ["sheen"]})
        self.assertNotIn("UseSheen", self.store.assets[MATERIALS + "/MI_Velvet"].switches)

    def test_the_expression_mode_leaves_the_shading_model_to_the_master(self):
        self.master.tags["PlynthShadingMode"] = "expression"
        paint = material("Paint", description={
            "features": [], "depth_off": [], "not_carried": [],
            "overrides": {"blend": "opaque", "model": "clear_coat", "two_sided": False}})
        self.send(document([paint], []))
        sets = self.store.assets[MATERIALS + "/MI_Paint"].props["base_property_overrides"].props
        self.assertNotIn("override_shading_model", sets)

    def test_the_instances_are_tagged_with_what_was_written(self):
        self.send()
        oak = self.store.assets[MATERIALS + "/MI_OakPlanks"]
        self.assertEqual(oak.tags[ue.TAG_BUILDING], "House")
        self.assertTrue(oak.tags[instance_state.TAG_VALUES])
        self.assertNotEqual(oak.tags[instance_state.TAG_VALUES], instance_state.UNKNOWN)

    def test_a_second_send_changes_nothing(self):
        self.send()
        ctx = self.send()
        self.assertEqual(set(self.actions(ctx).values()), {"unchanged"})
        self.assertEqual(ctx.edited, [])
        self.assertEqual(len(self.store.created), 3)

    def test_a_changed_material_updates_an_instance_the_user_did_not_touch(self):
        self.send()
        changed = entries()
        changed[1] = material("Plaster", klass="plaster", values={"roughness": 0.4})
        ctx = self.send(document(changed, SLOTS))
        self.assertEqual(self.actions(ctx)["MI_Plaster"], "updated")
        plaster = self.store.assets[MATERIALS + "/MI_Plaster"]
        self.assertEqual(plaster.props["scalar_parameter_values"][0].props["parameter_value"], 0.4)
        self.assertEqual(ctx.edited, [])

    def test_an_instance_the_user_changed_is_never_overwritten_only_reported(self):
        self.send()
        plaster = self.store.assets[MATERIALS + "/MI_Plaster"]
        Library.set_material_instance_scalar_parameter_value(plaster, "RoughnessScale", 3.0)
        changed = entries()
        changed[1] = material("Plaster", klass="plaster", values={"roughness": 0.4})
        ctx = self.send(document(changed, SLOTS))
        self.assertEqual(ctx.edited, [MATERIALS + "/MI_Plaster"])
        self.assertEqual(self.actions(ctx)["MI_Plaster"], "unchanged")
        names = [item.props["parameter_info"].props["name"] for item in plaster.props["scalar_parameter_values"]]
        self.assertEqual(sorted(names), ["Roughness", "RoughnessScale"])
        self.assertIs(ctx.instances["Plaster"], plaster)

    def test_a_switch_the_user_turned_on_counts_as_a_change(self):
        self.send()
        plaster = self.store.assets[MATERIALS + "/MI_Plaster"]
        Library.set_material_instance_static_switch_parameter_value(plaster, "UseHeight", True)
        ctx = self.send()
        self.assertEqual(ctx.edited, [MATERIALS + "/MI_Plaster"])

    def test_an_instance_from_before_the_note_was_written_is_made_again(self):
        old = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_Plaster"))
        old.tags[ue.TAG_BUILDING] = "House"
        old.tags[ue.TAG_SOURCE] = "old"
        ctx = self.send()
        self.assertEqual(self.actions(ctx)["MI_Plaster"], "updated")
        self.assertIs(old.props["parent"], self.master)
        self.assertEqual(ctx.edited, [])

    def test_an_asset_that_is_not_this_buildings_is_left_alone(self):
        theirs = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_Plaster"))
        ctx = self.send()
        self.assertEqual(ctx.edited, [MATERIALS + "/MI_Plaster"])
        self.assertIsNone(theirs.props["parent"])
        self.assertEqual(theirs.tags, {})

    def test_an_instance_the_engine_will_not_show_is_kept(self):
        self.send()
        plaster = self.store.assets[MATERIALS + "/MI_Plaster"]
        plaster.tags[instance_state.TAG_VALUES] = instance_state.UNKNOWN
        ctx = self.send()
        self.assertEqual(ctx.edited, [MATERIALS + "/MI_Plaster"])

    def test_cleanup_removes_unused_instances_but_keeps_changed_ones(self):
        self.send()
        Library.set_material_instance_vector_parameter_value(self.store.assets[MATERIALS + "/MI_OakPlanks"],
                                                             "Tint", Color(1, 0, 0, 1))
        ctx = self.send(document([entries()[1]], SLOTS[:2]))
        cleanup.run(ctx)
        left = sorted(path.rsplit("/", 1)[-1] for path in self.store.assets if "MI_" in path)
        self.assertEqual(left, ["MI_OakPlanks", "MI_Plaster"])
        self.assertIn(MATERIALS + "/MI_OakPlanks", ctx.edited)
        removed = [entry["path"].rsplit("/", 1)[-1] for entry in ctx.result.assets if entry["action"] == "removed"]
        self.assertEqual(removed, ["MI_Neutral_Glass"])

    def test_the_old_per_slot_instances_of_the_last_release_are_removed(self):
        old = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_Wall_w1_Left"))
        old.tags[ue.TAG_BUILDING] = "House"
        old.tags[ue.TAG_SOURCE] = "old"
        ctx = self.send()
        cleanup.run(ctx)
        self.assertNotIn(MATERIALS + "/MI_Wall_w1_Left", self.store.assets)
        self.assertEqual(ctx.edited, [])

    def old_asset(self, name):
        asset = self.store.add(Material(MATERIALS + "/" + name))
        asset.tags[ue.TAG_BUILDING] = "House"
        return asset

    def test_the_old_parents_and_class_instances_are_removed(self):
        for name in ("M_Plynth_Opaque", "MI_Class_Wood", "T_Plynth_Default_Color"):
            self.old_asset(name)
        ctx = self.send()
        old_parents.run(ctx)
        left = sorted(path.rsplit("/", 1)[-1] for path in self.store.assets if "Plynth_" in path or "Class" in path)
        self.assertEqual(left, ["M_Plynth_Master"])

    def test_the_old_parents_stay_while_a_changed_instance_may_use_them(self):
        self.old_asset("MI_Class_Wood")
        ctx = self.send()
        ctx.edited.append(MATERIALS + "/MI_Plaster")
        old_parents.run(ctx)
        self.assertIn(MATERIALS + "/MI_Class_Wood", self.store.assets)


if __name__ == "__main__":
    unittest.main()
