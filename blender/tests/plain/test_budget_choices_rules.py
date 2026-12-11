"""The rules of the part texture caps, hero materials, light budget and cull distances (issues 249, 252 and 258)
without Blender. Run: python -I blender/tests/plain/run_plain_tests.py test_budget_choices_rules.py
"""
import os
import sys
import unittest

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

try:
    from plynth.exporting import cull_rules, light_budget_rules  # noqa: E402
    from plynth.exporting import texture_budget as tb  # noqa: E402
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

SIZES = {"item": 1024, "dressing": 512}
CLASSES = [{"name": "tiny", "max_side": 0.15, "distance": 10.0}, {"name": "small", "max_side": 0.5, "distance": 25.0},
           {"name": "medium", "max_side": 1.5, "distance": 0.0}]


class PartCaps(unittest.TestCase):
    # A picture only capped kinds show gets the largest of their caps.
    def test_cap_is_the_largest_of_the_kinds(self):
        self.assertEqual(tb.part_cap(SIZES, {"item"}, False), 1024)
        self.assertEqual(tb.part_cap(SIZES, {"item", "dressing"}, False), 1024)

    # A shell user, a kind with no size, no kinds or no sizes means no part cap.
    def test_no_cap_when_anything_is_uncapped(self):
        self.assertIsNone(tb.part_cap(SIZES, {"item"}, True))
        self.assertIsNone(tb.part_cap(SIZES, {"item", "door"}, False))
        self.assertIsNone(tb.part_cap(SIZES, set(), False))
        self.assertIsNone(tb.part_cap({}, {"item"}, False))

    # Usage is noted per owner: kinds of part, shell, hero. An instanced mesh stands for its own kind.
    def test_usage_of_objects(self):
        usage = {}
        tb.note_usage(usage, "Wood", "item", None, False)
        tb.note_usage(usage, "Wood", "instance", "dressing", False)
        tb.note_usage(usage, "Brick", "walls", None, True)
        tb.note_usage(usage, "Brick", None, None, False)
        tb.note_usage(usage, "Rail", "railing", None, False)
        self.assertEqual(usage["Wood"], {"kinds": {"item", "dressing"}, "shell": False, "hero": False, "decal": False})
        self.assertEqual(usage["Brick"], {"kinds": set(), "shell": True, "hero": True, "decal": False})
        self.assertEqual(usage["Rail"]["kinds"], {"railing"})
        found = tb.entry_usage(usage, ["Wood"], SIZES)
        self.assertEqual(found, {"part_cap": 1024, "hero": False, "part_kinds": ["dressing", "item"], "decal": False})
        self.assertIsNone(tb.entry_usage(usage, ["Wood", "Brick"], SIZES)["part_cap"])
        self.assertTrue(tb.entry_usage(usage, ["Wood", "Brick"], SIZES)["hero"])
        self.assertIsNone(tb.entry_usage(usage, ["Wood", "Unknown"], SIZES)["part_cap"])
        self.assertIsNone(tb.entry_usage(usage, ["Rail"], SIZES)["part_cap"])

    # The cap: part cap and small cap together take the stricter, the general cap still limits, hero skips both.
    def test_cap_for_with_part_cap_and_hero(self):
        budget = {"max_size": 2048, "small_item_max_size": 512, "small_item_size": 0.5}
        self.assertEqual(tb.cap_for(False, budget, 1024), 1024)
        self.assertEqual(tb.cap_for(True, budget, 1024), 512)
        self.assertEqual(tb.cap_for(False, budget, 4096), 2048)
        self.assertEqual(tb.cap_for(True, budget, 1024, hero=True), 2048)
        full = {"max_size": None, "small_item_max_size": None, "small_item_size": 0.5}
        self.assertEqual(tb.cap_for(False, full, 1024), 1024)
        self.assertIsNone(tb.cap_for(False, full, None))
        self.assertIsNone(tb.cap_for(False, full, 1024, hero=True))
        self.assertIsNone(tb.cap_for(False, None, 1024))

    # A part cap reduces a 4K picture to 1K, and a hero picture keeps 4K.
    def test_sizes(self):
        full = {"max_size": None, "small_item_max_size": None, "small_item_size": 0.5}
        self.assertEqual(tb.target_size(4096, 4096, tb.cap_for(False, full, 1024)), (1024, 1024))
        self.assertIsNone(tb.cap_for(False, full, 1024, hero=True))

    # Merged equal pictures: uncapped wins, the larger cap otherwise, hero and kinds add up.
    def test_merge_keeps_the_part_fields(self):
        first = {"images": [], "users": ["A"], "uses": [], "small": True, "part_cap": 512, "hero": False,
                 "part_kinds": ["dressing"]}
        second = {"images": [], "users": ["B"], "uses": [], "small": True, "part_cap": 1024, "hero": True,
                  "part_kinds": ["item"]}
        kept = tb.merge_same_content([first, second], lambda entry: 1)
        self.assertEqual(len(kept), 1)
        self.assertEqual((kept[0]["part_cap"], kept[0]["hero"], kept[0]["part_kinds"]), (1024, True, ["dressing", "item"]))
        third = {"images": [], "users": ["C"], "uses": [], "small": True, "part_cap": None, "hero": False, "part_kinds": []}
        kept = tb.merge_same_content([dict(first, images=[], users=["A"]), third], lambda entry: 1)
        self.assertIsNone(kept[0]["part_cap"])

    # The kind a picture is reported under is the one with the largest cap, the first by name on a tie.
    def test_report_kind(self):
        self.assertEqual(tb.report_kind(SIZES, ["dressing", "item"]), "item")
        self.assertEqual(tb.report_kind({"door": 512, "item": 512}, ["item", "door"]), "door")
        self.assertEqual(tb.report_kind(SIZES, ["window"]), "")

    # file_entry carries the part kind only when there is one.
    def test_file_entry_part_kind(self):
        self.assertNotIn("part_kind", tb.file_entry("a.png", 4, 4, 4, 4, 10))
        self.assertEqual(tb.file_entry("a.png", 4, 4, 8, 8, 10, part_kind="item")["part_kind"], "item")


class LightBudget(unittest.TestCase):
    BUDGET = {"lights": {"l1": {"shadow": False, "range": 7.5}, "l2": {"shadow": True}}}

    # A light the budget names gets its shadow switch and range; the range is empty when the budget gives none.
    def test_values(self):
        self.assertEqual(light_budget_rules.values_for(self.BUDGET, "l1"), (False, 7.5))
        self.assertEqual(light_budget_rules.values_for(self.BUDGET, "l2"), (True, None))

    # Lights the budget does not name, a missing id and no budget give nothing.
    def test_nothing(self):
        self.assertIsNone(light_budget_rules.values_for(self.BUDGET, "l9"))
        self.assertIsNone(light_budget_rules.values_for(self.BUDGET, None))
        self.assertIsNone(light_budget_rules.values_for(None, "l1"))


class Cull(unittest.TestCase):
    # The first class that holds the size gives its distance.
    def test_classes(self):
        self.assertEqual(cull_rules.distance_for(CLASSES, 0.1), 10.0)
        self.assertEqual(cull_rules.distance_for(CLASSES, 0.15), 10.0)
        self.assertEqual(cull_rules.distance_for(CLASSES, 0.3), 25.0)

    # A class that is never culled, a prop above every class and no classes give none.
    def test_none(self):
        self.assertIsNone(cull_rules.distance_for(CLASSES, 1.0))
        self.assertIsNone(cull_rules.distance_for(CLASSES, 2.0))
        self.assertIsNone(cull_rules.distance_for(None, 0.1))
        self.assertIsNone(cull_rules.distance_for([], 0.1))

    # Only items and set dressing are props.
    def test_props(self):
        self.assertTrue(cull_rules.is_prop("item"))
        self.assertTrue(cull_rules.is_prop("dressing"))
        self.assertFalse(cull_rules.is_prop("walls"))
        self.assertFalse(cull_rules.is_prop("door"))
        self.assertFalse(cull_rules.is_prop(None))


if __name__ == "__main__":
    unittest.main()
