import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402
from fake_engine import (Color, Material, MaterialInstanceConstant, Library, Store, Texture, document, engine,  # noqa: E402
                         material, temp_folder)
from plynth_unreal import instance_plan, instance_state, live_meshes, library_manifest, ue  # noqa: E402
from plynth_unreal.steps import cleanup, instances, old_parents  # noqa: E402

MATERIALS = "/Game/Plynth/House/Materials"
SHARED = "/Game/Plynth/Shared/Materials"
TEXTURES = "/Game/Plynth/Shared/Textures"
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
        ctx.texture_folder = TEXTURES
        ctx.parents = {"master": self.master}
        instances.run(ctx)
        return ctx

    # Returns what happened to each instance by its name without the content hash.
    def actions(self, ctx):
        return dict((re.sub(r"_[0-9a-f]{8}$", "", entry["path"].rsplit("/", 1)[-1]), entry["action"])
                    for entry in ctx.result.assets)

    # Returns the shared instances of a name, MI_<key>_<hash>, oldest first.
    def all_shared(self, name):
        return [self.store.assets[path] for path in self.store.created
                if re.match(SHARED + "/" + name + "_[0-9a-f]{8}$", path) and path in self.store.assets]

    # Returns the one shared instance of a name.
    def shared(self, name):
        found = self.all_shared(name)
        self.assertEqual(len(found), 1, name)
        return found[0]

    # Returns the one shared instance a send of a single material makes.
    def shared_after(self, entry):
        self.send(document([entry], []))
        return self.shared("MI_" + entry["key"])

    def test_the_first_send_makes_the_material_instances(self):
        ctx = self.send()
        self.assertEqual(self.actions(ctx), {"MI_OakPlanks": "created", "MI_Plaster": "created",
                                             "MI_Neutral_Glass": "created"})

    def test_each_material_instance_has_the_master_as_parent(self):
        self.send()
        for name in ("MI_OakPlanks", "MI_Plaster", "MI_Neutral_Glass"):
            self.assertIs(self.shared(name).props["parent"], self.master)

    def test_defaults_are_left_unset_on_the_material_instance(self):
        ctx = self.send(document([material("Plain")], []))
        plain = self.shared("MI_Plain")
        self.assertEqual(plain.props["scalar_parameter_values"], [])
        self.assertEqual(plain.props["vector_parameter_values"], [])
        self.assertEqual(plain.switches, {})
        self.assertEqual(self.actions(ctx)["MI_Plain"], "created")

    def test_the_maps_values_and_two_sided_setting_are_set(self):
        self.send()
        oak = self.shared("MI_OakPlanks")
        self.assertEqual(oak.switches, {"UseBaseColorMap": True})
        self.assertIs(oak.props["texture_parameter_values"][0].props["parameter_value"],
                      self.store.assets[TEXTURES + "/T_OakPlanks_BaseColor"])
        plaster = self.shared("MI_Plaster")
        self.assertEqual([(item.props["parameter_info"].props["name"], item.props["parameter_value"])
                          for item in plaster.props["scalar_parameter_values"]], [("Roughness", 0.9)])
        glass = self.shared("MI_Neutral_Glass")
        self.assertTrue(glass.props["base_property_overrides"].props["two_sided"])
        self.assertTrue(glass.props["base_property_overrides"].props["override_two_sided"])

    def test_the_blend_and_shading_model_are_overrides(self):
        self.send()
        glass = self.shared("MI_Neutral_Glass").props["base_property_overrides"].props
        self.assertTrue(glass["override_blend_mode"])
        self.assertEqual(glass["blend_mode"], "BlendMode.BLEND_TRANSLUCENT")
        self.assertFalse(glass["override_shading_model"])
        plaster = self.shared("MI_Plaster").props["base_property_overrides"].props
        self.assertFalse(plaster["override_blend_mode"])

    # A cut-out with a clip level sets it as an override, and a plan that gives none clears it again. Only an
    # instance that sets it lists it in its fingerprint.
    def test_the_opacity_clip_of_a_cut_out_is_an_override(self):
        self.send(document([material("Leaf", blend="masked", klass="other", two_sided=True, opacity_clip=0.5)], []))
        leaf = self.shared("MI_Leaf")
        sets = leaf.props["base_property_overrides"]
        self.assertTrue(sets.props["override_opacity_mask_clip_value"])
        self.assertEqual(sets.props["opacity_mask_clip_value"], 0.5)
        self.assertEqual(instance_state.snapshot(leaf)["opacity_clip"], 0.5)
        instances.set_opacity_clip(sets, None)
        self.assertFalse(sets.props["override_opacity_mask_clip_value"])
        self.assertNotIn("opacity_clip", instance_state.snapshot(leaf))
        self.assertNotIn("opacity_clip", instance_state.snapshot(self.shared_after(material("Plain"))))

    def test_a_clear_coat_material_overrides_the_shading_model(self):
        paint = material("Paint", klass="other", textures={"coat": "Textures/Paint_Coat.png"},
                         description={"features": ["clear_coat"], "depth_off": [], "not_carried": [],
                                      "overrides": {"blend": "opaque", "model": "clear_coat", "two_sided": False}})
        self.store.add(Texture(TEXTURES + "/T_Paint_Coat"))
        ctx = self.send(document([paint], []))
        instance = self.shared("MI_Paint")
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
        self.assertEqual(ctx.not_exact, {self.shared("MI_Velvet").get_name(): ["sheen"]})
        self.assertNotIn("UseSheen", self.shared("MI_Velvet").switches)

    def test_the_expression_mode_leaves_the_shading_model_to_the_master(self):
        self.master.tags["PlynthShadingMode"] = "expression"
        paint = material("Paint", description={
            "features": [], "depth_off": [], "not_carried": [],
            "overrides": {"blend": "opaque", "model": "clear_coat", "two_sided": False}})
        self.send(document([paint], []))
        sets = self.shared("MI_Paint").props["base_property_overrides"].props
        self.assertNotIn("override_shading_model", sets)

    def test_the_instances_are_tagged_with_what_was_written(self):
        self.send()
        oak = self.shared("MI_OakPlanks")
        self.assertEqual(oak.tags[library_manifest.TAG_LIBRARY], "shared")
        self.assertNotIn(ue.TAG_BUILDING, oak.tags)
        self.assertTrue(oak.tags[instance_state.TAG_VALUES])
        self.assertNotEqual(oak.tags[instance_state.TAG_VALUES], instance_state.UNKNOWN)

    def test_a_second_send_changes_nothing(self):
        self.send()
        ctx = self.send()
        self.assertEqual(set(self.actions(ctx).values()), {"unchanged"})
        self.assertEqual(ctx.edited, [])
        self.assertEqual(len(self.store.created), 3)

    def test_a_changed_material_gets_a_new_shared_instance_and_the_old_one_stays(self):
        self.send()
        before = self.shared("MI_Plaster")
        changed = entries()
        changed[1] = material("Plaster", klass="plaster", values={"roughness": 0.4})
        ctx = self.send(document(changed, SLOTS))
        self.assertEqual(self.actions(ctx)["MI_Plaster"], "created")
        old, new = self.all_shared("MI_Plaster")
        self.assertIs(old, before)
        self.assertIs(ctx.instances["Plaster"], new)
        self.assertEqual(new.props["scalar_parameter_values"][0].props["parameter_value"], 0.4)
        self.assertEqual(old.props["scalar_parameter_values"][0].props["parameter_value"], 0.9)
        self.assertEqual(ctx.edited, [])

    def test_a_shared_instance_the_user_changed_is_never_overwritten_only_reported(self):
        self.send()
        plaster = self.shared("MI_Plaster")
        Library.set_material_instance_scalar_parameter_value(plaster, "RoughnessScale", 3.0)
        ctx = self.send()
        self.assertEqual(ctx.edited, [plaster.path])
        self.assertEqual(self.actions(ctx)["MI_Plaster"], "unchanged")
        names = [item.props["parameter_info"].props["name"] for item in plaster.props["scalar_parameter_values"]]
        self.assertEqual(sorted(names), ["Roughness", "RoughnessScale"])
        self.assertIs(ctx.instances["Plaster"], plaster)

    def test_a_switch_the_user_turned_on_counts_as_a_change(self):
        self.send()
        plaster = self.shared("MI_Plaster")
        Library.set_material_instance_static_switch_parameter_value(plaster, "UseHeight", True)
        ctx = self.send()
        self.assertEqual(ctx.edited, [plaster.path])

    # Makes the building's own MI_Plaster as a send of 0.5.4 left it, with the note of what Plynth wrote.
    def own_plaster(self):
        own = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_Plaster"))
        own.tags[ue.TAG_BUILDING] = "House"
        own.tags[ue.TAG_SOURCE] = "old"
        Library.set_material_instance_parent(own, self.master)
        Library.set_material_instance_scalar_parameter_value(own, "Roughness", 0.9)
        instance_state.record(own)
        return own

    def test_the_buildings_own_instance_of_an_earlier_send_gives_way_to_the_shared_one(self):
        self.own_plaster()
        ctx = self.send()
        self.assertIs(ctx.instances["Plaster"], self.shared("MI_Plaster"))
        self.assertEqual(ctx.edited, [])
        cleanup.run(ctx)
        self.assertNotIn(MATERIALS + "/MI_Plaster", self.store.assets)

    def test_an_own_instance_from_before_the_note_was_written_gives_way_too(self):
        old = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_Plaster"))
        old.tags[ue.TAG_BUILDING] = "House"
        old.tags[ue.TAG_SOURCE] = "old"
        ctx = self.send()
        self.assertIs(ctx.instances["Plaster"], self.shared("MI_Plaster"))
        self.assertEqual(ctx.edited, [])

    def test_the_buildings_own_instance_the_user_changed_is_kept_for_the_building(self):
        own = self.own_plaster()
        old_texture = self.store.add(Texture("/Game/Plynth/House/Textures/T_Plaster_BaseColor"))
        old_texture.tags[ue.TAG_BUILDING] = "House"
        Library.set_material_instance_texture_parameter_value(own, "BaseColorMap", old_texture)
        instance_state.record(own)
        Library.set_material_instance_scalar_parameter_value(own, "RoughnessScale", 3.0)
        ctx = self.send()
        self.assertIs(ctx.instances["Plaster"], own)
        self.assertEqual(ctx.edited, [MATERIALS + "/MI_Plaster"])
        self.assertEqual(self.all_shared("MI_Plaster"), [])
        cleanup.run(ctx)
        self.assertIn(MATERIALS + "/MI_Plaster", self.store.assets)
        self.assertIn(old_texture.path, self.store.assets)

    def test_an_asset_that_is_not_this_buildings_is_left_alone(self):
        theirs = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_Plaster"))
        ctx = self.send()
        self.assertEqual(ctx.edited, [MATERIALS + "/MI_Plaster"])
        self.assertIsNone(theirs.props["parent"])
        self.assertEqual(theirs.tags, {})

    def test_an_instance_the_engine_will_not_show_is_kept(self):
        self.send()
        plaster = self.shared("MI_Plaster")
        plaster.tags[instance_state.TAG_VALUES] = instance_state.UNKNOWN
        ctx = self.send()
        self.assertEqual(ctx.edited, [plaster.path])

    def test_cleanup_never_touches_shared_instances(self):
        self.send()
        ctx = self.send(document([entries()[1]], SLOTS[:2]))
        cleanup.run(ctx)
        left = sorted(re.sub(r"_[0-9a-f]{8}$", "", path.rsplit("/", 1)[-1]) for path in self.store.assets if "MI_" in path)
        self.assertEqual(left, ["MI_Neutral_Glass", "MI_OakPlanks", "MI_Plaster"])

    def test_a_material_that_binds_a_texture_of_the_buildings_folder_stays_in_the_building(self):
        self.store.add(Texture("/Game/Plynth/House/Textures/T_House_Interiors"))
        room = material("Rooms")
        ctx = fake_engine.context(self.folder, document([room], []))
        ctx.texture_folder = TEXTURES
        ctx.parents = {"master": self.master}
        wanted = instance_plan.plan(room, {})
        wanted["textures"]["InteriorAtlas"] = "/Game/Plynth/House/Textures/T_House_Interiors"
        made = instances.build(ctx, room, wanted, self.master, "")
        self.assertEqual(made.path, MATERIALS + "/MI_Rooms")
        self.assertEqual(made.tags[ue.TAG_BUILDING], "House")

    def test_what_a_live_change_made_stays_until_the_whole_building_is_sent(self):
        wall = self.store.add(Material(MATERIALS + "/SM_Wall_live"))
        wall.tags.update({ue.TAG_BUILDING: "House", live_meshes.TAG_DONE: "SM_Wall_live"})
        paint = self.store.add(MaterialInstanceConstant(MATERIALS + "/MI_Plaster_Live"))
        paint.tags[ue.TAG_BUILDING] = "House"
        cleanup.run(self.send(send={"shell": False, "openings": False, "props": True}))
        self.assertIn(wall.path, self.store.assets)
        self.assertIn(paint.path, self.store.assets)
        cleanup.run(self.send(send={"shell": True, "openings": True, "props": True}))
        self.assertNotIn(wall.path, self.store.assets)
        self.assertNotIn(paint.path, self.store.assets)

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
