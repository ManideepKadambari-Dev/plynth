import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..", "..", "engines", "unreal")))

from fake_engine import material  # noqa: E402
from plynth_unreal import instance_plan, materials_file, shader_budget  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402

ASSETS = {"Textures/Plant_Leaf_BaseColor.png": "T_Plant_Leaf_BaseColor",
          "Textures/Plant_Leaf_Opacity.png": "T_Plant_Leaf_Opacity"}


class AssetSidesTests(unittest.TestCase):
    # The cut-out material of a library asset arrives two sided, and its instance shows both sides of the card
    # with its opacity picture as the mask.
    def test_cut_out_card_shows_both_sides(self):
        leaf = material("Plant_Leaf", blend="masked", klass="other", asset="plant", two_sided=True,
                        textures={"base_color": "Textures/Plant_Leaf_BaseColor.png",
                                  "opacity": "Textures/Plant_Leaf_Opacity.png"})
        found = instance_plan.plan(leaf, ASSETS)
        self.assertTrue(found["two_sided"])
        self.assertEqual(found["overrides"], {"blend": "masked", "model": "standard", "two_sided": True})
        self.assertEqual(found["textures"]["OpacityMap"], "T_Plant_Leaf_Opacity")

    # An even part opacity arrives as a number with the blend translucent, and the instance carries the number.
    def test_even_opacity_is_blended(self):
        sheer = material("Curtain_Sheer", blend="translucent", klass="other", asset="curtain", two_sided=True,
                         values={"opacity": 0.5})
        found = instance_plan.plan(sheer, {})
        self.assertEqual(found["overrides"]["blend"], "translucent")
        self.assertTrue(found["overrides"]["two_sided"])
        self.assertEqual(found["scalars"]["Opacity"], 0.5)

    # The level a cut-out is cut at travels as a property override beside the blend.
    def test_cut_out_carries_its_opacity_clip(self):
        leaf = material("Plant_Leaf", blend="masked", klass="other", asset="plant", two_sided=True, opacity_clip=0.5,
                        textures={"base_color": "Textures/Plant_Leaf_BaseColor.png",
                                  "opacity": "Textures/Plant_Leaf_Opacity.png"})
        found = instance_plan.plan(leaf, ASSETS)
        self.assertEqual(found["overrides"], {"blend": "masked", "model": "standard", "two_sided": True,
                                              "opacity_clip": 0.5})

    # A blended material has nothing to cut, so a clip level in its entry is not used.
    def test_blended_material_has_no_opacity_clip(self):
        sheer = material("Curtain_Sheer", blend="translucent", klass="other", asset="curtain", two_sided=True,
                         opacity_clip=0.5, values={"opacity": 0.5})
        self.assertNotIn("opacity_clip", instance_plan.plan(sheer, {})["overrides"])

    # Two cut-outs that differ only in their clip level need the same shaders.
    def test_clip_level_is_not_a_shader_combination(self):
        plans = []
        for clip in (0.25, 0.75):
            leaf = material("Plant_Leaf", blend="masked", klass="other", asset="plant", two_sided=True,
                            opacity_clip=clip, textures={"base_color": "Textures/Plant_Leaf_BaseColor.png",
                                                         "opacity": "Textures/Plant_Leaf_Opacity.png"})
            plans.append(instance_plan.plan(leaf, ASSETS))
        self.assertNotEqual(plans[0]["overrides"], plans[1]["overrides"])
        self.assertEqual(shader_budget.plan_combination(plans[0]), shader_budget.plan_combination(plans[1]))

    # The materials file check takes a clip level from 0 to 1 and refuses anything else.
    def test_clip_level_is_checked(self):
        materials_file.validate_material(material("Leaf", blend="masked", opacity_clip=0.5), "materials[0]")
        for bad in (1.5, -0.1, "half", True):
            with self.assertRaises(LinkError):
                materials_file.validate_material(material("Leaf", blend="masked", opacity_clip=bad), "materials[0]")


if __name__ == "__main__":
    unittest.main()
