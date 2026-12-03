import copy
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from fake_engine import document, material, temp_folder, write_json  # noqa: E402
from plynth_unreal import instance_plan, materials_file  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402


def oak():
    return material("OakPlanks", textures={"base_color": "Textures/OakPlanks_BaseColor.jpg",
                                           "normal": "Textures/OakPlanks_Normal.png"})


class MaterialsFileTests(unittest.TestCase):
    def test_a_valid_file_reads_back(self):
        with temp_folder() as folder:
            path = write_json(folder, "House_materials.json", document([oak()], [("Wall_w1_Left", "OakPlanks")]))
            doc = materials_file.read(path)
        self.assertEqual(doc["materials"][0]["key"], "OakPlanks")

    def test_a_missing_or_broken_file_is_bad_job(self):
        with temp_folder() as folder:
            with self.assertRaises(LinkError) as missing:
                materials_file.read(folder + "/none_materials.json")
            self.assertEqual(missing.exception.code, "bad_job")
            with open(folder + "/broken_materials.json", "w") as handle:
                handle.write("{")
            with self.assertRaises(LinkError):
                materials_file.read(folder + "/broken_materials.json")

    def test_a_slot_naming_an_unknown_material_is_refused(self):
        with self.assertRaises(LinkError) as caught:
            materials_file.validate(document([oak()], [("Wall_w1_Left", "Nothing")]))
        self.assertIn("names a material", caught.exception.message)

    def test_an_unknown_class_or_blend_is_refused(self):
        for changes in ({"class": "wooden"}, {"blend": "additive"}):
            with self.assertRaises(LinkError):
                materials_file.validate(document([material("A", **changes)], []))

    def test_a_texture_outside_the_textures_folder_is_refused(self):
        entry = material("A", textures={"base_color": "../x.png"})
        with self.assertRaises(LinkError):
            materials_file.validate(document([entry], []))

    def test_textures_are_listed_once_with_their_channel_and_srgb(self):
        twin = copy.deepcopy(oak())
        twin["key"] = "OakPlanks_TwoSided"
        twin["two_sided"] = True
        listed = materials_file.texture_list(document([oak(), twin], []))
        self.assertEqual([item["asset"] for item in listed], ["T_OakPlanks_BaseColor", "T_OakPlanks_Normal"])
        self.assertEqual([item["channel"] for item in listed], ["base_color", "normal"])
        self.assertEqual([item["srgb"] for item in listed], [True, False])

    def test_two_files_with_one_name_get_different_assets(self):
        entry = material("A", textures={"base_color": "Textures/A.jpg", "normal": "Textures/A.png"})
        names = [item["asset"] for item in materials_file.texture_list(document([entry], []))]
        self.assertEqual(len(set(names)), 2)


class InstancePlanTests(unittest.TestCase):
    def plan(self, entry):
        assets = {"Textures/OakPlanks_BaseColor.jpg": "T_OakPlanks_BaseColor",
                  "Textures/OakPlanks_Normal.png": "T_OakPlanks_Normal"}
        return instance_plan.plan(entry, assets)

    def test_a_material_at_its_defaults_sets_nothing(self):
        wanted = self.plan(material("Plain"))
        self.assertEqual((wanted["switches"], wanted["scalars"], wanted["vectors"], wanted["textures"]),
                         ({}, {}, {}, {}))
        self.assertFalse(wanted["two_sided"])

    def test_maps_set_their_switch_and_texture(self):
        wanted = self.plan(oak())
        self.assertEqual(wanted["switches"], {"UseBaseColorMap": True, "UseNormalMap": True})
        self.assertEqual(wanted["textures"], {"BaseColorMap": "T_OakPlanks_BaseColor",
                                              "NormalMap": "T_OakPlanks_Normal"})
        self.assertNotIn("BaseColor", wanted["vectors"])

    def test_values_are_set_only_when_they_differ_and_have_no_map(self):
        entry = material("Red", values={"base_color": [0.5, 0.1, 0.1], "roughness": 0.9, "metallic": 1.0})
        wanted = self.plan(entry)
        self.assertEqual(wanted["vectors"]["BaseColor"], [0.5, 0.1, 0.1, 1.0])
        self.assertEqual(wanted["scalars"], {"Roughness": 0.9, "Metallic": 1.0})

    def test_opacity_is_ignored_by_the_opaque_parent_and_used_by_the_others(self):
        opaque = self.plan(material("A", values={"opacity": 0.4}))
        masked = self.plan(material("B", blend="masked", values={"opacity": 0.4}))
        self.assertNotIn("Opacity", opaque["scalars"])
        self.assertEqual(masked["scalars"]["Opacity"], 0.4)

    def test_the_world_tile_size_goes_in_centimetres(self):
        wanted = self.plan(material("Brick", settings={"mapping": "world", "world_tile_size": [0.6, 0.3]}))
        self.assertEqual(wanted["scalars"]["WorldTileSize"], 60.0)
        self.assertTrue(wanted["switches"]["UseWorldMapping"])

    def test_a_tile_of_one_metre_leaves_the_tile_size_unset(self):
        self.assertNotIn("WorldTileSize", self.plan(material("A"))["scalars"])

    def test_settings_off_their_defaults_are_set(self):
        entry = material("A", settings={"tiling": [2.0, 3.0], "offset": [0.5, 0.0], "rotation": 90.0,
                                        "tint": [1.0, 0.5, 0.5], "roughness_scale": 2.0, "normal_strength": 0.5})
        wanted = self.plan(entry)
        self.assertEqual(wanted["vectors"]["Tiling"], [2.0, 3.0, 0.0, 0.0])
        self.assertEqual(wanted["vectors"]["Offset"], [0.5, 0.0, 0.0, 0.0])
        self.assertEqual(wanted["vectors"]["Tint"], [1.0, 0.5, 0.5, 1.0])
        self.assertEqual((wanted["scalars"]["Rotation"], wanted["scalars"]["RoughnessScale"],
                          wanted["scalars"]["NormalStrength"]), (90.0, 2.0, 0.5))
        self.assertNotIn("MetallicScale", wanted["scalars"])

    def test_the_glow_turns_on_the_emissive_feature(self):
        entry = material("Light_Strip", klass="light", settings={"emissive": {"colour": [1.0, 0.8, 0.5],
                                                                              "strength": 5.0}})
        wanted = self.plan(entry)
        self.assertTrue(wanted["switches"]["UseEmissive"])
        self.assertEqual(wanted["vectors"]["EmissiveColor"], [1.0, 0.8, 0.5, 1.0])
        self.assertEqual(wanted["scalars"]["EmissiveStrength"], 5.0 * instance_plan.EMISSIVE_STRENGTH_SCALE)

    def test_two_sided_is_carried(self):
        self.assertTrue(self.plan(material("A", two_sided=True))["two_sided"])

    def test_names(self):
        self.assertEqual(instance_plan.instance_name(oak()), "MI_OakPlanks")
        self.assertEqual(instance_plan.class_instance_name(oak()), "MI_Class_Wood")
        self.assertEqual(instance_plan.class_instance_name(material("G", blend="translucent", klass="glass")),
                         "MI_Class_Glass_Translucent")
        self.assertEqual(instance_plan.class_instance_name(material("M", blend="masked", klass="fabric")),
                         "MI_Class_Fabric_Masked")

    def test_a_packed_image_is_listed_as_a_linear_orm_texture(self):
        packed = material("Packed", textures={"base_color": "Textures/Packed_BaseColor.jpg",
                                              "orm": "Textures/Packed_ORM.png"})
        doc = document([packed], [])
        materials_file.validate(doc)
        listed = materials_file.texture_list(doc)
        self.assertEqual([(item["asset"], item["channel"], item["srgb"]) for item in listed],
                         [("T_Packed_BaseColor", "base_color", True), ("T_Packed_ORM", "orm", False)])

    def test_a_bad_packed_image_name_is_refused(self):
        packed = material("Packed", textures={"orm": "../x.png"})
        with self.assertRaises(LinkError) as caught:
            materials_file.validate(document([packed], []))
        self.assertIn("textures.orm", caught.exception.message)

    def test_a_material_without_the_orm_field_still_reads(self):
        entry = oak()
        entry["textures"].pop("orm", None)
        materials_file.validate(document([entry], []))

    def test_the_packed_image_turns_on_the_packed_switch_and_sets_the_map(self):
        packed = material("Packed", textures={"orm": "Textures/Packed_ORM.png"})
        wanted = instance_plan.plan(packed, {"Textures/Packed_ORM.png": "T_Packed_ORM"})
        self.assertEqual(wanted["switches"], {"UsePackedORM": True})
        self.assertEqual(wanted["textures"], {"ORMMap": "T_Packed_ORM"})

    def test_the_orm_texture_gets_mask_compression_and_no_srgb(self):
        from fake_engine import Obj
        from plynth_unreal import texture_settings
        texture = Obj(srgb=True, compression_settings=None, flip_green_channel=False)
        texture_settings.apply(texture, "orm", False)
        self.assertEqual(texture.props["compression_settings"], "TextureCompressionSettings.TC_MASKS")
        self.assertFalse(texture.props["srgb"])
        self.assertEqual(texture_settings.problem(texture, "orm", False), "")
        texture.props["srgb"] = True
        self.assertIn("sRGB", texture_settings.problem(texture, "orm", False))
        self.assertEqual(texture_settings.sampler("orm"), "MaterialSamplerType.SAMPLERTYPE_MASKS")



class LookTests(unittest.TestCase):
    # A file with weathering and breakup reads; a broken breakup or weathering entry is refused.
    def test_weathering_and_breakup_read_and_broken_ones_are_refused(self):
        entry = material("Brick", settings={"breakup": {"macro": 0.3, "detail_normal": 0.4}})
        doc = document([entry], [("Wall_w1_Left", "Brick")])
        doc["weathering"] = {"amount": 0.5, "dirt_height": 0.6, "streaks": True, "edge_wear": True, "seed": 1}
        materials_file.validate(doc)
        broken = copy.deepcopy(doc)
        broken["materials"][0]["settings"]["breakup"] = {"macro": "lots"}
        with self.assertRaises(LinkError):
            materials_file.validate(broken)
        broken = copy.deepcopy(doc)
        broken["weathering"] = {"amount": 0.5}
        with self.assertRaises(LinkError):
            materials_file.validate(broken)

    # Breakup turns on world macro variation and the parents' detail normal at the file's strengths.
    def test_breakup_turns_on_macro_and_detail(self):
        entry = material("Brick", settings={"breakup": {"macro": 0.3, "detail_normal": 0.4}})
        wanted = instance_plan.plan(entry, {})
        self.assertEqual(wanted["switches"], {"UseMacroVariation": True, "MacroInWorld": True, "UseDetailNormal": True})
        self.assertEqual(wanted["scalars"], {"MacroStrength": 0.3, "DetailNormalStrength": 0.4})
        self.assertEqual(wanted["defaults"], {"DetailNormalMap": "T_Plynth_Default_DetailNormal"})
        self.assertNotIn("defaults", instance_plan.plan(material("Plain"), {}))

    # Weathering turns on for building materials of the opaque and masked parents, never for furniture or glass.
    def test_weathering_switch(self):
        self.assertEqual(instance_plan.plan(material("Brick"), {}, True)["switches"], {"UseWeathering": True})
        self.assertEqual(instance_plan.plan(material("Brick", blend="masked"), {}, True)["switches"],
                         {"UseWeathering": True})
        self.assertEqual(instance_plan.plan(material("Brick"), {}, False)["switches"], {})
        self.assertEqual(instance_plan.plan(material("Glass", blend="translucent", klass="glass"), {}, True)["switches"],
                         {})
        self.assertEqual(instance_plan.plan(material("Sofa_Fabric", asset="sofa"), {}, True)["switches"], {})


if __name__ == "__main__":
    unittest.main()
