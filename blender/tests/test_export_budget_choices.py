import os
import unittest

import bpy

from export_helpers import ExportTest, fixture_project


class ExportBudgetChoiceTests(ExportTest):
    # Saves a copy of the shared build with clean materials and a ceiling light marker added, as the build makes one.
    def blend_with_light(self):
        project = fixture_project(clean=True)
        bpy.ops.wm.open_mainfile(filepath=project + "/build/building.blend")
        light = bpy.data.objects.new("Light_f1_l1", bpy.data.lights.new("Light_f1_l1", "POINT"))
        light.location = (2.0, -2.0, 2.9)
        light["plynth_id"] = "l1"
        light["plynth_kind"] = "light"
        bpy.context.scene.collection.objects.link(light)
        copy = self.path("lit", "building.blend")
        os.makedirs(os.path.dirname(copy))
        bpy.ops.wm.save_as_mainfile(filepath=copy, copy=True, relative_remap=False)
        return copy

    # Returns the texture files of a result by name.
    def pictures(self, result):
        return {entry["file"]: entry for entry in result["output"]["texture_files"]}

    # Without any budget key the export gives no part kind, no cull property and no culled count.
    def test_nothing_changes_without_the_keys(self):
        result = self.export(clean=True)
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("culled_props", result["output"])
        for entry in result["output"]["texture_files"]:
            self.assertNotIn("part_kind", entry)
        self.assertFalse([o for o in bpy.data.objects if "plynth_cull_distance" in o])

    # A light budget turns the named light's shadow off and keeps its range as a property; the report sees it.
    def test_light_budget(self):
        blend = self.blend_with_light()
        params = self.params(blend_file=blend, clean=True, profile="unreal")
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual([light["shadow"] for light in result["output"]["lights"]], [True])
        params = self.params(blend_file=blend, clean=True, profile="unreal")
        params["light_budget"] = {"lights": {"l1": {"shadow": False, "range": 6.5}}}
        self.assert_job_valid(params)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual([light["shadow"] for light in result["output"]["lights"]], [False])
        light = bpy.data.objects["Light_f1_l1"]
        self.assertFalse(light.data.use_shadow)
        self.assertAlmostEqual(light["plynth_range"], 6.5)

    # A light the budget does not name is left alone.
    def test_light_budget_leaves_other_lights(self):
        blend = self.blend_with_light()
        params = self.params(blend_file=blend, clean=True, profile="unreal")
        params["light_budget"] = {"lights": {"other": {"shadow": False}}}
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assertEqual([light["shadow"] for light in result["output"]["lights"]], [True])
        self.assertNotIn("plynth_range", bpy.data.objects["Light_f1_l1"])

    # Cull classes give each item mesh the distance of its size class, and the output counts them.
    def test_cull_distance(self):
        params = self.params(clean=True)
        params["cull"] = {"classes": [{"name": "tiny", "max_side": 0.15, "distance": 10.0},
                                      {"name": "big", "max_side": 100.0, "distance": 30.0}]}
        self.assert_job_valid(params)
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        items = [o for o in bpy.data.objects if o.get("plynth_kind") == "item"]
        self.assertTrue(items)
        for obj in items:
            self.assertEqual(obj["plynth_cull_distance"], 30.0, obj.name)
        self.assertEqual(result["output"]["culled_props"], len(items))
        for obj in bpy.data.objects:
            if obj.get("plynth_kind") not in ("item", "dressing"):
                self.assertNotIn("plynth_cull_distance", obj, obj.name)

    # A class that is never culled gives no property and no count.
    def test_never_culled_class(self):
        params = self.params(clean=True)
        params["cull"] = {"classes": [{"name": "big", "max_side": 100.0, "distance": 0.0}]}
        result = self.export(params=params)
        self.assertTrue(result["ok"], result["error"])
        self.assertNotIn("culled_props", result["output"])

    # A part cap names the kind of the pictures only items show when streaming is asked, keeps them within the cap and
    # never makes one larger, and leaves the pictures a wall shows at their size. The
    # sofa's pictures are one colour, which the export writes 4 by 4 (issue 182), so the cap has nothing to make
    # smaller here; TextureBudgetTests.test_part_cap checks the cap on a large picture.
    def test_part_texture_cap_and_hero(self):
        plain = self.export(clean=True)
        self.assertTrue(plain["ok"], plain["error"])
        before = self.pictures(plain)
        params = self.params(clean=True)
        params["texture_budget"]["max_size"] = None
        params["texture_budget"]["small_item_max_size"] = None
        params["texture_budget"]["part_max_size"] = {"item": 128}
        params["texture_budget"]["part_streaming"] = True
        self.assert_job_valid(params)
        capped = self.export(params=params)
        self.assertTrue(capped["ok"], capped["error"])
        after = self.pictures(capped)
        kinds = {name: entry.get("part_kind") for name, entry in after.items()}
        self.assertIn("item", kinds.values())
        for name, entry in after.items():
            if entry.get("part_kind"):
                self.assertLessEqual(max(entry["width"], entry["height"]), 128, name)
                if max(before[name]["width"], before[name]["height"]) <= 128:
                    self.assertEqual((entry["width"], entry["height"]), (before[name]["width"], before[name]["height"]),
                                     name)
            elif name in before:
                self.assertEqual((entry["width"], entry["height"]), (before[name]["width"], before[name]["height"]), name)
        # The same job with every catalog material a hero changes nothing for the sofa: its materials came with the
        # asset and have no catalog id, so they cannot be heroes and keep their kind. The catalog paint only shows on
        # the shell and names no kind. TextureBudgetTests.test_part_cap checks a hero item picture.
        from export_helpers import _clean_fixture
        heroes = sorted({m["material"] for m in _clean_fixture["materials"] if m.get("material")})
        params = self.params(clean=True)
        params["texture_budget"]["max_size"] = None
        params["texture_budget"]["small_item_max_size"] = None
        params["texture_budget"]["part_max_size"] = {"item": 128}
        params["texture_budget"]["part_streaming"] = True
        params["texture_budget"]["hero_materials"] = heroes
        kept = self.export(params=params)
        self.assertTrue(kept["ok"], kept["error"])
        self.assertEqual({name: entry.get("part_kind") for name, entry in self.pictures(kept).items()}, kinds)


if __name__ == "__main__":
    unittest.main()
