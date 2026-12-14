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


class ExtraChannelPlanTests(unittest.TestCase):
    CHANNELS = ("emission", "height", "specular", "specular_tint", "transmission", "subsurface",
                "subsurface_radius", "sheen", "sheen_tint", "sheen_roughness", "coat", "coat_roughness", "coat_normal")

    def entry(self, channels, model="standard", features=(), blend="opaque", depth_off=(), not_carried=(),
              surface=None):
        textures = dict((name, "Textures/M_%s.png" % name) for name in channels)
        found = material("M", blend=blend, textures=textures, description={
            "features": list(features), "depth_off": list(depth_off), "not_carried": list(not_carried),
            "overrides": {"blend": blend, "model": model, "two_sided": False}})
        if surface is not None:
            found["surface_values"] = surface
        return found

    def plan(self, entry):
        assets = dict(("Textures/M_%s.png" % name, "T_M_" + name) for name in self.CHANNELS)
        return instance_plan.plan(entry, assets)

    def test_every_extra_channel_sets_its_map_and_switch(self):
        wanted = self.plan(self.entry(self.CHANNELS, "clear_coat",
                                      ["clear_coat", "emission", "height", "specular", "subsurface", "sheen",
                                       "transmission"], not_carried=["subsurface", "sheen"]))
        textures = wanted["textures"]
        for parameter in ("EmissiveMap", "HeightMap", "SpecularMap", "TransmissionMap", "ClearCoatMap",
                          "ClearCoatRoughnessMap", "ClearCoatNormalMap"):
            self.assertIn(parameter, textures)
        for switch in ("UseEmissive", "UseEmissiveMap", "UseSpecular", "UseSpecularMap", "UseTransmission",
                       "UseTransmissionMap", "UseClearCoat", "UseClearCoatMap", "UseClearCoatNormal"):
            self.assertTrue(wanted["switches"][switch], switch)
        self.assertEqual(wanted["scalars"]["ClearCoatRoughness"], 1.0)

    def test_what_one_model_cannot_carry_stays_off_and_is_reported(self):
        wanted = self.plan(self.entry(("coat", "sheen", "sheen_tint"), "clear_coat", ["clear_coat", "sheen"],
                                      not_carried=["sheen"]))
        self.assertNotIn("UseSheen", wanted["switches"])
        self.assertNotIn("SheenMap", wanted["textures"])
        self.assertEqual(wanted["not_exact"], ["sheen"])
        self.assertEqual(wanted["overrides"]["model"], "clear_coat")

    def test_height_is_sent_with_depth_off(self):
        wanted = self.plan(self.entry(("height",), features=["height"], depth_off=["height"],
                                      surface={"height_scale": 0.02, "height_midlevel": 0.3}))
        self.assertIn("HeightMap", wanted["textures"])
        self.assertNotIn("UseHeight", wanted["switches"])
        self.assertNotIn("UseDisplacement", wanted["switches"])
        self.assertEqual(wanted["scalars"]["HeightScale"], 0.02)
        self.assertEqual(wanted["scalars"]["HeightMidlevel"], 0.3)
        self.assertEqual(wanted["scalars"]["DisplacementMagnitude"], 2.0)
        self.assertEqual(wanted["scalars"]["DisplacementCenter"], 0.3)

    # Glass is translucent by override; its index of refraction is not sent, because Plynth glass bends no light
    # (issue 273).
    def test_glass_is_translucent_by_override_without_refraction(self):
        wanted = self.plan(self.entry(("transmission",), features=["transmission"], blend="translucent",
                                      surface={"ior": 1.45}))
        self.assertEqual(wanted["overrides"], {"blend": "translucent", "model": "standard", "two_sided": False})
        self.assertNotIn("RefractionIOR", wanted["scalars"])
        self.assertEqual(wanted["not_exact"], [])

    def test_subsurface_on_glass_is_not_exact(self):
        wanted = self.plan(self.entry(("subsurface",), "subsurface", ["subsurface"], blend="translucent"))
        self.assertEqual(wanted["overrides"]["model"], "standard")
        self.assertEqual(wanted["not_exact"], ["subsurface"])
        self.assertNotIn("UseSubsurface", wanted["switches"])

    def test_a_radius_map_decides_the_subsurface_colour(self):
        wanted = self.plan(self.entry(("subsurface", "subsurface_radius"), "subsurface", ["subsurface"]))
        self.assertEqual(wanted["vectors"]["SubsurfaceColor"], [1.0, 1.0, 1.0, 1.0])
        self.assertTrue(wanted["switches"]["UseSubsurfaceMap"])

    def test_specular_tint_has_no_parameter_and_is_reported(self):
        wanted = self.plan(self.entry(("specular", "specular_tint"), features=["specular"]))
        self.assertEqual(wanted["not_exact"], ["specular_tint"])

    def test_an_emission_map_takes_the_strength_of_the_surface(self):
        wanted = self.plan(self.entry(("emission",), features=["emission"], surface={"emission_strength": 4.0}))
        self.assertEqual(wanted["scalars"]["EmissiveStrength"], 4.0)

    def test_a_material_without_a_description_has_the_old_meaning(self):
        wanted = self.plan(material("Old", blend="masked", two_sided=True))
        self.assertEqual(wanted["overrides"], {"blend": "masked", "model": "standard", "two_sided": True})
        self.assertEqual(wanted["not_exact"], [])

    def test_the_extra_textures_are_listed_with_their_colour_space(self):
        doc = document([self.entry(self.CHANNELS, features=["emission"])], [])
        materials_file.validate(doc)
        listed = dict((item["channel"], item["srgb"]) for item in materials_file.texture_list(doc))
        self.assertTrue(listed["emission"] and listed["specular_tint"] and listed["sheen_tint"])
        self.assertFalse(listed["height"] or listed["coat_normal"] or listed["subsurface_radius"])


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

    # Issue 290: the glow of a lamp's bulb is in nits and follows the send's light scale; other glows do not.
    def test_a_lamp_glow_follows_the_light_scale(self):
        entry = material("Lamp_Bulb", settings={"emissive": {"colour": [1.0, 0.8, 0.6], "strength": 38000.0,
                                                             "follows_lights": True}})
        wanted = instance_plan.plan(entry, {}, glow_scale=0.005)
        self.assertTrue(wanted["switches"]["UseEmissive"])
        self.assertAlmostEqual(wanted["scalars"]["EmissiveStrength"], 190.0)
        self.assertEqual(instance_plan.plan(entry, {}, glow_scale=1.0)["scalars"]["EmissiveStrength"],
                         instance_plan.MAX_LAMP_GLOW)
        strip = material("Light_Strip", klass="light", settings={"emissive": {"colour": [1.0, 0.8, 0.5], "strength": 5.0}})
        self.assertEqual(instance_plan.plan(strip, {}, glow_scale=0.005)["scalars"]["EmissiveStrength"],
                         5.0 * instance_plan.EMISSIVE_STRENGTH_SCALE)
        materials_file.validate(document([entry], [("Lamp_Bulb", "Lamp_Bulb")]))

    def test_two_sided_is_carried(self):
        self.assertTrue(self.plan(material("A", two_sided=True))["two_sided"])

    def test_names(self):
        self.assertEqual(instance_plan.instance_name(oak()), "MI_OakPlanks")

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
