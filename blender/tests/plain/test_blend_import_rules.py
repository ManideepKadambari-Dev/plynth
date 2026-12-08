"""Tests of the .blend import rules in plain Python, with no Blender: python -I test_blend_import_rules.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
FILE = os.path.normpath(os.path.join(HERE, "..", "..", "plynth", "importers", "blend_rules.py"))
SPEC = importlib.util.spec_from_file_location("blend_rules", FILE)
rules = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(rules)

PNG = b"\x89PNG\r\n\x1a\n" + b"\x00" * 24
EXR = b"\x76\x2f\x31\x01" + b"\x00" * 24
TGA = b"\x00\x00\x02\x00\x00\x00\x00\x00" + b"\x01" * 24
WEBP = b"RIFF\x10\x00\x00\x00WEBPVP8 " + b"\x00" * 16


# Returns a node of a layer collection tree.
def tree(key, children=(), exclude=False, hidden=False):
    return {"key": key, "exclude": exclude, "hidden": hidden, "children": list(children)}


class PackedNameTests(unittest.TestCase):
    # A packed picture keeps its own format: by its bytes first, then its own name, then Blender's format.
    def test_suffix_by_content(self):
        self.assertEqual(rules.image_suffix(PNG, "TARGA", "a.tga"), ".png")
        self.assertEqual(rules.image_suffix(EXR, "PNG", ""), ".exr")
        self.assertEqual(rules.image_suffix(WEBP, "PNG", ""), ".webp")
        self.assertEqual(rules.image_suffix(b"II*\x00rest", "PNG", ""), ".tif")
        self.assertEqual(rules.image_suffix(TGA, "PNG", "//tex/bark.tga"), ".tga")
        self.assertEqual(rules.image_suffix(TGA, "TARGA", ""), ".tga")
        self.assertEqual(rules.image_suffix(TGA, "", ""), ".png")

    # Two pictures with the same name and other bytes get other files; the same bytes get the same file.
    def test_name_by_content(self):
        first = rules.packed_image_name("bark.tga", TGA, "TARGA", "")
        second = rules.packed_image_name("bark.tga", TGA + b"\x02", "TARGA", "")
        self.assertNotEqual(first, second)
        self.assertEqual(first, rules.packed_image_name("bark.tga", TGA, "TARGA", ""))
        self.assertTrue(first.startswith("bark_"))
        self.assertTrue(first.endswith(".tga"))
        self.assertEqual(len(first), len("bark_") + rules.HASH_LENGTH + len(".tga"))

    # Odd characters and copy numbers of image names make plain file names.
    def test_safe_stem(self):
        self.assertEqual(rules.safe_stem("Leaf Color.png"), "Leaf_Color")
        self.assertEqual(rules.safe_stem("wood.png.001"), "wood_png_001")
        self.assertEqual(rules.safe_stem("C:\\maps\\rock.exr"), "rock")
        self.assertEqual(rules.safe_stem(""), "image")


class LayerRuleTests(unittest.TestCase):
    # An excluded collection and its children are left out; a hidden one keeps its objects marked hidden.
    def test_collection_states(self):
        root = tree("scene", [
            tree("dining", [tree("chairs")]),
            tree("highpoly", [tree("detail")], exclude=True),
            tree("helpers", [tree("inner")], hidden=True),
        ])
        states = rules.collection_states(root)
        self.assertEqual(states, {"scene": "shown", "dining": "shown", "chairs": "shown", "helpers": "hidden",
                                  "inner": "hidden"})

    # A collection linked in two places shows when either place shows it.
    def test_collection_in_two_places(self):
        root = tree("scene", [tree("a", [tree("shared")], hidden=True), tree("b", [tree("shared")])])
        self.assertEqual(rules.collection_states(root)["shared"], "shown")
        root = tree("scene", [tree("b", [tree("shared")]), tree("a", [tree("shared")], hidden=True)])
        self.assertEqual(rules.collection_states(root)["shared"], "shown")

    # Objects of excluded collections or of none stay out; an object in a shown and a hidden collection shows.
    def test_object_states(self):
        states = {"scene": "shown", "helpers": "hidden"}
        memberships = {"table": ["scene"], "helper": ["helpers"], "both": ["helpers", "scene"],
                       "highpoly": ["highpoly"], "orphan": []}
        self.assertEqual(rules.object_states(memberships, states), {"table": False, "helper": True, "both": False})

    # The scene with the most objects is read; the first of equal ones; none when every scene is empty.
    def test_pick_scene(self):
        self.assertEqual(rules.pick_scene([2, 5, 5]), 1)
        self.assertEqual(rules.pick_scene([3]), 0)
        self.assertIsNone(rules.pick_scene([0, 0]))
        self.assertIsNone(rules.pick_scene([]))

    # The warning names each part once, sorted.
    def test_not_kept_message(self):
        text = rules.not_kept_message(["hair strands of Tree (Fur)", "Grass", "Grass"])
        self.assertEqual(text, "Left out what cannot become a mesh: Grass, hair strands of Tree (Fur).")


if __name__ == "__main__":
    unittest.main()
