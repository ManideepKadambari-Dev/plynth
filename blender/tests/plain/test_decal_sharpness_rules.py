"""The rules that keep decal pictures sharp (issue 125) without Blender: the drawn sample pictures are at least 2048
pixels on their longer side, and a picture only decals show is never capped. Run:
python -I blender/tests/plain/run_plain_tests.py test_decal_sharpness_rules.py
"""
import glob
import json
import os
import sys
import unittest

BLENDER = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
if BLENDER not in sys.path:
    sys.path.insert(0, BLENDER)

try:
    from plynth.exporting import texture_budget as tb  # noqa: E402
    from plynth.imagehead import header_size  # noqa: E402
except ImportError:
    raise unittest.SkipTest("numpy is not installed")

SAMPLES = os.path.join(BLENDER, "..", "samples", "decals")
SIZES = {"item": 1024, "dressing": 512}
BUDGET = {"max_size": 1024, "small_item_max_size": 256}


class SamplePictures(unittest.TestCase):
    # Every sample decal has a colour and an opacity picture of 2048 pixels or more on the longer side.
    def test_every_picture_is_large(self):
        folders = sorted(glob.glob(os.path.join(SAMPLES, "decal_*")))
        self.assertGreaterEqual(len(folders), 12)
        for folder in folders:
            with open(os.path.join(folder, "material.json"), encoding="utf-8") as handle:
                maps = json.load(handle)["maps"]
            for name in ("base_color", "opacity"):
                width, height = header_size(os.path.join(folder, maps[name]))
                self.assertGreaterEqual(max(width, height), 2048, "%s %s" % (os.path.basename(folder), name))


class DecalCaps(unittest.TestCase):
    # A decal picture gets no cap, not the general one, the small item one or a part one.
    def test_decal_is_never_capped(self):
        self.assertIsNone(tb.cap_for(True, BUDGET, 512, decal=True))
        self.assertIsNone(tb.cap_for(False, BUDGET, None, decal=True))
        self.assertEqual(tb.cap_for(False, BUDGET, None), 1024)

    # A material only decals show is a decal usage; any other user of it makes it an ordinary one.
    def test_decal_usage(self):
        usage = {}
        tb.note_usage(usage, "Crack", "decal", None, False)
        tb.note_usage(usage, "Mixed", "decal", None, False)
        tb.note_usage(usage, "Mixed", "item", None, False)
        tb.note_usage(usage, "Brick", "walls", None, False)
        self.assertTrue(tb.entry_usage(usage, ["Crack"], SIZES)["decal"])
        self.assertFalse(tb.entry_usage(usage, ["Mixed"], SIZES)["decal"])
        self.assertFalse(tb.entry_usage(usage, ["Brick"], SIZES)["decal"])
        self.assertFalse(tb.entry_usage(usage, ["Crack", "Brick"], SIZES)["decal"])
        self.assertFalse(tb.entry_usage(usage, ["Crack", "Unknown"], SIZES)["decal"])
        self.assertFalse(tb.entry_usage(usage, [], SIZES)["decal"])

    # Two equal pictures merged stay decals only when both were.
    def test_merge_keeps_decal_only_when_both_are(self):
        def entry(decal):
            return {"images": [], "small": False, "users": ["A"], "uses": [], "part_cap": None, "hero": False,
                    "part_kinds": [], "decal": decal}
        merged = tb.merge_same_content([entry(True), entry(True)], lambda e: 1)
        self.assertTrue(merged[0]["decal"])
        merged = tb.merge_same_content([entry(True), entry(False)], lambda e: 1)
        self.assertFalse(merged[0]["decal"])


if __name__ == "__main__":
    unittest.main()
