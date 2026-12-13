import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..", "..", "engines", "unreal")))

from fake_engine import material  # noqa: E402
from plynth_unreal import instance_plan  # noqa: E402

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


if __name__ == "__main__":
    unittest.main()
